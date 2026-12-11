#include "logger.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#ifndef LOG_RING_SIZE
#define LOG_RING_SIZE 2048
#endif

// 本变体(bluepill_f103c8)默认 Serial = USART2:PA2=TX、PA3=RX,不占用 PA9/PA10
#define logSerial Serial

static LogLevel curLevel = L_INFO;  // 默认不输出每秒一行的心跳(DBG),串口发 "level d" 打开
static char ring[LOG_RING_SIZE];
static uint16_t ringHead = 0;
static bool ringFull = false;

static void ringPut(const char* s, size_t n) {
    for (size_t i = 0; i < n; i++) {
        ring[ringHead++] = s[i];
        if (ringHead >= LOG_RING_SIZE) {
            ringHead = 0;
            ringFull = true;
        }
    }
}

void logBegin() { logSerial.begin(115200); }
void logSetLevel(LogLevel lv) { curLevel = lv; }
LogLevel logGetLevel() { return curLevel; }

void logf(LogLevel lv, const char* tag, const char* fmt, ...) {
    // 心跳(DBG)级别低时不写入环形缓冲区,避免把事件挤掉
    if (lv > curLevel) return;
    static const char lc[] = {'E', 'W', 'I', 'D'};
    char line[128];
    uint32_t ms = millis();
    int n = snprintf(line, sizeof line, "[%06lu.%03lu] %c %-5s ", ms / 1000UL, ms % 1000UL, lc[lv], tag);
    if (n < 0) return;
    if ((size_t)n >= sizeof line) n = sizeof line - 1;
    va_list ap;
    va_start(ap, fmt);
    int m = vsnprintf(line + n, sizeof line - n - 2, fmt, ap);
    va_end(ap);
    if (m < 0) m = 0;
    size_t len = n + m;
    if (len > sizeof line - 2) len = sizeof line - 2;
    line[len++] = '\n';
    line[len] = 0;
    logSerial.write((const uint8_t*)line, len);
    if (lv != L_DBG) ringPut(line, len);
}

void logPrintRaw(const char* s) { logSerial.print(s); }

void logDump() {
    logSerial.print("---- log dump begin ----\n");
    if (ringFull) {
        // 已回绕:最旧的数据从 ringHead 开始,先跳到下一行开头,避免打印半行
        uint16_t i = ringHead, cnt = 0;
        while (cnt < LOG_RING_SIZE && ring[i] != '\n') {
            i = (i + 1) % LOG_RING_SIZE;
            cnt++;
        }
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
            strncpy(out, buf, n - 1);
            out[n - 1] = 0;
            len = 0;
            return true;
        }
        if (len < sizeof buf - 1) buf[len++] = c;
    }
    return false;
}
