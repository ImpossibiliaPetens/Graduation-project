// 智能花园浇水系统固件 —— STM32F103C8T6 + Arduino(STM32duino)
// 规则: 只有同时满足 "白天(BH1750) + 土壤干(PA0) + 水箱有水(PA7)" 才自动浇水;
//       夜里、缺水、传感器读不到时一律不开泵。
// 显示: 0.91 寸 OLED (SSD1306 128x32, I2C 0x3C)。
// 按键: MENU 进入/切换设置项, UP/DOWN 改数值或翻页, OK 手动浇水(开/停)。
// 设置只保存在 RAM 里, 断电后恢复 config.h 里的默认值。
#include <Arduino.h>
#include <Wire.h>
#include <U8g2lib.h>
#include "config.h"
#include "logger.h"
#include "font_garden_cn12.h"

U8G2_SSD1306_128X32_UNIVISION_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);

// ---------------------------------------------------------------- 设置
struct Settings {
  uint8_t soilDryPct = DEF_SOIL_DRY_PCT;
  uint8_t soilWetPct = DEF_SOIL_WET_PCT;
  uint16_t lightLux = DEF_LIGHT_LUX;
  uint8_t waterSec = DEF_WATER_SEC;
  bool autoOn = true;
} cfg;

// ---------------------------------------------------------------- 传感器数据
struct Sensors {
  uint16_t soilRaw = 0;
  int soilPct = 0;
  bool soilOk = false;
  float lux = 0;
  bool luxOk = false;
  float temp = 0, hum = 0;
  bool shtOk = false;
  bool water = false;   // true = 水箱有水
} sen;

static bool isDay = false;
// 不用 printf 的浮点支持(会多占约 10KB Flash, C8T6 放不下), 温度自己格式化成 "23.5"
static const char *fmtT(float t) {
  static char b[12];
  int v = (int)(t * 10.0f + (t >= 0 ? 0.5f : -0.5f));
  snprintf(b, sizeof b, "%s%d.%d", v < 0 ? "-" : "", abs(v) / 10, abs(v) % 10);
  return b;
}
#define LUX(x) ((long)((x) + 0.5f))
#define HUM(x) ((int)((x) + 0.5f))
static uint32_t uptimeSec() { return millis() / 1000UL; }   // 板上没有 RTC, 时间戳用开机后的秒数

// ---------------------------------------------------------------- 蜂鸣器(非阻塞)
struct Beeper {
  uint8_t left = 0;
  uint16_t onMs = 80;
  uint32_t t = 0;
  bool on = false;
  void beep(uint8_t n, uint16_t ms = 80) { left = n; onMs = ms; on = false; t = millis() - 1000; }
  void update() {
    uint32_t now = millis();
    if (on) {
      if (now - t >= onMs) { digitalWrite(PIN_BUZZER, LOW); on = false; t = now; }
    } else if (left && now - t >= 80) {
      digitalWrite(PIN_BUZZER, HIGH); on = true; t = now; left--;
    }
  }
} beeper;

// ---------------------------------------------------------------- I2C 传感器
static bool bh1750Start() {
  Wire.beginTransmission(BH1750_ADDR); Wire.write(0x01);            // 上电
  if (Wire.endTransmission() != 0) return false;
  Wire.beginTransmission(BH1750_ADDR); Wire.write(0x10);            // 连续高分辨率, 120ms/次
  return Wire.endTransmission() == 0;
}

static bool bh1750Read(float &lux) {
  if (Wire.requestFrom((uint8_t)BH1750_ADDR, (uint8_t)2) != 2) return false;
  uint16_t raw = (uint16_t)Wire.read() << 8;
  raw |= Wire.read();
  lux = raw / 1.2f;
  return true;
}

static uint8_t crc8(const uint8_t *d, int n) {
  uint8_t c = 0xFF;
  for (int i = 0; i < n; i++) {
    c ^= d[i];
    for (int b = 0; b < 8; b++) c = (c & 0x80) ? (c << 1) ^ 0x31 : (c << 1);
  }
  return c;
}

static bool sht30Read(float &t, float &h) {
  Wire.beginTransmission(SHT30_ADDR);
  Wire.write(0x24); Wire.write(0x00);                                // 单次测量, 高重复性
  if (Wire.endTransmission() != 0) return false;
  delay(20);
  if (Wire.requestFrom((uint8_t)SHT30_ADDR, (uint8_t)6) != 6) return false;
  uint8_t b[6];
  for (int i = 0; i < 6; i++) b[i] = Wire.read();
  if (crc8(b, 2) != b[2] || crc8(b + 3, 2) != b[5]) return false;
  uint16_t rt = ((uint16_t)b[0] << 8) | b[1];
  uint16_t rh = ((uint16_t)b[3] << 8) | b[4];
  t = -45.0f + 175.0f * rt / 65535.0f;
  h = 100.0f * rh / 65535.0f;
  return true;
}

// ---------------------------------------------------------------- 采样
static uint16_t readSoilRaw() {
  uint32_t sum = 0;
  for (int i = 0; i < 16; i++) { sum += analogRead(PIN_SOIL); delayMicroseconds(200); }
  return sum / 16;
}

static bool waterDebounced() {
  static uint8_t same = 0;
  static bool stable = false;
  bool now = digitalRead(PIN_WATER) == WATER_PRESENT_LEVEL;
  if (now == stable) { same = 0; }
  else if (++same >= 3) { stable = now; same = 0; }
  return stable;
}

static void sampleSensors() {
  static uint32_t lastSht = 0, bhStart = 0;
  static uint8_t luxFail = 0;
  static bool bhRunning = false;

  sen.soilRaw = readSoilRaw();
  sen.soilOk = sen.soilRaw >= 200 && sen.soilRaw <= 4000;     // 太小/太大多半是线没接
  long p = (long)(SOIL_RAW_DRY - (long)sen.soilRaw) * 100 / (SOIL_RAW_DRY - SOIL_RAW_WET);
  sen.soilPct = constrain(p, 0, 100);

  sen.water = waterDebounced();

  uint32_t now = millis();
  if (!bhRunning) {
    bhRunning = bh1750Start();
    bhStart = now;
    if (!bhRunning) sen.luxOk = false;
  } else if (now - bhStart >= 200) {
    float l;
    if (bh1750Read(l)) { sen.lux = l; sen.luxOk = true; luxFail = 0; }
    else if (++luxFail >= 3) { sen.luxOk = false; bhRunning = false; }   // 读不到就重新初始化
  }

  if (now - lastSht >= 2000) {
    lastSht = now;
    float t, h;
    sen.shtOk = sht30Read(t, h);
    if (sen.shtOk) { sen.temp = t; sen.hum = h; }
  }

  // 白天判断带回差; 光照传感器读不到时当作夜里(不浇水)
  bool wasDay = isDay;
  if (!sen.luxOk) isDay = false;
  else {
    float hi = cfg.lightLux * (1.0f + LIGHT_HYST_PCT / 100.0f);
    float lo = cfg.lightLux * (1.0f - LIGHT_HYST_PCT / 100.0f);
    if (isDay) isDay = sen.lux >= lo;
    else isDay = sen.lux >= hi;
  }

  // ---- 状态变化写日志 (只在变化时记一条, 不刷屏)
  static bool first = true, pLux, pSoil, pSht, pWater;
  if (first) { pLux = sen.luxOk; pSoil = sen.soilOk; pSht = sen.shtOk; pWater = sen.water; first = false; }
  if (sen.luxOk != pLux) { pLux = sen.luxOk; if (pLux) LOGI("SENSOR", "BH1750 恢复"); else LOGE("SENSOR", "BH1750 读不到, 按夜里处理, 不浇水"); }
  if (sen.soilOk != pSoil) { pSoil = sen.soilOk; if (pSoil) LOGI("SENSOR", "土壤传感器恢复 raw=%u", sen.soilRaw); else LOGE("SENSOR", "土壤读数异常 raw=%u (线没接?), 不自动浇水", sen.soilRaw); }
  if (sen.shtOk != pSht) { pSht = sen.shtOk; if (pSht) LOGI("SENSOR", "SHT30 恢复"); else LOGW("SENSOR", "SHT30 读不到"); }
  if (sen.water != pWater) { pWater = sen.water; if (pWater) LOGI("WATER", "水箱有水"); else LOGW("WATER", "水箱没水"); }
  if (isDay != wasDay) LOGI("LIGHT", "%s lux=%ld 阈值=%u", isDay ? "转为白天" : "转为夜里", LUX(sen.lux), cfg.lightLux);
}

// ---------------------------------------------------------------- 浇水状态机
enum State : uint8_t { IDLE, AUTO_WATER, MANUAL_WATER };
static State state = IDLE;
static uint32_t stateT0 = 0;
static uint32_t lastEnd = 0;
static bool everWatered = false;
static const char *lastStop = "";

static void pump(bool on) {
  digitalWrite(PIN_PUMP, on ? HIGH : LOW);      // 同时点亮 U5
  digitalWrite(PIN_VALVE, on ? HIGH : LOW);     // 电磁阀 LED
}

static void startWatering(State s, const char *why) {
  state = s;
  stateT0 = millis();
  pump(true);
  beeper.beep(1);
  LOGI("PUMP", "开始浇水 [%s] %s soil=%d%%(raw %u) lux=%ld T=%s H=%d",
       s == MANUAL_WATER ? "手动" : "自动", why, sen.soilPct, sen.soilRaw, LUX(sen.lux), fmtT(sen.temp), HUM(sen.hum));
}

static void stopWatering(const char *why, bool alarm) {
  uint32_t run = (millis() - stateT0) / 1000UL;
  pump(false);
  state = IDLE;
  lastEnd = millis();
  everWatered = true;
  lastStop = why;
  if (alarm) { beeper.beep(3, 200); LOGW("PUMP", "停止浇水 原因=%s 本次 %lus soil=%d%%", why, (unsigned long)run, sen.soilPct); }
  else LOGI("PUMP", "停止浇水 原因=%s 本次 %lus soil=%d%%", why, (unsigned long)run, sen.soilPct);
}

static bool soakDone() {
  return !everWatered || millis() - lastEnd >= (uint32_t)SOAK_WAIT_SEC * 1000UL;
}

static void updateWatering() {
  static uint32_t lastAlarm = 0;
  uint32_t now = millis();
  uint32_t run = (now - stateT0) / 1000UL;

  switch (state) {
    case IDLE:
      if (cfg.autoOn && isDay && sen.soilOk && sen.water &&
          sen.soilPct < cfg.soilDryPct && soakDone()) {
        startWatering(AUTO_WATER, "白天+土壤干+有水");
      } else if (cfg.autoOn && isDay && sen.soilOk && !sen.water &&
                 sen.soilPct < cfg.soilDryPct && now - lastAlarm >= (uint32_t)NO_WATER_ALARM_SEC * 1000UL) {
        lastAlarm = now;
        beeper.beep(3, 200);                    // 要浇水但水箱没水
        LOGW("ALARM", "土壤干(%d%%)需要浇水, 但水箱没水", sen.soilPct);
      }
      break;
    case AUTO_WATER:
      if (!sen.water) stopWatering("no water", true);
      else if (!sen.soilOk) stopWatering("soil sensor err", true);
      else if (!isDay) stopWatering("night", false);
      else if (sen.soilPct >= cfg.soilWetPct) stopWatering("soil wet", false);
      else if (run >= cfg.waterSec) stopWatering("time up", false);
      break;
    case MANUAL_WATER:
      if (!sen.water) stopWatering("no water", true);
      else if (run >= MANUAL_MAX_SEC) stopWatering("manual max", false);
      break;
  }
}

// ---------------------------------------------------------------- 按键
struct Key {
  uint8_t pin;
  bool stable = false;        // true = 按下
  bool last = false;
  uint32_t tChange = 0, tHold = 0;
  bool pressedEvt = false;    // 本次循环刚按下(含长按连发)
  bool first() const { return pressedEvt && millis() - tChange < 400; }   // 只算第一下, 不含连发
  void update() {
    bool raw = digitalRead(pin) == LOW;
    uint32_t now = millis();
    pressedEvt = false;
    if (raw != last) { last = raw; tChange = now; }
    if (now - tChange >= 30 && raw != stable) {
      stable = raw;
      if (stable) { pressedEvt = true; tHold = now + 400; }
    }
    if (stable && now >= tHold) { pressedEvt = true; tHold = now + 120; }   // 长按连发
  }
} keyMenu{PIN_KEY_MENU}, keyUp{PIN_KEY_UP}, keyDown{PIN_KEY_DOWN}, keyOk{PIN_KEY_OK};

// ---------------------------------------------------------------- 界面
static const uint8_t SET_COUNT = 5;
static int8_t setIdx = -1;          // -1 = 不在设置里
static uint8_t page = 0;            // 主界面页: 0 总览, 1 温湿度水箱, 2 细节
static uint32_t lastKey = 0;

static void logSettings(const char *why) {
  LOGI("CFG", "%s: 干<%u%% 停>=%u%% 白天>%ulx 最长%us 自动=%s", why, cfg.soilDryPct, cfg.soilWetPct,
       cfg.lightLux, cfg.waterSec, cfg.autoOn ? "开" : "关");
}

static void adjust(int d) {
  switch (setIdx) {
    case 0: cfg.soilDryPct = constrain((int)cfg.soilDryPct + d, 0, (int)cfg.soilWetPct - 1); break;
    case 1: cfg.soilWetPct = constrain((int)cfg.soilWetPct + d, (int)cfg.soilDryPct + 1, 100); break;
    case 2: cfg.lightLux = constrain((int)cfg.lightLux + d * 10, 10, 20000); break;
    case 3: cfg.waterSec = constrain((int)cfg.waterSec + d, 1, 120); break;
    case 4: cfg.autoOn = !cfg.autoOn; break;
  }
  logSettings("按键修改");
}

static void handleKeys() {
  keyMenu.update(); keyUp.update(); keyDown.update(); keyOk.update();
  bool any = keyMenu.pressedEvt || keyUp.pressedEvt || keyDown.pressedEvt || keyOk.pressedEvt;
  if (any) lastKey = millis();
  if (setIdx >= 0 && millis() - lastKey > 15000) setIdx = -1;     // 15 秒没操作退出设置

  if (keyMenu.first()) {
    setIdx = (setIdx + 1 >= SET_COUNT) ? -1 : setIdx + 1;
    beeper.beep(1, 30);
    LOGD("KEY", "MENU -> %s", setIdx < 0 ? "主界面" : "设置项");
  }
  if (setIdx >= 0) {
    if (keyUp.pressedEvt) { adjust(+1); beeper.beep(1, 20); }
    if (keyDown.pressedEvt) { adjust(-1); beeper.beep(1, 20); }
    if (keyOk.pressedEvt) { setIdx = -1; beeper.beep(1, 30); LOGD("KEY", "OK 退出设置"); }
  } else {
    if (keyUp.first()) page = (page + 2) % 3;       // 三页: 总览 / 温湿度水箱 / 细节
    if (keyDown.first()) page = (page + 1) % 3;
    if (keyOk.first()) {
      if (state == IDLE) {
        if (sen.water) startWatering(MANUAL_WATER, "按键 OK");
        else { beeper.beep(3, 200); LOGW("KEY", "OK 手动浇水被拒绝: 水箱没水"); }   // 没水不能手动浇
      } else {
        LOGI("KEY", "OK 手动停止"); stopWatering("manual stop", false);
      }
    }
  }
}

// ===== OLED 中文界面 BEGIN (tools/make_font.py 从这两行标记之间收集汉字生成字库)
// 屏幕 128x32, 字库 12 点阵 (文泉驿), 每屏两行: 基线 y=11 和 y=27。
static void statusText(char *buf, size_t n) {
  if (state == AUTO_WATER || state == MANUAL_WATER) {
    snprintf(buf, n, "%s浇水中 %lu秒", state == MANUAL_WATER ? "手动" : "自动",
             (unsigned long)((millis() - stateT0) / 1000UL));
  } else if (!cfg.autoOn) {
    snprintf(buf, n, "自动浇水已关闭");
  } else if (!sen.luxOk) {
    snprintf(buf, n, "光照传感器故障");
  } else if (!sen.soilOk) {
    snprintf(buf, n, "土壤传感器故障");
  } else if (!sen.water && sen.soilPct < cfg.soilDryPct) {
    snprintf(buf, n, "水箱缺水,请加水");
  } else if (!isDay) {
    snprintf(buf, n, "夜间,不浇水");
  } else if (sen.soilPct >= cfg.soilDryPct) {
    snprintf(buf, n, "土壤湿度正常");
  } else if (!soakDone()) {
    uint32_t left = SOAK_WAIT_SEC - (millis() - lastEnd) / 1000UL;
    snprintf(buf, n, "等待渗水 %lu秒", (unsigned long)left);
  } else {
    snprintf(buf, n, "条件满足,准备浇水");
  }
}

static void drawUi() {
  char l1[48], l2[48];
  if (setIdx >= 0) {
    static const char *names[SET_COUNT] = {"干燥阈值", "停止湿度", "白天光照", "单次时长", "自动模式"};
    snprintf(l1, sizeof l1, "设置 %d/%d %s", setIdx + 1, SET_COUNT, names[setIdx]);
    switch (setIdx) {
      case 0: snprintf(l2, sizeof l2, "< %u%% >  上下键调", cfg.soilDryPct); break;
      case 1: snprintf(l2, sizeof l2, "< %u%% >  上下键调", cfg.soilWetPct); break;
      case 2: snprintf(l2, sizeof l2, "< %ulx >  上下键调", cfg.lightLux); break;
      case 3: snprintf(l2, sizeof l2, "< %u秒 >  上下键调", cfg.waterSec); break;
      default: snprintf(l2, sizeof l2, "< %s >  上下键调", cfg.autoOn ? "开" : "关"); break;
    }
  } else if (page == 0) {                       // 总览: 土壤 + 光照, 状态
    char a[12], b[12];
    if (sen.soilOk) snprintf(a, sizeof a, "%d%%", sen.soilPct); else strcpy(a, "--");
    if (sen.luxOk) snprintf(b, sizeof b, "%ld", LUX(sen.lux)); else strcpy(b, "--");
    snprintf(l1, sizeof l1, "土壤%s 光照%s", a, b);
    statusText(l2, sizeof l2);
  } else if (page == 1) {                       // 温湿度 + 水箱
    if (sen.shtOk) snprintf(l1, sizeof l1, "温度%s℃ 湿度%d%%", fmtT(sen.temp), HUM(sen.hum));
    else snprintf(l1, sizeof l1, "温度-- 湿度--");
    snprintf(l2, sizeof l2, "水箱:%s 自动:%s", sen.water ? "有水" : "缺水", cfg.autoOn ? "开" : "关");
  } else {                                      // 细节: 原始读数和阈值
    snprintf(l1, sizeof l1, "原始值%u 水位脚%d", sen.soilRaw, digitalRead(PIN_WATER));
    snprintf(l2, sizeof l2, "干<%u 停≥%u 光%u", cfg.soilDryPct, cfg.soilWetPct, cfg.lightLux);
  }
  oled.clearBuffer();
  oled.setFont(font_garden_cn12);
  oled.drawUTF8(0, 11, l1);
  oled.drawUTF8(0, 27, l2);
  oled.sendBuffer();
}

static void drawSplash() {
  oled.clearBuffer();
  oled.setFont(font_garden_cn12);
  oled.drawUTF8(0, 11, "智能花园浇水系统");
  oled.drawUTF8(0, 27, "启动中...");
  oled.sendBuffer();
}
// ===== OLED 中文界面 END

// ---------------------------------------------------------------- 入口
void setup() {
  pinMode(PIN_PUMP, OUTPUT);   digitalWrite(PIN_PUMP, LOW);       // 上电先保证水泵是关的
  pinMode(PIN_VALVE, OUTPUT);  digitalWrite(PIN_VALVE, LOW);
  pinMode(PIN_BUZZER, OUTPUT); digitalWrite(PIN_BUZZER, LOW);
  pinMode(PIN_WATER, INPUT_PULLUP);
  pinMode(PIN_KEY_MENU, INPUT_PULLUP);
  pinMode(PIN_KEY_UP, INPUT_PULLUP);
  pinMode(PIN_KEY_DOWN, INPUT_PULLUP);
  pinMode(PIN_KEY_OK, INPUT_PULLUP);
  pinMode(PIN_SOIL, INPUT_ANALOG);
  analogReadResolution(12);

  logBegin(uptimeSec);                                            // USART1: PA9=TX, PA10=RX, 115200
  logSetLevel(L_INFO);                                            // 默认只记操作和异常; 串口输入 level d 可看传感器明细
  Wire.begin();
  Wire.setClock(100000);
  oled.begin();
  oled.enableUTF8Print();
  drawSplash();
  beeper.beep(2, 60);
  delay(600);
  lastKey = millis();
  LOGI("BOOT", "固件启动 (%s %s)", __DATE__, __TIME__);
  logSettings("默认设置");
}

// ---------------------------------------------------------------- 串口命令
static void printStatus() {
  char st[32]; statusText(st, sizeof st);
  char b[160];
  snprintf(b, sizeof b, "状态: %s | soil raw=%u %d%% | lux=%ld 白天=%d | T=%s H=%d | 水=%d\n",
           st, sen.soilRaw, sen.soilPct, LUX(sen.lux), isDay, fmtT(sen.temp), HUM(sen.hum), sen.water);
  logPrintRaw(b);
}

static void handleCommand(char *line) {
  char a[16] = "", b[16] = "", c[16] = "";
  int n = sscanf(line, "%15s %15s %15s", a, b, c);
  if (n < 1) return;
  LOGI("CMD", "%s", line);
  if (!strcmp(a, "help")) {
    logPrintRaw("命令: help | status | dump | level e|w|i|d | water | auto on|off\n"
                "      set dry N | set wet N | set lux N | set sec N\n");
  } else if (!strcmp(a, "status")) printStatus();
  else if (!strcmp(a, "dump")) logDump();
  else if (!strcmp(a, "level") && n >= 2) {
    logSetLevel(b[0] == 'e' ? L_ERR : b[0] == 'w' ? L_WARN : b[0] == 'i' ? L_INFO : L_DBG);
    logPrintRaw("ok\n");
  } else if (!strcmp(a, "water")) {
    if (state == IDLE) {
      if (sen.water) startWatering(MANUAL_WATER, "串口命令");
      else { LOGW("CMD", "手动浇水被拒绝: 水箱没水"); }
    } else stopWatering("cmd stop", false);
  } else if (!strcmp(a, "auto") && n >= 2) {
    cfg.autoOn = !strcmp(b, "on"); logSettings("串口修改");
  } else if (!strcmp(a, "set") && n >= 3) {
    int v = atoi(c);
    if (!strcmp(b, "dry")) cfg.soilDryPct = constrain(v, 0, (int)cfg.soilWetPct - 1);
    else if (!strcmp(b, "wet")) cfg.soilWetPct = constrain(v, (int)cfg.soilDryPct + 1, 100);
    else if (!strcmp(b, "lux")) cfg.lightLux = constrain(v, 10, 20000);
    else if (!strcmp(b, "sec")) cfg.waterSec = constrain(v, 1, 120);
    else { logPrintRaw("未知设置项\n"); return; }
    logSettings("串口修改");
  } else logPrintRaw("未知命令, 输入 help 查看\n");
}

void loop() {
  static uint32_t tSample = 0, tUi = 0, tLog = 0;
  uint32_t now = millis();

  beeper.update();
  handleKeys();
  char line[48];
  if (logReadLine(line, sizeof line)) handleCommand(line);

  if (now - tSample >= 500) {
    tSample = now;
    sampleSensors();
    updateWatering();
  }
  if (now - tUi >= 200) { tUi = now; drawUi(); }
  if (now - tLog >= 2000) {
    tLog = now;
    static uint8_t cnt = 0;
    if (++cnt >= 5 || state != IDLE) {            // 空闲时每 10 秒一条传感器记录, 浇水时每 2 秒一条
      cnt = 0;
      LOGD("SENSOR", "soil raw=%u %d%% | lux=%ld 白天=%d | T=%s H=%d | 水=%d | state=%d",
           sen.soilRaw, sen.soilPct, LUX(sen.lux), isDay, fmtT(sen.temp), HUM(sen.hum), sen.water, state);
    }
  }
}
