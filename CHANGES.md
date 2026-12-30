# 本地改动

相对起点 breezeczz `83d6ea5`（v519）的全部改动。2026-12-29 起他的仓库只作参考，不再合并他的更新；原因和实测数据在 [HANDOFF.md](HANDOFF.md)。

标了 **未上机** 的只在电脑上测过，其余都在这台平板上运行过。

## 存储和启动

| 改动 | 文件 | 说明 |
| --- | --- | --- |
| 不改分区表 | `build_pad_source_storage.py`、`PadProbeResetDxe.c`、`build_userdata_image.py` | 启动区、系统、数据都放在原有的 `userdata` 里，固件把它（第 14 项）当启动卷 |
| 从内存试用 | `build_ram_boot.py`、`PAD_RAM_PAYLOAD`、`PadInitrdDxe.c` | `ram-boot.img` 自带内核和附加包，不写平板；启动头用版本 3 |
| 不用电脑就能启动，保留官方 recovery | `firmware/BootSelect/BootSelect.c`、`scripts/build_persistent_boot.py`、`tests/test_pad_boot_select.py` | **12-29 写入 `boot_b`，从分区进官方 recovery 和 macOS 各一次，正常。写 `boot_b` 会清掉“启动成功”标记，已用 `scripts/pad_slot_success.py` 恢复（见 `HANDOFF.md`）。插着线关机会停在转储模式：装着的镜像把关机充电交给原厂内核，它会去挂载 `userdata`。已改成充电开机也进 macOS，14:11 写入，机主测过开关机、插电和 recovery，都正常。** 给 `boot_b` 用的镜像：原厂内核留在原位，后面接上我们的固件。普通启动和充电开机进 macOS，进 recovery 和认不出来的情况交给原厂内核。原因：`recovery` 分区没有内核（`STOCK/images/recovery.img` 内核长度 0），引导程序拿 `boot` 的内核去配。判断依据读自 `STOCK/images/abl.img` 的 LinuxLoader（`0x11cbc`–`0x11d6c`）。还原：`fastboot flash boot_b ../inputs/firmware/stock/boot_b.img` |
| 一次编译全部 | `build_first_boot.sh`、`check_first_boot.py`、`build_base_addon.py` | 含 `--system`（换 macOS 版本）；信任清单按 `board.toml` 的版本生成 |
| 源码版本固定并核对 | `configs/companion-pins.toml`、`check_source_pins.py`、`build_first_boot.sh` | 只影响编译，不影响镜像。检出的版本不对就停止编译。关：删掉 `build_first_boot.sh` 里那一行 |
| 打包检查 | `.github/workflows/package.yml` | 只在电脑上和 GitHub 上用。运行 `scripts/package.sh --check --no-deps`，不编译、不产出镜像；原来是没填的官方模板 |
| 卡住时报告 | `PadStuck.h`、`PadStuckReport.inc` | 只在内存启动用的固件里。30 秒起在屏幕上写出停在哪个模块，120 秒后重启回 fastboot |
| 连续启动测试 | `--boot-loop`、`tablet_boot_loop.py` | 反复启动固件，不进 macOS。`--loop-short` 只启动到 `ScmDxeCompat`，`--fast-tick` 加快时钟中断 |
| 没人处理的中断先关掉 | `opd2404-gic-unhandled-interrupt.patch`（`ArmGicV3Dxe.c`） | 对照测试各启动一次：没有它卡住，有它走完；还没做连续启动。原厂 `IPCCDxe`（`+0x3b40`）收到中断先关掉再处理；它的处理函数登记在 XBL 里，在我们的固件中不会运行，中断会一直重来。关：`--keep-unhandled-irq`，只用于测试 |
| 主动触发核间通信中断 | `--self-ping`（`PadStuckReport.inc`） | 仅测试镜像。用 `live.dts` 的 `ipcc-self-ping-apss`，屏幕写出中断 261 的状态 |
| 去掉 `-v`、`vc-text=1` | `board.toml` | 它们让启动慢到几分钟 |
| 不因断网重启 | `PadUfsBootTrace.inc`（`resetWithoutWifi`） | 他的版本 60 秒没有 Wi-Fi 就重启平板 |
| 从原厂全量包解分区并核对哈希 | `scripts/extract_stock_ota.py` | 查原厂做法用，只读全量包，不影响镜像 |
| 序列号从 `device.json` 读 | `scripts/*.py`（`bound_serial`） | 代替写死的他的序列号 |
| 存储报 `UNIT ATTENTION` 后重发 | `PadUfsRetry.h`、`DirectUfsData.inc`、`build_pad_source_storage.py` | 镜像正常启动和读写，`attn=0`、`errs=0`；**重发本身没有触发过**，只在电脑上测过。原来只在设备忙时重发，这种提示直接变成读写错误。原厂内核（`boot.img`，6.1.157）的 `scsi_io_completion_action`（0x39e7f4）对不可移除的盘马上重发，照做；次数沿用原有上限 50。错误类型从每条命令自己的回复里取。次数看 `hw.opd2404_ufs_stats` 的 `attn=`。测试 `tests/pad_ufs_retry.cpp`。关：`PadUfsRetry::again` 里去掉 `attention` |
| 存储控制器不回答时复位再重发 | `PadUfsReset.h`（步骤）、`PadUfsGate.h`（复位时挡住其他人）、`PadUfsRecover.inc`（线程和报告）、`PadUfsMcq.inc`、`DirectUfsData.inc`、`KernelSupport.c`、`build_pad_source_storage.py` | 2026-12-27 已刷入：读写正常、`errs=0`，链路状态读全（`complete=1`、`ready=1`）。机主手动触发过一次只复位控制器：第 1 遍成功，57 毫秒，前后数据校验一致。**重发请求、真的不回答时的自动复位、连存储芯片一起复位还没在平板上试过**，只在电脑上模拟过。原来一个请求 10 秒（写 15 秒）没有回答，整个存储就停到重启。顺序照原厂 `ufs_qcom.ko`（`ufs_qcom_device_reset`、`ufs_qcom_link_startup_notify`、`ufs_qcom_ice_enable`，PHY 表 `phy_cal_table_rate_A_g5`）和原厂内核的 `ufshcd_reset_and_restore`；时钟、通道等设置在开机时从正常工作的链路上读下来，缺一项就不启用。最多试 5 遍，60 秒内最多 3 次，救不回来还是像以前一样停掉。**和原厂不同的一处：**原厂每次都拉存储芯片的复位脚；这里有写完但没 `SYNCHRONIZE CACHE` 的数据时不拉，怕丢掉芯片缓存里的内容。状态看 `hw.opd2404_ufs_reset`。测试 `tests/test_pad_ufs_recover.py`。关：`sysctl hw.opd2404_ufs_reset_control=0`（root，到重启为止）；一直关就去掉 `DirectUfsData.inc` 里的 `padUfsRecoverInit ()` 调用 |
| 存储芯片丢了缓存就不再写 | `PadUfsRetry.h`（`cacheGone`）、`PadUfsReset.h`（`Unsaved.lost`）、`PadUfsMcq.inc`（`padUfsWriteRefused`、`padUfsFlushed`）、`PadUfsRecover.inc`、`build_pad_source_storage.py` | 2026-12-27 已刷入：读写正常，没有误停写（`cache_lost=0`、`errs=0`）；芯片真的丢缓存没有遇到过，也没有造出来。芯片复位后只说一次（`UNIT ATTENTION` 29h），缓存里没落盘的写入可能已经没了。以前只重发当前命令，下一次 `SYNCHRONIZE CACHE` 照样成功，文件系统不知道丢了数据；我们复位控制器后的检查也会吞掉这句话。现在有没落盘的写入时，写入、落盘和 UNMAP 一律报错到重启，读取照常。**和原厂不同：**原厂内核（`scsi_io_completion_action`）只重发。思路来自 GuangYiDing/OPPO-Pad-Mini-macOS-Release 的 `#214`，代码是自己写的。状态看 `hw.opd2404_ufs_reset` 的 `cache_lost=`。没有开关 |
| 停存储链路 | `PadUfsHibern8.h` | **未上机，默认关。** `deep-sleep=1` 先停链路（Wi-Fi 的 PCIe 还有电时退回普通待机，见“待机、充电和 USB”），`2` 是他的原版，`0` 不用最深待机 |

## 系统和账号

| 改动 | 文件 | 说明 |
| --- | --- | --- |
| Apple 账号和 iCloud | `pad_adt_identity.py`、`private/opd2404-apple-identity.json` | 机型沿用 Mac17,11，每台平板一个固定的序列号和 MLB。ECID 不变，钥匙串和 Wi-Fi 地址因此不变 |
| 系统名报 `Mac OS X` | `opd2404-os-name-view.patch`、附加包 `coreos/` | 苹果服务器对 `macOS` 返回 503。BuildID 写死为 26C91 的，换版本要改 |
| 不报处理器频率 | `opd2404-no-cpu-frequency.patch` | 2026-12-27 已刷入，核对过：内核对 `hw.cpufrequency` 和 `hw.busfrequency` 回答“没有”（errno 2）。`hw.cpufrequency`（连同 `_min`、`_max`）和 `hw.busfrequency` 原来都是 0（2026-12-27 在平板上读到）；苹果芯片的正式版内核没有这几项，现在也这样回答。参考项目说有的安装程序见到 0 会拒绝安装，本机没有遇到过。关：从 `patches/xnu/edge-series` 删掉这一行 |
| 认识 macOS 27 的“占用者提示”（0x200） | `patches/xnu/opd2404-kqueue-owner-probe.patch` | 2026-12-30 从内存启动过（镜像 `20261229-rotate`）：20 分钟内 `locationd`、`mds_stores` 没有新的崩溃报告。崩溃本来就是偶发的，还不能说明已修好。 针对 `locationd`、`mds_stores` 的崩溃（见 `HANDOFF.md` 的“小问题”）。26C91 的 libdispatch 1605.60.5 在 `_dispatch_event_loop_wait_for_ownership`（0x1855c56a0）确实发 0x388，其中 0x200 是新的；我们的内核是 macOS 26 的，不认识，把询问当成唤醒留了下来。补丁照 26C91 自己的内核（xnu-13432.61.2）重写：不留记录、不报错、不唤醒；没有占用者也没有服务线程时，把查到的线程暂记为占用者，让它得到等待者的优先级；普通的线程请求一来就撤销暂记。各处地址写在补丁开头。没有用 GuangYiDing `2e9f51f` 的写法（只丢掉询问，占用者得不到优先级）；这个标志最早由 yzddmr6 找到。测试 `tests/test_pad_kqueue_owner_hint.py` 运行内核里的真实函数。关：从 `patches/xnu/edge-series` 去掉这一行 |
| 子进程不继承的文件（`FD_CLOFORK`）和按进程查身份 | `patches/xnu/opd2404-darwin26-fcntl-persona.patch` | 2026-12-30 从内存启动过（镜像 `20261229-rotate`）：`F_DUPFD_CLOFORK`、`F_GETFD`、`F_SETFD` 都对，子进程里这个文件确实关了，父进程照常能用。**`persona` 那一个没有试。** 26C91 的内核有、我们的源码没有的两个接口，照它的机器码补：`fcntl` 的 `F_DUPFD_CLOFORK`（115）、`F_GETFD`/`F_SETFD` 的标志 2；`persona` 的第 10 号操作（按审计令牌查进程的身份，只有 root、查自己、或有 `com.apple.private.persona-proc-info` 权限的程序能用）。原来都回“参数错误”。本机日志里没见过因此报错的程序。思路来自 xin1104 `e8192188`。测试 `tests/test_pad_clofork_persona.py` 运行内核里的真实代码。关：从 `patches/xnu/edge-series` 去掉这一行 |
| 联合挂载的卷里按编号找路径 | `patches/xnu/opd2404-volfs-union.patch` | **没有上机验证。** 上层卷找不到这个编号时再到下层找，和内核里的 `vnode_getfromid` 一样；原来直接回“没有这个文件”。来自 xin1104 `e8192188`。测试同上。关：从 `edge-series` 去掉这一行 |
| 程序用短路径启动 | `opd2404-exec-firmlink-path.patch` | 否则 Firefox 的网页进程读不了自己的文件 |
| 沙盒里可加载显卡驱动 | `upstream-macos-gpu-bundles-sandbox-map.patch` | 官方补丁，原样。Safari 靠它用上显卡。关：`gpu-bundle-mmap=0`。UniXNU 更新后可删 |
| 占位服务 | `unixnu-absentd`（`stage_pad_dualmode.py --absentd`） | 让 `mobileactivationd`、`cryptexd` 不再每 10 秒重试。它每次开机的崩溃报告是正常的 |
| 重启原因 | `PadLastReset.inc`、`PadPowerLog.h`、`package/startup/` | `hw.opd2404_last_reset`，每次开机记进 `/private/var/log/unixnu-last-reset.log` |
| 点一下进 fastboot | `package/fastboot-app/`、`PadFastboot.inc` | 倒计时 5 秒后正常重启。管理员账户即可。2026-12-30 有 3 次开机（最近 12 次里）读电源芯片失败，`hw.opd2404_restart_to_fastboot` 是 -6，应用说内核没有这个功能；当时读一次失败就不再试。现在开机时会重试，每次点应用也会再试，`hw.opd2404_last_reset` 记下总线的错误码（12-30 装上，开机正常；还没碰上读失败的开机，所以重试是否管用没有验证；总线为什么一时读不出还不清楚） |
| 远程登录 | `package/remote-login/`、`tablet_ssh.sh` | 只认密钥 `.cache/ssh/tablet`，只放行账户 `wuming`。账户名写在 `sshd.conf`、`remote-login.sh`（两处要一起改，否则脚本关掉 SSH）和 `tablet_ssh.sh`。本机已能登录 |
| 芯片随机数 | `PadRandom.h`、`PadRandom.inc` | 镜像里的种子每次相同，开机时补一次真随机数。`touch-streams` 第 2 扇区确认 256 字节、结果正常。关：`opd2404-random=0` |
| USB 只读取硬件日志 | `scripts/pad_hardware_log.py`、`scripts/read_hardware_log.py` | 只读 Linux 下按 Data 的范围读取 APFS，取最新一份启动日志。本机实测 `touch-streams` 没有目录，`log-steps` 成功取回日志，读到第 5 分钟 |
| 硬件日志 | `package/hardware-log/`、`tablet_logs.sh` | `touch-streams` 的数据卷里没找到采样目录。对照版 `log-steps` 在服务启动 75 秒后采样，首轮每项前写标记并请求同步。实测首轮完成，用时 5 秒。还原时撤销首轮标记和延时调整，原为 30 秒 |
| 查启动时停住 | `PadUfsBootTrace.inc`（`padHangWatch`）、`hardware-log.sh`、`build_ram_boot.py --add-arg`、`pad_start_loop.sh`、`tests/pad_start_loop.sh` | 默认关，只给测试镜像用：`--add-arg opd2404-hang-watch=1`。第 37–47 秒每 0.2 秒一条记录，第 75 秒自己回 fastboot。12-26 从内存启动 2 次：一次正常，一次录到了约第 41 秒的重启 |
| 电源芯片看门狗没人喂 | `PadUfsBootTrace.inc`（`padPmicSpmiWait`、`padPmicWdtInit`、`padPmicWdtUsable`）、`tests/test_pad_power_watchdog.py` | 设置时一次读写失败，看门狗就开着而不再喂，40 秒后复位。现在超时后再看一次应答，设置最多写三次，核对不过也照样喂，和原厂 `oplus_bsp_dfr_pmic_watchdog.ko` 的 `pmicwd_kthread` 一样。测试开关：`opd2404-wdt-fault`。12-26 从内存对照各 1 次：旧做法第 40.8 秒重启，电源芯片写明 `PMIC_WATCHDOG_S2`；带修复正常。23:24 已刷入，启动 1 次正常 |

## 显示

| 改动 | 文件 | 说明 |
| --- | --- | --- |
| 视频不再卡死屏幕 | `PadDpuPlanes.h`、`PadDpuVideo.inc`、`PadDpuScanout.inc` | 接受软件解码的画面，最多放大 8 倍；仍不能显示的视频层留黑，不拒绝整帧 |
| 亮屏马上有画面 | `PadDpuScanout.inc`（`padBlankForSleep`）、`PadDpuVblank.inc`、`PadLegacyDisplay.cpp` | 熄屏前留住当前画面。中途锁屏或系统自己关了显示时仍为黑色 |
| 其他分辨率下的指针 | `PadDpuRm.h`、`PadDpuScanout.inc` | 指针不缩放，画面不再停住 |
| 亮度滑块到 0 时留着最暗的背光 | `PadBacklight.cpp`（`kMinLevel`）、`tests/test_pad_backlight.py` | 2026-12-30 从内存启动过（镜像 `20261229-rotate`）：硬件日志里两次采样背光都停在 2 级（`cur=2`），没有关掉；机主说除 U 盘外“应该都正常”，没有单独说这一项。 机主 12-29 要的。低于 2 级的请求都显示成 2 级（约 2.33 尼特），原来 0 是关背光，屏幕全黑后找不到滑块。原厂最低也是 2 级：`live.dts` 的 `Dual dsi csot nt36532 video mode panel with DSC`（`qcom,mdss-dsi-bl-min-level`）和 `display_brightness_config_csot-novatek.xml`（`min="2"`）。熄屏和睡眠照旧关背光。macOS 关屏前会先发 0（`out/logs/panic-0753/trace.txt`），所以请求 0 不改动醒来时要恢复的亮度。关：`kMinLevel` 改为 0 |
| 画面跟着平板转 | `PadOrient.h`（规则）、`PadSensors.cpp`（`orientTick`）、`PadSensorHid.inc`（`opd2404_orientation_hid_publish`）、`build_pad_display.py`（`DisplayContainerID`）、`PadTouchGpio.inc`、`PadPanelPen.inc`、`PadAudio.cpp`、`KernelSupport.c`、`startup.sh`、`tests/test_pad_orient.py` | **2026-12-30 10:44 在装好的系统上打开：0、90、180、270 度都转，macOS 的画面跟着转（`CGDisplayRotation` 和 WindowServer 日志）；机主试过，触摸可以；接上磁吸键盘会回横屏；转过后四周的黑边已修，见下一行。** 从镜像 `20261230-no-cutout` 起默认打开（12-30 上机，开机后自己打开）。想法来自 xin1104，做法不同：他用一个后台程序转画面，再在驱动里转触点；这里向 macOS 报一个朝向传感器（HID 0x20/0x8A），画面由 26C91 的 WindowServer 自己转。手指和笔的位置也是 macOS 自己换算（SkyLight 的 `BKHIDDirectTouchEventProcessor` 和 `_WSHIDUpdateCursorLocationToDeviceScaledPoint`），驱动不能再转。跟着转的还有：笔的倾斜方向；边缘握持区，按原厂 `nvt_mode_switch` 发 `0x7a`、`0x7c`、`0x7b`；左右声道，按原厂 `resourcemanager.xml` 的 `smartpa_rotation_cmd_mapping`，在 180、270 度对调。竖过来约 0.6 秒后转；平放、晃动、熄屏时不转；磁吸键盘接着时固定横屏。这些时间和角度是自己定的，原厂的 `sns_device_orient.json` 只有 `param0` 到 `param7`，没有名字。关：`sudo sysctl hw.opd2404_rotate=0`；每次开机都关：`sudo touch /private/var/db/org.unixnu.no-auto-rotate`。`DisplayContainerID` 一直都报，macOS 只用它找传感器属于哪块屏 |
| 不把屏幕当成有摄像头缺口的 | `pad_adt_identity.py`（`drop_board_camera_cutout`）、`check_first_boot.py`、`tests/test_pad_apple_identity.py` | **上机确认**（12-30，四个方向都铺满 3000×2120，菜单栏 45 点变 30 点），镜像 `20261230-no-cutout`。设备信息沿用 `Mac17,11`，`artwork-device-subtype` 是 1986。CoreUI 的 `CUICreateDisplayShapeAndComputeCornerRadius` 按它取 `Eraserhead_1986`，里面有顶部居中的摄像头区域，WindowServer 就在顶部留 85 像素；画面转过去后整屏缩成 2878×2033，四周是黑边。现在这一项和 `partially-occluded-display` 都写 0：同一个函数在平板上查 `Eraserhead_0`，没有形状。菜单栏变矮，全屏应该能用到最上面，macOS 应该也不再画屏幕圆角（这两点没单独看）。关：去掉三处 `drop_board_camera_cutout` 调用 |
| 背光写失败时再试 | `PadBacklightService.cpp`（`retryStep`）、`tests/test_pad_backlight.py` | 2026-12-30 从内存启动过（镜像 `20261229-rotate`）：写了 269 次，失败 0 次，**所以重试没有触发过**。 原来写失败就停在旧亮度，到下次动滑块为止。现在隔 50 毫秒再写，最多三次；每个新亮度（渐变的每一步也算）都重新有三次。没有开关。想法来自 xin1104 |
| 外接显示器只报 sRGB | `PadExternalDisplay.cpp` | **没有上机验证，本机还没接过外接显示器。** 原来还报 P3、10 位、PQ、HLG，HLG 的分数最高；但 `PadDp.cpp` 一直只发 8 位普通 RGB，也不发 HDR 信息，系统选了那几种颜色就会不对。没有开关 |
| 显示没准备好时不再当成准备好 | `PadDpuState.h`、`PadDp.cpp`、`PadExternalDisplay.cpp`、`PadDpuScanout.inc` | 2026-12-30 从内存启动过（镜像 `20261229-rotate`）：显示正常。**失败的情况没有出现过。** 失败码 `0xdead…` 的最高位也是 1，原来只看这一位。正常启动没有区别。测试 `tests/test_pad_display_state.py` |
| 画面卡死 24 秒后重启，现在真的有效 | `PadDpuScanout.inc`、`PadDpuVblank.inc` | 2026-12-30 从内存启动过（镜像 `20261229-rotate`）：用了 20 多分钟没有误重启；没有专门试画面不动放 1 分钟。**真的卡死没有出现过。** 卡住的时刻记的是物理计数器，看门狗拿虚拟计数器去比，两者可以差很多。现在用同一个。同时补上：放弃等待的那一帧时，两处没有清掉“卡住”的标记（总线不在线、驱动停止），否则画面静止 24 秒会误重启。测试同上。没有开关 |
| 颜色数据 | `PadDpuColor.inc` | 取自本机 `vendor.img`，不能提交 |

## 显卡（`patches/native-metal/`、`patches/mesa/`）

驱动是 breezeczz 的 `1328cea`。前四个补丁在上游修好后就可以删。

| 补丁 | 修的问题 | 测试 |
| --- | --- | --- |
| `shader-writes-before-render-target` | 窗口按钮花屏 | `tablet_heap_check.sh` |
| `surface-read-after-scheduled` | Photo Booth 照片有黑块。换驱动时必须保留 | `tablet_surface_check.sh` |
| `opengl-depth-once` | Firefox 滚动时闪烁 | `tablet_gl_depth_check.sh` |
| `hdr-movie-formats` | HDR 视频黑屏 | `tablet_hdr_check.sh` |
| `opd2404-a7xx-ir3-quirks`、`caihong-cache-revision` | 他的着色器编译器补丁，以及换掉旧缓存 | - |
| 显卡没起来时不再反复重启 | `PadA750Graphics.inc`、`PadUfsBootTrace.inc` | **没有上机验证。** 原来不管成不成都标记“显卡在用”，看门狗等不到显卡就重启（`gpu-hfi-dead`），于是反复重启。现在只有成功才标记，最后一步失败还会关掉显卡中断；失败的报告照样写进启动记录。没有显卡时能不能进桌面没有试过。没有开关 |

## 视频

| 改动 | 文件 | 说明 |
| --- | --- | --- |
| 视频固件放进镜像 | `build_pad_wifi_addon.py --video-firmware` | 没有它硬件解码全部失败（`fw_rc=-2`） |
| 沙盒程序的硬件解码 | `drivers/PadVideoService/`、`opd2404-video-plugin-view.patch` | Firefox、Chromium、App Store 应用。测试 `tablet_sandbox_decode.sh` |
| 重播和跳转不占内存、不丢帧 | `patches/iris33/opd2404-guest-surfaces.patch` | 测试 `tablet_movie_jump.sh` |
| 消息竞争、HEVC 能力查询 | `caihong-message-race.patch`、`caihong-decoder-capabilities.patch` | 来自旧移植 |
| 超过 2 MiB 的视频帧 | `patches/iris33/opd2404-frame-pieces.patch`、`package/iris33/VtPieces.h` | 本机实测：4K HEVC 30 帧（每帧 3.9 到 5.1 MB）反复解码，`bad 0`，`err=0`、`large=0`；没有逐像素比对。VideoToolbox 把大帧拆成几条消息，原来每条都当坏帧拒绝；现在拼好再解码。比解码器输入缓冲区还大的帧报错，不再截断。`VtPieces.h` 和测试来自 GuangYiDing/OPPO-Pad-Mini-macOS-Release（BSD-2-Clause-Patent）。测试 `tests/pad_video_pieces.cpp`。关：从 `build_pad_iris_video.py` 的列表里去掉这个补丁 |
| 隔行 H.264 改走软件解码 | `patches/iris33/opd2404-refuse-interlaced.patch`、`package/iris33/VtInterlace.h` | 本机实测（12-26 已刷入）：1080i 的 50 帧全部解出，和强制软件解码的校验值相同，沙盒里也一样；普通 H.264、HEVC 仍走硬件。驱动只会解逐行画面，隔行的要开始后才发现，播放器一直等（`9b669f50` 上重现过：15 秒没有画面）。现在看 `avcC` 就拒绝，macOS 自己换成软件解码。原厂 `msm_video.ko` 只在压缩格式（UBWC）下解隔行，我们输出的是线性格式。检查和测试来自 GuangYiDing/OPPO-Pad-Mini-macOS-Release。测试 `tests/pad_video_interlace.cpp`。关：从 `build_pad_iris_video.py` 的列表里去掉这个补丁 |
| 视频中途换分辨率 | `patches/iris33/opd2404-size-change.patch`、`package/iris33/VtStreamSize.h` | 本机实测（12-26 已刷入）：720p、1080p、540p 连续切换，VP9、AV1 都是 90/90 帧，和 FFmpeg 的结果逐字节相同，沙盒里也一样，驱动错误 0。VP9、AV1 在同一个会话里换尺寸，后面的画面全丢（`7c119516` 之前的镜像上重现过：90 帧只出来 30 和 28 帧）。以前一收到通知就拆掉画面缓冲区；现在等旧画面全部出来，看到“最后一帧”的标记（可能带在空缓冲区上，也可能单独来）才停输出、退缓冲区，再按新尺寸向 macOS 重新要。原厂 `msm_video.ko` 也是两处都认这个标记：`handle_output_buffer` 和 `handle_session_last_flag_info`（都调用 `msm_vidc_process_psc_last_flag`），带标记的缓冲区不算坏画面。开头的尺寸和容器写的差一整块（16）以上时，也按视频流自己的。做法来自 GuangYiDing/OPPO-Pad-Mini-macOS-Release。测试 `tests/test_pad_video_size_change.py`、`tests/pad_video_stream_size.cpp`。关：从 `build_pad_iris_video.py` 的列表里去掉这个补丁 |
| 程序退出后别人还在用它的视频连接 | `patches/iris33/opd2404-late-calls.patch` | 12-27 已刷入：九段解码照旧全对，`late=0`；漏洞本身没在平板上造出来。一个程序可以把连接交给另一个程序；打开它的程序一退出，内核不等里面的调用结束就关闭（`iokit_task_terminate_phase2`），会话已经释放却还在被使用。现在先等调用结束再关，之后的调用一律拒绝，记在 `hw.opd2404_iris33_status` 的 `late=`。电脑上用真实源码测过：不打补丁时 AddressSanitizer 报 `heap-use-after-free`（`tests/test_pad_video_late_calls.py`）。思路来自 OPPO-Pad-Mini-macOS-Release `#186`。关：从 `build_pad_iris_video.py` 的清单里去掉 |
| 视频出错时不提前释放内存 | `patches/iris33/opd2404-close-wait.patch`、`PadIrisVideoProbe.cpp`（`QcomIrisDeviceWait`） | 2026-12-27 已刷入：正常视频全对，会话都关干净。**出错后等应答、停固件这两条路在平板上没有走到过**，只在电脑上模拟过。以前会话一出错就不等固件答应关闭，等了 1 秒没有应答也照样释放，固件可能还在往那些内存里写。现在照原厂 `msm_video.ko`：出错也等应答（`msm_vidc_session_close`，1000 毫秒，`core_data_pineapple`）；等不到就先停固件再释放（`msm_vidc_inst_timeout`、`msm_vidc_core_deinit_locked`），之后自动重新启动它；固件重启时没有应答就关掉，下次打开视频再试（`msm_vidc_core_init_wait`），以前要重启平板。上层（`VtHost.cpp`）等设备会话关闭后才归还画面。**代价：**停固件时，别的程序正在放的硬件视频也会出错一次，原厂也这样。测试 `tests/test_pad_video_close.py`，旧代码在里面会失败。思路来自 OPPO-Pad-Mini-macOS-Release `#215`，代码是自己写的。关：从 `build_pad_iris_video.py` 的清单里去掉，并还原 `QcomIrisDeviceWait` |
| 部分尺寸的视频不再每帧抄一遍 | `patches/iris33/opd2404-surface-size.patch`、`package/iris33/VtStreamSize.h`（`pictureBytes`） | **12-27 刷入，在平板上核对过。** 解码器直接写进播放器的画面缓冲区，前提是它够大；CoreVideo 给 8 位的 854x480、848x480、640x480 等尺寸的内存不够（854x480 少 256 字节），这时内核改用自己的缓冲区，再用处理器逐帧抄过去（抄这一步是从代码读出的，没有计数）。现在向系统要内存时写明大小（`IOSurfaceAllocSize`）。12-27 在平板上用普通程序量过（`scripts/tablet/pixel_fit_check.m`，用的是真实的 CoreVideo，没有换内核）：8 位 1826 种尺寸原来 1412 种合适，加上大小后全部合适；10 位原来就全部合适。真的解码 854x480 的 H.264，拿到的缓冲区也不合适。换上新内核后，VideoToolbox 确实把这个大小传了下去：240p 到 1080p 的十段影片，拿到的缓冲区全部合适。省下的不多：854x480 每帧约 0.65 MB。测试 `tests/test_pad_video_surface_size.py`。思路来自 OPPO-Pad-Mini-macOS-Release `#217`。关：从 `build_pad_iris_video.py` 的清单里去掉 |
| FFmpeg 类播放器（PiliPlus）不再丢画面，也不再让解码服务崩溃 | `patches/iris33/opd2404-step-decode.patch` | **12-27 刷入，在平板上核对过。** 只改 `VtHost.cpp`。这类播放器每解一帧就等一次“全部完成”，原来内核每次都关掉硬件会话再重开，17 帧后接不上，最后有一帧 10 秒没有回复，系统的解码服务崩溃（12-27 在平板上重现，见 `HANDOFF.md` 的“视频”）。现在：等完以后空闲满 1 秒才关，接不下去的会话不关；关的过程中到的“等待完成”也回复；新会话从 IDR 或 I 帧才开始送给解码器，前面的帧马上当作丢掉交回（起点规则是在平板上量的）；一帧 1 秒没有画面就排空解码器，3 秒还没有就关会话。测试 `tests/test_pad_video_host_step.py` 用真实的 `VtHost.cpp` 和模拟的解码器。关：从 `build_pad_iris_video.py` 的清单里去掉 |

## 声音和摄像头

| 改动 | 文件 | 说明 |
| --- | --- | --- |
| 启动音频处理器 | `PadAdsp.cpp`、`PadAdspFirmware.*` | 电量、充电、扬声器都靠它。固件每次从平板的 `modem_b` 读 |
| 音量 | `PadAudioPlugIn.c`、`PadAudioLoudness.h` | 范围到 -63.5 dB，初始一半，重启后保留；50% 以上最多加 6 dB，带限幅 |
| 麦克风断音 | `PadAudioPlugIn.c` | 输入等 1440 帧，原来 192 |
| 音频处理器丢了“播完”的通知，扬声器自己恢复 | `PadAudioQueue.h`、`PadAudio.cpp` | 2026-12-30 从内存启动过（镜像 `20261229-rotate`）：声音正常，`sent=8734 done=8734`，`resync`、`lost`、`stale` 都是 0，**所以恢复没有触发过**。 原来每丢一次就少一个缓冲区，丢满 4 次就没有声音，到下次重新开始播放才恢复。现在按编号核对：后面的编号到了，前面丢的也算播完，声音不断；1 秒没有任何通知，或发送全被拒绝，就清空重来，断约 1 秒。原厂依据：`libar-gsl.so` 等缓冲区播完的时限是 1000 ms（0x34424），通知里同一个字段就是缓冲区编号（0x37acc）。DisplayPort 和耳机输出见下一行。测试 `tests/test_pad_audio_queue.py` 运行真实的函数。看音频状态里的 `resync=`、`lost=`、`stale=` |
| DisplayPort 和耳机输出同样自己恢复 | `PadAudio.cpp`、`tests/test_pad_audio_queue.py` | **没有上机验证。** 和扬声器用同一套代码，三路各跑同样的七种情况。播放序号跨次播放继续，不再从 0 开始，所以上一次迟到的通知不会算到新的一次。没有开关 |
| 音频服务没准备好时问满 15 秒 | `PadPmicGlink.cpp`（`audioState`） | 2026-12-30 从内存启动过（镜像 `20261229-rotate`）：开机后声音正常。**服务迟迟没准备好的情况没有出现过。** 原来问三次就放弃，服务很快回答“还没好”时约 1.5 秒就用完。原厂问 10 秒，不限次数（`spf_core_dlkm.ko` 的 `spf_core_is_apm_ready`、`spf_core_add_child_devices`） |
| 照片颜色、曝光、噪点 | `PadCameraPicture.h` | 代替他的换算、曝光和白平衡。测试 `tablet_camera_mic.sh` |
| 偶尔没有摄像头 | `PadCamera.cpp`、`PadVirtualUvc.cpp` | 来自旧移植 |
| 1920x1080 | `convertLarge` | **未上机。** 关：`opd2404-camera-1080=0` |
| 虚拟摄像头空闲时不再空转 | `PadVirtualUvc.cpp` | **未上机** |

## 触摸和键盘

| 改动 | 文件 | 说明 |
| --- | --- | --- |
| 接受本机触摸固件 | `PadTouchGpio.inc` | 版本 0x1d，他的是 0x1e |
| 蓝牙键盘 | `PadBluetoothHciShim.inc`、`PadPogoHid.inc`、`package/coverd/` | 连接参数；不再把按键写进日志 |
| 唤醒后重新接上蓝牙键盘 | `package/coverd/coverd_bt.m` | 入睡时 macOS 结束程序的连接却不发断开通知，`coverd` 以为还连着，唤醒后按键没反应。现在蓝牙一关就忘掉这条连接，唤醒后重新接上。没有开关。上机试过一次：睡 41 秒，唤醒后 0.69 秒接上，能打字 |
| 键盘触点按原厂时序供电 | `PadPogoPower.h`、`PadPogoUart.inc`、`tests/pad_pogo_power.cpp` | 供电至少 2 秒，之后 0.5 秒没有数据就断电，数据线低满 0.6 秒再供电（原厂 `oplus_bsp_pogo_keyboard.ko` 的 `keyboard_core_heartbeat_hrtimer`、`keyboard_core_poweroff_hrtimer`）。以前 3 秒后只断 0.13 秒，键盘自己重启，蓝牙每约 8 秒断一次。没有开关。上机试过一轮：装上取下 3 次，蓝牙没有断 |
| 大小写灯发丢了会再发 | `PadPogoLight.h`、`PadPogoHid.inc`、`PadPogoUart.inc`、`tests/pad_pogo_light.cpp` | **12-30 11:42 已刷入，开机正常；灯还没有试。** 记下 macOS 要的状态，由串口线程等 15 毫秒后发，线忙最多试 3 次；键盘报来的状态不同就再发。键盘随屏幕睡着时不发，这一条是我们加的。以前只发一次。原厂依据：`oplus_bsp_pogo_keyboard.ko` 的 `pogo_keyboard_led_process`、`pogo_keyboard_event_handler`、`pogo_keyboard_recv`。没有开关 |
| 屏幕键盘 | `package/touch-keyboard/`、`scripts/build_pad_touch_keyboard.py`、`scripts/install_touch_keyboard.sh`、`startup.sh`、`tests/pad_touch_keyboard.c` | **2026-12-30 机主在平板上打出了字。** 点输入框从底部弹出；键位照 MacBook，方向键改成全尺寸（14:00 装上，机主用它打出了字）；整块或左右分开（两半一样宽），用“分开/合并”键换；接着实体键盘（包括蓝牙）时不自己弹，菜单栏的键盘图标可以叫出或收起。锁屏上也能用（12-30 机主用它打密码解了锁；不接实体键盘自己出来还没试）。登录窗口（重启后）也能用（12-30 15:08 机主用它登录；程序要带 SkyLight 在登录前查的 `__CGPreLoginApp` 节），安装：`install_touch_keyboard.sh --login`，要管理员密码，去掉用 `sudo sh ~/"Library/Application Support/ScreenKeyboard/login-window.sh" --remove`。按键用 `CGEventPost` 发。不在启动镜像里，用 `install_touch_keyboard.sh` 装到用户文件夹；每装一个新版本，要在“系统设置 > 隐私与安全 > 系统与App保护覆盖”里允许 ScreenKeyboard 一次。启动区里 13:11 刷入的旧的一份用不了，下一次刷写后由 `startup.sh` 删掉。关掉：`ScreenKeyboard.app/Contents/MacOS/TouchKeyboard --off`，或删掉这个程序和 `~/Library/LaunchAgents/org.unixnu.screenkeyboard.plist` |
| 蓝牙键盘的大小写灯 | `package/coverd/cover_light.h`、`coverd_bt.m`、`PadPogoHid.inc`、`PadCoverProtocol.h`、`tests/pad_cover_light.c` | **12-30 11:57 已刷入，机主看到灯亮了。** 以前走蓝牙时驱动对灯返回“不支持”，也没有人写给键盘。原厂依据：键盘固件 KA026_A_1.5.7 的报告描述、`libbluetooth_jni.so` 的 `bta_hh_le_write_rpt`。没有开关。macOS 开着“用大写锁定键切换 ABC 输入法”时，短按不亮灯是正常的 |
| 随机地址以芯片的回答为准 | `PadBluetoothHciShim.inc`、`tests/pad_bluetooth_shim.cpp` | 芯片拒绝 `0x2005` 后不再放过用随机地址的扫描，否则唤醒时 `bluetoothd` 可能退出（718）。没有开关。睡 23 秒后唤醒没有退出，但没有遇到被拒绝的情况 |
| 按住电源键时不报音量键 | `PadPowerButton.cpp` | 否则强制重启时音量会跑到 100 |
| 触摸走 SPI + DMA | `PadTouchGpi.h`、`PadTouchGpiWire.inc` | 补齐原厂 `live.dts` 的 `qupv3_1_geni_se@ac0000` 数据流 `0xa3` 后，`touch-streams` 记录了 425 次传输，失败 0 次，探测固件 187 ms、主固件 172 ms。那次进桌面后又重启，时刻和电源芯片看门狗没人喂的故障相同（推断同因，已修，见 `HANDOFF.md`）。`log-steps` 两次唤醒都成功，累计 7890 次传输，失败 0 次，跳过两次多余加载。引擎设置按原厂 `spi-msm-geni.ko` 的仅 DMA 路径。出错就退回原来的引脚方式。关：`opd2404-touch-gpi=0` |
| 触摸启动逐步写盘 | `PadUfsBootTrace.inc` 的 `opd2404_touch_step` | 12-26 有效：指出停在第 31 步。只在第一次设置时写，约 15 次 |
| 背光改共用时钟时拿锁 | `PadBacklight.cpp`、`PadTouchTransport.cpp` | 已随触摸驱动上机，没单测并发。否则可能抹掉别的驱动刚打开的时钟 |
| 熄屏时不多装一次触摸固件 | `PadTouchTransport.cpp` | 两次亮屏后很快能滑动，未读到 `reloads_spared` 数值 |
| 触摸固件装失败后一直重试 | `PadTouchRetry.h`、`PadTouchGpio.inc` | 2026-12-30 从内存启动过（镜像 `20261229-rotate`）：三次亮屏 `resume_errors=0`，机主没有发现触摸问题，固件加载 173 ms，**所以重试没有触发过**。 原来连续失败 3 次就不再装，触摸要到下次熄屏再亮屏才恢复；亮屏时出错后装失败、芯片又不再发中断，则一次都不会重试。现在第一次失败后等 1 秒，以后每 2 秒一次，不限次数，熄屏时不装。原厂依据：`oplus_bsp_tp_nt36532_noflash.ko` 的 `nvt_esd_handle`（0x3ca4，超过 2000 ms 没有中断就 `nvt_reset` 重装）、`oplus_bsp_tp_common.ko` 的 `esd_handle_func`（每次都重新排队）、`live.dts` 的 `esd_handle_support`。正常亮屏照旧只装一次。测试 `tests/test_pad_touch_retry.py` 运行真实的循环，旧代码五例有四例失败。看 `hw.opd2404_input_status` 的 `resume_errors=` |

## 待机、充电和 USB

| 改动 | 文件 | 说明 |
| --- | --- | --- |
| 保护套和电源键唤醒 | `PadSleep.cpp` | 套子的中断目标在第 8 位；电源键的中断要打开 |
| 睡前关手电筒 | `PadSleep.cpp`（`kIOMessageSystemWillSleep`） | **没有上机验证。** 灯由电源芯片自己供着，系统睡了也会一直亮。只在灯开着时写。没有开关。想法来自 xin1104 |
| 合套不唤醒、按键马上亮屏 | `PadSleep.cpp`、`PadPowerButton.cpp` | 已装上，效果还没有验证 |
| 按原厂规则限制处理器发热 | `PadShellTemp.h`（规则）、`PadShellTemp.cpp`（读传感器）、`PadCpuFreq.cpp`（限频）、`KernelSupport.c`（`hw.opd2404_shell_status`）、`tests/pad_shell_temp.cpp` | **12-29 17:41 已刷入，从内部存储启动 1 次正常。** 六个传感器读数合理，限频随表面温度升降；第一版重启进 fastboot 时卡住过一次，改过的连续重启 10 次、固定在 11 级重启 3 次都没有卡，原因未明（见 `HANDOFF.md` 的待机和功耗）。芯片到 75 °C，最大核（cpu7）最高 2496 MHz；表面到 33 °C 同样限最大核，37 °C 起所有核一起降，越热越低。原厂来源：`sys_thermal_control_config.xml`（`tsensor_feature`、`globalPolicy`、`thermal_cpulevel`）、`horae.conf`（温度分级）、`horae_SM8650_CAIHONG.conf`（六个传感器算出正面、边框、背面，取最热的）、`qcom-spmi-adc5-gen3.ko` 和 `qcom-vadc-common.ko`（读法和换算）、`live.dts` 的 `svooc_mos_btb_therm_default` 和 `pinctrl-spmi-gpio.ko` 的 `pmic_gpio_config_set`（充电接口旁的传感器在 PM8550 的 gpio12 上，读之前要关掉上拉和引脚：0x9342 写 5，0x9346 写 0）。和原厂不同：13 级起原厂关掉最大核和两个中核，这里不关，最大核限 902 MHz；充电的限制没有做；跑分软件没有例外；表面每 5 秒读一次，原厂的间隔没有查。限频不参与换核的判断，否则任务会被赶到 cpu2–4 上全速跑。传感器读不出时只剩芯片温度这条。关：启动参数 `opd2404-stock-heat=0`（1 只看芯片，2 只看表面；第 8 到 15 位固定某一档 tempGear，只给测试镜像用） |
| 处理器按折算后的负载调频 | `PadCpuLoad.h`（规则）、`PadCpuFreq.cpp`、`KernelSupport.c`（状态多一行）、`tests/pad_cpu_load.cpp` | **12-29 19:06 已刷入。从内存和内部存储各启动一次，都进了桌面；效果还没有量。** 忙碌时间按当时的频率折算，每 16 ms 一算；目标负载 80%，cpu2–6 从 2188.8 MHz、cpu7 从 2112 MHz 起 95%；忙到 90% 先跳到 1344（cpu0–1）、1612.8（cpu2–6）、1478.4 MHz（cpu7），再逐级往上。来源：`init.kernel.post_boot-pineapple_default_2_3_2_1.sh`（`uag` 的 `hispeed_freq`、`target_loads`）、`cpufreq_uag.ko`（`uag_gov_get_util`、`uag_gov_init` 里的 90）、`sched-walt.ko`（`scale_exec_time`）。和原厂不同：有画面时保留最低 35%，原厂靠逐帧的 `frame_boost`，我们没有；单线程跳核、四个以上大核同时忙、游戏和 120 Hz 加速用旧算法（前两种的界限是自己定的）。L3、内存和换核的规则按同样的工作量换算，没有另调。关：`opd2404-cpufreq-load=0` |
| 表面很热时限制显卡和亮度 | `PadShellTemp.h`、`PadShellTemp.cpp`、`PadA750Dcvs.inc`（`padSurfaceCap`）、`PadBacklightService.cpp`（`opd2404_backlight_set_cap`）、`tests/pad_shell_temp.cpp` | **12-29 18:02 已刷入，在平板上核对过（366 MHz 那一档没有）。** 显卡：表面 47 °C 起最高 500 MHz，53 °C 起 366 MHz。亮度：41 °C 起最高 600 尼特，43 °C 450，45 °C 350，47 °C 250，49 °C 起 100；只压低比上限更亮的，macOS 的滑块不动，约 1 秒内渐变（渐变速度是自己定的）。来源：`sys_thermal_control_config.xml`（`globalPolicy` 的 `gpu`、`brightness`，`thermal_gpulevel`）、`display_brightness_config_common.xml`（`temperature_limit_nit`）、`oplus-services.jar`（`OplusFeatureTemperatureLimitBrightness` 的 `getConfigNit`、`postProcess`）。没做：45 °C 起原厂还改刷新率（`refreshRate="1"`，含义没查）。关：`opd2404-stock-heat=3` |
| 电池过热时关机 | `PadBatteryHeat.h`（规则）、`PadPmicGlink.cpp`、`tests/pad_battery_heat.cpp` | **12-30 11:42 已刷入，开机正常；关机本身没有验证，也没法安全地试。** 每 5 秒看一次电池温度，高于 77 °C 连续 6 次或高于 72 °C 连续 18 次就关机；写完文件系统，但不等程序退出。以前 53 °C 停止充电，再热也不关机。原厂依据：`oplus_chg_v2.ko` 的 `oplus_comm_tbatt_power_off_kthread` 和 `live.dts` 的 `oplus_spec,poweroff_*_batt_temp`。关掉：启动参数 `opd2404-heat-off=0`。没有改充电 |
| 没电关机、闲置关屏 | `package/power-guard/` | 睡眠中定时醒来看电量；插着充电器时不自动待机。没电关机还没有验证 |
| Wi-Fi 的 PCIe 还有电时不进最深待机 | `PadSleep.cpp`（`opd2404_deep_sleep_ready`）、`PadWifiPower.inc`（`opd2404_wifi_link_powered`）、`tests/test_pad_wifi_sleep.py` | **未上机；`deep-sleep=0` 时没有作用。** 原来 `deep-sleep=1` 只停存储，主供电一断，运行中的 Wi-Fi 芯片就丢了链路。原厂先让芯片进 M3、再关链路（`cnss2.ko` 的 `cnss_pci_suspend_bus`）。链路没关（默认如此，或 `opd2404-wifi-sleep=3` 被拒绝）就退回普通待机，次数在 `hw.opd2404_sleep_status` 的 `deep=(… wifi=…)` |
| 睡前关 Wi-Fi 的 PCIe 链路，醒后恢复 | `PadWifiLinkSleep.inc`、`PadWifiLinkConfig.h`、`PadWifiPower.inc`、`PadWifiDma.inc`、`PadWifiRuntime.cpp`、`WifiNet-awdl.patch`、`tests/test_pad_wifi_link.py` | **未上机，默认关，只在隔空投送镜像里有。** `opd2404-wifi-sleep=3`：芯片进 M3 后存下配置空间，关总线主控，进 D3hot，发 PME_TURNOFF，拉低 PERST#，再关 PHY、时钟和两个电源域；芯片的供电和 WLAN_EN 不动，固件留在芯片里。醒来重新训练最多 4 次，间隔 0.5、1、1.5 秒，恢复配置后退出 M3；固件丢了或训练不成，就给芯片断电重来，最多 3 次。还不行就保持关闭，下次睡醒再试。顺序照原厂 `cnss2.ko`（`cnss_pci_suspend_bus`、`cnss_pci_resume_bus`、`cnss_set_pci_link`）、`pci-msm-drv.ko`（`msm_pcie_pm_suspend`、`msm_pcie_disable`、`msm_pcie_enable_link`）和 `gdsc-regulator.ko`（`gdsc_disable`）。“断电重来 3 次”是我们加的。没做的：RPMh 的供电投票保持不变。结果在 Wi-Fi 供电报告的 `WiFi link:` 一行 |
| M3 里丢了固件也能重启 | `patches/wifi/module-awdl/40-saving-restart.patch`（`m3_lost`、`ath12k_mhi_stop`、`ath12k_core_restart`） | **未上机，只在隔空投送镜像里有，`opd2404-wifi-sleep=2` 和 `3` 才用到。** 原来 SUSPEND 标志留着，驱动拒绝关机和开机，固件再也起不来。主机上用驱动的真实函数重现过，改后能重启 |
| 睡前停 Wi-Fi | `patches/wifi/WifiNet-awdl.patch`（`opd2404_wifi_sleep`）、`PadSleep.cpp`、`tests/test_pad_wifi_sleep.py` | **未上机，默认关，只在隔空投送镜像里有。** `opd2404-wifi-sleep=1` 睡前断网关射频，`2` 再让芯片进 M3，`3` 再关 PCIe 链路（见上面）；醒来反着做，然后让系统自动重连。目的是解决长时间待机丢固件。来自 UniXNU-sheng `358df51` 的 `sheng_wifi_sleep_radio`；和它不同：断网 2 秒内没做完就不进 M3，射频开好后才通知系统重连。芯片不回答时入睡最多晚 10 秒 |
| USB 中继器先查归属再写 | `PadSpmiOwner.h`、`PadUsbDwc3.cpp`（`repeater`）、`tests/test_pad_spmi_owner.py` | 2026-12-30 从内存启动过（镜像 `20261229-rotate`）：通道 0x251 归我们，状态 0x80 正常（`rep=0x2510080`）。 电源芯片的这一块不归我们时不再写，USB 初始化报失败并记一行日志。原厂每次写之前都查（`spmi-pmic-arb.ko` 的 `pmic_arb_offset_v7`）。本机 USB 能用，说明归我们，所以正常情况下没有区别。没有开关 |
| USB 传输完成后马上处理 | `PadUsbEventLines.h`、`PadUsbDwc3.cpp`（`QcomDwc3Nub`）、`tests/test_pad_usb_lines.py` | 2026-12-30 从内存启动过（镜像 `20261230-usb-lines`）：U 盘插上约 2 秒出现磁盘，两个分区自动挂载，同一段 256 MB 不走缓存读两遍，校验值相同；写 256 MB 再读回，校验值相同。拔掉重插能认出并挂载，其中一次 90 秒后这个 U 盘报“介质不存在”，读不了，再重插后随机读 4.3 GB 没有错误，原因未定（`HANDOFF.md` 第 6 节）。**2 号线（音频、摄像头）没有试。** 原来每个 USB 传输都要等 5 秒超时，U 盘认得出但不出现磁盘。苹果的 `AppleUSBXHCI::start`（26C91 `0xb461890`）逐个问 0 到 7 号中断线，传输完成在 1 号，音频和摄像头在 2 号；这台只有一根线（`live.dts` 的 `dwc3@a600000`，SPI 0x85），只报 0 号。现在由我们的 USB 节点提供 1、2 号线，用定时器触发，处理全是苹果自己的代码。刚有事件时每 125 微秒看一次，安静越久越慢，最长 4 毫秒；拔掉设备就停。看 `hw.opd2404_usb_status` 的 `lines:`，插着 U 盘时 `events=` 应当增长。关：启动参数 `opd2404-usb-poll=0` |
| 给 USB 设备供电前先设电流上限 | `PadPmicGlink.cpp`（`setVbusBoost`）、`tests/test_pad_usb_supply.py` | 镜像 `20261230-usb-supply-2`。12-30 用前一个镜像插上 U 盘时，ADSP 接受了这个值（`limrc=0`）；**不解决写入时的卡顿**：带着它保存同一个 PDF 仍然卡，写入慢时电压没有下降（`HANDOFF.md` 第 6 节）。保留它是因为原厂这样做。 原厂插上设备时先设 5 V 输出的电流上限，再打开输出（`oplus_chg_v2.ko` 的 `oplus_wired_otg_enable_handler_work`）；以前这里只打开，上限留给 ADSP 自己的默认值。现在先发属性 64、值 1300000：`oplus_mms_wired_probe` 在设备树没有 `oplus_spec,usbtemp_otg_cc_boot_current_limit` 时用这个值，这台没有。原厂原样传给 ADSP，日志把单位写成 mA；同一接口的输入电流上限（属性 10）用的是微安，所以这个值应当是 1.3 A。原厂在电量低于 2% 且电池是 `silicon` 时改用 500，这里没有做。看 `hw.opd2404_charger_status` 的 `limrc=`：0 是 ADSP 接受了，-1 是还没发过。关：启动参数 `opd2404-otg-limit=0` |
| USB 主机按原厂设置 | `PadUsbStockHost.h`、`PadUsbDwc3.cpp`、`tests/test_pad_usb_stock_host.py` | 2026-12-30 10:17 从内存启动（镜像 `20261230-usb-stock`）：U 盘约 3 秒后挂载，翻面重插能认，拔掉后 9 V 充电正常；存同一个大 PDF 时等写入的时间从约 52 秒降到 10 和 15 秒，但仍会卡（见 `HANDOFF.md` 第 6 节）；**平板作为设备接电脑没有验证**（没有被认出，前两个镜像启动后也没有）。来源是原厂内核的 `dwc3_core_init`、`__dwc3_set_mode` 和 `dwc3-msm.ko` 的 `dwc3_otg_start_host`，偏移写在头文件里：① 链路限制在 5 Gbps（LLUCTL 第 10 位）；② 打开时钟门控（GCTL 第 0 位清零）；③ 启动主机前写 GUSB2PHYCFG、GUCTL1、GUCTL、GUCTL3；④ 主机运行时允许 USB 3 接口空闲挂起（GUSB3PIPECTL 第 17 位），停止时清掉；⑤ 换角色时不再复位核心：原厂从 1.90a 起不复位，这台正是 1.90a，以前的版本常量写错了，每次都复位；⑥ `ldog3` 从 912 改回 880 mV。看 `hw.opd2404_usb_status` 的 `stock:` 行。关：启动参数 `opd2404-usb-stock=0` 关掉 ①–⑤，⑥ 要改代码 |
| 电荷泵按型号设置 | `PadSc8547.cpp`、`tests/test_pad_charge_pump.py` | 2026-12-30 从内存启动过（镜像 `20261229-rotate`）：两颗都是 `id=0x67`，`r07` 主 0x00、从 0x01，`fail=0`；充电 8.73 V、1.87 A，和以前一样。 原来读错了型号寄存器（0x31），两颗都按老款 SC8547 写 0x07（04、05）。原厂读 0x36，等于 0x67 就是 SC8547A，写 00、01（`oplus_chg_v2.ko` 的 `sc8547a_driver_probe`、`sc8547_slave_charger_probe`、`sc8547_voocphy_hw_setting`、`sc8547_slave_hw_setting`）。主片 0x02 和 0x04 的先后也改成和原厂一样，其余的值和顺序本来就相同。充电开关位（0x07 的第 7 位）一直是关，充电功率不变。上机后看 `hw.opd2404_charger_status` 的 `sc8547:`，`id=` 应为 `0x67` |
| 供电请求用完就释放 | `PadUsbDwc3.cpp`、`PadAudio.cpp` | 否则视频驱动偶尔拿不到供电 |
| 电池循环次数 | `PadBattery.h`、`PadBattery.cpp`、`PadPmicGlink.cpp` | 本机读数是 0，2026-12-26 用同一条回复里的剩余容量、满充容量、健康度核对过位置（见 `HANDOFF.md`），原厂界面用的也是这个计数。另报 `gauge_left`、`gauge_full`、`gauge_health`、`charger_cycle`。按 `oplus_chg_v2.ko` 的 `oem_read_buffer` 和 `oplus_sm8350_get_batt_cc` 替换最后一次只读查询。无效回复或超时后，下轮起退回属性 15，通道重连前不重试。设 `useLegacyCycles` 初值为 true 可关闭。充电控制不变 |
| 电池剩余时间 | `PadBattery.h`（`PadBatteryTimes`）、`PadBattery.cpp` | 本机实测：拔电约 70 秒后 `pmset -g batt` 显示 4:20，随电流变化到 3:50，和电量除以电流相符；接电脑 USB 时没有估计。**充满时间和低电量标志还没看过**。按电量计的电量和平均电流估算，报 `TimeRemaining`、`AvgTimeToEmpty`、`AvgTimeToFull`；用电池且不高于 10% 时报 `AtWarnLevel`。原厂没有可用的值：`oplus_chg_v2.ko` 的 `battery_psy_get_prop`（0x3434）把“耗尽时间”写死为 3600，“充满时间”是上层写进去的。充电控制不变。测试 `tests/pad_battery_times.cpp`。关：去掉 `refresh` 里 `times.update` 起的 5 行 |
| 没有电池读数时不编数字 | `PadSensorHid.inc` | **没有上机验证。** 电压、电流两个传感器原来在没有读数时报 3850 mV、500 mA，电流为 0 也报 500 mA。现在没有读数就不报，0 就报 0。没有开关 |
| 开机时间不靠联网也准 | `package/PadClockOffset.h`、`KernelSupport.c` 的 `kern.monotoniclock_offset_usecs` | 12-27 已刷入，两次启动在联网前只差 0.19 和 0.24 秒，之前是 2166 秒。关机很久再开还没试过。系统的 `timed` 每次开机都丢掉自己的缓存，因为内核没有这个值；现在有了，它就用缓存加上电源芯片计数器走过的秒数算出时间。能写的人和 `settimeofday` 相同（`com.apple.private.settime` 或 root），只存在内存里。原厂把差值存在 `/mnt/vendor/persist/time`（`time_daemon`），电源芯片里没有这一格（`live.dts` 的 `sdam@7000`、`sdam@7100`），所以不往芯片里写。计数器归零后，如果关机时间比归零前走过的还长，`timed` 发现不了，会慢到联网为止。关：去掉 `sysctl_register_oid` 那一行 |
| 计数器的校准值 | `evidence/opd2404-clock-calibration.json`（不提交） | 旧值在 12-25 计数器归零后失效。2026-12-26 重新测：时间减计数器 = 1798124310 秒，五次相差不到 0.02 秒。只管 `timed` 启动前的几秒；计数器再归零后又会失效，不影响上一条 |

## 网络（`patches/wifi/module/`，由 `pad_wifi_module.py` 打在副本上，不要改检出的源码）

| 改动 | 文件 | 说明 |
| --- | --- | --- |
| 连过加密网络后能连开放网络 | `10-open-after-wpa.patch` | |
| 企业网络登录 | `20-login.patch`、`PadWifiLogin.h` | WPA/WPA2 的 802.1X，由系统的 `eapolclient` 登录 |
| 省电 | `30-power-save.patch` | `log-steps` 三轮全量采样均开启，断线计数 0。十分钟内断线三次就自己关掉。关：`opd2404-wifi-ps=0` 或 `hw.opd2404_wifi_ps=0` |
| 固件重启时不再 panic | `40-restart.patch`、`build_pad_ath12k.py`（`without_table`） | 等固件期间不处理请求和发送；设备表为空时按“没有”回答。从内存启动试过一次：睡 36 分钟，固件丢了，恢复，没有重启 |
| 自动连接 | `patches/wifi/WifiNet.patch`（事件 55）、`PadWifiRuntime.cpp` | 告诉 `airportd` 驱动可用，固件恢复后再告诉一次。从内存启动试过：开机和唤醒后都自动连上 |
| 链路信息 | `PadWifiOffer.h` | `log-steps` 的 `hw.opd2404_wifi_status` 显示接入点提供 Wi-Fi 5、40 MHz，实用 40 MHz |
| 驱动消息 | `hw.opd2404_wifi_log`、`wifi_record.sh` | 最近 512 条，换网络时也不丢 |
| 隔空投送（软件 AWDL） | `patches/wifi/module-awdl/`、`ShengEthernet-awdl.patch`、`WifiNet-awdl.patch`、`compose_pad_wifi.py`、`pad_wifi_module.py`、`build_pad_ath12k.py`、`PadWifiRuntime.cpp`、`companion-pins.toml` | **未上机，默认镜像里没有。** 用 `UNIXNU_PAD_AWDL=1` 另编一个镜像（启动参数 `awdl=1`），多一个网络接口 `awdl0`。代码是 UniXNU-sheng `358df51` 和它的 Wi-Fi 模块 `aa9a1b0`，我们原有的修复（企业登录、省电、固件重启、接收环大小）都移植了过去。`en0` 的收发路径不变。没有的：和蓝牙错开频道（我们的蓝牙驱动没有这个接口），所以传文件时蓝牙可能变差。关：不用这个镜像，或去掉 `awdl=1` |
