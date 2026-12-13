# 单车位光敏停车板固件(70×60 mm)

PlatformIO + Arduino(STM32duino),目标板:立创·地阔星 STM32F103C8T6,经 DAP-Link 下载。

```bash
cd hardware/parking-bluepill/firmware
pio run              # 编译
pio run -t upload    # 下载
```

没装 PlatformIO core、只剩它下载过的工具链时,可以用 `python build_gcc.py <U8g2库目录>` 编译。

**供电**:SG90 要 5V,只用 DAP-Link 的 3V3 供电时舵机不动,运行时用 Type-C 给核心板供电(同时拔掉 DAP-Link 的 3V3 线)。

## 行为

- **上电前 3 秒标定**:此时车位必须是空的,记下光敏电阻的"空车位"读数作基准。要重新标定就按核心板复位键,或在串口发 `cal`。
- **判定有车**:PA0 读数比基准高 800 以上,并连续保持 1.5 s;回落到 400 以内并连续保持 1.5 s 才判定无车(迟滞 + 去抖)。数值在 `src/config.h`。
- **输出**:空闲 → 绿灯亮;有车 → 绿灯灭。
- **进场**:保安按微动开关(COM 接 GND、NO 接 PB13)抬杆;车位检测到有车就落杆(没检测到则松手 5 s 后落下)。
- **出场**:车位由有车变空闲 → 自动抬杆放行,5 s 后落下。舵机到位 0.8 s 后断开脉冲,避免抖动。
- **MQ-135**:通电预热 60 s(屏幕显示倒计时),之后记基准,显示相对变化;比基准高 400 计数或模块 DO 触发就显示 ALARM。**只能看相对变化,不是精确浓度。**
- **OLED**:中文四行:车位、道闸(手动/放行)、开关状态和按下次数、光敏读数/触发门限和气体状态。1.3" 屏默认按 SH1106 驱动,换 0.96" 屏要把 `OLED_IS_SH1106` 改成 0。屏上要加新汉字时改 `tools/make_font.py` 里的 `CHARS` 再运行一次(需要 Pillow,在 Windows 上取宋体)。

## 引脚

| 功能 | 引脚 |
|---|---|
| 光敏电阻(ADC) | PA0 |
| MQ-135 AO / DO | PA4 / PA9 |
| 绿灯 | PB12 |
| 舵机 SG90 | PA8 |
| 微动开关(COM 接 GND、NO 接此脚) | PB13 |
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

- 2026-12-13 用 `build_gcc.py` 编译并下载到实物(Flash 约 45 KB)。进场、出场流程通过调试器模拟开关和遮挡验证过;实体开关按下能在屏幕上显示。
- 进出场时舵机的实际动作、光敏门限还没有在实物上确认。
- `tools/host_test.cpp` 在电脑上测了检测逻辑(标定、迟滞、去抖、传感器故障、MQ 预热和报警),通过:
  `g++ -std=c++11 -Wall -I src tools/host_test.cpp -o /tmp/host_test && /tmp/host_test`
- 阈值是按器件手册估的,实物上发 `level d`,看串口心跳里的 `ldr=` 和 `base=` 再调 `LDR_ON_DELTA`。舵机的抬杆/落杆脉宽(`SERVO_US_UP/DOWN`)也要按实际装的杆调。
- 日志模块在电脑上用假串口测过(时间戳格式、级别过滤、环形缓冲回绕后 `dump` 只输出完整行、超长行截断、命令分段到达);`log_capture.py` 用虚拟串口测过收发和存文件。**没有接真实 USB 转 TTL 测过。**
