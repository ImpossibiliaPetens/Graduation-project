// 智能花园浇水系统 —— 引脚与参数 (引脚对应 README 的"引脚分配"表)
#pragma once
#include <Arduino.h>

// ---------------------------------------------------------------- 引脚
#define PIN_SOIL      PA0   // 土壤传感器模拟输出 (3.3V 供电)
#define PIN_PUMP      PA4   // 高电平: 经 R2 驱动 Q1 -> 水泵, 同时点亮 U5
#define PIN_VALVE     PA5   // 高电平: 点亮 U6 (电磁阀目前用 LED 模拟)
#define PIN_BUZZER    PA6   // 高电平: 经 R3 驱动 Q2 -> 有源蜂鸣器
#define PIN_WATER     PA7   // 水位开关, 另一端接 GND, 内部上拉
#define PIN_KEY_MENU  PB12
#define PIN_KEY_UP    PB13
#define PIN_KEY_DOWN  PB14
#define PIN_KEY_OK    PB15
// I2C1: PB6 = SCL, PB7 = SDA (Wire 默认就是这两个脚)

// ---------------------------------------------------------------- 传感器
#define BH1750_ADDR   0x23   // ADDR 接地
#define SHT30_ADDR    0x44   // ADDR 接地

// 水位开关: 开关闭合(PA7 被拉到 GND)时是否表示"有水"。
// 浮球开关装法不同结果相反, 装好后用串口或 OLED 看一下, 不对就改这里。
#define WATER_PRESENT_LEVEL LOW

// 土壤传感器标定 (12 位 ADC, 0..4095)。电容式传感器越干读数越大。
// 空气中(最干)和泡在水里(最湿)各读一次, 把读数填在这里。
#define SOIL_RAW_DRY  2900
#define SOIL_RAW_WET  1300

// ---------------------------------------------------------------- 默认设置 (按键可改, 断电后恢复)
#define DEF_SOIL_DRY_PCT   30    // 低于此湿度开始浇水
#define DEF_SOIL_WET_PCT   60    // 达到此湿度停止浇水
#define DEF_LIGHT_LUX      200   // 高于此光照才算白天
#define DEF_WATER_SEC      10    // 单次浇水最长时间 (秒)

#define SOAK_WAIT_SEC      300   // 两次浇水之间至少间隔 (秒), 让水渗下去
#define MANUAL_MAX_SEC     30    // 手动浇水最长时间 (秒)
#define LIGHT_HYST_PCT     20    // 白天/夜里判断的回差, 防止光照在阈值附近来回跳
#define NO_WATER_ALARM_SEC 60    // 缺水报警的间隔 (秒)
