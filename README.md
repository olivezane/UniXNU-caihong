# UniXNU 设备适配 · 一加平板 Pro（OPD2404），只装 macOS

在一加平板 Pro（OPD2404 / caihong，骁龙 8 Gen 3，Adreno 750）上运行 macOS 27.3.1（26C91）。起点是 [breezeczz/UniXNU-caihong](https://github.com/breezeczz/UniXNU-caihong)
（`83d6ea5`，v519），驱动和绝大部分工作都是他的。从 2026-12-29 起本仓库独立维护，他的仓库只作参考，不再合并他的更新。
技术细节见[他 v519 的 README](https://github.com/breezeczz/UniXNU-caihong/blob/83d6ea5b9251d26afcfd7d17043fa1d9a4d85dca/README.md)。

## 和他的版本有什么不同

| | 本仓库 | breezeczz |
| --- | --- | --- |
| 系统 | 只有 macOS | 安卓和 macOS |
| 安卓固件 | `OPD2404_17.0.0.101(CN01)`，安卓 17，B 槽 | 较旧，A 槽 |
| 分区表 | **不改**，全部放在原有的 `userdata` 里 | 新建三个分区 |
| 启动 | 每次用电脑 `fastboot boot` | 相同，或从安卓远程启动 |

`userdata` 里：启动区在 0，系统在 1 GiB，数据在 18 GiB。另外修了一些问题，如窗口按钮花屏、Safari 没用上显卡、拍照有黑块、摄像头偏绿、
麦克风断音、保护套和电源键唤醒、Apple 账号登录、HDR 视频，完整列表在 [CHANGES.md](CHANGES.md)。

## 能用什么

桌面、触摸、官方磁吸键盘、Wi-Fi、蓝牙、扬声器、麦克风、前后摄像头、网页视频（含 4K、HDR）、Apple 账号和 iCloud、9 V 充电、自动待机、保护套唤醒，都在平板上试过。
每一项的依据和限制在 [porting.toml](porting.toml)。

没试过或没开：外接显示器、蓝牙耳机、手写笔（充电已关）、最深一级待机（已关）、低电量关机。待机最长睡过一夜（8.85 小时），那是 Wi-Fi 修复之前；修复后最长 36 分钟。

**已知问题：** 已装的系统里 U 盘认得出但磁盘不出现；已改好并从内存启动试过读写，还没有刷入。从内存启动（`ram-boot.img`）偶尔会卡在固件文字（测试中约 36 次一次）。可能的原因已找到，固件里也加了修复，但还没用连续多次启动证明，见 [HANDOFF.md](HANDOFF.md)。

## 编译

需要 Linux、[toolchain/](toolchain/) 里的 arm64e 编译器、`sources/` 下的官方源码、macOS 26C91 的 IPSW，以及从**自己这台平板**的固件包里取出的文件
（清单和哈希见 [proprietary-files.txt](proprietary-files.txt)）。这些都不在仓库里。源码版本固定在 [configs/companion-pins.toml](configs/companion-pins.toml)（编译前会核对）、[feeds.toml](feeds.toml) 和 [unixnu.lock](unixnu.lock)。

```bash
source private/env.sh
bash scripts/build_first_boot.sh            # 全部重新编译；--kernel 不重编固件，--payload-only 连内核也不重编
```

| 文件（`out/first-boot/`） | 用途 |
| --- | --- |
| `ram-boot.img` | 从内存试用新版本，不写入平板 |
| `userdata-boot.img` | 更新已装好的系统，数据保留 |
| `carrier/boot.img` | 启动已装好的系统 |
| `userdata.img` | 全新安装，**清空 `userdata`** |

`scripts/package.sh --check --no-deps` 是官方打包脚本的检查模式：确认配置、源码版本和补丁清单能解析，不编译，GitHub 上的 `package` 也只做这一步。
镜像只能在自己的电脑上编译，因为里面有这台平板的固件文件，不能公开。

## 使用

让平板进入 fastboot（在 macOS 里打开“应用程序”中的 Fastboot 就行），然后：

```bash
fastboot boot out/first-boot/ram-boot.img
```

满意后写入，再启动：

```bash
fastboot flash userdata out/first-boot/userdata-boot.img
```

```bash
fastboot boot out/first-boot/carrier/boot.img
```

**不要运行 `fastboot flash partition`**：这台平板的引导程序会先清空整个存储。全新安装后要把数据卷扩到最大，做法见 [CLAUDE.md](CLAUDE.md)。

## 文档

| 文件 | 内容 |
| --- | --- |
| [porting.toml](porting.toml) | 本机的移植记录，[官方格式](https://unixnu.com/porting/records) |
| [CHANGES.md](CHANGES.md) | 相对起点（breezeczz v519）的全部改动，怎么关掉 |
| [HANDOFF.md](HANDOFF.md) | 现状、没解决的问题、待测项、各主题的结论 |
| [CLAUDE.md](CLAUDE.md) | 给 AI 助手的规则和做法 |
| [docs/caihong-dpu.md](docs/caihong-dpu.md) | 显示控制器的工作方式、约束和诊断 |
| [docs/gpu-acceptance-criteria.md](docs/gpu-acceptance-criteria.md) | 图形和性能验收 |
| [docs/debugging.md](docs/debugging.md) | macOS 里的排查技巧 |
| [package/](package/README.md)、[toolchain/](toolchain/README.md) | 驱动源码和编译工具 |

官方文档：[移植步骤](https://unixnu.com/porting/steps) · [设备仓库](https://unixnu.com/porting/device-repository) · [驱动适配](https://unixnu.com/porting/drivers) · [启动排查](https://unixnu.com/porting/bring-up)。许可证见 [LICENSE](LICENSE)。
