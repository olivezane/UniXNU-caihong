# 排查记录

规矩、和 breezeczz 的差别、当前结论在 `CLAUDE.md`。这里只放过程：试过什么、看到什么、排除了什么。新的写在最上面。
时间是电脑时间。没写"用户看到"的，都是从日志或计数读出来的。

## 功耗控制（2026-12-24 夜，进行中）

**21:36 刷入 `20261224-2129-safari-gpu`，用户确认稳定。**

**刷入后发现的问题：** 已安装的镜像里 `power-guard` 每次开机都被 `remote-login.sh` 删掉（我们自己留下的清理代码，后来把功能加回来时没有去掉）。
所以现在这个镜像没有“快没电时正常关机”，也没有“闲置关屏”。源码已修，下一个镜像生效。
另外 v519 默认会在 macOS 自己决定睡眠时进入最深一级；这台上 `will_sleep=0`，还没有发生过。临时用 `caffeinate -i`（普通用户，重启即失效）挡住。

**测量**（`scripts/tablet_power.sh`，整机功率 = 电池 + USB×0.92）：
| 状态 | 功率 | 说明 |
|---|---|---|
| 亮屏，没人碰约 1–2 分钟，插着电脑 | 中位 2.17 W（1.98–3.73，12 次） | 30 Hz，背光 254，DDR 2–3 档，核心断电 0% |
| 用户在用 Safari | 中位 6.52 W | 不能当基准 |
| 熄屏 | 没测到 | 关屏开关要 root；请用户按电源键后再测 |

旧移植在这台上：亮屏闲置 2.7–3.0 W（60 Hz），熄屏约 1.94 W，浅待机约 1.27 W（每档只测一次）。

**这次改的：**
- 打开核心断电（去掉 `opd2404-cpu-c4=0`）。他默认开，旧移植在这台上用过同一个状态，错误 0。新开关 `hw.opd2404_cpu_idle_deep` 可以在同一次开机里对比。
- 自动待机：`power-guard` 用他的睡眠路径，条件抄旧移植（熄屏 5 分钟、没插电、没声音、没流量、没 SSH）。每半小时黑屏醒一次看电量；电量不到 5% 不待机。日志记录前后 `uah`。
- 电源键唤醒：他的 `PadSleep.cpp` 把 INTID 513 列为唤醒源，但代码里没有一处打开它，而 ArmCpu 只保留睡前已打开的中断，所以按源码看按键叫不醒。抄旧移植（这台上实测过）的打开方式，并忽略唤醒的那一下，免得又关屏。
- 保护套唤醒：中断目标字段改到第 8 位（旧移植 88→90 证实过）。
- 最深一级默认关（`deep-sleep=0`），这时也不写撤供电的投票。原因：没有找到睡前让 UFS 休眠的步骤。`hw.opd2404_sleep_deep=1` 可以打开，要用户同意。

**镜像：`out/candidates/20261224-2150-power/`**（内核 `9605d8d2148e`，参数 984 字节）。四项内容检查通过，待机规则模拟 13 项通过。**还没有上机。**

**上机顺序（从内存临时启动，不刷入）：**
1. 进桌面后看 `hw.opd2404_cpu_idle` 是否 `active_osi…`、`err=0`；`hw.opd2404_sleep_status` 是否 `stage=2 button_irq=0/… deep_on=0`；`power-guard` 进程在。
2. 没人碰时 `scripts/tablet_power.sh`，`cpu_idle_deep` 开、关、开各一次。
3. 用户按电源键熄屏，再测一次（SSH 连着就不会待机）。
4. 用户拔线、熄屏、放 6 分钟以上，按电源键唤醒；再来一次用保护套唤醒。看日志里的 `uah`、`pwr_wakes`、`hall_wakes`、Wi-Fi 是否恢复。叫不醒就长按电源键。

**没查到：** 其他移植项目没有公布待机功耗。官方仓库 12-15 以来没有新的省电提交。

## Safari 里 bilibili 控制栏缺图标：WebKit 的绘图进程一直没有显卡驱动（2026-12-24 夜）

**按钮花屏：用户确认已好**（`20261224-2108-heapfix`）。按用户要求，显卡驱动换回 breezeczz 的（`1328cea`，他的脚本不改），只加同一个修复补丁。
平板上用 `HEAP_CHECK_DRIVER` 直接加载测试：三种设置各 300 次提交、约 6000 次核对，0 错；主机 52 项和 `pm4_a740_test` 通过。编译结果 cdhash `72862706…`。

**复现**（`scripts/tablet_web_probe.sh`，自己的窗口、不带登录信息，不看用户的屏幕）：播放页的网页结构完整，没有失败的资源。
WebKit 自己的快照里图标齐全，屏幕上没有播放、音量、设置、画中画、全屏图标。图标的共同点是外层 `opacity: 0.9`。
`web_layers.html` 缩小范围：普通和裁剪的 SVG 正常；半透明组里的 SVG，同一次绘制里有多个时 15/15 丢失，一次只画一个（`late`）时正常；同样半透明的普通方块正常。

**原因：** 系统日志里每个 `com.apple.WebKit.GPU` 进程都有 `file system sandbox blocked mmap() of '/Library/GPUBundles/NativeAdrenoMetal.bundle/…'`。
苹果的 `com.apple.WebKit.GPUProcess.sb` 对这个目录只给 `file-read*`，不给 `file-map-executable`。所以 Safari 一直在没有显卡的后备路径上画。
后备路径为什么丢半透明组，没有查。官方 UniXNU 2026-12-21 的 `macos-gpu-bundles-sandbox-map.patch` 就是为此写的，我们的 `429d337c` 是 11-17 的；
breezeczz 搬过一批官方补丁（`upstream-*`），没有这一个。已原样加入 `patches/xnu/edge-series`。
**预测的依据：** 不在沙盒里的程序用同一套画布（`scripts/tablet_group_check.sh`，显卡在画）15 组全对。

**镜像：`out/candidates/20261224-2129-safari-gpu/`**（内核 `9c57f9af064b`，`ram-boot.img` 为 `6c07c8a0…`，参数 988 字节）。内容检查通过，内核里有 `gpu-bundle-mmap`，
驱动和编译结果一致，不含诊断功能。21:30 从内存临时启动，约 40 秒进桌面，没有刷入。

**启动后测到的**（`out/logs/live-safari-gpu/`，用户还没有看过）：`web_layers.html` 11 行全部 0 错（之前 4–5 行全丢）；bilibili 播放页的播放、音量、设置、画中画、全屏图标都在屏幕画面里；
WebKit.GPU 里有驱动自己的日志，没有 `blocked mmap`，播放中没有崩溃，`gpu_fault_reset=0`；按钮花屏的复现程序 300 次提交 0 错；硬件解码 `err=0`。
截窗里视频是黑的：视频走显示控制器单独的一层，播放时 `DPU_PROGRAM kind=video` 持续增加（6901→7665），颜色只能用眼睛看。
Safari 第一次用上显卡，所以网页视频、滚动、长时间浏览都要重新看。他的驱动没有旧移植的视频部分，
但 `20261224-1657-video` 也是他的驱动，那时网页视频正常。

**走过的弯路：** 先切换了 11 个驱动开关，都没有变化——驱动根本没有加载。小画布起初全空，先后猜过桌面会话和行宽，都不对，实际是 `@('BGRA')` 被编译成单个字符。
平板上 `log` 是 zsh 的内建命令，要写 `/usr/bin/log`。

## 三个窗口按钮花屏：在平板上复现，找到两处驱动错误并修正（2026-12-24 夜）

**状态：** 驱动错误已在平板上复现，修正后同一测试 0 错。带修正的镜像 `out/candidates/20261224-2108-heapfix/`（内核 `a05bdc978ae8`，`ram-boot.img` 为 `6f43c121…`，不含诊断功能，内容检查通过）21:09 从内存临时启动，没有刷入；约 40 秒后 SSH 能连上，桌面进程在运行，装入的驱动和编译结果一致。用系统里的这份驱动再跑复现程序：600 次提交，0 错（`out/logs/live-heapfix/`）。用户还没有看过按钮。

**现象的测量**（诊断镜像，注入手指，读显示控制器的输出，`out/logs/live-touch/`）：约一半画面不对，第一个按钮对，第二、三个只剩轮廓和一圈模糊的阴影。
68×68 的小图里有 48×48 的旧内容。`gpu_sync=7`、`dpu_ubwc_scanout=0` 都照样花，所以不是内核缓存维护，也不是显示压缩。

**复现程序** `scripts/tablet/heap_check.m`，用 `scripts/tablet_heap_check.sh 次数 "环境变量"...` 运行：像 Core Animation 那样在一个 `MTLHeap` 里反复回收内存画小图，由 GPU 逐像素核对。
不需要触摸、诊断镜像或 root。`HEAP_CHECK_DRIVER=路径` 直接加载另一个驱动，**试新驱动不用重启**（旁边要放 `NativeAdrenoMetal.publish`）。

| 条件（原驱动） | 出错的提交 |
| --- | --- |
| 回收内存 + 计算着色器写过 | 11/80 |
| 不用计算着色器写 / 不回收 / 不用堆 / 用 `MTLFence` | 0 |
| `NATIVE_METAL_DISABLE_FAST_SYNC=1` | 0 |

**原因**（官方 NativeMetal `7b8620c` 和他的 `1328cea` 代码相同，所以换哪个都花）：
1. `ib_writer.cpp`：计算着色器写的图被别的着色器读时，新数据留在 UCHE 缓存里不写回。内存回收后改用来画图，这一步只算“读后写”，不要求写回，
   旧数据之后才落到内存，盖住新画面。修正：交给颜色、深度、拷贝硬件之前，有脏数据就先写回并失效。
2. `sync.rs`：新图只和旧范围重叠一部分时，旧范围的记录被整个删掉，剩下那部分再被使用就完全没有同步。修正：切开，只处理重叠的部分。

补丁：`patches/native-metal/shader-writes-before-render-target.patch`（含测试）。当时加在 107 的驱动上，后来改为加在 breezeczz 的驱动上。

**验证：** 平板上 600 次提交、12008 次核对，0 错；原驱动 150 次提交错 39–40 处；用时没有变化（0.26–0.30 秒）。主机：planner 52 项全过，
新加的按 4 KiB 逐页记账的模型 20 万步一致，去掉修正第 6 步就报错。自带的参考实现有同样的错误，一并改了。
`pm4_a740_test` 默认设置和 `DISABLE_FAST_SYNC` 通过；`DISABLE_FAST_CCU_BARRIER`、`SPLIT_ALL_BARRIERS` 两种设置在未改的官方源码上同样失败。
**推断，未证实：** 按钮花屏就是这个错误。依据是条件和残留内容都吻合。bilibili 进度条是不是同一原因，也还不知道。

## 合并 breezeczz v506–v519，加官方显卡修复（2026-12-24 晚，用户不在，平板已拔）

**最终测试镜像：`out/candidates/20261224-2007-v519/`**（内核 `56912c4469c8`，`ram-boot.img` 为 `6ee9523f…`，参数 988 字节）。代替 `20261224-1843-integrated`，
下一节列的整合内容都在里面。

**20:08 临时启动，用户确认进了桌面。** 开机约 6 分钟时（`out/logs/live-v519/`）：校验 63737 次、解压错误 0，压缩登记表最多用到 3 条、拒绝 0
（这个镜像里登记表没有填满），视频层已显示，显示没有卡住。花屏是否还在，等用户说。
开机头几分钟会卡：“软件更新”在装 Xcode 命令行工具（`142-28105`），`system_installd` 占满一个核。每次重启都打断它，所以次次开机重来；
01:46、01:59、04:12（平板时间）各开始过一次，都没有结束记录。让它装完就不再占。

**用户看到仍花屏：** 三个窗口按钮在按下、放大时花。所以压缩登记和 `7bc4d61` 都不是原因。
- **用户 20:3x 补充：是用手指点的时候花（没有鼠标键盘）。** 之前的测试全部用鼠标事件，没有测到用户的情况：64 帧干净（`out/logs/live-v519/buttons.png`）只说明鼠标按下时正常。
- 触摸和鼠标在这里是两条路：现在系统收到真正的触摸屏（`pointer=0`，`NSScreen.touchCapabilities=1`），按 breezeczz 在 `PadTouchPointer.inc` 的注释，
  macOS 27 触摸时会把控件放大，鼠标事件会让它缩回去。**旧移植默认把一根手指当鼠标**（`hw.opd2404_touch_native=0`），所以 107 “不花”很可能只是没走触摸放大，不能证明它的显卡部分没有这个错（推断，未在 107 上验证）。
- 和 107 逐行对比：显卡侧代码等同，编译选项等同，107 也开着压缩。上一条说明这个对比不能定位原因。
- **诊断镜像** `out/candidates/20261224-2040-touch-diag-NOT-FOR-DAILY-USE/ram-boot.img`（`UNIXNU_PAD_SCREEN_DIAG=1`）：`hw.opd2404_dpu_region` 读出显示控制器真正输出的一小块画面，
  `hw.opd2404_touch_inject` 从触摸驱动注入一根手指，画面和缓存相关的开关不用 root 就能改。它绕过了录屏和输入权限，所以只能临时启动，不能刷入。
  `scripts/tablet_button_probe.sh 目录` 在平板上编译并运行测试窗口，`scripts/show_button_probe.py` 拼成图。

本机改动仍然没有提交；合并前的状态在 git 引用 `refs/backup/before-v519` 和 `out/known-good/20261224-local-changes-before-v519/`。

**针对花屏，新加两处**（原因仍未证实，都只在电脑上测过）：
- **他的压缩登记修复（v506–v519）**：以前同一处登记代码插了两遍，压缩画面的登记表会漏项、慢慢填满。生成的驱动源码里旧插入 0 处、新插入 2 处。
  107 开机时压缩是关的，后来手动打开，登记次数少得多，所以 107 不花并不能排除这个原因。
  反面证据：`wc-flush` 花屏时校验 57530 次、错误 0。
- **官方 Adreno740 `7bc4d61`**：GPU 切换任务和页表之前就先禁止自动掉电，原先是切换完才禁止。107 的掉电代码和现在一样，所以它也解释不了 107 为什么不花。
  做成补丁 `patches/adreno740/ifpc-off-before-context-switch.patch`，由 `build_first_boot.sh` 打上，驱动版本不变。
  官方测试 ring、submit、preempt、vm、smmuctx 新旧两版都过；官方没更新 `test_submit.cpp`，里面写死的位置在临时副本里后移了 2 个字。

官方另外两个新提交没用：`1a52bb3`（一致性默认开）我们的 `PadA750Coherence.inc` 已经自己打开；`63d501e` 是沙盒诊断。
官方 NativeMetal #90 报告过 B 站和抖音客户端的问题，机型是 Adreno 740，没有人回复，没有结论。

**合并时的取舍：**
- 画面翻转用他的新编码。不支持的翻转如果是视频层，就不显示这一层，不拒绝整帧（拒绝会让整个屏幕卡住）。
- 我们的 `opd2404-batch-cache-flush.patch` 删掉，由他的 `opd2404-pmap-batch-wimg-flush.patch` 代替，改的是同一处。
- 屏幕颜色校准数据取自本机 17.0.0.101 的 `vendor.img`，放在 `../inputs/firmware/display/`，由 `build_first_boot.sh` 复制；没有它编不过。
- “Wi-Fi 断开 60 秒就重启平板”关掉（`PadUfsBootTrace.inc`，`resetWithoutWifi`）。它是给他远程调试用的，现在装在平板上的版本里也有。

**他带来的新东西：** 显示睡眠和唤醒加固、显示停住时自动恢复、95 °C 以上降频、USB 主机（扩展坞在他的平板上能用）、文件共享。
- 显示停住 24 秒、或两次恢复失败后 12 秒会重启平板。读代码确认：只在提交的帧迟迟没显示出来时计时，静止画面和熄屏不触发。
- USB 主机在这里默认不向外供 5 V，自带供电的扩展坞才可能用。打开供电（`hw.opd2404_usb_otg=1`）要先问用户。
- **熄屏再唤醒可能出现登录界面**（他的默认值，`aks-screen-lock`）。密码是 UniXNU 文档里的默认密码：`../UniXNU/docs/devices/index.md`。

**等用户回来测（顺序）：**
1. 反复点窗口左上角三个按钮；Safari 放 bilibili，看进度条那一栏。
2. 停手几秒再动，看有没有闪；换一个分辨率再换回，看指针和画面。
3. 摘下键盘，用蓝牙打字几分钟。
4. 摄像头颜色；网页视频全屏。
5. 不碰平板，等到系统设置里的关屏时间，看屏幕会不会关、按电源键能不能亮、要不要登录。
6. 仍花屏时：先读 `sysctl hw.opd2404_dpu hw.opd2404_dpu_regs`（看 `UBWC_TABLE` 那行）和日志，再跑 `scripts/tablet/window_check.js`。

## 整合旧移植（2026-12-24 晚，用户不在，平板已拔）

用户要求：把旧移植里有用的都整合过来，按官方顺序继续，少出 bug，**只交一个最终测试镜像**，等用户回来一起测。

**已整合**（都只在电脑上编译和测试过，新镜像里还没上机）：

| 内容 | 文件 | 旧移植里的依据 |
| --- | --- | --- |
| 用完电源请求后清掉等待位，否则视频驱动偶尔拿不到供电 | `PadUsbDwc3.cpp`、`PadAudio.cpp` | 查实的根因 |
| 视频消息竞争、HEVC 能力查询 | `patches/iris33/caihong-message-race.patch`、`caihong-decoder-capabilities.patch` | 前者 300 万条里丢 401 条变为 0；后者只在电脑上核对过 |
| 按住电源键时不报音量键 | `PadPowerButton.cpp` | 强制重启时音量跑到 100 的原因 |
| 蓝牙键盘的连接参数 | `PadBluetoothHciShim.inc`、`PadCoverAddress.h`、`PadPogoHid.inc`、`PadBluetooth.cpp` | 用户确认能用（106/107） |
| 键盘服务只认已配对的键盘，不再把按键内容写进日志 | `package/coverd/coverd_bt.m` | 旧移植一直在用 |
| 非原生分辨率时指针不缩放，画面不再停住 | `PadDpuRm.h`、`PadDpuScanout.inc` | 105 |
| 自动刷新率：有输入或连续动画才升，单次重画不升 | `PadDpuScanout.inc`、`PadA750Dcvs.inc` | 用户确认正常（104） |
| 左右两半屏在同一帧内切换时序 | `PadDpuPanel.inc`、`PadDpuScanout.inc` | 100、101 |
| 摄像头颜色范围、开机偶尔没有摄像头 | `PadCamera.cpp`、`PadVirtualUvc.cpp`、`usb-uvc-*.json` | 颜色由用户确认（68/69） |
| 没装键盘时每 100 ms 才查一次触点 | `PadPogoUart.inc` | 省电 |
| 没电前正常关机、闲置后关屏 | `package/power-guard/` | 脚本模拟过；真关机和闲置关屏从没实测 |
| Metal 组件换回 107 的，打开 `--dpu-fence-gate` | `scripts/build_first_boot.sh` | 用户确认 107 不花屏 |

镜像 `out/candidates/20261224-1843-integrated/` 没有启动过，已由上一节的镜像代替。

审查时改掉一处：107 的 `padAwaitMidFrame` 关着中断等，最长约 0.5 ms。107 的启动参数带 `interrupt-masked-debug-mode=0`，这边没有，内核关中断满
500 µs 会崩溃（旧移植 root-probe-13 见过）。现在开着中断等，只在写寄存器时关。

**没有整合：**
- USB 主机（110–115）：从没做完，改用他 v519 的版本。
- CPU 限频和关内存投票：很可能就是旧移植卡的原因（推断）。
- AWDL（隔空投送）：会动 Wi-Fi，用户说过别动。
- 旧的面板睡眠和待机模块：他的 `PadSleep.cpp` 已代替。

**和 107 剩下的差别：** 系统版本，107 是 26C5035r，现在是 26C62。压缩不能排除，见上一节。

## 未解决：花屏（2026-12-24）

**现象（用户看到）：** 主要是点左上角关闭、最小化、缩放按钮时花；Safari 里 bilibili 播放器的进度条那一栏显示不全。原因未证实。

试过的镜像都只是临时启动，没有刷入：

| 镜像（`out/candidates/`） | 和前一个的差别 | 结果 |
| --- | --- | --- |
| `20261224-1730-clean` | 清掉旧移植的改动，换成他的 Metal 组件和装配步骤 | 能进桌面 |
| `20261224-1745-keystore` | 加密钥服务参数 `offline-key-events=1 aks=1 aks-sls=3` | 用户看到仍花屏；解压错误 0 |
| `20261224-1815-ubwc1-test` | 测试用，`opd2404_dpu_ubwc_scanout = 1`，桌面不压缩（他的默认是 2） | 17:54 启动；用户没说看到什么。源码已改回 2 |
| `20261224-1805-frame-queue` | keystore 加他的换帧队列 `--dpu-commit-active` | 18:04 启动；用户看到仍花屏，小部件有内容 |
| `20261224-1825-shader-quirks` | frame-queue 加他的着色器编译器补丁，并换掉着色器缓存版本 | 18:15 启动，进了桌面；WindowServer 的着色器确认全部重编（`cold=128`，旧缓存命中 0）。用户看到仍花屏 |
| `20261224-1823-wc-flush` | shader-quirks 加内核补丁 `opd2404-batch-cache-flush` | 18:26 启动，进了桌面；解压错误 0。用户看到仍花屏 |
| `20261224-1823-wc-flush-metal88` | wc-flush 换上 107 的旧 Metal 组件（`9279cfe9`，NativeMetal `7b8620c`） | 没启动过；已由 `1843-integrated` 代替 |

**和旧移植 107 的对比（用户确认 107 不花，只是卡）：** 显卡驱动是同一版（Adreno740 `0bd6c5e`），显示和显卡文件差别很小。花屏在旧移植上
12-22 查清过：内核批量把页改成写合并时不清 CPU 缓存，清零的脏行事后盖掉已画好的内容。修复是 `patches/xnu/opd2404-batch-cache-flush.patch`，
那次用户确认"不花屏了"。12-24 清理时把它删了，现在加回。

但只有这个补丁不够：12-24 装在平板上的 `20261224-1657-video` 带着它，用户仍看到桌面元素花掉、闪烁。各镜像的组合：

| 镜像 | 缓存补丁 | 换帧队列 | Metal 组件 | 花屏 |
| --- | --- | --- | --- | --- |
| 旧移植 107 | 有 | 有 | 旧（NativeMetal `7b8620c`） | 不花 |
| `1657-video` | 有 | 无 | 旧 | 花 |
| `1805` / `1825` | 无 | 有 | 他的 v505 | 花 |

补丁和换帧队列在新工程里还没有同时用过，`1823-wc-flush` 就是这个组合，用户看到仍花屏。
花屏之后再读：校验 57530 次、解压错误 0，没有欠载、GPU 复位（`out/logs/live-wcflush/after-click.txt`）。所以补丁消掉了解压错误，但不是花屏的全部原因。

**剩下的主要差别是 Metal 组件。** 两边都是官方 NativeMetal，共同基础是 `a5618f7`（12-22 合入官方）。旧移植用官方 `7b8620c`（多了并行编译着色器）；
现在用他的 `1328cea`，只多一个提交（SSBO 阈值 256 MiB、只读全局地址 `ACCESS_CAN_REORDER`、批处理查找），本机的官方 `7b8620c` 里没有它。
另外现在的编译器带他的 ir3 补丁，旧的没有。`1823-wc-flush-metal88` 用来验证这一点。107 还开了 `UNIXNU_PAD_DPU_FENCE_GATE=1`，读代码看只影响延迟。

**着色器编译器补丁（没有修好花屏，保留）：** 他的 `patches/mesa/opd2404-a7xx-ir3-quirks.patch` 规避 Adreno 7xx 的三个硬件缺陷，是他在同一个 Metal
组件里加的（提交 `dc33bfb`，v109）。我们的编译器库是旧移植时编的，没有打这个补丁。现在由 `build_first_boot.sh` 打上。缓存版本号里
不含这个补丁，所以 `patches/native-metal/caihong-cache-revision.patch` 改了版本号，避免平板继续用旧着色器。
三个官方 ir3 补丁在编译器源码里已是最新版。

官方 Adreno740 `7bc4d61` 已放进新镜像，见最上面一节。

**换帧队列：** 他的 `docs/caihong-dpu.md` 用到 `hw.opd2404_dpu_reuse_layout`，只有带 `--dpu-commit-active` 编译才有，我们原先漏了。
补上前每帧整套配置显示（`path=address` 0 次），补上后约 99% 只更新地址。选项已生效，但没有修好花屏。

**frame-queue 的计数**（`out/logs/live-1805/`）：开机后一分半钟内有 6 次桌面解压错误（`data_errors=6`，管线 `0x6`），之后到 18:08 没再增加，
用户操作期间也没有。没有欠载、被拒的帧或 GPU 复位。
shader-quirks 启动时是 51 次（管线 `0x8`，18:16 到 18:17 没再增加，`out/logs/live-1825/`）。keystore 镜像是 0 次，换帧队列加上后才出现。
加上缓存补丁后（wc-flush）又是 0 次：开机约一分半钟内校验 18400 次，没有欠载、GPU 复位或 context fault（`out/logs/live-wcflush/`）。
说明那些解压错误很可能也是清零脏行造成的（推断）。
操作期间显示输出这一侧没有报错，花掉的内容更像是 GPU 画出来时就错了（推断，未证实）。

**已排除：**
- 视频层挡住控制栏：视频在桌面层下面，顺序正确。
- 刷新率：面板是 120 Hz。
- GPU 缓存一致性检查：`A750 coherence: stage=3`，和他的设计一致。
- 旧 Metal 组件留下的着色器缓存：两边编译器只差一处优化标记，那处已单独区分缓存。
- `nmv2-err WS-UBWC ren miss`：正常探测，不是错误。

## 已解决：桌面小部件不加载（2026-12-24）

日志里是 `Content load not possible: data protection level`，全系统报 `AKS: Error: Locked`。原因是没带密钥服务的三个参数，服务没启动。
带上后 `hw.opd2404_aks_status` 有应答，第一分钟之后没有钥匙串错误。用户看到小部件有内容（frame-queue 镜像）。

## 已查明：部分网页元素不加载（2026-12-24）

失败的请求都是 TLS 连接被关闭。同一网络下电脑访问同样的域名也失败：`hm.baidu.com`、`www.google-analytics.com`、
`www.googletagmanager.com`、`securepubads.g.doubleclick.net`。是网络拦截，不是平板的问题。

## 已解决：网页视频卡死屏幕（2026-12-24）

WindowServer 把视频作为单独一层交给显示，被拒的帧会一直重发，一层被拒就整屏卡死。改动见 `CLAUDE.md` 的 Local changes。
用户先看到不卡但黑屏有声音，后来说播放正常。装上的版本有一次启动记录了 9041 帧，没有被拒的帧，也没有漏掉的视频层。

## 刷入过的版本（`out/known-good/`，2026-12-24）

| 目录 | 缺什么 |
| --- | --- |
| `20261224-1540` | 触摸、Wi-Fi、电量、充电、声音 |
| `20261224-1546-touch` | Wi-Fi、电量、充电、声音 |
| `20261224-1553-wifi` | 电量、充电、声音 |
| `20261224-1617-audio` | 网页视频会卡死屏幕 |
| `20261224-1657-video` | 17:03 起装在平板上 |

`20261224-local-changes-before-cleanup/` 是清理前的本地改动快照。清掉的有：旧 Metal 组件、`opd2404-batch-cache-flush` 内核补丁、
两个视频补丁、电源保护、电源键改动。
