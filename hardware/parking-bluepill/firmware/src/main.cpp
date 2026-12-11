// 单车位光敏停车板固件
//  - PA0 光敏电阻测"是否被挡光":上电标定基准 + 迟滞 + 去抖
//  - 绿灯 PB12:空闲亮,有车灭;SG90 收费杆 PA8:空闲抬杆,有车落杆
//  - MQ-135 (PA4 AO / PA9 DO):预热 60 s 后显示相对变化,超阈值报警
//  - SH1106 OLED (I2C1 PB6/PB7) 显示状态
#include <Arduino.h>
#include <U8g2lib.h>
#include <Servo.h>
#include <Wire.h>
#include "config.h"
#include "parking_logic.h"

#if OLED_IS_SH1106
U8G2_SH1106_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);
#else
U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);
#endif

#if ENABLE_LOG
#define LogSerial Serial  // 本变体默认 Serial = USART2(PA2 TX / PA3 RX),不占用 PA9/PA10
#define LOG(...) LogSerial.printf(__VA_ARGS__)
#else
#define LOG(...) ((void)0)
#endif

static SlotDetector slot(COVER_VOLTAGE_RISES, LDR_ON_DELTA, LDR_OFF_DELTA, LDR_DEBOUNCE_MS);
static GasMonitor gas(MQ_WARMUP_MS, MQ_ALARM_ON, MQ_ALARM_OFF);
static Servo barrier;
static bool servoAttached = false;
static uint32_t servoDetachAt = 0;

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
}

static void applyOutputs(uint32_t now) {
    bool free_ = !slot.occupied();
    digitalWrite(PIN_LED_FREE, free_ ? HIGH : LOW);
    moveBarrier(free_, now);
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

void setup() {
#if ENABLE_LOG
    LogSerial.begin(115200);
#endif
    pinMode(PIN_LED_FREE, OUTPUT);
    pinMode(PIN_MQ_DO, INPUT);  // 模块自带上拉/推挽,板上没有外加电阻
    pinMode(PIN_LDR, INPUT_ANALOG);
    pinMode(PIN_MQ_AO, INPUT_ANALOG);
    analogReadResolution(12);

    Wire.setSCL(PIN_I2C_SCL);
    Wire.setSDA(PIN_I2C_SDA);
    oled.begin();

    uint32_t now = millis();
    slot.startCalibration(now, CALIBRATE_MS);
    digitalWrite(PIN_LED_FREE, HIGH);
    moveBarrier(true, now);
    LOG("parking single-slot firmware start, calibrating %d ms\r\n", CALIBRATE_MS);
}

void loop() {
    static uint32_t tLoop = 0, tUi = 0, tLog = 0;
    uint32_t now = millis();
    if (now - tLoop < LOOP_PERIOD_MS) return;
    tLoop = now;

    slot.update(readAvg(PIN_LDR), now);
    bool doHit = digitalRead(PIN_MQ_DO) == (MQ_DO_ACTIVE_LOW ? LOW : HIGH);
    // 预热期间 DO 还不稳定,不让它触发报警
    gas.update(readAvg(PIN_MQ_AO), gas.warmingUp() ? false : doHit, now);

    if (slot.takeChanged()) {
        applyOutputs(now);
        LOG("slot -> %s\r\n", slot.occupied() ? "OCCUPIED" : "FREE");
    }
    if (servoAttached && (int32_t)(now - servoDetachAt) >= 0) {
        barrier.detach();
        servoAttached = false;
    }

    if (now - tUi >= UI_PERIOD_MS) {
        tUi = now;
        drawUi(now);
    }
    if (now - tLog >= LOG_PERIOD_MS) {
        tLog = now;
        LOG("ldr=%u base=%u cover=%d occ=%d fault=%d | mq=%d warm=%d alarm=%d\r\n", slot.raw(), slot.baseline(),
            slot.coverAmount(), slot.occupied(), slot.fault(), gas.rise(), gas.warmingUp(), gas.alarm());
    }
}
