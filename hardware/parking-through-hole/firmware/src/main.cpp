// 直插版停车板固件
//  - PA0 光敏电阻测"是否被挡光":上电标定 + 迟滞 + 去抖;按键 PB9 短按重新标定、长按静音
//  - 绿灯 PB0 = 空闲,红灯 PB1 = 有车;蜂鸣器 PA8:有车切换短响,空气报警间断响
//  - MQ-135 (PA1 AO / PA10 DO):预热 60 s 后显示相对变化;DHT11 (PB8) 温湿度
//  - SSD1306/SH1106 OLED (I2C1 PB6/PB7)
#include <Arduino.h>
#include <U8g2lib.h>
#include <Wire.h>
#include "config.h"
#include "dht11.h"
#include "parking_logic.h"

#if OLED_IS_SH1106
U8G2_SH1106_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);
#else
U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);
#endif

#if ENABLE_LOG
#define LOG(...) Serial.printf(__VA_ARGS__)
#else
#define LOG(...) ((void)0)
#endif

static SlotDetector slot(COVER_VOLTAGE_FALLS, LDR_ON_DELTA, LDR_OFF_DELTA, LDR_DEBOUNCE_MS);
static GasMonitor gas(MQ_WARMUP_MS, MQ_ALARM_ON, MQ_ALARM_OFF);

static bool muted = false;
static int dhtTemp = 0, dhtHum = 0;
static bool dhtOk = false;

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

void setup() {
#if ENABLE_LOG
    Serial.begin(115200);
#endif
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

    slot.startCalibration(millis(), CALIBRATE_MS);
    applyLeds();
    LOG("parking through-hole firmware start, calibrating %d ms\r\n", CALIBRATE_MS);
}

void loop() {
    static uint32_t tLoop = 0, tUi = 0, tLog = 0, tDht = 0;
    uint32_t now = millis();
    updateBuzzer(now);
    if (now - tLoop < LOOP_PERIOD_MS) return;
    tLoop = now;

    switch (pollButton(now)) {
        case BTN_SHORT:
            slot.startCalibration(now, CALIBRATE_MS);
            applyLeds();
            LOG("recalibrate\r\n");
            break;
        case BTN_LONG:
            muted = !muted;
            beepUntil = 0;
            LOG("mute=%d\r\n", muted);
            break;
        default: break;
    }

    slot.update(readAvg(PIN_LDR), now);
    bool doHit = digitalRead(PIN_MQ_DO) == (MQ_DO_ACTIVE_LOW ? LOW : HIGH);
    gas.update(readAvg(PIN_MQ_AO), gas.warmingUp() ? false : doHit, now);

    if (slot.takeChanged()) {
        applyLeds();
        beepOnce(BEEP_OCCUPY_MS, now);
        LOG("slot -> %s\r\n", slot.occupied() ? "OCCUPIED" : "FREE");
    }

    if (now - tDht >= DHT_PERIOD_MS) {
        tDht = now;
        int t, h;
        dhtOk = dht11Read(PIN_DHT11, t, h);
        if (dhtOk) { dhtTemp = t; dhtHum = h; }
    }
    if (now - tUi >= UI_PERIOD_MS) {
        tUi = now;
        drawUi(now);
    }
    if (now - tLog >= LOG_PERIOD_MS) {
        tLog = now;
        LOG("ldr=%u base=%u cover=%d occ=%d fault=%d | mq=%d warm=%d alarm=%d | dht=%d %dC %d%%\r\n", slot.raw(),
            slot.baseline(), slot.coverAmount(), slot.occupied(), slot.fault(), gas.rise(), gas.warmingUp(),
            gas.alarm(), dhtOk, dhtTemp, dhtHum);
    }
}
