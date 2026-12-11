# 直插版停车板固件(96×68 mm)

PlatformIO + Arduino(STM32duino),目标板:立创·地阔星 STM32F103C8T6,经 DAP-Link 下载。

```bash
cd hardware/parking-through-hole/firmware
pio run              # 编译
pio run -t upload    # 下载
pio device monitor   # 串口日志,115200
```

## 行为

- **上电前 3 秒标定**:此时车位必须是空的。**按键 PB9 短按**可随时重新标定(要先把车位清空)。
- **判定有车**:PA0 读数比基准低 800 以上,并连续保持 1.5 s;回升到 400 以内并连续保持 1.5 s 才判定无车。数值在 `src/config.h`。
- **指示**:空闲 → 绿灯;有车 → 红灯。有车状态切换时蜂鸣器短响一声。
- **按键长按 1.5 s**:静音开关。
- **MQ-135**:预热 60 s,之后显示相对变化,超过阈值或 DO 触发 → 屏幕 ALARM + 蜂鸣器间断响。只能看相对变化。
- **DHT11**:每 2 秒读一次温湿度,读失败显示 `--`。
- **OLED**:默认 SSD1306(0.96");换 1.3" 的 SH1106 要把 `OLED_IS_SH1106` 改成 1。
- **串口日志**:每秒一行,走 USART2(PA2/PA3)。

## 引脚

| 功能 | 引脚 |
|---|---|
| 光敏电阻(ADC) | PA0 |
| MQ-135 AO / DO | PA1 / PA10 |
| 绿灯 / 红灯 | PB0 / PB1 |
| 蜂鸣器(2N7000 驱动) | PA8 |
| DHT11 | PB8 |
| 按键 | PB9 |
| OLED SCL / SDA | PB6 / PB7 |

## 验证情况

- 已用 PlatformIO 编译通过(Flash 75%,RAM 29%)。
- `tools/host_test.cpp` 在电脑上测了检测逻辑,通过(命令同上一块板的 README)。
- **没有在实物上跑过,DHT11 的时序读取尤其没验证过**(它是自己写的位时序,不同厂家的模块时序有差别)。读不出来时先看模块引脚顺序和板上有没有上拉。
- 光敏阈值是估的,看串口 `ldr=`/`base=` 后调 `LDR_ON_DELTA`。
