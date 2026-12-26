# 驱动源码

这个目录是 OPD2404 专用的内核驱动，以及随附加包装入 macOS 的程序。它们由 `scripts/build_first_boot.sh` 编译，共用部分来自固定版本的 UniXNU 源码。本地改了哪些，见 [CHANGES.md](../CHANGES.md)。

| 文件 | 内容 |
| --- | --- |
| `KernelSupport.c` | 启动入口和大部分 `hw.opd2404_*` 状态 |
| `DirectUfsData.inc`、`PadUfs*`、`Source*.cpp` | 内置存储、加密、根卷和数据卷的挂载 |
| `PadLegacyDisplay.cpp`、`PadDpu*`、`PadBacklight*` | 内屏和背光，说明见 [caihong-dpu.md](../docs/caihong-dpu.md) |
| `PadExternalDisplay.cpp`、`PadDp.*` | 外接显示器 |
| `PadA750*` | Adreno 750 的内核部分 |
| `PadIris*`、`iris33/` | 视频硬解 |
| `PadAudio*`、`PadAw882xx.*`、`PadAdsp*` | 扬声器、麦克风和音频 DSP |
| `PadCamera*`、`PadVirtualUvc.cpp` | 摄像头，以虚拟 USB 摄像头提供给 macOS |
| `PadTouch*`、`PadPogo*`、`PadCover*`、`PadPencilCharger.cpp` | 触摸、磁吸键盘和笔 |
| `PadWifi*`、`PadBluetooth*` | 无线网络和蓝牙 |
| `PadBattery.*`、`PadPmicGlink.cpp`、`PadChargerLink.cpp`、`PadSc8547.cpp` | 电池和充电 |
| `PadSleep.cpp`、`PadCpu*`、`PadThermal*`、`PadRpmhVote.*`、`PadPowerButton.cpp` | 待机、调频、温控、供电和按键 |
| `PadUsb*` | USB |
| `PadUfsBootTrace.inc`、`PadLastReset.inc`、`PadPowerLog.h`、`hardware-log/` | 启动记录、重启原因和硬件日志 |
| `keystore/`、`aes/` | 钥匙串和软件加密 |
| `coverd/`、`power-guard/`、`startup/`、`wifi-setup/`、`remote-login/`、`fastboot-app/` | macOS 里的后台服务和 Fastboot 应用 |
| `corefp-helper/`、`music-bridge/` | breezeczz 的可选组件，本机镜像不包含 |

需要注意：

- `PadPlatformPower.cpp` 只向 macOS 提供它要求的电源管理接口，不操作高通寄存器。
- 部分构建脚本靠文字匹配来修改源码。改动后要重新编译，不能只看语法。
