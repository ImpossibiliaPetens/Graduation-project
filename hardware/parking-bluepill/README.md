# 智能停车位检测板(单车位光敏版,70×60 mm)

基于 11-12 版(`ca61ce0`)修改,主控为立创地阔星 STM32F103C8T6 开发板(C22396880),板子缩到 70×60 mm(嘉立创免费打样范围内),只保留 1 个车位。

## 功能与引脚

| 功能 | 器件 | 引脚 |
|---|---|---|
| 车位检测 | RL1 光敏电阻 GL5528(C10081)+ R5 10k 上拉,C1 100nF 滤波 | PA0(ADC1) |
| 车位指示灯 | D1 绿色 LED + R9 220Ω | PB12 |
| 收费杆舵机 | J4(SG90,GND/5V/SIG) | PA8(TIM1_CH1) |
| 保安开关 | 微动开关,板上没有插座,从核心板引线:COM→GND、NO→PB13 | PB13(内部上拉) |
| 空气质量 | J5(MQ-135,VCC/GND/DO/AO);AO 经 R13–R15 分压 | AO→PA4(ADC),DO→PA9 |
| OLED | J2(GND/3V3/SCL/SDA,SH1106 1.3") | PB6/PB7(I2C1) |
| 3V3 引出 | J3 | — |

光敏电阻测的是"光被挡住":车停上去挡光,PA0 电压升高。依赖环境光,软件要先标定再设阈值并加迟滞。

## 文件

- `parking_smd.kicad_*`、`SMDPark.pretty/`:KiCad 9 工程(导入嘉立创EDA 的步骤和注意事项见 `CHANGES.md`)。
- `fabrication/`:Gerber、BOM、贴片坐标(已在嘉立创EDA 中 DRC 0 问题后导出)。BOM 里 RL1 和 J1–J5 是直插件,手工焊,贴片下单时删掉这几行。
- `docs/solder_guide.png`:焊接辅助图和焊接清单。
- `bom_jlcsmt.csv`:贴片 BOM(带立创编号)。
- `firmware/`:PlatformIO 固件,说明见其中的 README。

## 未验证项

- 核心板的两排孔距 15.24 mm 和引脚位置是按常见 C8T6 板假设的,焊前请用实物核对。
- 没有做过电路仿真。固件见 `firmware/`,已下载到实物运行,验证范围见其中的 README。
