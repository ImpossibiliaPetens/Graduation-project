// 单车位光敏停车板固件
//  - PA0 光敏电阻测"是否被挡光":上电标定基准 + 迟滞 + 去抖
//  - 绿灯 PB12:空闲亮,有车灭;SG90 收费杆 PA8:平时落杆;开关放车进场,车走了自动抬杆放行
//  - MQ-135 (PA4 AO / PA9 DO):预热 60 s 后显示相对变化,超阈值报警
//  - SH1106 OLED (I2C1 PB6/PB7) 显示状态
//  - 串口日志 + 命令(USART2 PA2/PA3,115200),见 logger.h
//  - 微动开关 PB13:保安按下抬杆;车位检测到有车立即落杆
#include <Arduino.h>
#include <U8g2lib.h>
#include <Servo.h>
#include <Wire.h>
#include "config.h"
#include "font_cn.h"
#include "logger.h"
#include "parking_logic.h"

#if OLED_IS_SH1106
U8G2_SH1106_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);
#else
U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);
#endif

static SlotDetector slot(COVER_VOLTAGE_RISES, LDR_ON_DELTA, LDR_OFF_DELTA, LDR_DEBOUNCE_MS);
static GasMonitor gas(MQ_WARMUP_MS, MQ_ALARM_ON, MQ_ALARM_OFF);
static Servo barrier;
static bool servoAttached = false;
static uint32_t servoDetachAt = 0;
static uint32_t occupiedCount = 0;  // 本次上电以来"有车"的次数
static bool gateUp = false;         // 最近一次给舵机的指令,屏幕显示用
static uint32_t pressCount = 0;     // 开关按下次数,屏幕显示用

static uint16_t readAvg(uint32_t pin) {
    uint32_t s = 0;
    for (int i = 0; i < ADC_SAMPLES; i++) s += analogRead(pin);
    return (uint16_t)(s / ADC_SAMPLES);
}

static void moveBarrier(bool up, uint32_t now) {
    if (!servoAttached) {
        barrier.attach(PIN_SERVO, 500, 2500);
        servoAttached = true;
    }
    barrier.writeMicroseconds(up ? SERVO_US_UP : SERVO_US_DOWN);
    gateUp = up;
    servoDetachAt = now + SERVO_DETACH_MS;
    LOGI("servo", "%s (%dus)", up ? "UP" : "DOWN", up ? SERVO_US_UP : SERVO_US_DOWN);
}

static bool gateHeld = false;       // 抬杆保持中(开关按住,或倒计时未到)
static bool exiting = false;        // 本次抬杆是因为车离开(放行),不是按开关
static bool buttonDown = false;     // 去抖后的开关状态
static uint32_t holdEndsAt = 0;     // 到这个时刻落杆(开关还按着就继续等)

static void openGate(uint32_t now, bool forExit) {
    gateHeld = true;
    exiting = forExit;
    holdEndsAt = now + GATE_HOLD_MS;
    moveBarrier(true, now);
}

static void closeGate(uint32_t now, const char* why) {
    gateHeld = false;
    LOGI("gate", "close: %s", why);
    moveBarrier(false, now);
}

// 车位状态变化时调用
static void applyOutputs(uint32_t now) {
    bool free_ = !slot.occupied();
    digitalWrite(PIN_LED_FREE, free_ ? HIGH : LOW);
    if (free_) {
        LOGI("gate", "car left -> open");
        openGate(now, true);
    } else if (gateHeld && !buttonDown) {
        closeGate(now, "car parked");
    }
}

// 每次 loop 都调用:按下立即抬杆,松手 GATE_HOLD_MS 后落杆
static void updateButton(uint32_t now) {
    static bool lastRaw = false;
    static uint32_t rawSince = 0;
    bool raw = digitalRead(PIN_BUTTON) == LOW;
    if (raw != lastRaw) {
        lastRaw = raw;
        rawSince = now;
    }
    if (raw != buttonDown && now - rawSince >= BUTTON_DEBOUNCE_MS) {
        buttonDown = raw;
        if (buttonDown) {
            LOGI("btn", "pressed -> open");
            pressCount++;
            openGate(now, false);
        } else {
            holdEndsAt = now + GATE_HOLD_MS;
            LOGI("btn", "released, hold %lu ms", (unsigned long)GATE_HOLD_MS);
        }
    }
    if (gateHeld && !buttonDown && (int32_t)(now - holdEndsAt) >= 0) closeGate(now, "timeout");
}

static void startCalibration(uint32_t now, const char* why) {
    slot.startCalibration(now, CALIBRATE_MS);
    digitalWrite(PIN_LED_FREE, HIGH);
    if (!gateHeld) moveBarrier(false, now);
    LOGI("cal", "start (%s), %d ms, slot must be EMPTY", why, CALIBRATE_MS);
}

// 画一行 UTF-8 文字:ASCII 用 6x12 字体,汉字查 font_cn.h 的 12x12 点阵。y 是这一行的顶部
static void drawText(int x, int y, const char* s) {
    oled.setFont(u8g2_font_6x12_tr);
    while (*s) {
        uint8_t c = (uint8_t)*s;
        if (c < 0x80) {
            oled.drawGlyph(x, y + 10, c);
            x += 6;
            s++;
            continue;
        }
        if (!s[1] || !s[2]) break;
        uint16_t code = ((c & 0x0F) << 12) | ((s[1] & 0x3F) << 6) | (s[2] & 0x3F);  // 汉字是 3 字节
        for (const CnGlyph& g : CN_GLYPHS) {
            if (g.code == code) {
                oled.drawXBMP(x, y, 12, 12, g.bits);
                break;
            }
        }
        x += 12;
        s += 3;
    }
}

// 屏幕四行:车位 / 道闸 / 开关 / 光敏读数与气体
static void drawUi() {
    char buf[48];
    oled.clearBuffer();

    const char* st;
    if (slot.calibrating()) st = "标定中";
    else if (slot.fault()) st = "光敏故障";
    else st = slot.occupied() ? "有车" : "空闲";
    snprintf(buf, sizeof buf, "车位: %s", st);
    drawText(0, 1, buf);

    snprintf(buf, sizeof buf, "道闸: %s%s", gateUp ? "抬起" : "落下",
             gateHeld ? (exiting ? " (放行)" : " (手动)") : "");
    drawText(0, 17, buf);

    snprintf(buf, sizeof buf, "开关: %s  按%lu次", buttonDown ? "按下" : "松开", (unsigned long)pressCount);
    drawText(0, 33, buf);

    // "当前读数/翻转门限":空闲时超过门限算有车,有车时低于门限算离开
    unsigned limit = slot.baseline() + (slot.occupied() ? LDR_OFF_DELTA : LDR_ON_DELTA);
    const char* air = gas.warmingUp() ? "预热" : (gas.alarm() ? "报警" : "正常");
    snprintf(buf, sizeof buf, "光%4u/%-4u 气%s", slot.raw(), slot.calibrating() ? 0u : limit, air);
    drawText(0, 49, buf);

    oled.sendBuffer();
}

// ---- 状态变化 → 日志 ----
static void logTransitions(bool doHit) {
    static bool wasCal = true, wasFault = false, wasWarm = true, wasAlarm = false;
    if (wasCal && !slot.calibrating()) {
        if (slot.haveBaseline()) {
            LOGI("cal", "done, baseline=%u", slot.baseline());
            if (slot.weakBaseline())
                LOGW("cal", "baseline %u too close to 4095, ON delta %d may never be reached", slot.baseline(),
                     LDR_ON_DELTA);
        } else {
            LOGE("cal", "failed: no valid LDR reading (raw=%u)", slot.raw());
        }
    }
    wasCal = slot.calibrating();
    if (slot.fault() != wasFault) {
        wasFault = slot.fault();
        if (wasFault) LOGE("ldr", "fault: raw=%u out of range, check LDR / R5", slot.raw());
        else LOGI("ldr", "fault cleared, raw=%u", slot.raw());
    }
    if (wasWarm && !gas.warmingUp()) LOGI("mq", "warm-up done, baseline=%u", gas.baseline());
    wasWarm = gas.warmingUp();
    if (gas.alarm() != wasAlarm) {
        wasAlarm = gas.alarm();
        if (wasAlarm) LOGW("mq", "ALARM rise=%+d DO=%d", gas.rise(), doHit);
        else LOGI("mq", "alarm cleared rise=%+d", gas.rise());
    }
}

// ---- 串口命令 ----
static void logStatus(uint32_t now) {
    LOGI("stat", "up=%lus slot=%s count=%lu ldr=%u base=%u cover=%d fault=%d weak=%d | mq rise=%+d warm=%lus alarm=%d",
         (unsigned long)(now / 1000), slot.calibrating() ? "CAL" : (slot.occupied() ? "FULL" : "FREE"),
         (unsigned long)occupiedCount, slot.raw(), slot.baseline(), slot.coverAmount(), slot.fault(),
         slot.weakBaseline(), gas.rise(), (unsigned long)gas.warmupLeftSec(now), gas.alarm());
}

static void handleCommand(const char* line, uint32_t now) {
    char a[12] = "", b[12] = "";
    if (sscanf(line, "%11s %11s", a, b) < 1) return;
    LOGI("cmd", "> %s", line);
    if (!strcmp(a, "help")) {
        logPrintRaw("commands: help | status | dump | level e|w|i|d | cal | servo up|down\n");
    } else if (!strcmp(a, "status")) {
        logStatus(now);
    } else if (!strcmp(a, "dump")) {
        logDump();
    } else if (!strcmp(a, "level")) {
        LogLevel lv = b[0] == 'e' ? L_ERR : b[0] == 'w' ? L_WARN : b[0] == 'i' ? L_INFO : L_DBG;
        logSetLevel(lv);
        logPrintRaw("ok\n");
    } else if (!strcmp(a, "cal")) {
        startCalibration(now, "cmd");
    } else if (!strcmp(a, "servo")) {
        moveBarrier(strcmp(b, "down") != 0, now);  // 测试用,下次车位状态变化时会恢复
    } else {
        logPrintRaw("unknown command, type help\n");
    }
}

void setup() {
    logBegin();
    pinMode(PIN_LED_FREE, OUTPUT);
    pinMode(PIN_MQ_DO, INPUT);  // 模块自带上拉/推挽,板上没有外加电阻
    pinMode(PIN_LDR, INPUT_ANALOG);
    pinMode(PIN_MQ_AO, INPUT_ANALOG);
    pinMode(PIN_BUTTON, INPUT_PULLUP);
    analogReadResolution(12);

    Wire.setSCL(PIN_I2C_SCL);
    Wire.setSDA(PIN_I2C_SDA);
    oled.begin();

    LOGI("boot", "parking single-slot (70x60) firmware, built " __DATE__ " " __TIME__);
    LOGI("boot", "LDR on/off=%d/%d debounce=%dms, MQ warm-up %lus, type 'help' for commands", LDR_ON_DELTA,
         LDR_OFF_DELTA, LDR_DEBOUNCE_MS, (unsigned long)(MQ_WARMUP_MS / 1000));
    startCalibration(millis(), "boot");
}

void loop() {
    static uint32_t tLoop = 0, tUi = 0, tHb = 0;
    uint32_t now = millis();

    char cmd[48];
    if (logReadLine(cmd, sizeof cmd)) handleCommand(cmd, now);
    updateButton(now);

    // 舵机到位后断开脉冲(放在节拍判断之前,手动抬杆时也要及时处理)
    if (servoAttached && (int32_t)(now - servoDetachAt) >= 0) {
        barrier.detach();
        servoAttached = false;
    }

    if (now - tLoop < LOOP_PERIOD_MS) return;
    tLoop = now;

    slot.update(readAvg(PIN_LDR), now);
    bool doHit = digitalRead(PIN_MQ_DO) == (MQ_DO_ACTIVE_LOW ? LOW : HIGH);
    // 预热期间 DO 还不稳定,不让它触发报警
    gas.update(readAvg(PIN_MQ_AO), gas.warmingUp() ? false : doHit, now);
    logTransitions(doHit);

    if (slot.takeChanged()) {
        if (slot.occupied()) occupiedCount++;
        LOGI("slot", "-> %s (ldr=%u base=%u cover=%d) count=%lu", slot.occupied() ? "OCCUPIED" : "FREE", slot.raw(),
             slot.baseline(), slot.coverAmount(), (unsigned long)occupiedCount);
        applyOutputs(now);
    }

    if (now - tUi >= UI_PERIOD_MS) {
        tUi = now;
        drawUi();
    }
    if (now - tHb >= HEARTBEAT_MS) {
        tHb = now;
        LOGD("hb", "ldr=%u base=%u cover=%d occ=%d fault=%d | mq=%d raw_do=%d warm=%d alarm=%d", slot.raw(),
             slot.baseline(), slot.coverAmount(), slot.occupied(), slot.fault(), gas.rise(), doHit, gas.warmingUp(),
             gas.alarm());
    }
}
