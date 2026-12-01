// PetFeeder 底板固件 —— STM32F103C8T6 + Arduino(STM32duino)
// 功能: 定时/手动出粮(电机 + LED), 手动/自动出水(LED), 粮位/水位/人体红外检测,
//       OLED 显示(时钟、状态、出粮进度条), 蜂鸣器提示, 5 个按键(含设置菜单)。
// 时钟: 用 millis() 软件计时(开发板 8MHz 晶振,日误差约几秒)。板上没有备用电池,
//       断电后时间回到"编译时间",需要时在菜单里重新校时。
#include <Arduino.h>
#include <Wire.h>
#include <U8g2lib.h>
#include "config.h"

U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);

// ---------------------------------------------------------------- 软件时钟
static uint32_t clockBaseSec = 0;   // t0 时刻对应的"当天秒数"
static uint32_t clockT0 = 0;        // millis()
static uint32_t nowSec() {
  return (clockBaseSec + (millis() - clockT0) / 1000UL) % 86400UL;
}
static void setClock(uint8_t h, uint8_t m, uint8_t s) {
  clockBaseSec = (uint32_t)h * 3600UL + (uint32_t)m * 60UL + s;
  clockT0 = millis();
}
static void clockFromCompileTime() {
  int h = 0, m = 0, s = 0;
  sscanf(__TIME__, "%d:%d:%d", &h, &m, &s);
  setClock(h, m, s);
}

// ---------------------------------------------------------------- 设置
struct Settings {
  uint8_t fh[2] = {8, 18};
  uint8_t fm[2] = {0, 0};
  uint8_t feedSec = FEED_DEFAULT_SEC;
  bool autoOn = true;
} cfg;

// ---------------------------------------------------------------- 蜂鸣器(非阻塞)
struct Beeper {
  uint8_t left = 0;     // 剩余响的次数
  uint16_t onMs = 80, offMs = 80;
  bool on = false;
  uint32_t t = 0;
} bz;
static void beep(uint8_t n, uint16_t onMs = 80, uint16_t offMs = 80) {
  bz.left = n; bz.onMs = onMs; bz.offMs = offMs; bz.on = false; bz.t = millis() - offMs;
}
static void beeperTick() {
  uint32_t now = millis();
  if (bz.on) {
    if (now - bz.t >= bz.onMs) { digitalWrite(PIN_BUZZER, LOW); bz.on = false; bz.t = now; if (bz.left) bz.left--; }
  } else if (bz.left && now - bz.t >= bz.offMs) {
    digitalWrite(PIN_BUZZER, HIGH); bz.on = true; bz.t = now;
  }
}

// ---------------------------------------------------------------- 按键
struct Button {
  uint8_t pin;
  bool stable = HIGH, lastRaw = HIGH;
  uint32_t tChange = 0, tPressed = 0, tRepeat = 0;
  bool pressedEvent = false;   // 按下沿(含长按自动重复)
  explicit Button(uint8_t p) : pin(p) {}
  void tick() {
    uint32_t now = millis();
    bool raw = digitalRead(pin);
    pressedEvent = false;
    if (raw != lastRaw) { lastRaw = raw; tChange = now; }
    if (now - tChange >= DEBOUNCE_MS && raw != stable) {
      stable = raw;
      if (stable == LOW) { pressedEvent = true; tPressed = now; tRepeat = now + 400; }
    }
    if (stable == LOW && now >= tRepeat && now - tPressed >= 400) {   // 长按重复
      pressedEvent = true; tRepeat = now + 120;
    }
  }
};
Button bFeed(PIN_BTN_FEED), bWater(PIN_BTN_WATER), bMode(PIN_BTN_MODE), bUp(PIN_BTN_UP), bDown(PIN_BTN_DOWN);

// ---------------------------------------------------------------- 状态
enum Screen : uint8_t { S_MAIN, S_CLK_H, S_CLK_M, S_F1_H, S_F1_M, S_F2_H, S_F2_M, S_DUR, S_COUNT };
static Screen screen = S_MAIN;

static bool feeding = false;
static uint32_t feedT0 = 0, feedDurMs = 0;
static bool watering = false;
static uint32_t waterT0 = 0;
static bool lastPir = false;
static uint32_t lastPirWater = 0;
static int32_t lastFeedMinuteId = -1;      // 防止同一分钟重复触发
static uint32_t lastFoodAlert = 0, lastWaterAlert = 0;
static const char* toast = nullptr;
static uint32_t toastUntil = 0;

static bool foodEmpty()  { return digitalRead(PIN_FOOD_SW)  == FOOD_EMPTY_LEVEL; }
static bool waterLow()   { return digitalRead(PIN_WATER_SW) == WATER_LOW_LEVEL; }
static void showToast(const char* s, uint16_t ms = 1500) { toast = s; toastUntil = millis() + ms; }

// ---------------------------------------------------------------- 出粮 / 出水
static void feedStart(const char* why) {
  if (feeding) return;
  if (!FEED_ALLOW_WHEN_EMPTY && foodEmpty()) {
    beep(3, 120, 100); showToast("NO FOOD!"); return;
  }
  feeding = true; feedT0 = millis(); feedDurMs = (uint32_t)cfg.feedSec * 1000UL;
  digitalWrite(PIN_LED_FOOD, HIGH);
  beep(1, 150);
  showToast(why, 800);
}
static void feedStop() {
  feeding = false;
  analogWrite(PIN_MOTOR, 0);
  digitalWrite(PIN_MOTOR, LOW);
  digitalWrite(PIN_LED_FOOD, LOW);
  beep(2, 80, 80);
}
static void feedTick() {
  if (!feeding) return;
  uint32_t el = millis() - feedT0;
  if (el >= feedDurMs) { feedStop(); return; }
  uint32_t pct = MOTOR_PWM_PERCENT;
  if (el < MOTOR_RAMP_MS) pct = pct * el / MOTOR_RAMP_MS;     // 软启动
  analogWrite(PIN_MOTOR, (int)(pct * 255UL / 100UL));
}
static void waterStart(const char* why) {
  if (watering) return;
  if (waterLow()) { beep(3, 120, 100); showToast("NO WATER!"); return; }
  watering = true; waterT0 = millis();
  digitalWrite(PIN_LED_WATER, HIGH);
  beep(1, 100);
  showToast(why, 800);
}
static void waterTick() {
  if (watering && millis() - waterT0 >= (uint32_t)WATER_SEC * 1000UL) {
    watering = false; digitalWrite(PIN_LED_WATER, LOW); beep(2, 60, 60);
  }
}

// 缺粮/缺水: LED 慢闪 + 周期提示音
static void alertTick() {
  uint32_t now = millis();
  bool blink = (now / 500) % 2;
  if (!feeding) digitalWrite(PIN_LED_FOOD, foodEmpty() ? blink : LOW);
  if (!watering) digitalWrite(PIN_LED_WATER, waterLow() ? blink : LOW);
  if (foodEmpty() && now - lastFoodAlert > (uint32_t)LOW_ALERT_PERIOD_S * 1000UL) { lastFoodAlert = now; beep(2, 60, 60); }
  if (waterLow() && now - lastWaterAlert > (uint32_t)LOW_ALERT_PERIOD_S * 1000UL) { lastWaterAlert = now; beep(3, 60, 60); }
}

// 定时出粮
static void scheduleTick() {
  if (!cfg.autoOn) return;
  uint32_t s = nowSec();
  uint32_t minuteOfDay = s / 60;
  for (uint8_t i = 0; i < 2; i++) {
    uint32_t target = (uint32_t)cfg.fh[i] * 60 + cfg.fm[i];
    if (minuteOfDay == target && (int32_t)minuteOfDay != lastFeedMinuteId) {
      lastFeedMinuteId = (int32_t)minuteOfDay;
      feedStart("AUTO FEED");
    }
  }
}

// 人体红外: 宠物靠近 => 自动出水(冷却)
static void pirTick() {
  bool pir = digitalRead(PIN_PIR) == HIGH;
  if (PIR_AUTO_WATER && cfg.autoOn && pir && !lastPir &&
      (lastPirWater == 0 || millis() - lastPirWater > (uint32_t)PIR_COOLDOWN_SEC * 1000UL)) {
    lastPirWater = millis();
    waterStart("PET NEAR");
  }
  lastPir = pir;
}

// ---------------------------------------------------------------- 按键处理
static uint8_t wrap(int v, int lo, int hi) { return v > hi ? lo : (v < lo ? hi : v); }
static void adjust(int d) {
  uint32_t s = nowSec();
  uint8_t h = s / 3600, m = (s / 60) % 60;
  switch (screen) {
    case S_CLK_H: setClock(wrap(h + d, 0, 23), m, 0); break;
    case S_CLK_M: setClock(h, wrap(m + d, 0, 59), 0); break;
    case S_F1_H: cfg.fh[0] = wrap(cfg.fh[0] + d, 0, 23); break;
    case S_F1_M: cfg.fm[0] = wrap(cfg.fm[0] + d, 0, 59); break;
    case S_F2_H: cfg.fh[1] = wrap(cfg.fh[1] + d, 0, 23); break;
    case S_F2_M: cfg.fm[1] = wrap(cfg.fm[1] + d, 0, 59); break;
    case S_DUR:  cfg.feedSec = wrap(cfg.feedSec + d, 1, 30); break;
    default: break;
  }
}
static void buttonsTick() {
  bFeed.tick(); bWater.tick(); bMode.tick(); bUp.tick(); bDown.tick();
  if (bMode.pressedEvent && bMode.stable == LOW && millis() - bMode.tPressed < 200) {
    screen = (Screen)((screen + 1) % S_COUNT);   // 逐项进入设置, 最后回到主界面
    beep(1, 30);
  }
  if (screen == S_MAIN) {
    if (bFeed.pressedEvent && millis() - bFeed.tPressed < 200)  feedStart("MANUAL FEED");
    if (bWater.pressedEvent && millis() - bWater.tPressed < 200) waterStart("MANUAL WATER");
    if (bUp.pressedEvent && millis() - bUp.tPressed < 200) {
      cfg.autoOn = !cfg.autoOn; showToast(cfg.autoOn ? "AUTO ON" : "AUTO OFF"); beep(1, 40);
    }
    if (bDown.pressedEvent && millis() - bDown.tPressed < 200 && feeding) { feedStop(); showToast("STOPPED"); }
  } else {
    if (bUp.pressedEvent) adjust(+1);
    if (bDown.pressedEvent) adjust(-1);
  }
}

// ---------------------------------------------------------------- 显示
static void two(char* p, uint8_t v) { p[0] = '0' + v / 10; p[1] = '0' + v % 10; }
static void drawField(int x, int y, uint8_t v, bool sel) {
  char b[3] = {0, 0, 0}; two(b, v);
  if (sel) { oled.drawBox(x - 1, y - 9, 14, 11); oled.setDrawColor(0); }
  oled.drawStr(x, y, b);
  oled.setDrawColor(1);
}
static void drawMain() {
  uint32_t s = nowSec();
  char buf[24];
  oled.setFont(u8g2_font_ncenB14_tr);
  snprintf(buf, sizeof buf, "%02lu:%02lu:%02lu", s / 3600, (s / 60) % 60, s % 60);
  oled.drawStr(8, 16, buf);
  oled.setFont(u8g2_font_6x12_tf);
  snprintf(buf, sizeof buf, "%s", cfg.autoOn ? "AUTO" : "MANUAL");
  oled.drawStr(0, 30, buf);
  snprintf(buf, sizeof buf, "%02u:%02u %02u:%02u", cfg.fh[0], cfg.fm[0], cfg.fh[1], cfg.fm[1]);
  oled.drawStr(60, 30, buf);      // 两个投喂时间
  snprintf(buf, sizeof buf, "Food:%s Water:%s", foodEmpty() ? "LOW" : "OK", waterLow() ? "LOW" : "OK");
  oled.drawStr(0, 43, buf);
  if (digitalRead(PIN_PIR) == HIGH) oled.drawStr(110, 43, "PIR");
  if (feeding) {                                   // 出粮进度条
    uint32_t el = millis() - feedT0; if (el > feedDurMs) el = feedDurMs;
    oled.drawFrame(0, 50, 128, 12);
    oled.drawBox(2, 52, (uint16_t)(124UL * el / feedDurMs), 8);
    snprintf(buf, sizeof buf, "%lu/%us", (el + 999) / 1000, (unsigned)cfg.feedSec);
    oled.setDrawColor(2); oled.drawStr(50, 60, buf); oled.setDrawColor(1);
  } else if (watering) {
    oled.drawStr(0, 60, "Dispensing water...");
  } else if (toast && millis() < toastUntil) {
    oled.drawStr(0, 60, toast);
  } else {
    oled.drawStr(0, 60, "FEED WATER MODE UP");
  }
}
static void drawMenu() {
  uint32_t s = nowSec();
  char b[8];
  oled.setFont(u8g2_font_6x12_tf);
  oled.drawStr(0, 10, "SETTINGS  (MODE=next)");
  oled.drawStr(0, 26, "Clock");
  drawField(60, 26, s / 3600, screen == S_CLK_H); oled.drawStr(76, 26, ":");
  drawField(82, 26, (s / 60) % 60, screen == S_CLK_M);
  oled.drawStr(0, 40, "Feed 1");
  drawField(60, 40, cfg.fh[0], screen == S_F1_H); oled.drawStr(76, 40, ":");
  drawField(82, 40, cfg.fm[0], screen == S_F1_M);
  oled.drawStr(0, 54, "Feed 2");
  drawField(60, 54, cfg.fh[1], screen == S_F2_H); oled.drawStr(76, 54, ":");
  drawField(82, 54, cfg.fm[1], screen == S_F2_M);
  snprintf(b, sizeof b, "%us", (unsigned)cfg.feedSec);
  oled.drawStr(100, 26, "Run");
  if (screen == S_DUR) { oled.drawBox(98, 31, 30, 11); oled.setDrawColor(0); }
  oled.drawStr(100, 40, b);
  oled.setDrawColor(1);
}
static uint32_t lastDraw = 0;
static void displayTick() {
  if (millis() - lastDraw < 100) return;
  lastDraw = millis();
  oled.clearBuffer();
  if (screen == S_MAIN) drawMain(); else drawMenu();
  oled.sendBuffer();
}

// ---------------------------------------------------------------- 入口
void setup() {
  pinMode(PIN_LED_FOOD, OUTPUT);  digitalWrite(PIN_LED_FOOD, LOW);
  pinMode(PIN_LED_WATER, OUTPUT); digitalWrite(PIN_LED_WATER, LOW);
  pinMode(PIN_BUZZER, OUTPUT);    digitalWrite(PIN_BUZZER, LOW);
  pinMode(PIN_MOTOR, OUTPUT);     digitalWrite(PIN_MOTOR, LOW);
  pinMode(PIN_FOOD_SW, INPUT);    // 板上已有外部上拉
  pinMode(PIN_WATER_SW, INPUT);
  pinMode(PIN_PIR, INPUT);
  pinMode(PIN_BTN_FEED, INPUT_PULLUP);
  pinMode(PIN_BTN_WATER, INPUT_PULLUP);
  pinMode(PIN_BTN_MODE, INPUT_PULLUP);
  pinMode(PIN_BTN_UP, INPUT_PULLUP);
  pinMode(PIN_BTN_DOWN, INPUT_PULLUP);

  Wire.setSDA(PB7); Wire.setSCL(PB6);
  Wire.begin();
  oled.begin();
  oled.setBusClock(400000);
  clockFromCompileTime();

  // 开机自检画面
  oled.clearBuffer();
  oled.setFont(u8g2_font_ncenB14_tr);
  oled.drawStr(8, 28, "PetFeeder");
  oled.setFont(u8g2_font_6x12_tf);
  oled.drawStr(8, 48, "Starting...");
  oled.sendBuffer();
  beep(1, 100);
  delay(800);
}

void loop() {
  buttonsTick();
  scheduleTick();
  pirTick();
  feedTick();
  waterTick();
  alertTick();
  beeperTick();
  displayTick();
}
