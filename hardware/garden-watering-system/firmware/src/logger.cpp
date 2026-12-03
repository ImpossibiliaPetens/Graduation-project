#include "logger.h"
#include <stdarg.h>
#include <stdio.h>

#ifndef LOG_RING_SIZE
#define LOG_RING_SIZE 1536
#endif

#define logSerial Serial1                       // USART1: RX=PA10, TX=PA9
static uint32_t (*clockFn)() = nullptr;
static LogLevel curLevel = L_DBG;
static char ring[LOG_RING_SIZE];
static uint16_t ringHead = 0;                   // 下一个写入位置
static bool ringFull = false;

static void ringPut(const char* s, size_t n) {
  for (size_t i = 0; i < n; i++) {
    ring[ringHead++] = s[i];
    if (ringHead >= LOG_RING_SIZE) { ringHead = 0; ringFull = true; }
  }
}

void logBegin(uint32_t (*fn)()) {
  clockFn = fn;
  Serial1.setRx(PA10);
  Serial1.setTx(PA9);
  logSerial.begin(115200);
}
void logSetLevel(LogLevel lv) { curLevel = lv; }
LogLevel logGetLevel() { return curLevel; }

void logf(LogLevel lv, const char* tag, const char* fmt, ...) {
  if (lv > curLevel) return;
  static const char lc[] = {'E', 'W', 'I', 'D'};
  char line[120];
  uint32_t ms = millis();
  uint32_t cs = clockFn ? clockFn() : 0;
  int n = snprintf(line, sizeof line, "[%05lu.%03lu %02lu:%02lu:%02lu] %c %-6s ",
                   ms / 1000UL, ms % 1000UL, cs / 3600UL, (cs / 60UL) % 60UL, cs % 60UL, lc[lv], tag);
  if (n < 0) return;
  if ((size_t)n >= sizeof line) n = sizeof line - 1;
  va_list ap; va_start(ap, fmt);
  int m = vsnprintf(line + n, sizeof line - n - 2, fmt, ap);
  va_end(ap);
  if (m < 0) m = 0;
  size_t len = n + m;
  if (len > sizeof line - 2) len = sizeof line - 2;
  line[len++] = '\n';
  line[len] = 0;
  logSerial.write((const uint8_t*)line, len);
  ringPut(line, len);
}

void logPrintRaw(const char* s) { logSerial.print(s); }

void logDump() {
  logSerial.print("---- log dump begin ----\n");
  if (ringFull) {
    // 缓冲区已回绕: 最旧的数据从 ringHead 开始, 先跳到下一行开头避免半行
    uint16_t i = ringHead, cnt = 0;
    while (cnt < LOG_RING_SIZE && ring[i] != '\n') { i = (i + 1) % LOG_RING_SIZE; cnt++; }
    i = (i + 1) % LOG_RING_SIZE;
    for (; i != ringHead; i = (i + 1) % LOG_RING_SIZE) logSerial.write((uint8_t)ring[i]);
  } else {
    for (uint16_t i = 0; i < ringHead; i++) logSerial.write((uint8_t)ring[i]);
  }
  logSerial.print("---- log dump end ----\n");
}

bool logReadLine(char* out, size_t n) {
  static char buf[48];
  static size_t len = 0;
  while (logSerial.available()) {
    char c = (char)logSerial.read();
    if (c == '\r') continue;
    if (c == '\n') {
      buf[len] = 0;
      strncpy(out, buf, n - 1); out[n - 1] = 0;
      len = 0;
      return true;
    }
    if (len < sizeof buf - 1) buf[len++] = c;
  }
  return false;
}
