# 宠物喂食器底板(PetFeeder_Baseboard)

STM32F103C8T6 开发板插在 2×1×20P 母排针座上的载板,2 层板,76.2 × 83.82 mm。嘉立创 EDA 专业版工程名 `PetFeeder_Baseboard`(Gerber 已从 EDA 导出,未下单)。

出粮/出水用 LED 模拟,另有一个小直流电机(YZLDJ-030P-12117-29.5)在出粮时转动,表示喂食器在工作。

## 功能与引脚

| 功能 | 引脚 | 说明 |
|---|---|---|
| 粮位检测 | PA0 | 微动开关,10k 上拉到 3V3 |
| 水位检测 | PA2 | 浮球开关,10k 上拉到 3V3 |
| 人体红外 | PB12 | SB312,接 J_PIR |
| OLED(I2C) | PB6 SCL / PB7 SDA | 各 10k 上拉,接 J_OLED(4P) |
| 出粮 LED / 出水 LED | PA4 / PA5 | 串 1k |
| 蜂鸣器 | PB8 | 经 S8050 驱动,有源蜂鸣器接 3V3 |
| 直流电机 | PA6(TIM3_CH1) | 100Ω 串联(R12)→ AO3400A 栅极,10k 下拉(R13),SS14 续流,0.1µF 滤波 |
| 按键 | PB13 喂食 / PB14 喂水 / PB15 模式 / PA8 上 / PB5 下 | 内部上拉,另一端接 GND |

供电:DC 5V ≥ 2A(中心正极)→ SS14 → 5V,开发板 5V 脚取电。**不要同时插 USB**。板上没有备用电池,断电后 RTC 时间会丢。

## 文档

- [`docs/wiring-diagram.png`](docs/wiring-diagram.png):接线图(U1 引脚 → 排针/元件 → 外接件)
- [`docs/assembly-guide.png`](docs/assembly-guide.png):焊接辅助图 + 焊接清单
- [`docs/schematic/`](docs/schematic):嘉立创 EDA 导出的完整原理图(SVG 矢量 + PNG,含分区图)
- [`docs/development-doc.docx`](docs/development-doc.docx):开发文档(供写毕业设计说明书参考)
- [`docs/oled-pinout.png`](docs/oled-pinout.png):OLED 引脚图

HTML 源文件在同目录(`*.html`)。

## 状态与待核对

- 原理图 DRC 0 错误,PCB DRC 0 问题,自动布线 100%。
- 焊接辅助图中的元件位置按工程布局绘制,电机区位置为估算,以板上丝印为准。
- 待核对:SB312 与 OLED 模块的引脚顺序、DC 插座封装与所购型号是否一致、开发板两排排针间距、适配器极性。
- 电机堵转电流约 1.5A,超过 SS14(1A)额定值,避免卡死。
