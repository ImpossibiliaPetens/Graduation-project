// 单车位光敏停车板固件
//  - PA0 光敏电阻测"是否被挡光":上电标定基准 + 迟滞 + 去抖
//  - 绿灯 PB12:空闲亮,有车灭;SG90 收费杆 PA8:空闲抬杆,有车落杆
//  - MQ-135 (PA4 AO / PA9 DO):预热 60 s 后显示相对变化,超阈值报警
//  - SH1106 OLED (I2C1 PB6/PB7) 显示状态
//  - 串口日志 + 命令(USART2 PA2/PA3,115200),见 logger.h
#include <Arduino.h>
#include <U8g2lib.h>
#include <Servo.h>
#include <Wire.h>
#include "config.h"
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
    servoDetachAt = now + SERVO_DETACH_MS;
    LOGI("servo", "%s (%dus)", up ? "UP" : "DOWN", up ? SERVO_US_UP : SERVO_US_DOWN);
}

static void applyOutputs(uint32_t now) {
    bool free_ = !slot.occupied();
    digitalWrite(PIN_LED_FREE, free_ ? HIGH : LOW);
    moveBarrier(free_, now);
}

static void startCalibration(uint32_t now, const char* why) {
    slot.startCalibration(now, CALIBRATE_MS);
    digitalWrite(PIN_LED_FREE, HIGH);
    moveBarrier(true, now);
    LOGI("cal", "start (%s), %d ms, slot must be EMPTY", why, CALIBRATE_MS);
}

static void drawUi(uint32_t now) {
    char buf[32];
    oled.clearBuffer();
    oled.setFont(u8g2_font_6x10_tr);
    oled.drawStr(0, 11, "P1");
    oled.setFont(u8g2_font_logisoso20_tr);
    const char* st;
    if (slot.calibrating()) st = "CAL...";
    else if (slot.fault()) st = "LDR ERR";
    else st = slot.occupied() ? "FULL" : "FREE";
    oled.drawStr(24, 22, st);

    oled.setFont(u8g2_font_6x10_tr);
    snprintf(buf, sizeof buf, "LDR %4u base %4u", slot.raw(), slot.baseline());
    oled.drawStr(0, 36, buf);
    if (slot.weakBaseline()) oled.drawStr(0, 46, "! base too bright/dark");

    if (gas.warmingUp()) {
        snprintf(buf, sizeof buf, "MQ warm-up %lus", (unsigned long)gas.warmupLeftSec(now));
    } else {
        snprintf(buf, sizeof buf, "MQ %+d %s", gas.rise(), gas.alarm() ? "ALARM" : "ok");
    }
    oled.drawStr(0, 62, buf);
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
    if (servoAttached && (int32_t)(now - servoDetachAt) >= 0) {
        barrier.detach();
        servoAttached = false;
    }

    if (now - tUi >= UI_PERIOD_MS) {
        tUi = now;
        drawUi(now);
    }
    if (now - tHb >= HEARTBEAT_MS) {
        tHb = now;
        LOGD("hb", "ldr=%u base=%u cover=%d occ=%d fault=%d | mq=%d raw_do=%d warm=%d alarm=%d", slot.raw(),
             slot.baseline(), slot.coverAmount(), slot.occupied(), slot.fault(), gas.rise(), doHit, gas.warmingUp(),
             gas.alarm());
    }
}
