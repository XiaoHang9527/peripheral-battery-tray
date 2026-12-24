# Peripheral Battery Tray · 外设电量

在 Windows 托盘和任务栏查看无线鼠标、键盘、遥控器和部分蓝牙耳机的电量。无线接收器设备有活动时才自动读取电量，蓝牙设备显示 Windows 已上报的电量。

## 下载

**下载 Windows x64 便携版 v0.3.1** · [Gitee 下载](https://gitee.com/xiaohang_hw/peripheral-battery-tray/releases/download/native-v0.3.1/peripheral-battery-tray-native.exe) · [GitHub 下载](https://github.com/XiaoHang9527/peripheral-battery-tray/releases/download/native-v0.3.1/peripheral-battery-tray-native.exe)

支持 Windows 10 / 11 x64。下载 `peripheral-battery-tray-native.exe` 后直接运行，无需安装 Python。升级时可在「更多操作」中检查更新，或退出旧版后替换 EXE。Windows 版从 v0.3.1 起优先使用 Gitee，连接失败时自动切换到 GitHub。v0.3.0 及更早版本仍从 GitHub 检查更新。

**[v0.3.1 更新说明](CHANGELOG.md)** · [Gitee 发行版](https://gitee.com/xiaohang_hw/peripheral-battery-tray/releases) · [GitHub 发行版](https://github.com/XiaoHang9527/peripheral-battery-tray/releases) · [Gitee 源码](https://gitee.com/xiaohang_hw/peripheral-battery-tray) · [GitHub 源码](https://github.com/XiaoHang9527/peripheral-battery-tray)

## 界面截图

以下截图来自 Windows 版 v0.3.0，设备和电量为示例数据。

### 设备概览

概览显示设备类型、电量、读数时间和低电量提示。单击设备行即可查看详情。展开「更多操作」可以开关任务栏圆环和开机自启、检查更新或确认全部刷新。

<img src="windows-native/screenshots/overview-030.png" alt="浅色概览，显示鼠标、键盘和遥控器的电量" width="340"> <img src="windows-native/screenshots/dark-030.png" alt="深色概览，低电量和上次电量有独立文字提示" width="340">

### 任务栏圆环

悬停查看上次读数和更新时间，左键仅刷新对应设备，右键打开概览。查看详情和修改设置不会主动查询设备。「全部刷新」需要确认，可能唤醒休眠中的外设。

![鼠标电量悬停卡片](windows-native/screenshots/hover-030.png)

### 设置

可选择跟随 Windows、浅色或深色主题，为单个设备开关任务栏圆环，并调整刷新间隔和低电量阈值。

在「设置 → 设备管理」中拖动左侧六点手柄即可排序。点击设备名称可固定托盘设备、单独开关通知、调整阈值和复制诊断信息。0.3.0 起设置自动保存。[查看多设备设置说明](windows-native/README.md#多设备管理)

<img src="windows-native/screenshots/settings-030.png" alt="外观、设备顺序和全局刷新设置" width="340"> <img src="windows-native/screenshots/details-030.png" alt="鼠标的独立提醒和刷新设置" width="340">

蓝牙设备的上报频率由系统和设备决定。[查看蓝牙遥控器设置示例](windows-native/screenshots/ble-030.png)

## 支持的设备

| 品牌 | 型号 | 连接方式与条件 |
| --- | --- | --- |
| AULA 狼蛛 | F75、F99 | 使用 `3554:FA09` 或 `3554:FB40` 的 Compx 2.4 GHz USB 接收器，需上报电量。 |
| Logitech 罗技 | MX Vertical。其他型号按 HID++ 协议识别。 | 通过兼容的 USB 接收器连接，设备需通过 HID++ 2.0 上报精确百分比。 |
| Rapoo 雷柏 | VT3 Pro、VT1 Pro Max、VT0、VT9（第二代）、VT3 Max（第二代） | 2.4 GHz USB 接收器，需匹配对应版本的 [接收器 ID 和报文长度](windows-native/README.md#雷柏接收器匹配)。 |
| Razer 雷蛇 | Viper Ultimate、Mamba Wireless、Basilisk Ultimate、Viper V2 Pro、DeathAdder V3 Pro | 使用对应型号的 2.4 GHz USB 接收器。 |
| Glorious | Model O Wireless、Model D Wireless、Model O- Wireless、Model D- Wireless | 使用对应型号的 2.4 GHz USB 接收器。 |
| WLMouse | YING Magnesium | 使用 `36A7:A874` 的 8K USB 接收器。 |
| Google | Chromecast Voice Remote（Windows 显示为 Chromecast Remote） | 原生版 0.1.4 起，通过低功耗蓝牙读取 Windows 已上报的电量。 |
| 小米 | Mi Air 2S 等兼容的经典蓝牙耳机 | 原生版显示 Windows 上报的耳机整体电量。 |

部分狼蛛 F87 Pro 使用相同的 Compx 协议，兼容性取决于接收器 ID 和电量报文。验证雷柏 M350（`24AE:187B`）电池供电的电量无法读取。

## 源码与文档

- [Windows 原生版源码、设备支持与构建说明](windows-native/)在 `windows-native/`。
- [Python 版源码、运行与维护说明](python/)独立保存在 `python/`，可按目录内的说明运行。
- [项目状态](项目状态.md)记录两版的功能和本地目录。切换版本前，请先从托盘退出当前程序。
