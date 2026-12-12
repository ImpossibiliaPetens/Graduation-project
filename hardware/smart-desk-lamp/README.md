# 智能台灯控制器

STM32F103C8T6（立创·地阔星）+ SU-03T 离线语音模块 + 0.96" OLED + 无源蜂鸣器 + 光敏电阻 + 2 个按键 + USB 灯座。

## 功能

- 三种灯光模式：小夜灯 30%、阅读灯 60%、照明灯 90%
- 自动调光：按环境光在三档之间切换
- 阅读提醒：连续阅读 40 分钟后语音播报并播放音乐
- 按键和离线语音两种控制方式，OLED 显示状态

## 目录

| 路径 | 内容 |
|---|---|
| `firmware/` | STM32 程序源码、链接脚本、编译脚本 |
| `tools/` | 通过 DAPLink 烧录、读取状态、生成字模的脚本 |
| `docs/智能台灯控制器开发文档.docx` | 功能、语音指令、按键、接线、协议说明 |
| `docs/main_中文注释.c` | 带中文注释的完整源码（与 `firmware/main.c` 编译结果一致） |
| `docs/code/` | 按功能划分的 5 张代码图 |

## 语音指令

唤醒词“你好宇轩”。模块 B2 → PB12、PB13 → 模块 B3，9600 8N1。

| 指令 | 模块发给 STM32 |
|---|---|
| 小夜灯 | EF 01 FE |
| 阅读灯 | EF 02 FE |
| 照明灯 | EF 03 FE |
| 测试提醒 | EF 04 FE |
| 关灯 | EF 05 FE |
| 自动模式 | EF 06 FE |
| 知道了 | EF 07 FE |

STM32 发送 `AA 55 01 55 AA` 时，模块播报阅读提醒。语音模块固件在智能公元平台（smartpi.cn）按上表配置生成，本仓库不包含固件文件。

## 编译与烧录

需要 Python 3（`hidapi`、`Pillow`）和 arm-none-eabi-gcc（脚本默认使用 PlatformIO 自带的工具链）。

```powershell
powershell -File firmware/build.ps1
python tools/flash.py firmware/lamp.bin
python tools/lamp.py
```

## 状态

语音控制、自动调光、提醒播报已实测。完整 40 分钟计时和按键全部功能待验证，交流供电电源尚未制作。
