// 单车位光敏停车板(70x60 mm)引脚与参数。引脚来自 parking_smd.kicad_pcb 的 J1 网络。
#pragma once

// ---------- 引脚 ----------
#define PIN_LDR        PA0   // 光敏电阻分压点(10k 上拉到 3V3,光敏电阻接地;被挡住 → 电压升高)
#define PIN_LED_FREE   PB12  // 绿色 LED(经 220R),亮 = 车位空闲
#define PIN_SERVO      PA8   // SG90 信号(TIM1_CH1)
#define PIN_MQ_AO      PA4   // MQ-135 AO,经 10k+10k+10k 分压后接入(ADC = AO × 2/3)
#define PIN_MQ_DO      PA9   // MQ-135 DO。PA9 同时是 USART1_TX,所以串口日志用 USART2
#define PIN_I2C_SCL    PB6
#define PIN_I2C_SDA    PB7

// ---------- 串口日志 ----------
// 日志走 USART2(PA2=TX、PA3=RX,115200),实现在 logger.cpp,电脑端用 tools/log_capture.py 存成文件
#define HEARTBEAT_MS        1000   // DBG 级心跳间隔(串口发 "level d" 才输出)

// ---------- OLED ----------
// 1.3" 一般是 SH1106,0.96" 一般是 SSD1306。屏幕右边多出 2 列噪点/整体偏移 = 选错了
#define OLED_IS_SH1106 1

// ---------- 车位检测 ----------
#define CALIBRATE_MS        3000   // 上电后用前 3 秒取"空车位"基准 → 上电时车位必须是空的
#define LDR_ON_DELTA        800    // 比基准高出这么多(ADC 计数,满量程 4095)才判定"有车"
#define LDR_OFF_DELTA       400    // 回落到这个以内才判定"无车"(迟滞)
#define LDR_DEBOUNCE_MS     1500   // 状态必须连续保持这么久才切换

// ---------- 收费杆(SG90) ----------
#define SERVO_US_UP         1500   // 抬杆脉宽 µs,按实物调整
#define SERVO_US_DOWN       600    // 落杆(平时)脉宽 µs
#define SERVO_DETACH_MS     800    // 到位后断开脉冲,避免舵机一直抖/发热

// ---------- 保安开关(微动开关)与道闸 ----------
#define PIN_BUTTON          PB13   // 开关 COM 接 GND、NO 接 PB13;用内部上拉,按下 = 低电平
#define BUTTON_DEBOUNCE_MS  30     // 电平稳定这么久才算一次按下/松开
#define GATE_HOLD_MS        5000   // 松开开关后 / 车离开后,抬杆保持这么久再落下

// ---------- 空气质量(MQ-135) ----------
#define MQ_WARMUP_MS        60000UL  // 加热预热 60 s,期间读数不可信
#define MQ_AO_DIV_NUM       3        // AO 电压 = ADC 脚电压 × 3/2
#define MQ_AO_DIV_DEN       2
#define MQ_ALARM_ON         400      // 比基准高出这么多(ADC 计数)报警
#define MQ_ALARM_OFF        200
#define MQ_DO_ACTIVE_LOW    1        // 多数 MQ-135 模块 DO 超阈值时输出低电平

// ---------- 采样 ----------
#define ADC_SAMPLES         16       // 每次取 16 次平均
#define LOOP_PERIOD_MS      50
#define UI_PERIOD_MS        250
