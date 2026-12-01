#pragma once
// 轻量日志: 串口(USART1, PA9=TX, PA10=RX, 115200 8N1)实时输出 + RAM 环形缓冲区(可用 dump 命令回读)
#include <Arduino.h>

enum LogLevel : uint8_t { L_ERR = 0, L_WARN = 1, L_INFO = 2, L_DBG = 3 };

void logBegin(uint32_t (*clockSecFn)());        // clockSecFn: 返回"当天秒数",用于时间戳
void logSetLevel(LogLevel lv);
LogLevel logGetLevel();
void logf(LogLevel lv, const char* tag, const char* fmt, ...) __attribute__((format(printf, 3, 4)));
void logDump();                                 // 把环形缓冲区的内容按时间顺序打印到串口
bool logReadLine(char* out, size_t n);          // 非阻塞读一行串口命令(收到换行才返回 true)
void logPrintRaw(const char* s);                // 不带时间戳的输出(命令回显)

#define LOGE(tag, ...) logf(L_ERR,  tag, __VA_ARGS__)
#define LOGW(tag, ...) logf(L_WARN, tag, __VA_ARGS__)
#define LOGI(tag, ...) logf(L_INFO, tag, __VA_ARGS__)
#define LOGD(tag, ...) logf(L_DBG,  tag, __VA_ARGS__)
