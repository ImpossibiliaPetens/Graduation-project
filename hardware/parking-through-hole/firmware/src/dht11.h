// DHT11 单总线读取(bit-bang,读取期间约 4 ms 关中断)
#pragma once
#include <Arduino.h>

// 成功返回 true;temp 单位 ℃,hum 单位 %RH(DHT11 只有整数精度)
static inline bool dht11Read(uint32_t pin, int& temp, int& hum) {
    uint8_t d[5] = {0, 0, 0, 0, 0};
    pinMode(pin, OUTPUT);
    digitalWrite(pin, LOW);
    delay(20);  // 起始信号:拉低 ≥18 ms
    pinMode(pin, INPUT_PULLUP);
    delayMicroseconds(30);

    auto waitLevel = [&](int level, uint32_t timeoutUs) -> int32_t {
        uint32_t t0 = micros();
        while (digitalRead(pin) == level) {
            if (micros() - t0 > timeoutUs) return -1;
        }
        return (int32_t)(micros() - t0);
    };

    noInterrupts();
    bool ok = true;
    // 响应:低 80 µs + 高 80 µs
    if (waitLevel(HIGH, 100) < 0) ok = false;  // 等总线被拉低
    if (ok && waitLevel(LOW, 120) < 0) ok = false;
    if (ok && waitLevel(HIGH, 120) < 0) ok = false;
    for (int i = 0; ok && i < 40; i++) {
        if (waitLevel(LOW, 100) < 0) { ok = false; break; }   // 每位以 ~50 µs 低电平开头
        int32_t high = waitLevel(HIGH, 120);                   // 高电平 ~27 µs=0,~70 µs=1
        if (high < 0) { ok = false; break; }
        d[i / 8] <<= 1;
        if (high > 40) d[i / 8] |= 1;
    }
    interrupts();
    if (!ok) return false;
    if ((uint8_t)(d[0] + d[1] + d[2] + d[3]) != d[4]) return false;
    hum = d[0];
    temp = d[2];
    return true;
}
