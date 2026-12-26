# 现状、问题和结论

按主题写，情况变了就直接改对应的条目，不写流水账。规则在 [CLAUDE.md](CLAUDE.md)，改动清单在 [CHANGES.md](CHANGES.md)。
除非写明“推断”，都是在这台平板上看到、测到，或从代码里读到的。2026-12-26 以前的逐日记录见 `git show db84c0e:HANDOFF.md`。

## 现在装的

`out/known-good/20261226-2324-watchdog-fix/`，macOS 27.3.1（26C91），2026-12-26 23:24 刷入启动区（`0001f50a…`），系统和数据没动。内容是上一版加电源芯片看门狗的修复（见“平板突然重启”）。刷写后从内部存储启动一次：`pmic_wdt=1 err=0 late=0 tries=1`，过了第 41 秒，九段解码全对，视频和存储错误都是 0（`out/logs/20261226-watchdog-fix/flashed-state.txt`、`flashed-video.txt`）。

**每次开机要用电脑 `fastboot boot` 它的 `boot.img`（`6c4b773a…`，只有固件，和上一版相同），不能用 `fastboot reboot`。** 更早目录里的 `boot.img` 都没有“没人处理的中断先关掉”的修复。2244 那一版和更早的都可能在约第 41 秒突然重启。

要退回时，下面这些可以直接刷启动区（`userdata-boot.img`），系统和数据不动：

| 镜像（`out/known-good/`） | 和后一个相比缺什么 |
| --- | --- |
| `20261226-2244-size-change` | 看门狗的修复 |
| `20261226-2143-three-fixes-wuming` | 视频修复：隔行 H.264 交给软件解码，视频中途换分辨率 |
| `20261226-1616-gauge-check` | 三处小修；SSH 只放行旧账户名 `unixnu` |
| `20261225-2356-icloud-osname2` | 触摸走 DMA、Wi-Fi 省电、真随机数、硬件日志、开机固件的卡住修复 |
| `20261225-2236-movie-jump` | Apple 账号、iCloud |
| `20261225-2214-hdr-fastboot3` | 跳转后更快放掉内存、AV1 不丢帧 |
| `20261225-2039-sandbox-video` | HDR 视频、重播内存、Fastboot 应用 |
| `20261225-2011-startup4` | 沙盒程序的硬件解码。平板自己重启时退到这个 |

更早的 `20261225-0010-keep-picture` 等属于 26C62，要连系统一起换回：用 `out/ufs-100g/unixnu-root-26C62.img` 和它的启动区，由 `build_userdata_image.py --keep-data` 拼成一个镜像。数据不会回到升级前。

## 没解决的问题

### 1. 从内存启动偶尔卡在固件里（正在查）

- 现象：屏幕停在固件文字，最后一行是 `IsArmV8Smc() … TRUE`，不进内核。
- 2026-12-26 11:25，新镜像 `stock-hardware3` 第一次启动时停住。之后做连续启动测试：`loop-hardware3` 20 次没停；`loop-known-good` 第 16 次停住。
  **所以不是新镜像带来的，旧镜像从内存启动也会停。** 从内部存储启动用的是另一份固件（`boot.img`），没有做过连续启动测试。
- 位置（屏幕报告，30、45、60、75 秒四次相同）：`ScmDxeCompat+6FD0`，正在初始化 smcinvoke，第一次调用安全区。这里只要返回值大于 0 就原样重发，没有上限。
- 读代码得到的原因（对照测试和屏幕照片都支持）：核间通信中断 261（`ipcc@406000`，电平触发）没人处理。
  - `Smp2pDxe` 在 `ScmDxeCompat` 之前启动，经 `IPCCDxe`（`+0x26dc`）打开这个中断。处理函数只登记在 XBL 的表里（`uefi_b` `0xa7006148`），中断却直接在 GIC 里打开（`0xa7005fc8`）。
  - 我们的 `ArmGicV3Dxe.c` 查不到处理函数，原来只回“处理完了”，信号没清就马上再来。有中断在等，虚拟机管理程序就每次都打断安全调用并返回 1，驱动不停重发。
  - 只有别的处理器正好在这段时间发信号才会触发，所以是偶发。是哪个处理器还不知道。
- 已排除（读 `tz_b`、`hyp_b`）：注册请求在安全区里没有会卡住的等待；管理程序里没有会一直留着的“待处理”标记。时钟中断调快到 0.1 毫秒，3 次都没停。
- 修复：没人处理的中断先关掉（`opd2404-gic-unhandled-interrupt.patch`）。这句 `Spurious GIC interrupt` 只进内存日志，屏幕上看不到。
- 对照测试（2026-12-26，`out/candidates/20261226-gic-fix/`，两个镜像都主动触发中断 261，各启动一次，记录在 `out/logs/20261226-gic-fix/`）：
  - `ping-unfixed.img`（不带修复）：卡住，约 200 秒后回到 fastboot。
  - `ping-fixed.img`（带修复）：走完固件，29.9 秒回到 fastboot，其中 15 秒是停着显示结果。
  - 照片（同一目录）：触发前 `enabled=1`，即原厂驱动确实打开了 261。不带修复的停在 `ScmDxeCompat+6FD0`，调用链和偶发那次完全相同，`x0=1`（被中断，重发）。
  - 带修复的结束时 `enabled=0`。`IPCCDxe` 里关中断的函数（`+0x31c4`）只由它自己的中断入口调用，而那段在这里不运行，所以只能是修复关掉的：中断确实来过。
  - `waiting=`、`pending=` 在这里没有用。报告运行时中断是打开的，在等的会先被取走；`pending` 由管理程序按自己的软件记录回答（`hyp_b` `0x6ab40`），不是硬件的信号线，中断关掉后它不再更新。
- 还没证明：自然出现的偶发卡住就是这个中断造成的。要用带修复的镜像（不主动触发）连续启动。`hardware3-gic-fix.img`（带修复、能进 macOS）12-26 14:11 启动一次，过了固件，停在后面的内核里，见第 2 个问题。
- 卡住后平板能自己重启回 fastboot，已多次看到。
- 之前的测试镜像在 `out/candidates/20261226-boot-loop/`，记录在 `out/logs/20261226-boot-loop/`。工具：`python3 scripts/tablet_boot_loop.py 镜像 --rounds 次数 --linux-between --log 文件`。
- 标准：偶尔停一次也算失败。修好后要在相同条件下连续启动，次数远多于出现过的频率（约 36 次一次）。

### 2. 平板突然重启（约第 41 秒那种：原因已用对照证实，修复已刷入）

- 12-24 07:53（平板时间）：日志突然中断，约 13 秒后新内核启动，没有崩溃文本。当时正在经 SSH 执行 `ioreg -l -w0`；这条命令之前跑过十几次都没事。
- 12-25 20:43：`sandbox-video` 镜像第一次启动约 40 秒后停住并重启。没有崩溃文本，电源芯片只记了 `off=processor`。同一镜像之后没有再出现；192 个解码会话、中途结束程序、多路同时解码都没能重现。
- 12-26 14:11：`hardware3-gic-fix.img` 从内存启动，内核跑了约 6 秒后停住，之后重启。这是新内核第一次真正运行，所以它的新功能都可能是原因。记录在 `out/logs/20261226-gic-fix/restart-1411/`。
  - 最后一条记录在第 5837 毫秒（第 24 扇区），下一条本该在 6.09 秒。之后的记录是更早一次启动留下的。没有崩溃文本。
  - 停之前都正常：8 个核、显卡（ZAP 验证成功）、Wi-Fi 固件、蓝牙、音频、开屏（`step=61` 是已完成，正常启动也停在这里）。
  - 已排除：通道归属（`devcfg.img` 的 `gpii_perms`：通道 0 即 `0x40` 归主系统；`qupv3_perms`：SE4 即 `0x0d` 是 SPI、仅 DMA、归主系统）；中断风暴（内核会关掉没人处理的中断）；DMA 通道的设置（与 `msm_gpi.ko` 的 `gpi_config_interrupts`、`gpi_alloc_chan`、`gpi_alloc_ev_chan` 一致）。
  - 对照原厂发现两处不对，已改：引擎没有 FIFO 时原厂 `spi_geni_mas_setup` 跳过 `geni_se_init`，我们却写了 `0x20`、`0x24`、`0x28`、`0xe30`；背光驱动改共用时钟时没有拿锁，可能抹掉触摸刚打开的时钟。
  - 14:27 用 `touch-steps.img`（`12cb0eca…`）再启动一次，也停住了。它每一步之前先写盘，最后一条是 `touch-step=31`，内核启动后 6070 毫秒：**停在触摸芯片的第一次 DMA 传输**，硬件日志程序这时还没开始。记录在 `out/logs/20261226-touch-steps/run1/`。
  - **找到的错误：漏接了一条 SMMU 流。** 一次传输用两条流：描述环走 `0xb6`（`gpi-dma@a00000`；`msm_gpi.ko` `gpi_alloc_ring`），收发的数据走 `0xa3`（上一级的 `qupv3_1_geni_se@ac0000`；`spi-msm-geni.ko` `spi_geni_probe` `0xdbc` 取上一级设备，`spi_geni_prepare_message` `0x21cc`、`0x2234` 用它映射）。我们只接了 `0xb6`，而本机 SMMU 拒绝没有接入的流（`scr0=00260406`，第 10 位）。
  - 推断，没证明：触摸的内存通路和存储在同一条总线（`aggre1_noc`）上，被拒绝的访问卡住了它，所以记录也同时中断。被拒绝为什么会让整机停住，没有在固件里查到。
  - 描述符格式、门铃顺序（先发后收）已和 `spi_geni_transfer_one` 对过，一致。
  - 15:09:41 从内存启动 `touch-streams.img`（`2c1825d3…`，带固件修复）。补齐两条流后首次读芯片标识返回（`touch-step=40 value=0`）。进了桌面，随后又重启。记录在 `out/logs/20261226-touch-streams/run1/`。
  - 本次有效扇区是 1–112，最后一条 40367 ms，后面 93 条属于旧启动。触摸 `gpi=1`，12 MHz，425 次传输，0 次失败，293 包、290 次有接触、坏包 0。第 26 扇区记录探测固件加载 187 ms，第 27 扇区主固件加载 172 ms。第 28 扇区已可收触摸包。第 2 扇区随机数状态 `fed=256 bytes result=good`。屏幕提交和显示都是 1249 帧。没有 panic 或 GPU 挂死记录。电脑 15:12:07 看到 USB 9008，15:12:41 回 fastboot。只读 Linux 的原厂 `pmic-pon-log.ko` 最后一组为 `PS_HOLD / HARD_RESET`，不能据此定位驱动。
  - 只读查询 Data，`unixnu-hardware-log.log` 空，没有 `unixnu-hardware/`。可能还没采样，也可能没来得及落盘。原脚本等 30 秒，读完一整轮才同步。此前 12-25 的镜像没有这项服务，也曾在约 40 秒重启，两次是否同因未知。
  - 对照镜像 `20261226-log-steps/ram-boot.img`（`25259cd1…`），沿用 `touch-streams` 的固件、内核、设备树、参数，只改附加包里的 `hardware-log.sh`。服务先写等待标记，等 75 秒才读驱动。首轮每次读取前写标记并请求同步。若在采样开始前停住，可排除这一轮查询。最后一条标记仅说明准备读哪一项，不能单凭它认定原因。
  - 15:23:37 内存启动 `log-steps` 一次，机主确认进桌面、触摸正常，两次锁屏再亮屏都很快能滑动。电脑 15:35:00 看到 fastboot。未用 SSH。只读 USB 取到内核记录和硬件日志，保存在 `out/logs/20261226-log-steps/run1/`。
  - 本次第 1–205 扇区记录到 160004 ms，已到预定终点。没有 panic 或 GPU 挂死记录。硬件日志文件名用的是校时前的时间，按文件内容核对。15:25:50 开始采样，15:25:55 完成首轮。第 1、3 分钟的全量采样和 15:30:57 第 5 分钟的变化采样都已保存。第 10 分钟采样预计在 15:35:57 左右，回到 fastboot 时还没到。
  - Data 的 `/Library/Logs/DiagnosticReports/` 有本次关机延迟报告，15:34:55 写入，解压后有 `com.apple.xpc.launchd.shutdownstall` 和 `system shutdown has begun`。原厂电源日志最后一组为 `PS_HOLD / HARD_RESET`。机主确认当时没卡，主动进了 fastboot。本次没有意外重启，不能据单次启动判定早先的重启已解决。
  - 步骤编号：10 开时钟，11 读时钟表，12 分配内存，13 查 SMMU，14 写 SMMU 上下文，15 接入两条流，16 已接入（值为 SMMU 错误状态，应为 0），20 写串口引擎，21 设通道中断，22 建事件环，23 建收发通道，24 启动通道，25 通道已启动，30 切引脚，31 第一次传输，40 已完成（值为错误码）。
- **约第 41 秒的重启，四次同一时刻**（记录开始后）：12-25 20:43 停在 40335 ms 之后，12-26 15:09 是 40367 ms，22:34 是 40375 ms，23:06 是 40743 ms（诊断镜像每 0.2 秒一条，下一条本该在 40.95 秒）。四个镜像不同。前三次的记录在 `out/logs/crash-20261225-sandbox-video/`、`20261226-touch-streams/run1/`、`20261226-size-change-2/restart1/`，第四次在 `20261226-hang-watch/recovery-1/`。
  - **原因：电源芯片的看门狗开着，却没人喂。** 它在记录开始后 0.25 秒内打开，时限 20 + 20 秒。
    - `padPmicWdtInit` 设置后要回读核对，有一次读写失败就记 `-9` 并返回，但狗已经开了。`padPmicWdtPet` 只在状态为 1 时才喂，于是 40 秒后硬件直接复位。
    - 读写会偶然失败：`padPmicSpmiWait` 等 5 毫秒，线程正好被切走时，回来先看到超时，没再看一眼应答。正常启动的 `hw.opd2404_watchdog_status` 里也常见 `err=1`。
    - 停之前系统是好的：喂狗循环第 11 次刚在 40139 ms 跑完，8 个核几十毫秒内都活动过。所以没有崩溃文本，虚拟机管理程序的看门狗（28/32 秒）也没有动作。
  - **修复**：等待超时后再看一次应答；设置最多写三次；核对不过也照样喂（原厂 `oplus_bsp_dfr_pmic_watchdog.ko` 的 `pmicwd_kthread` 就是不管成败一直喂）。内核日志有一行 `OPD2404 power chip watchdog: ready, tries N, late answers N`，`tries` 大于 1 就是碰上了。
  - **对照（2026-12-26，`out/candidates/20261226-watchdog-fix/`，都从内存启动，人为造成核对失败；记录在 `out/logs/20261226-watchdog-fix/`）：**
    - 旧做法（`test-old-fault.img`，`opd2404-wdt-fault=2`）：`pmic_wdt=-9 pets=0`，最后一条记录 40755 ms，第 131 扇区，进 recovery。真实故障那次是 40743 ms，也是第 131 扇区。电源芯片写明 `Reset Trigger: PMIC_WATCHDOG_S2`。
    - 带修复（`test-fixed-fault.img`，`opd2404-wdt-fault=1`）：同样 `-9`，照样喂了 29 次，第 41 秒没有重启，136 秒后自己回到 fastboot。
    - 还没直接看到的：自然发生的那几次里，状态就是 `-9`（当时的镜像不记录它）。以后看 `tries` 是否会大于 1。
  - 修复 23:24 刷入。机主选择跳过连续启动测试，所以带修复的版本到现在只启动过 2 次（测试 1 次、已装 1 次），还不能说偶发问题都没了。要测就用 `test-loop.img` 和 `scripts/pad_start_loop.sh`，先问机主。测试镜像绝不能刷写。
  - 已排除：8 个核同时深睡（23:06 那次一次都没有）；Wi-Fi 关联（12-25 那次早已连上，另外几次没在连）；录制程序写第 113 条（诊断镜像在 37.2 秒就写过了）；硬件日志（等 75 秒才读）；`PadSleep.cpp`、`PadSystemProfile.sh`；视频单元（到 39 秒没有新请求）。
  - **更正以前的判断：** 之前说“8 个核都没有响应，32 秒后由虚拟机管理程序复位，再进 9008”，不对。平板是直接复位，进 recovery（23:06 那次没人按键，看到的就是这样）。9008 出现在停住后约 50 到 90 秒，应是按键进 fastboot 时经过的。按键强制重启会清掉电源芯片的记录，所以前几次读到的 `PS_HOLD / HARD_RESET` 不能当证据。要保住记录，在 recovery 菜单里选重启，再只按住音量减进 fastboot。
  - 工具：`opd2404-hang-watch=1` 的镜像在第 37–47 秒每 0.2 秒写一条，第 75 秒自己回 fastboot（正常约 139 秒回来）。`build_ram_boot.py --add-arg` 加测试参数，不用重编。`scripts/pad_start_loop.sh` 连续启动，每次都读记录，按记录是否超过 90 秒来判断（按键很快时，回来的时间和正常启动一样，不能用来判断）。**会让平板连续重启，运行前先问机主。**
  - 系统日志换算：`log show` 的 `machTimestamp` 除以 24000000，减去内核那句 `OPD2404 fastboot: ready` 的值，就是记录里的 `elapsed`。
- 再出现时：先进 fastboot 读记录，不要先正常开机，也不要先刷镜像。看记录时用 `uptime_ms - elapsed_ms` 是否相同来分辨哪些属于同一次启动。

### 3. 小问题

- 12-26 22:45 从内部存储启动后，Wi-Fi 约 4 分钟才连上（SSH 22:49 才通）。登录时第一次自动加入报 `driver not available`；之后为什么没有马上重试，没有查。只见过一次，日志在 `out/logs/20261226-size-change-2/flashed-wifi.txt`。
- 已安装版亮屏后触摸约 4 秒才有反应，重装固件占 3.1 秒。DMA 版启动时主固件加载 172 ms。机主实测两次唤醒都很快能滑动。`log-steps` 第 5 分钟累计 7890 次传输，失败 0 次，`resumes=2 resume_errors=0 reloads_spared=2`。最近一次固件加载 173 ms，未测从按键到能滑动的总耗时。
- 连续快速跳转 4K 视频时，Firefox 最多占 5.9 GB，停下后会放掉。推断是它自己还拿着画面。
- 插着充电器时手动选“睡眠”是否安全没有查清：充电驱动在睡眠时不运行。
- 在苹果菜单里选重启、或在 fastboot 里执行 `fastboot reboot`，都会进 recovery：启动分区里是原厂的，macOS 每次都要 `fastboot boot` `boot.img`。要进 fastboot 用 Fastboot 应用；不要在 recovery 里清除数据。
- 开机按键（读 `uefi.img` 的 `ButtonsDxe`、`OplusProject` 得到；2026-12-26 机主按这个办法进了 fastboot）：音量减在已解锁的机器上进 fastboot，没解锁才进 recovery，所以这台没有进 recovery 的按键。两个音量键一起按、又连着电脑，进 9008 下载模式，约 30 秒后自己退出。音量加 + 电源是强制重启（原厂 recovery 的文字说明）。顺序：先音量加 + 电源重启，松开，再只按住音量减。

## 等着上机试的

排查重启继续用 `out/candidates/20261226-log-steps/ram-boot.img`，与电池读数改动分开。

步骤：内存启动 → 摸屏幕、锁屏再亮屏两次、前后各拍一张、放一段视频、合套几分钟再打开 → 从首轮采样起至少再等 10 分钟（从内存启动算，预留 13 分钟） → 同意用 SSH 后运行 `scripts/tablet_logs.sh`，它会指出哪项没有生效。

| 新功能 | 看哪里 | 正常应为 |
| --- | --- | --- |
| 触摸走 SPI + DMA | `hw.opd2404_input_status` 的 `gpi=`、`fw_load_ms=`、`reloads_spared=` | `gpi=1`（2 开机时拒绝，3 后来失败） |
| 摄像头 1080p | `hw.opd2404_camera_status` 的 `convert:` | 低于 33000 us |
| Wi-Fi 省电 | `hw.opd2404_wifi_status` 的 `power_save=`、`lost=` | `1`（2 是已自动关掉） |
| 5 GHz 链路 | `hw.opd2404_wifi_status` 的 `link:` | `log-steps` 三轮全量采样均为接入点提供 Wi-Fi 5、40 MHz，使用 40 MHz，省电开、断线计数 0。更宽的链路待测 |
| 芯片随机数 | `hw.opd2404_random` | `fed=256 bytes result=good` |
| 电池循环次数 | `hw.opd2404_charger_status` 的 `batt_cycles=`、`gauge_left=`、`gauge_full=`、`gauge_health=` | `cc_source=oem`，`gauge_left` 除以 100 与 `uah` 除以 1000 相同，`gauge_full` 约 9492。本机现在是 0。-1 表示没有有效值，`fallback` 表示退回属性 15 |

错误码：
- `gpi_error`：1 参数，2 引擎不空闲，3 命令超时，4 状态不对，5 回读不符，6 传输超时，7 引擎报错，8 事件不对，9 长度不够，10 串口引擎忙，11 已停止；100 时钟，101 芯片标识不认识，102 准备失败，103 两种方式读到的标识不同。
- `storage_link` 的 `enter_error`、`exit_error`：1 有命令没完成，2 控制器没准备好，3 命令被拒绝，4 没有回答，5 电源状态不对，6 链路丢失，7 控制器忘了设置。

其他还没试过的：
- 隔行 H.264 改走软件解码：从内存启动试过，有效，还没刷写。镜像 `out/candidates/20261226-interlaced/`（`ram-boot.img` `bda78e95…`，`userdata-boot.img` `ee646fbd…`），内容是现在装的加这一处。
- 视频中途换分辨率：修正版从内存启动过两次。22:34 那次进桌面后自己重启（见“平板突然重启”），22:38 那次九段解码全对，`iris33-vtpv` 的 `err=0`。22:44 机主同意后刷入。镜像 `out/candidates/20261226-size-change-2/`（`ram-boot.img` `5667eb1d…`，`userdata-boot.img` `b1536111…`），内容是上一条加这一处。核对用 `sandbox_decode_check` 解 `out/test-media/` 里的片段：`vp9-switch.mp4` `8c6fbfe2b0ad4fb7`，`av1-switch.mp4` `833a212454cfe939`，和 FFmpeg 相同。
- 三处小修（已装）还剩下没看过的。和突然重启的调查分开看，不要混在一次启动里下结论。
  - 登录：平板账户已从 `unixnu` 改名为 `wuming`，已能登录。账户再改名时要同时改 `CHANGES.md` 里列的三个文件。
  - 视频：通过。`scripts/tablet_movie_jump.sh` 放 1 秒 4K HEVC（30 帧全部超过 2 MiB），`bad 0`，`err=0`、`large=0`。没有逐像素比对，也没有用旧镜像放同一段来对照。
  - 电池：用电池时通过。拔电后驱动马上有估计，`pmset -g batt` 约 70 秒后才显示（之前是 `(no estimate)`），92% 时 4:20，约 2.1 A。接电脑 USB 时仍在放电，不给估计。还要看：接充电器真正充电时的充满时间，电量不高于 10% 时的 `AtWarnLevel`。
  - 存储：读写正常，两次启动的 `attn`、`errs` 都是 0。这种提示不能主动造出来，重发本身没有触发过。
- 电影的颜色和全屏、本地 4K 文件、明亮处拍照、录像。
- 蓝牙耳机、USB 声音、手写笔书写、扩展坞和外接显示器。
- 合着套子时不误醒、按电源键马上亮屏（已装，没有验证）。
- 长时间待机、低电量关机、长时间使用。
- 自动旋转：`scripts/tablet_rotate_check.sh` 只编译过。运行时人要在旁边，按提示点红色方块。

**要用户同意才能打开的：** 最深待机（`deep-sleep=1`）、手写笔充电（`opd2404-pencil`）、电荷泵快充、把启动镜像写进启动分区。

## 决定不做的

- **电荷泵快充**：直接给电池送大电流，协议靠微秒级时序，看不到实机就写不安全。没有写控制代码。
- **显卡 1 GHz**：原厂有三张频率表。按大核最高 3302 MHz 推断，这台属于上限 903 MHz 的那张，已经在用。
- **电池大电流保护（BCL）**：配不全会把显卡压到 209/288 MHz。
- **Music 组件**：要用安卓版 Apple Music 里的库解密受保护的歌曲。
- **CPU 限频、关内存投票**：很可能就是旧移植卡的原因（推断）。
- **隔空投送（AWDL）**：会动 Wi-Fi，用户说过别动。
- 平板上没有或 macOS 用不上的硬件：NPU、CVP、加密引擎、NFC、红外、指纹、基带、卫星定位。相机的硬件 ISP 由软件换算代替。

原厂设备树里启用的 389 种节点和全部原厂模块都对照过，没有再找到能离线做又有用的。

## 各主题的结论

### 显示和显卡

- **WindowServer 会一直重发被拒的帧**，所以一个视频层被拒就会卡死整个屏幕。不能显示的层必须略过，不能拒绝整帧。
- **窗口按钮花屏**：计算着色器写的数据留在显卡缓存里，内存回收后才落下来，盖住新画面。`tablet_heap_check.sh`：修正前 150 次提交错 39 到 40 处，修正后 0。只有用手指才会出现，因为触摸时 macOS 会放大控件。
- **照片黑块**：程序只等 `waitUntilScheduled` 就读画面，而 `IOSurfaceLock` 不等显卡。`tablet_surface_check.sh`：修正前 2016 张全部不完整，修正后 1382 张 0 张。只 `commit` 不等的程序仍可能读不全。
- **Safari 缺图标**：它的绘图进程不许加载显卡驱动，一直没用上显卡。加入官方补丁后好了。
- **Firefox 闪烁**有两个原因：OpenGL 深度被换算两遍（60 项错 57，修正后 0）；网页进程因为启动路径不同读不了自己的文件，约 1 秒就退出。
- **HDR 黑屏**：系统用私有像素格式 540、543 读画面，驱动不认识。黑的是 HDR，不是 4K。
- **亮屏黑一秒**：macOS 不知道电源键关过屏，8 秒里只送来 2 帧。现在留住熄屏前的画面。
- 屏幕原色是 Display P3，系统按 sRGB 处理，所以普通内容偏艳。可以在“系统设置 > 显示器 > 颜色描述文件”里选 Display P3。
- 显示停住 24 秒会重启平板（他的保护），静止画面和熄屏不触发。

### 视频

- 沙盒里的程序不能直接打开内核的解码器，要由系统服务代办，而且要点名才会用。`drivers/PadVideoService` 做的就是点名。四种编码各 120 帧都走硬件，校验和与普通程序相同。
- 系统只收 `/Library/Video/Plug-Ins` 里苹果签名的插件，而且不报错，所以插件要出现在 `/System/Library/Video/Plug-Ins`。
- 重播时内存一直涨：归还画面的消息里键名写错（`,uu+`，应为 `,ui+`），系统忽略了它。4K 循环播放从 3 GB 以上降到 299 MB。breezeczz 和 sheng 的代码里也有这个错。
- AV1 停顿后不能让解码器排空，否则会丢 50 帧。现在 400 帧丢 0。
- VideoToolbox 一条消息最多 2 MiB，更大的帧拆开发，除最后一条外标志为 `0x10`，不等回答。我们原来不认识（读代码得到，没有用旧镜像重现；改后大帧能解码）。
- 测内存只用 `footprint`：`heap` 会暂停解码进程，带来假的超时。
- 电脑上一次只编一段 4K 测试片，同时编三段会占满内存。

### Apple 账号和 iCloud

2026-12-26 登录成功。要同时满足：
1. 机型报 Mac17,11，序列号和 MLB 是苹果格式，并写进 V3 格式的 NVRAM。
2. 系统名报 `Mac OS X`。服务器对 `<macOS;…>` 返回 503。只改 `/System/Library/CoreServices` 不够，CoreFoundation 读的是 Cryptexes 下的那一份，两处都要盖住。
3. 换机型后旧的 Anisette 状态（`/private/var/db/fpsd/adi/adi.pb`）对不上，要改名让系统重建。旧文件留作 `adi.pb.old`。

设备证明（BAA）因为没有安全隔区一直失败，不影响登录。退出登录和全部 iCloud 服务没有逐项试过。

### 网络

- 连过加密网络后连不上开放网络：`wpa_supplicant` 留着上一个网络的协议，内核拒绝。已修正。
- 企业网络：系统的 `eapolclient` 登录，`wpa_supplicant` 只做密钥握手。WPA2 企业网络（PEAP）在平板上能用；WPA（1）企业只有离线测试；不支持 WPA3 企业 192 位。
- 部分网页元素不加载是网络拦截，同一网络下的电脑也一样（`hm.baidu.com`、`www.google-analytics.com` 等）。

### 待机和功耗

- 合套后约 2 分 15 秒入睡，开套同一秒亮屏，Wi-Fi 自动连回。睡 415 秒约 0.6 W，只测过一次。
- 亮屏闲置中位 2.17 W，用 Safari 中位 6.52 W。黑屏闲置约 1.6 W，单核断电开或关没有差别。
- **电池循环次数是 0，这是电量计的真实读数，不是读错**（`out/candidates/20261226-gauge-check/ram-boot.img`，`ddf232b4…`，从内存启动一次，19–179 s 的记录里 50 次读数全部相同）。
  - 位置核对：同一条回复（操作码 0x10000）里剩余容量 492530（单位 0.01 mAh，即 4925.3 mAh），与 `uah=4925398` 一致；满充 9492 mAh，乘以 `soc` 51.89% 也得 4925 mAh；健康度 100。循环次数夹在这几项之间，在数据偏移 28。
  - 同一次启动的硬件日志（`out/logs/20261226-gauge-check/run1/`）：触摸传输 9076 次，失败 0 次；Wi-Fi 省电开，断线 0；随机数正常。摄像头和存储深度待机没有测到。机主确认进了桌面、没有自己重启。
  - 原厂界面显示的就是它：`BatteryService` ← `/sys/class/power_supply/battery/cycle_count` ← `oplus_chg_v2.ko` `battery_psy_get_prop`（0x3578）← 功能 0x198 ← `oplus_sm8350_get_batt_cc`（+0x1d70，不分支）。界面计数（0x1dc）不在本机 `live.dts` 的功能组里，原厂读它得 0。
  - 旁证：属性 15 也是 0（原厂 `/proc/charger_cycle` 在本机读的就是它，因为 `oplus,voocphy_support` 是 3）。`oplusreserve1` 里原厂充电服务自己存的 `b_cyclecount` 也是 0，但那条记录可能还是初始值。
  - 没查清：回复里 `charger_cycle` 是 5。原厂只在 `voocphy_support` 为 1 的机型上读它，本机不读，所以不拿它当循环次数。电量计为什么是 0（换过电池、计数被清过，或本来就没走满一次）从固件里看不出来。
- 处理器整簇从来没有断过电：cpu7 每秒被叫醒约 950 次，最可疑的是虚拟摄像头线程（推断）。`stock-hardware3` 里改了，装上后再测。
- 电池剩余时间：26C91 的 `powerd` 只读 `TimeRemaining`（代码 `0x100013cec`），65535 表示没有估计，超过 1200 分钟按 1200 显示。`AvgTimeTo…` 和 `AtWarnLevel` 它不读，只给别的程序看。
- 9 V 快充约 3 分钟稳定在 8.73 V / 1.87 A，电池充入约 10 W。低电量充起和充满后停充没有测过。
- 最深待机会在存储链路还在工作时断掉主供电，他的代码里没有找到先停链路的步骤，所以关着。
- 用 Firefox 时处理器瞬时 67 到 95 °C，装软件时到过 97 °C，电池 39 到 41 °C。降频曲线是他的原样。
- 平板时间可能和电脑不同，刚开机时时钟是旧的。查日志按 `bootUUID` 分开。

### 声音和摄像头

- 麦克风 8 秒断音 326 次：内核每 480 帧交一次，系统却只等 192 帧。改为等 1440 帧后剩 1 次。
- 扬声器多加的 6 dB 是估计值，原厂杜比的增益在二进制里，没有读到。用户认可现在的音量。
- 暗处照片偏绿：自动白平衡只看 8 位平均值，暗处只有 1 到 4。改用 10 位测光，暗光时降到约 16 帧/秒。
- `tablet_camera_mic.sh` 重新编译后，macOS 可能会再问一次权限。

### 系统服务和重启记录

- `seputil` 不能拦：launchd 开机要用它做“数据保护”，拦了直接崩溃。`prngseedd` 也用它，每 10 秒失败一次，保持原样。
- 拦一个程序之前，先在日志里查它全部的启动，尤其是编号很小的进程。
- `launchctl disable` 在这里不管用：定时任务照样启动它，`bootout` 被系统拒绝。
- 占位程序 `unixnu-absentd` 一启动就被系统杀掉，launchd 随后移除那两个服务，重试也就停了。
- 没有 SSH 时，经机主同意启动只读 Linux 后，先用 `pad_reader.py trace` 保存内核记录。电脑上装 `libfsapfs-python`（测过 20261030），再用 `python3 scripts/pad_hardware_log.py out/logs/本次目录` 和 `python3 scripts/read_hardware_log.py 日志文件`。只查已保存的 APFS 检查点，最近的文件可能仍属上一次启动。核对文件头，不公开原始日志。
- 电源芯片自己记录最近约 6 次开关机。`watchdog-of-the-power-chip` 是卡死，`command-to-the-power-chip` 是内核紧急重启，`fault` 是供电或过热；`off=processor` 分不清正常重启和看门狗。
- 长按电源键强制重启会清空这份记录，之后第一条是 `power-was-gone`。
- 开机头几分钟可能会卡：“软件更新”在装 Xcode 命令行工具，每次重启都打断它，让它装完就好。

### 存储

- 数据卷 2026-12-24 扩到 472 GB。扩容后写入 26 GiB，重启前写的文件重启后校验一致。
- 多队列约 24.5 万次请求，错误 0。`timeouts` 会涨，不是读写错误。
- 加密引擎自检通过，但 macOS 没有用它加密数据（`opd2404-ufs-ice-advertise` 为 0）。
- 命令报错后的重发：设备忙和 `UNIT ATTENTION` 会重发（后者在平板上还没遇到过），其他错误直接上报。控制器完全不回答时没有复位的办法。
- 26C62 和 26C91 的内核只有编号和编译路径不同，接口表可以沿用。

### 写代码时踩过的坑

- 苹果汇编器把 `;` 后面当注释，`"dsb sy; isb"` 里的 `isb` 不会执行，要分两行。
- 应用要连整个包一起签名，只签程序会被系统当成“已损坏”。
- SSH 里不能用 `lldb` 附加系统进程。看系统库的代码，要让程序自己 `dlopen` 后写出来，在电脑上反汇编。
- 测试程序如果进沙盒前已经连上解码器，结果是假的。

## 可以参考的项目

- [yzddmr6/onepluspad-2pro-macos](https://github.com/yzddmr6/onepluspad-2pro-macos)（主体 BSD-2-Clause-Patent，用前看文件头）：一加平板 2 Pro，也基于 UniXNU。Apple 账号和沙盒解码的思路来自它。它把定时查询改成中断，亮屏静置约 3.9 W。
- [tiann/iDroid](https://github.com/tiann/iDroid)（GPL-3.0，代码不要抄进来）：不直接驱动硬件。`docs/gpu/` 里有 Adreno 750 算错的例子和 Safari 图块消失的原因。
- [GuangYiDing/OPPO-Pad-Mini-macOS-Release](https://github.com/GuangYiDing/OPPO-Pad-Mini-macOS-Release)（看的是 `55fb074`，v0.5.3；大多是 BSD-2-Clause-Patent，内核补丁是 APSL，`qcom_iris/` 里有 25 个 GPL-2.0 文件，用前看文件头）：OPPO Pad Mini，SM8845 和 Adreno 829，寄存器、固件和内核地址都不能照搬。下面只是读代码对照的结果，效果是对方自己报告的。没有找到能解释本机突然重启的内容。拼接大视频帧、`UNIT ATTENTION` 重发、电池剩余时间、拒绝隔行 H.264 四处已经照它的思路做了，见 [CHANGES.md](CHANGES.md)。
  - 显卡同步：`Opd2515AgxSurface.h` 让 `IOSurfaceLock` 在内核里等显卡画完（最多 250 毫秒），能补上“只 `commit` 不等的程序仍可能读不全”。它的内核地址是 26C5035r 的，要在 26C91 里重找，显卡驱动也要配合改。
  - 最深待机：`Opd2515Sleep.cpp`、`Opd2515SleepPlan.h`、`Opd2515UfsParkProto.h` 有各部件停下和恢复的先后顺序。
  - 存储：内核补丁 `0072`、`0073` 在控制器不回答时复位它，我们没有这一步。`tests/ufs_driver_sim.c` 在电脑上模拟存储控制器。
  - 空闲唤醒：`lpm quiet` 把各驱动的轮询对齐到 16 毫秒，它的模型里 10 秒的唤醒从 4375 次降到 629 次。
  - 视频：VP9、AV1 在同一个会话里换分辨率，本机会丢掉后面所有画面（2026-12-26 用 `sandbox_decode_check` 重现：720p、1080p、540p 各 30 帧，VP9 只出来 30 帧，AV1 28 帧；`fail_err=0x5000003`，`err_stage=54`）。它等到标着“最后一帧”的旧画面出来才停输出、退掉旧缓冲区，再按新尺寸重新要画面缓冲区（`VtHost.cpp` 的 `changeCapture`、`followStream`，`IrisMedia.cpp` 的 `streamOff`）；我们以前一收到通知就拆，也不改画面尺寸。已经照它改了三层，修正版已装，见 [CHANGES.md](CHANGES.md)。容器里另有说明的切换一般会重开会话，不走这条路（推断）。
  - 用不上：签名页补丁 `0044`（我们没有启用那两种改写），静止画面降刷新（要屏幕自己存图，本机屏是视频模式）。
