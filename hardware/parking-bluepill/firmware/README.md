# 单车位光敏停车板固件(70×60 mm)

PlatformIO + Arduino(STM32duino),目标板:立创·地阔星 STM32F103C8T6,经 DAP-Link 下载。

```bash
cd hardware/parking-bluepill/firmware
pio run              # 编译
pio run -t upload    # 下载
pio device monitor   # 串口日志,115200
```

## 行为

- **上电前 3 秒标定**:此时车位必须是空的,记下光敏电阻的"空车位"读数作基准。要重新标定就按核心板复位键。
- **判定有车**:PA0 读数比基准高 800 以上,并连续保持 1.5 s;回落到 400 以内并连续保持 1.5 s 才判定无车(迟滞 + 去抖)。数值在 `src/config.h`。
- **输出**:空闲 → 绿灯亮、收费杆抬起;有车 → 绿灯灭、收费杆落下。舵机到位 0.8 s 后断开脉冲,避免抖动。
- **MQ-135**:通电预热 60 s(屏幕显示倒计时),之后记基准,显示相对变化;比基准高 400 计数或模块 DO 触发就显示 ALARM。**只能看相对变化,不是精确浓度。**
- **OLED**:状态、LDR 读数和基准、MQ 状态。1.3" 屏默认按 SH1106 驱动,换 0.96" 屏要把 `OLED_IS_SH1106` 改成 0。
- **串口日志**:每秒一行,走 USART2(PA2/PA3)。PA9 被 MQ-135 的 DO 占用,所以没用 USART1。

## 引脚

| 功能 | 引脚 |
|---|---|
| 光敏电阻(ADC) | PA0 |
| MQ-135 AO / DO | PA4 / PA9 |
| 绿灯 | PB12 |
| 舵机 SG90 | PA8 |
| OLED SCL / SDA | PB6 / PB7 |

## 验证情况

- 已用 PlatformIO 编译通过(Flash 78%,RAM 30%)。
- `tools/host_test.cpp` 在电脑上测了检测逻辑(标定、迟滞、去抖、传感器故障、MQ 预热和报警),通过:
  `g++ -std=c++11 -Wall -I src tools/host_test.cpp -o /tmp/host_test && /tmp/host_test`
- **没有在实物上跑过。** 阈值是按器件手册估的,实物上要看串口日志里的 `ldr=` 和 `base=` 再调 `LDR_ON_DELTA`。舵机的抬杆/落杆脉宽(`SERVO_US_UP/DOWN`)也要按实际装的杆调。
- 板子没引出 PA2/PA3 的话把 `ENABLE_LOG` 设 0。
