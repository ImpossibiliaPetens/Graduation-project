// 直插版停车板固件
//  - PA0 光敏电阻测"是否被挡光":上电标定 + 迟滞 + 去抖;按键 PB9 短按重新标定、长按静音
//  - 绿灯 PB0 = 空闲,红灯 PB1 = 有车;蜂鸣器 PA8:有车切换短响,空气报警间断响
//  - MQ-135 (PA1 AO / PA10 DO):预热 60 s 后显示相对变化;DHT11 (PB8) 温湿度
//  - SSD1306/SH1106 OLED (I2C1 PB6/PB7)
//  - 串口日志 + 命令(USART2 PA2/PA3,115200),见 logger.h
#include <Arduino.h>
#include <U8g2lib.h>
#include <Wire.h>
#include "config.h"
#include "dht11.h"
#include "logger.h"
#include "parking_logic.h"

#if OLED_IS_SH1106
U8G2_SH1106_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);
#else
U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);
#endif

static SlotDetector slot(COVER_VOLTAGE_FALLS, LDR_ON_DELTA, LDR_OFF_DELTA, LDR_DEBOUNCE_MS);
static GasMonitor gas(MQ_WARMUP_MS, MQ_ALARM_ON, MQ_ALARM_OFF);

static bool muted = false;
static int dhtTemp = 0, dhtHum = 0;
static bool dhtOk = false;
static uint32_t dhtFails = 0;       // 连续读失败次数
static uint32_t occupiedCount = 0;  // 本次上电以来"有车"的次数

// ---- 非阻塞蜂鸣器 ----
static uint32_t beepUntil = 0;
static void beepOnce(uint32_t ms, uint32_t now) {
    if (!muted) beepUntil = now + ms;
}
static void updateBuzzer(uint32_t now) {
    bool on = false;
    if (!muted) {
        if ((int32_t)(beepUntil - now) > 0) on = true;
        else if (gas.alarm()) on = (now % (BEEP_ALARM_ON_MS + BEEP_ALARM_OFF_MS)) < BEEP_ALARM_ON_MS;
    }
    digitalWrite(PIN_BUZZER, on ? HIGH : LOW);
}

// ---- 按键:短按 / 长按 ----
enum BtnEvent { BTN_NONE, BTN_SHORT, BTN_LONG };
static BtnEvent pollButton(uint32_t now) {
    static bool stable = false, lastRaw = false, longFired = false;
    static uint32_t changeAt = 0, downAt = 0;
    bool raw = digitalRead(PIN_BUTTON) == LOW;
    if (raw != lastRaw) {
        lastRaw = raw;
        changeAt = now;
    }
    if ((uint32_t)(now - changeAt) < BTN_DEBOUNCE_MS || raw == stable) {
        if (stable && !longFired && now - downAt >= BTN_LONG_MS) {
            longFired = true;
            return BTN_LONG;
        }
        return BTN_NONE;
    }
    stable = raw;
    if (stable) {
        downAt = now;
        longFired = false;
        return BTN_NONE;
    }
    return longFired ? BTN_NONE : BTN_SHORT;
}

static uint16_t readAvg(uint32_t pin) {
    uint32_t s = 0;
    for (int i = 0; i < ADC_SAMPLES; i++) s += analogRead(pin);
    return (uint16_t)(s / ADC_SAMPLES);
}

static void applyLeds() {
    bool occ = slot.occupied();
    digitalWrite(PIN_LED_GREEN, occ ? LOW : HIGH);
    digitalWrite(PIN_LED_RED, occ ? HIGH : LOW);
}

static void startCalibration(uint32_t now, const char* why) {
    slot.startCalibration(now, CALIBRATE_MS);
    applyLeds();
    LOGI("cal", "start (%s), %d ms, slot must be EMPTY", why, CALIBRATE_MS);
}

static void setMuted(bool m) {
    muted = m;
    beepUntil = 0;
    LOGI("buzz", "mute=%d", muted);
}

static void drawUi(uint32_t now) {
    char buf[32];
    oled.clearBuffer();
    oled.setFont(u8g2_font_6x10_tr);
    oled.drawStr(0, 9, "Parking");
    if (muted) oled.drawStr(104, 9, "MUTE");

    oled.setFont(u8g2_font_logisoso20_tr);
    const char* st;
    if (slot.calibrating()) st = "CAL...";
    else if (slot.fault()) st = "LDR ERR";
    else st = slot.occupied() ? "FULL" : "FREE";
    oled.drawStr(0, 34, st);

    oled.setFont(u8g2_font_6x10_tr);
    snprintf(buf, sizeof buf, "LDR %4u base %4u", slot.raw(), slot.baseline());
    oled.drawStr(0, 45, buf);
    if (dhtOk) snprintf(buf, sizeof buf, "T %dC  H %d%%", dhtTemp, dhtHum);
    else snprintf(buf, sizeof buf, "DHT11 --");
    oled.drawStr(0, 55, buf);
    if (gas.warmingUp()) snprintf(buf, sizeof buf, "MQ warm-up %lus", (unsigned long)gas.warmupLeftSec(now));
    else snprintf(buf, sizeof buf, "MQ %+d %s", gas.rise(), gas.alarm() ? "ALARM" : "ok");
    oled.drawStr(0, 64, buf);
    oled.sendBuffer();
}

// ---- 状态变化 → 日志 ----
static void logTransitions(bool doHit) {
    static bool wasCal = true, wasFault = false, wasWarm = true, wasAlarm = false;
    if (wasCal && !slot.calibrating()) {
        if (slot.haveBaseline()) {
            LOGI("cal", "done, baseline=%u", slot.baseline());
            if (slot.weakBaseline())
                LOGW("cal", "baseline %u too dark, ON delta %d may never be reached", slot.baseline(), LDR_ON_DELTA);
        } else {
            LOGE("cal", "failed: no valid LDR reading (raw=%u)", slot.raw());
        }
    }
    wasCal = slot.calibrating();
    if (slot.fault() != wasFault) {
        wasFault = slot.fault();
        if (wasFault) LOGE("ldr", "fault: raw=%u out of range, check LDR1 / R1", slot.raw());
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

static void readDht() {
    int t, h;
    bool ok = dht11Read(PIN_DHT11, t, h);
    if (ok) {
        if (!dhtOk) LOGI("dht", "ok T=%dC H=%d%% (after %lu fails)", t, h, (unsigned long)dhtFails);
        else if (t != dhtTemp || h != dhtHum) LOGI("dht", "T=%dC H=%d%%", t, h);
        dhtTemp = t;
        dhtHum = h;
        dhtFails = 0;
    } else {
        dhtFails++;
        // 第一次失败和之后每 30 次(约 1 分钟)记一条,避免刷屏
        if (dhtFails == 1 || dhtFails % 30 == 0)
            LOGW("dht", "read failed x%lu, check J4 wiring/pull-up", (unsigned long)dhtFails);
    }
    dhtOk = ok;
}

// ---- 串口命令 ----
static void logStatus(uint32_t now) {
    LOGI("stat", "up=%lus slot=%s count=%lu ldr=%u base=%u cover=%d fault=%d weak=%d mute=%d", (unsigned long)(now / 1000),
         slot.calibrating() ? "CAL" : (slot.occupied() ? "FULL" : "FREE"), (unsigned long)occupiedCount, slot.raw(),
         slot.baseline(), slot.coverAmount(), slot.fault(), slot.weakBaseline(), muted);
    LOGI("stat", "mq rise=%+d warm=%lus alarm=%d | dht ok=%d T=%dC H=%d%% fails=%lu", gas.rise(),
         (unsigned long)gas.warmupLeftSec(now), gas.alarm(), dhtOk, dhtTemp, dhtHum, (unsigned long)dhtFails);
}

static void handleCommand(const char* line, uint32_t now) {
    char a[12] = "", b[12] = "";
    if (sscanf(line, "%11s %11s", a, b) < 1) return;
    LOGI("cmd", "> %s", line);
    if (!strcmp(a, "help")) {
        logPrintRaw("commands: help | status | dump | level e|w|i|d | cal | mute on|off | beep\n");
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
    } else if (!strcmp(a, "mute")) {
        setMuted(strcmp(b, "off") != 0);
    } else if (!strcmp(a, "beep")) {
        beepOnce(300, now);  // 测试蜂鸣器(静音时不响)
    } else {
        logPrintRaw("unknown command, type help\n");
    }
}

void setup() {
    logBegin();
    pinMode(PIN_LED_GREEN, OUTPUT);
    pinMode(PIN_LED_RED, OUTPUT);
    pinMode(PIN_BUZZER, OUTPUT);
    digitalWrite(PIN_BUZZER, LOW);
    pinMode(PIN_BUTTON, INPUT_PULLUP);
    pinMode(PIN_MQ_DO, INPUT);
    pinMode(PIN_LDR, INPUT_ANALOG);
    pinMode(PIN_MQ_AO, INPUT_ANALOG);
    analogReadResolution(12);

    Wire.setSCL(PIN_I2C_SCL);
    Wire.setSDA(PIN_I2C_SDA);
    oled.begin();

    LOGI("boot", "parking through-hole (96x68) firmware, built " __DATE__ " " __TIME__);
    LOGI("boot", "LDR on/off=%d/%d debounce=%dms, MQ warm-up %lus, type 'help' for commands", LDR_ON_DELTA,
         LDR_OFF_DELTA, LDR_DEBOUNCE_MS, (unsigned long)(MQ_WARMUP_MS / 1000));
    startCalibration(millis(), "boot");
}

void loop() {
    static uint32_t tLoop = 0, tUi = 0, tHb = 0, tDht = 0;
    uint32_t now = millis();
    updateBuzzer(now);

    char cmd[48];
    if (logReadLine(cmd, sizeof cmd)) handleCommand(cmd, now);

    if (now - tLoop < LOOP_PERIOD_MS) return;
    tLoop = now;

    switch (pollButton(now)) {
        case BTN_SHORT:
            LOGI("btn", "short press");
            startCalibration(now, "button");
            break;
        case BTN_LONG:
            LOGI("btn", "long press");
            setMuted(!muted);
            break;
        default: break;
    }

    slot.update(readAvg(PIN_LDR), now);
    bool doHit = digitalRead(PIN_MQ_DO) == (MQ_DO_ACTIVE_LOW ? LOW : HIGH);
    gas.update(readAvg(PIN_MQ_AO), gas.warmingUp() ? false : doHit, now);
    logTransitions(doHit);

    if (slot.takeChanged()) {
        if (slot.occupied()) occupiedCount++;
        LOGI("slot", "-> %s (ldr=%u base=%u cover=%d) count=%lu", slot.occupied() ? "OCCUPIED" : "FREE", slot.raw(),
             slot.baseline(), slot.coverAmount(), (unsigned long)occupiedCount);
        applyLeds();
        beepOnce(BEEP_OCCUPY_MS, now);
    }

    if (now - tDht >= DHT_PERIOD_MS) {
        tDht = now;
        readDht();
    }
    if (now - tUi >= UI_PERIOD_MS) {
        tUi = now;
        drawUi(now);
    }
    if (now - tHb >= HEARTBEAT_MS) {
        tHb = now;
        LOGD("hb", "ldr=%u base=%u cover=%d occ=%d fault=%d | mq=%d raw_do=%d warm=%d alarm=%d | dht=%d %dC %d%%",
             slot.raw(), slot.baseline(), slot.coverAmount(), slot.occupied(), slot.fault(), gas.rise(), doHit,
             gas.warmingUp(), gas.alarm(), dhtOk, dhtTemp, dhtHum);
    }
}
