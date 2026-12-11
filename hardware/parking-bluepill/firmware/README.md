# 单车位光敏停车板固件(70×60 mm)

PlatformIO + Arduino(STM32duino),目标板:立创·地阔星 STM32F103C8T6,经 DAP-Link 下载。

```bash
cd hardware/parking-bluepill/firmware
pio run              # 编译
pio run -t upload    # 下载
```

## 行为

- **上电前 3 秒标定**:此时车位必须是空的,记下光敏电阻的"空车位"读数作基准。要重新标定就按核心板复位键,或在串口发 `cal`。
- **判定有车**:PA0 读数比基准高 800 以上,并连续保持 1.5 s;回落到 400 以内并连续保持 1.5 s 才判定无车(迟滞 + 去抖)。数值在 `src/config.h`。
- **输出**:空闲 → 绿灯亮、收费杆抬起;有车 → 绿灯灭、收费杆落下。舵机到位 0.8 s 后断开脉冲,避免抖动。
- **MQ-135**:通电预热 60 s(屏幕显示倒计时),之后记基准,显示相对变化;比基准高 400 计数或模块 DO 触发就显示 ALARM。**只能看相对变化,不是精确浓度。**
- **OLED**:状态、LDR 读数和基准、MQ 状态。1.3" 屏默认按 SH1106 驱动,换 0.96" 屏要把 `OLED_IS_SH1106` 改成 0。

## 引脚

| 功能 | 引脚 |
|---|---|
| 光敏电阻(ADC) | PA0 |
| MQ-135 AO / DO | PA4 / PA9 |
| 绿灯 | PB12 |
| 舵机 SG90 | PA8 |
| OLED SCL / SDA | PB6 / PB7 |

## 日志

日志代码在 `src/logger.cpp`,从 USART2 输出(115200 8N1),同时在 RAM 里保留最近约 2 KB 的事件日志。

**接线**:USB 转 TTL 模块的 RX 接核心板 PA2,TX 接 PA3,GND 接 GND。不用接 3V3/5V。

**存成文件**:

```bash
pip install pyserial
python tools/log_capture.py COM5 --name parking_single          # Linux 例如 /dev/ttyUSB0
```

日志保存在 `logs/parking_single_日期_时间.log`(`logs/` 已加入 .gitignore)。每行前面是电脑时间,后面是固件时间戳 `[开机秒.毫秒] 级别 标签 内容`,例如:

```
2026-12-10 21:21:54.101 | [000004.000] I cal   done, baseline=1000
2026-12-10 21:22:10.512 | [000020.411] I slot  -> OCCUPIED (ldr=2950 base=1000 cover=1950) count=1
```

**记录的事件**:启动参数、标定开始/完成和基准值、基准过亮/过暗警告、车位 FREE/OCCUPIED 切换(含读数和累计次数)、舵机动作、光敏电阻故障/恢复、MQ-135 预热结束和报警/解除、串口命令。

**串口命令**(在 log_capture.py 的终端里输入后回车):

| 命令 | 作用 |
|---|---|
| `help` | 列出命令 |
| `status` | 打印当前状态 |
| `dump` | 回放 RAM 里保存的最近事件(断开串口时发生的也能看到,掉电后清空) |
| `level e\|w\|i\|d` | 设日志级别 |
| `cal` | 重新标定(车位要先清空) |
| `servo up\|down` | 测试舵机,车位状态下次变化时会恢复 |

默认级别是 INFO。发 `level d` 后每秒多输出一行 `hb` 心跳(各传感器原始读数),调阈值时用;心跳不写进 RAM 缓冲区,`dump` 里只有事件。

## 验证情况

- 已用 PlatformIO 编译通过(Flash 83%,RAM 40%)。
- `tools/host_test.cpp` 在电脑上测了检测逻辑(标定、迟滞、去抖、传感器故障、MQ 预热和报警),通过:
  `g++ -std=c++11 -Wall -I src tools/host_test.cpp -o /tmp/host_test && /tmp/host_test`
- **没有在实物上跑过。** 阈值是按器件手册估的,实物上发 `level d`,看串口心跳里的 `ldr=` 和 `base=` 再调 `LDR_ON_DELTA`。舵机的抬杆/落杆脉宽(`SERVO_US_UP/DOWN`)也要按实际装的杆调。
- 日志模块在电脑上用假串口测过(时间戳格式、级别过滤、环形缓冲回绕后 `dump` 只输出完整行、超长行截断、命令分段到达);`log_capture.py` 用虚拟串口测过收发和存文件。**没有接真实 USB 转 TTL 测过。**
