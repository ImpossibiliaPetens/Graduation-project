#pragma once
// ===== 引脚(与 PetFeeder_Baseboard 原理图一致) =====
#define PIN_FOOD_SW   PA0   // 粮位微动开关,板上 10k 上拉到 3V3
#define PIN_WATER_SW  PA2   // 水位浮球开关,板上 10k 上拉到 3V3
#define PIN_LED_FOOD  PA4   // 出粮 LED(高电平亮)
#define PIN_LED_WATER PA5   // 出水 LED(高电平亮)
#define PIN_MOTOR     PA6   // 电机 PWM -> AO3400A 栅极(高电平转)
#define PIN_BUZZER    PB8   // 蜂鸣器 -> S8050(高电平响)
#define PIN_PIR       PB12  // 人体红外 OUT(高电平 = 有人/宠物)
#define PIN_BTN_FEED  PB13  // SW1 喂食
#define PIN_BTN_WATER PB14  // SW2 喂水
#define PIN_BTN_MODE  PB15  // SW3 模式/菜单
#define PIN_BTN_UP    PA8   // SW4 上
#define PIN_BTN_DOWN  PB5   // SW5 下
// OLED: I2C1, SCL=PB6, SDA=PB7(Arduino 默认的 Wire 引脚)

// ===== 传感器有效电平(接线后按实物改这里) =====
// 开关闭合接地 = LOW。下面写"哪个电平代表缺粮/缺水"。
#define FOOD_EMPTY_LEVEL   LOW    // 粮位开关读到该电平 => 缺粮
#define WATER_LOW_LEVEL    LOW    // 水位开关读到该电平 => 缺水

// ===== 行为参数 =====
#define MOTOR_PWM_PERCENT  70     // 出粮时电机占空比(%)
#define MOTOR_RAMP_MS      300    // 电机软启动时间
#define FEED_DEFAULT_SEC   5      // 默认出粮时长(秒),可在菜单里改
#define WATER_SEC          3      // 出水 LED 亮的时间(秒)
#define PIR_AUTO_WATER     1      // 1: 自动模式下,检测到宠物靠近就出水
#define PIR_COOLDOWN_SEC   60     // 自动出水冷却时间
#define LOW_ALERT_PERIOD_S 30     // 缺粮/缺水提示音间隔(秒)
#define DEBOUNCE_MS        30
#define FEED_ALLOW_WHEN_EMPTY 0   // 0: 缺粮时拒绝出粮并提示; 1: 照常转电机
