#pragma once
// 轻量日志:串口(USART2,PA2=TX、PA3=RX,115200 8N1)实时输出 + RAM 环形缓冲区(串口发 dump 回读)
// 电脑端用 tools/log_capture.py 把串口内容保存成 .log 文件
#include <Arduino.h>

enum LogLevel : uint8_t { L_ERR = 0, L_WARN = 1, L_INFO = 2, L_DBG = 3 };

void logBegin();
void logSetLevel(LogLevel lv);
LogLevel logGetLevel();
void logf(LogLevel lv, const char* tag, const char* fmt, ...) __attribute__((format(printf, 3, 4)));
void logDump();                         // 按时间顺序打印环形缓冲区里的日志
bool logReadLine(char* out, size_t n);  // 非阻塞读一行串口命令(收到换行才返回 true)
void logPrintRaw(const char* s);        // 不带时间戳的输出(命令回显、帮助)

#define LOGE(tag, ...) logf(L_ERR, tag, __VA_ARGS__)
#define LOGW(tag, ...) logf(L_WARN, tag, __VA_ARGS__)
#define LOGI(tag, ...) logf(L_INFO, tag, __VA_ARGS__)
#define LOGD(tag, ...) logf(L_DBG, tag, __VA_ARGS__)
