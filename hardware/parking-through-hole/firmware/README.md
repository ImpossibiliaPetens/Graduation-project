# 直插版停车板固件(96×68 mm)

PlatformIO + Arduino(STM32duino),目标板:立创·地阔星 STM32F103C8T6,经 DAP-Link 下载。

```bash
cd hardware/parking-through-hole/firmware
pio run              # 编译
pio run -t upload    # 下载
```

## 行为

- **上电前 3 秒标定**:此时车位必须是空的。**按键 PB9 短按**可随时重新标定(要先把车位清空)。
- **判定有车**:PA0 读数比基准低 800 以上,并连续保持 1.5 s;回升到 400 以内并连续保持 1.5 s 才判定无车。数值在 `src/config.h`。
- **指示**:空闲 → 绿灯;有车 → 红灯。有车状态切换时蜂鸣器短响一声。
- **按键长按 1.5 s**:静音开关。
- **MQ-135**:预热 60 s,之后显示相对变化,超过阈值或 DO 触发 → 屏幕 ALARM + 蜂鸣器间断响。只能看相对变化。
- **DHT11**:每 2 秒读一次温湿度,读失败显示 `--`。
- **OLED**:1.3" SH1106 屏(128×64,I2C,引脚 GND/VCC/SCL/SDA,和板上 J2 顺序一致);换 0.96" SSD1306 屏要把 `OLED_IS_SH1106` 改成 0。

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

## 日志

日志代码在 `src/logger.cpp`,从 USART2 输出(115200 8N1),同时在 RAM 里保留最近约 2 KB 的事件日志。

**接线**:USB 转 TTL 模块的 RX 接核心板 PA2,TX 接 PA3,GND 接 GND。不用接 3V3/5V。

**存成文件**:

```bash
pip install pyserial
python tools/log_capture.py COM5 --name parking_th          # Linux 例如 /dev/ttyUSB0
```

日志保存在 `logs/parking_th_日期_时间.log`(`logs/` 已加入 .gitignore)。每行前面是电脑时间,后面是固件时间戳 `[开机秒.毫秒] 级别 标签 内容`,例如:

```
2026-12-10 21:21:54.101 | [000004.000] I cal   done, baseline=3500
2026-12-10 21:22:10.512 | [000020.411] I slot  -> OCCUPIED (ldr=600 base=3500 cover=2900) count=1
```

**记录的事件**:启动参数、标定开始/完成和基准值、基准过亮/过暗警告、车位 FREE/OCCUPIED 切换(含读数和累计次数)、按键短按/长按、静音、光敏电阻故障/恢复、MQ-135 预热结束和报警/解除、DHT11 温湿度变化和读失败(失败只在第 1 次和之后每约 1 分钟记一条)、串口命令。

**串口命令**(在 log_capture.py 的终端里输入后回车):

| 命令 | 作用 |
|---|---|
| `help` | 列出命令 |
| `status` | 打印当前状态 |
| `dump` | 回放 RAM 里保存的最近事件(断开串口时发生的也能看到,掉电后清空) |
| `level e\|w\|i\|d` | 设日志级别 |
| `cal` | 重新标定(车位要先清空) |
| `mute on\|off` | 静音开关(和长按按键一样) |
| `beep` | 蜂鸣器响 0.3 s(测试用) |

默认级别是 INFO。发 `level d` 后每秒多输出一行 `hb` 心跳(各传感器原始读数),调阈值时用;心跳不写进 RAM 缓冲区,`dump` 里只有事件。

## 验证情况

- 已用 PlatformIO 编译通过(Flash 81%,RAM 39%)。
- `tools/host_test.cpp` 在电脑上测了检测逻辑,通过(命令同上一块板的 README)。
- **没有在实物上跑过,DHT11 的时序读取尤其没验证过**(它是自己写的位时序,不同厂家的模块时序有差别)。读不出来时先看模块引脚顺序和板上有没有上拉。
- 光敏阈值是估的,发 `level d` 看串口心跳里的 `ldr=`/`base=` 后调 `LDR_ON_DELTA`。
- 日志模块在电脑上用假串口测过(时间戳格式、级别过滤、环形缓冲回绕后 `dump` 只输出完整行、超长行截断、命令分段到达);`log_capture.py` 用虚拟串口测过收发和存文件。**没有接真实 USB 转 TTL 测过。**
