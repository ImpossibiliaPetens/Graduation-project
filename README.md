# Graduation-project

毕业设计项目的硬件资料与申报材料。

## 项目列表

| 目录 | 说明 | 状态 |
|---|---|---|
| [`hardware/smart-desk-lamp`](hardware/smart-desk-lamp) | **智能台灯控制器**：STM32F103C8T6 开发板 + SU-03T 离线语音 + OLED + 蜂鸣器 + 光敏电阻，三种灯光模式、自动调光、40 分钟阅读提醒；固件、烧录工具、开发文档 | 固件已在实物上运行；电源部分未制作 |
| [`hardware/stm32-environment-monitor`](hardware/stm32-environment-monitor) | **基于 STM32 的多功能环境智能监控系统**：温湿度、光照、RTC、OLED、按键、LED、蜂鸣器、12V 灯带控制，12V 输入板载降压 | V1.2，已提交嘉立创打样 |
| [`hardware/garden-watering-system`](hardware/garden-watering-system) | **智能花园浇水系统**：STM32F103C8T6 开发板 + BH1750 光照 + SHT30 温湿度 + 土壤湿度 + OLED + 4 按键，白天且土壤干才浇水（水泵/电磁阀用 LED 模拟），嘉立创 EDA 工程、Gerber、BOM、物资清单、固件 | 硬件完成，已生成打板数据；固件已写 |
| [`hardware/parking-bluepill`](hardware/parking-bluepill) | **单车位光敏停车板（70×60 mm）**：地阔星 STM32F103C8T6 核心板 + 光敏电阻 + 绿灯 + SG90 收费杆 + 微动开关 + MQ-135 + SH1106 OLED，KiCad 工程、嘉立创 Gerber/贴片 BOM、焊接辅助图、固件 | 硬件已出 Gerber；固件已在实物上运行，进出场流程经调试器模拟验证 |
| [`hardware/parking-through-hole`](hardware/parking-through-hole) | **直插版停车板（96×68 mm）**：地阔星核心板 + 光敏电阻 + 红/绿灯 + 蜂鸣器 + DHT11 + MQ-135 + SH1106 OLED + 按键，全部直插件手工焊，KiCad 工程、BOM、固件 | 硬件完成；固件已编译，未在实物上测试 |
| [`hardware/pet-feeder-baseboard`](hardware/pet-feeder-baseboard) | **宠物喂食器底板**：STM32F103C8T6 开发板 + 粮位/水位开关 + 人体红外 + OLED + 5 按键 + 出粮/出水 LED + 蜂鸣器 + 出粮时转动的直流电机（AO3400A 驱动），嘉立创 EDA 工程，已导出 Gerber；接线图、焊接辅助图、固件 | 硬件完成，Gerber 已导出；固件已编译，未在实物上测试 |
| [`pet-feeder`](pet-feeder) | **星露谷小鸡宠物喂食器结构件**：外壳、背盖、套筒、按键推杆、底座等 STL 和尺寸说明 | 模型完成 |
| [`tda2030-amp-pcb`](tda2030-amp-pcb) | **TDA2030 功放板**：立创EDA 工程、原理图/PCB PDF、Gerber、BOM（约 99×61 mm 双层板） | 已导出 Gerber |
| [`smart-agriculture`](smart-agriculture) | **禾智云枢：多模态 AI 视觉 + 农业智能体的智慧农业大棚沙盘**（800×400mm，STM32F4 + 4G/MQTT/OneNET）：创新创业训练计划申报书、问题—对策图、系统原理图、搭建工程蓝图、三维展示 | 方案设计阶段 |

## 环境监控板（V1.2）简介

- 主控：立创·地阔星 STM32F103C8T6 开发板，插在 2×20 排母上。
- 传感与显示：GXHT30C 温湿度、SD3077 实时时钟（CR1220 备份电池）、0.96" OLED（4P 母座）、光敏电阻。
- 输出：有源蜂鸣器、红/绿/黄 LED、12V LED 灯带（AO3400A 开关）。
- 输入：4 个按键（PA0~PA3）。
- 供电：12V DC 座 → 保险丝 → XL1509 降压到 5V；3.3V 由开发板 LDO 提供。
- 下载程序：开发板自带 SWD 口，接 DAP-Link；Type-C 只供电。

![接线图](hardware/stm32-environment-monitor/docs/接线图.png)

更多内容（引脚表、BOM、Gerber、装配注意事项）见
[环境监控板 README](hardware/stm32-environment-monitor/README.md)，
原理图见 [`docs/原理图.png`](hardware/stm32-environment-monitor/docs/原理图.png)。

## 车位检测板（两块）

仓库里有两块不同的停车板，引脚分配和固件互不通用：

| | [`parking-bluepill`](hardware/parking-bluepill) | [`parking-through-hole`](hardware/parking-through-hole) |
|---|---|---|
| 尺寸 / 工艺 | 70×60 mm，贴片 + 少量直插 | 96×68 mm，全直插手工焊 |
| 车位 | 1 个，光敏电阻（挡光电压升高） | 1 个，光敏电阻（挡光电压下降） |
| 输出 | 绿灯、SG90 收费杆（开关放车进场，车走了自动抬杆） | 红/绿灯、蜂鸣器、按键重新标定/静音 |
| 环境 | MQ-135 | MQ-135 + DHT11 温湿度 |
| 屏幕 | 1.3" SH1106 | 1.3" SH1106 |

固件共用同一套检测逻辑（上电标定基准 + 迟滞 + 去抖，`parking_logic.h`），各自在板子目录的 `firmware/` 下，用 PlatformIO 编译（`pio run`）。检测逻辑在电脑上测过；单车位板的固件已在实物上运行，直插版**还没有在实物上跑过**。阈值和舵机脉宽需要按实物调整。更早的 4 车位红外版只留在 git 历史里，两块板的改动记录见各目录的 `CHANGES.md`。

## 禾智云枢（智慧农业）简介

- 痛点：整体方案成本高、单点设备数据孤立、长势靠人工巡检、交互门槛高、AI 直控不安全、实训缺载体。
- 方案：STM32F4 + EC800K 4G/MQTT + OneNET 底座；AgriLeaf-Det / AgriGrow-Seg / AgriFusion / AgriAgent 四个 AI 模块；“建议—审批—执行”分级控制，断网时本地规则兜底。
- 材料：[申报书](smart-agriculture/项目申报书_公开版.docx)、[商业计划书](smart-agriculture/商业计划书.docx)；详见 [smart-agriculture/README.md](smart-agriculture/README.md)。

![系统原理图](smart-agriculture/docs/系统原理图.png)

## 工具

- 环境监控板：嘉立创 EDA 专业版（`.epro`）
- 车位检测板：KiCad（嘉立创EDA 导入），固件 PlatformIO
- 宠物喂食器、花园浇水、车位检测固件：PlatformIO + Arduino（STM32duino）
- 宠物喂食器结构件：3D 打印（STL）
- 智慧农业沙盘：STM32CubeMX、OneNET 云平台
