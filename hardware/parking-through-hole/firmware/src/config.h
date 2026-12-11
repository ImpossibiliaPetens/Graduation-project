// 直插版停车板(96x68 mm)引脚与参数。引脚来自 parking_smd.kicad_pcb 的 J1 网络。
#pragma once

// ---------- 引脚 ----------
#define PIN_LDR        PA0   // 光敏电阻接 3V3、47k 接地,分压点接 PA0;被挡住 → 电压下降
#define PIN_MQ_AO      PA1   // MQ-135 AO,经 10k+20k 分压后接入(ADC = AO × 2/3)
#define PIN_MQ_DO      PA10  // MQ-135 DO
#define PIN_LED_GREEN  PB0   // 绿灯(220R):亮 = 空闲
#define PIN_LED_RED    PB1   // 红灯(220R):亮 = 有车
#define PIN_BUZZER     PA8   // 有源蜂鸣器,经 2N7000 驱动,高电平响
#define PIN_DHT11      PB8   // DHT11 数据脚(模块自带上拉)
#define PIN_BUTTON     PB9   // 按键,按下接地,用内部上拉
#define PIN_I2C_SCL    PB6
#define PIN_I2C_SDA    PB7

// ---------- 串口日志 ----------
// 日志走 USART2(PA2=TX、PA3=RX,115200),实现在 logger.cpp,电脑端用 tools/log_capture.py 存成文件
#define HEARTBEAT_MS        1000   // DBG 级心跳间隔(串口发 "level d" 才输出)

// ---------- OLED ----------
#define OLED_IS_SH1106 1   // 用的是 1.3" SH1106 屏(GND/VCC/SCL/SDA);换 0.96" SSD1306 屏改成 0

// ---------- 车位检测 ----------
#define CALIBRATE_MS        3000
#define LDR_ON_DELTA        800    // 比基准低这么多(ADC 计数)才判定"有车"
#define LDR_OFF_DELTA       400    // 回升到这个以内才判定"无车"
#define LDR_DEBOUNCE_MS     1500

// ---------- 按键 ----------
#define BTN_DEBOUNCE_MS     30
#define BTN_LONG_MS         1500   // 长按 = 静音开关;短按 = 重新标定(此时车位必须是空的)

// ---------- 蜂鸣器 ----------
#define BEEP_OCCUPY_MS      80     // 有车切换:短响一声
#define BEEP_ALARM_ON_MS    200    // 空气报警:响 200 ms、停 800 ms 循环
#define BEEP_ALARM_OFF_MS   800

// ---------- 空气质量(MQ-135) ----------
#define MQ_WARMUP_MS        60000UL
#define MQ_AO_DIV_NUM       3
#define MQ_AO_DIV_DEN       2
#define MQ_ALARM_ON         400
#define MQ_ALARM_OFF        200
#define MQ_DO_ACTIVE_LOW    1

// ---------- DHT11 ----------
#define DHT_PERIOD_MS       2000   // DHT11 最快 1 秒一次,取 2 秒更稳

// ---------- 采样 ----------
#define ADC_SAMPLES         16
#define LOOP_PERIOD_MS      50
#define UI_PERIOD_MS        250
