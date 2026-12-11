// 电脑上测试 parking_logic.h:g++ -std=c++11 -I../src host_test.cpp -o /tmp/host_test && /tmp/host_test
#include <cstdio>
#include <cstdlib>
#include "parking_logic.h"

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

static void feed(SlotDetector& d, uint16_t v, uint32_t& t, uint32_t ms, uint32_t step = 50) {
    for (uint32_t e = t + ms; t < e; t += step) d.update(v, t);
}

static void testRises() {  // 单车位板:挡光电压升高
    SlotDetector d(COVER_VOLTAGE_RISES, 800, 400, 1500);
    uint32_t t = 1000;
    d.startCalibration(t, 2000);
    feed(d, 1000, t, 2100);
    CHECK(d.haveBaseline() && d.baseline() == 1000 && !d.occupied());
    feed(d, 1500, t, 3000);            // 变化不够 800
    CHECK(!d.occupied());
    feed(d, 3000, t, 1000);            // 不够去抖时间
    CHECK(!d.occupied());
    feed(d, 3000, t, 1000);
    CHECK(d.occupied() && d.takeChanged());
    feed(d, 1600, t, 3000);            // 回落到 600 > off 400:仍保持有车(迟滞)
    CHECK(d.occupied());
    feed(d, 1300, t, 3000);            // 300 < 400:释放
    CHECK(!d.occupied());
    // 短暂遮挡(<去抖)不触发
    feed(d, 3000, t, 1000);
    feed(d, 1000, t, 2000);
    CHECK(!d.occupied());
}

static void testFalls() {  // 4 车位板:挡光电压下降
    SlotDetector d(COVER_VOLTAGE_FALLS, 800, 400, 1000);
    uint32_t t = 0;
    d.startCalibration(t, 1000);
    feed(d, 3500, t, 1100);
    CHECK(d.baseline() == 3500);
    feed(d, 500, t, 1500);
    CHECK(d.occupied());
    feed(d, 3400, t, 1500);
    CHECK(!d.occupied());
}

static void testFault() {
    SlotDetector d(COVER_VOLTAGE_RISES, 800, 400, 500);
    uint32_t t = 0;
    d.startCalibration(t, 500);
    feed(d, 1000, t, 600);
    feed(d, 4090, t, 2000);  // 贴近满量程视为传感器故障,不改变状态
    CHECK(d.fault() && !d.occupied());
    // 基准太高 → weak
    SlotDetector w(COVER_VOLTAGE_RISES, 800, 400, 500);
    t = 0;
    w.startCalibration(t, 500);
    feed(w, 3600, t, 600);
    CHECK(w.weakBaseline());
}

static void testGas() {
    GasMonitor g(60000, 400, 200);
    uint32_t t = 0;
    for (; t < 60000; t += 100) { g.update(1000, false, t); }
    CHECK(g.warmingUp());
    for (; t < 64000; t += 100) { g.update(1000, false, t); }
    CHECK(!g.warmingUp() && g.baseline() == 1000 && !g.alarm());
    g.update(1300, false, t);
    CHECK(!g.alarm());
    g.update(1500, false, t);
    CHECK(g.alarm());
    g.update(1250, false, t);          // 250 > off 200:保持
    CHECK(g.alarm());
    g.update(1100, false, t);
    CHECK(!g.alarm());
    g.update(1000, true, t);           // DO 触发也报警
    CHECK(g.alarm());
}

int main() {
    testRises();
    testFalls();
    testFault();
    testGas();
    printf(fails ? "%d FAILED\n" : "ALL PASSED\n", fails);
    return fails ? 1 : 0;
}
