# 排查记录

规矩、和 breezeczz 的差别、当前结论在 `CLAUDE.md`。这里只放过程：试过什么、看到什么、排除了什么。新的写在最上面。
时间是电脑时间。没写"用户看到"的，都是从日志或计数读出来的。

## 当前安装（2026-12-26 00:19）

`out/known-good/20261225-2356-icloud-osname2/`（内核 sha256 `b03768df…`，镜像哈希见目录内 `SHA256SUMS`）已按用户同意用 `fastboot flash userdata out/candidates/20261225-2356-icloud-osname2/userdata-boot.img` 刷入启动区，随后 `fastboot boot .../boot.img` 从内部存储启动。只写启动区，root 和数据区没动。
重启后 SSH 可连：`sw_vers --productName` 为 `Mac OS X`，`hw.product=Mac17,11`、`hw.target=K114cAP`，两处 `/private/var/ngpu/coreos` 的 `bindfs` 挂载都在，`Accounts4.sqlite` 有 4 条 `iCloud` 账户记录。上一个版本是 `out/known-good/20261225-2236-movie-jump/`。

## 苹果账号 / iCloud：Mac17,11 身份、Anisette 状态和系统名（2026-12-26 00:02，**在平板上登录成功**）

用户要求像 tiann/iDroid 那样能登录 iCloud。查了 iDroid 和它的补丁 iauth：iDroid 本身关闭了账户服务，iauth 在 iOS 里用 anisetted/nacd 补 GSA Anisette 和 Absinthe/NAC 签名；我们运行的是真实 macOS 用户态，之前日志里 `InitializeAbsinthe` 已经错误 0、设备证明 BAA 失败不影响登录，所以缺的不是那些钩子，而是设备身份和 Anisette。同平台的 yzddmr6/onepluspad-2pro-macos 已证明：ADT 报 Mac17,11、随机苹果格式序列号和 MLB 时账户与 iCloud 可登录。

改动和排查过程：
- `board.toml` 不再覆盖根身份，沿用 macOS profile 的 `Mac17,11 / K114c / K114cAP / Apple Inc.`；`/product` 的 `product-description` 和 `unique-model` 也沿用 profile（OnePlus Pad Pro 的 `product-name` 和 sRGB 的 `artwork-display-gamut` 保留）。`/product` 原有的 `fdr-product-type`/`sub-product-type=Mac17,11` 不变。
- `scripts/pad_adt_identity.py`：每台平板首次构建时在 `private/opd2404-apple-identity.json`（不入 git，权限 0600）生成并保存 10 位苹果格式序列号和 17 位 MLB，之后每次构建沿用；ADT 根节点写入 `serial-number`、`mlb-serial-number`。`/chosen` 换成 Apple Silicon 的 V3 NVRAM bank（64 KiB，系统区 16 KiB，公共区 48 KiB），写入 `4D1EDE05-38C7-4A6A-9CC6-4BCCA8B38C14:MLB` 和 `:ROM`（ROM 用驱动从 `unique-chip-id` 算出的同一个 Wi-Fi MAC）。V3 需要 `/chosen/nvram-raw=0`。旧的 32 KiB CHRP NVRAM 没有 GUID，提供不了 MLB/ROM。
- 故意没有改 `/chosen/unique-chip-id`（ECID）：它同时是软件 AppleKeyStore 设备密钥的来源（改了 Keychain 里已有的 Wi-Fi/蓝牙/App Store 状态会解不开）和 Wi-Fi 地址的来源；所以 IOPlatformUUID、Wi-Fi/蓝牙地址、Keychain 都保持原样。MobileGestalt 缓存每次开机由内核删除（`zzyb-native-cryptex-os-view.patch`），不残留旧机型答案。
- **第一次临时启动（23:26）**：`hw.product=Mac17,11`、`hw.target=K114cAP`、`IOPlatformSerialNumber=<本机序列号，不公开>`、`IOPlatformUUID=<本机 UUID，不公开>` 已生效；但登录时 `akd` 报 `ADIGetIDMSRouting failed -45061`、`AKAuthenticationError -7044` 和 `-22410 selected protocol key missing`。原因是旧机型时生成的 Anisette/ADI 状态（`/private/var/db/fpsd/adi/adi.pb`，14:10，1120 字节）和新的 client-info 不匹配。
- 用户同意后用 root 把 `/private/var/db/fpsd/adi/adi.pb`、`adi.pb.lck` 改名为 `adi.pb.old`、`adi.pb.lck.old` 备份；`launchctl kickstart -k system/com.apple.adid` 被 SIP 拒绝（错误 150），改用 `kill -TERM 508`，新 `adid` 生成空的 `adi.pb`。再次登录时 `akd` 重新做 provisioning，收到 `Start provisioning response code: 503`、`No response body for start provisioning request!`、`AKAnisetteError -8007`。
- **503 的原因**：macOS 27.3.1 的 `AuthKit` 从 `SystemVersion.plist` 的 `ProductName` 构造 `X-MMe-Client-Info`，得到 `<Mac17,11> <macOS;27.3.1;26C91> <com.apple.AuthKit/1 (com.apple.akd/1.0)>`。在平板上用 curl 对 `https://gsa.apple.com/grandslam/GsService2` 实测：`<macOS;...>` 返回 503，`<Mac OS X;...>` 返回 404（到达后端）；社区 SideStore #1745、iloader #1203 记录了 2026-11-19 后的这个变化。
- `patches/xnu/opd2404-os-name-view.patch`：在 `native_owner_macos_addon_sbin` 增加两处只读 union：`/private/var/ngpu/coreos` 到 `/System/Library/CoreServices` 和 `/System/Volumes/Preboot/Cryptexes/OS/System/Library/CoreServices`。`scripts/build_pad_wifi_addon.py` 在附加包 `coreos/` 生成 `SystemVersion.plist` 和 `.SystemVersionPlatform.plist`，只把 `ProductName` 改成 `Mac OS X`（版本/构建仍取 `board.toml`；BuildID 暂时固定为 26C91 的 `F19F2E34-FB3B-11F1-B23D-F814AA4CD761`，换 macOS 版本时要更新）。`scripts/check_first_boot.py` 核对两处路径、两个文件和 `Mac OS X`。
- **第一次只覆盖 `/System/Library/CoreServices` 不够**：重启后 `plutil /System/Library/CoreServices/SystemVersion.plist` 已是 `Mac OS X`，但 `sw_vers` 和 `AuthKit` 仍报 `macOS`。反查 CoreFoundation：`__CFCopySupplementalVersionDictionary` 读的是 `/System/Cryptexes/OS/System/Library/CoreServices/SystemVersion.plist`（`/System/Cryptexes/OS` 指向 `/System/Volumes/Preboot/Cryptexes/OS`），而 `/System` 挂到 preboot 路径的 bindfs 看不到后来挂在 `/System/Library/CoreServices` 的嵌套挂载。加第二处绑定后，`sw_vers` 显示 `ProductName: Mac OS X`，`AKDevice._osName`/`ak_clientInfoHeader` 也变成 `<Mac17,11> <Mac OS X;27.3.1;26C91>`。
- **结果（2026-12-26 00:02，用户说“好了”）**：`Accounts4.sqlite` 出现 `iCloud` 和用户邮箱的账户记录；`cloudd` 的 CloudKit 请求返回 HTTP 200，记录“successfully saved to the server”，`identityservicesd`/`apsd` 注册了推送 token。BAA 仍失败（`SecKeyCreateRandomKey_ios -26275`，没有安全隔区），和以前一样不影响登录。未测试退出登录、全部 iCloud 服务或重启后（当前为内存启动）。
- 镜像：`out/candidates/20261225-2356-icloud-osname2/`，已复制到 `out/known-good/20261225-2356-icloud-osname2/` 并刷入启动区（内核 sha256 `b03768df…`，`ram-boot.img` `16d5b276…`，`userdata-boot.img` `0585da51…`）；`check_first_boot.py` 全部 ALL OK。刷入后从内部存储启动确认修复生效。`adi.pb.old` 和 `adi.pb.lck.old` 备份留在 `/private/var/db/fpsd/adi/`。之前候选 `20261225-2321-icloud-identity/` 和 `20261225-2345-icloud-osname/` 保留。

## 上一个安装（2026-12-25 22:51）

`out/known-good/20261225-2236-movie-jump/`（跳转后内存更快放掉，AV1 停顿后继续放不丢帧），用户同意后把 `userdata-boot.img` 刷入启动区（最后写到 1 GiB，数据没动），从内部存储启动。
跳转测试 400 帧和 270 帧都丢 0（`jump-flashed.txt`），HDR 检查全部 good，存储错误 0，没有崩溃记录。上一个版本是 `20261225-2214-hdr-fastboot3`（4K HDR、重播内存、Fastboot 应用）。
`fastboot boot boot.img` 这条命令不返回，被超时终止，但平板正常启动。

## 点一下进 fastboot 的应用（2026-12-25 晚，**在平板上走通**）

用户：手动进 fastboot 太麻烦，要一个点一下就能进的应用。镜像 `out/candidates/20261225-2214-hdr-fastboot3/`（也含下面两处视频修复）。第一个 `20261225-2152-hdr-fastboot` 21:53 临时启动过。

- **标记**：和 Linux 的 `reboot bootloader` 一样，PMK8550 的 SDAM `0x7100` + `0x48`，位 1 到 7 写 2。`pad_reader.py fastboot` 一直用它，这台平板的引导程序认。
- **内核**：`package/PadFastboot.inc`，开关 `hw.opd2404_restart_to_fastboot`。写 1 后 10 分钟内的正常重启，由 `pad_halt_restart` 的最后一步写标记；重启取消了就什么也不留。
  崩溃和长按电源键不写。管理员账户就能设，不用 root（应用不能要密码）。读出负数表示不可用，数字是失败的步骤；启动日志里有 `OPD2404 fastboot: ready, channel …`。
- **应用**：`package/fastboot-app/Fastboot.c`，倒计时 5 秒，可以取消，然后请 `loginwindow` 正常重启，有没保存的文件时应用会问。第一次用系统会问是否允许控制 `loginwindow`。
  应用重新编译、内容变了以后会再问一次。`Fastboot --check` 只查开关和权限，不重启。
- **安装**：`startup.sh` 每个版本往 `/Applications` 放一次；用户删掉后不会再放回去。测试 `bash tests/startup.sh`。
- 第一个镜像里的应用被门禁（Gatekeeper）当成“已损坏”拦下：只签了程序，没有封装整个应用包（`codesign -v`：`code has no resources but signature indicates they must be present`）。
  现在 `ldid16k` 签整个包，带 `_CodeSignature/CodeResources`；副本在平板上能运行。`check_first_boot.py` 会查。
- 启动脚本在进桌面约 1 分钟后才跑到，应用那时才出现。
- **走通（22:03）**：从 `/tmp` 打开修好的应用，用户在平板上允许，24 秒后平板在 fastboot 里。电源芯片的记录是一次正常重启（`off=processor type=hard on=restart`）。
  第二个镜像 `20261225-2201-hdr-fastboot2` 启动后自动装上了新应用，签名完整，`--check` 正常。
- 没有 AppKit：电脑上的链接环境里没有它，对话框用 `CFUserNotification`。
- 平时在苹果菜单里选重启仍会进 recovery，这一点没有改。

## 4K（HDR）视频黑屏、重播和跳转时解码器占内存（2026-12-25 晚，**黑屏和重播内存 22:23 刷入；跳转的改正 22:51 刷入**）

用户：Firefox 放 4K 视频黑屏。日志、测试输出在 `out/logs/4k-20261225/`。现在的镜像是 `out/candidates/20261225-2214-hdr-fastboot3/`。

- **黑的是 HDR，不是 4K。** 同一段 4K AV1，标成 BT.709 时窗口和全屏都正常；只把颜色标记改成 PQ 或 HLG 就是纯黑，解码照常（不丢帧，网页里读出的画面也对）。
  网站的 4K 档常常是 HDR。用户放的那段是不是 HDR 没有查（不看用户的页面）。
- **原因**：系统的电影图层（`AVSampleBufferDisplayLayer`，Firefox 放 HDR 用它）经 `HDRProcessing` 合成，把双平面画面当成苹果私有的像素格式 540（8 位）或 543（10 位）来读。
  显卡驱动不认识，纹理是 nil，整个计算命令出错（`rc=-4`），图层就空着。普通图层放 HDR 不走这条路，一直正常。
- **修法**：`patches/native-metal/hdr-movie-formats.patch`。硬件给出 Y、Cb、Cr，系统的着色器要红=Cr、绿=Y、蓝=Cb（六种顺序都试过，只有这种灰阶是中性的，六个色块都对）。
- **测试**：`scripts/tablet_hdr_check.sh [驱动包]`，不开窗口、不用重启。装着的驱动：PQ、HLG 共 5 行 WRONG；新驱动全部 good（SDR 差 2 以内，PQ 差 17，HLG 差 23，来自系统的色调映射）。
  新驱动的回归（直接加载）：`heap_check` 3023 次 0 错，OpenGL 深度 0/60 错，`scheduled` 0 残缺。
- **临时启动 `20261225-2152-hdr-fastboot` 后**（21:57）：`tablet_hdr_check.sh` 用系统里装的驱动全部 good；自己的 Firefox 放 4K PQ、HLG，窗口有画面（平均亮度 129、134，以前是 0），
  硬件解码，2.3 秒 70 帧丢 0 帧。沙盒解码四种编码、`scheduled`/`completed` 0 残缺、OpenGL 深度 0/60 错。用户自己的视频还没看过。

**第二个问题**，查黑屏时发现：一个会话放完再从头放（循环、跳转），解码服务每次多占 6 个画面（4K 约 150 MB），到会话结束才放。

- 原因：内核替程序查找画面缓冲的 `IOSurface` 客户端一直不关。Firefox 循环一段 4 秒的 4K：36 秒后 `VTDecoderXPCService` 占 4.8 GB，196 次错误、5 次固件错误（`sys_err=0x5000003`）、丢 189 帧。
- 偶尔一次查找失败（`stage 41`，0xe00002c2，为什么失败不清楚）后，`holder` 留着，以后每次都走不通（`stage 40/42/82`），六个槽位都空，解码停住。用户自己的 Firefox 21:21:56 也有一次。
- **第一版没有用**：只在设备会话关闭时放掉。循环时它一直不关，20 秒后仍有 4.0 GB。
- **第二版（22:04 启动）只去掉了错误**：查找画面的客户端约 2 秒换一个，`stage 41` 没有了（错误 196 → 14，记录表 64 格满了以后重复查同一个画面会得到 0xe00002c2），但内存照涨。
- **根源**：`heap`、`leaks --trace` 看到画面都在系统解码插件（`ParavirtualizedVideoDecoder`）的“待用”字典里。设备会话每关一次，内核用 `Dfub` 退回 6 个没用上的画面，
  但键名写成 `,uu+`、类型写成 `=uu+`；VideoToolbox（26C91，反汇编）读的是 `,ui+` 和 `=ui+`，消息被忽略。每轮正好漏 6 个（4K 约 150 MB）。
- **第三版**（`patches/iris33/opd2404-guest-surfaces.patch`）：改正这两处，保留换客户端和 `holder` 退回普通查找。breezeczz 和 sheng 的代码里也有这个错。
- **第三版在平板上（22:15 临时启动 `20261225-2214-hdr-fastboot3`）**：同样的重播测试 35 秒内一直是 296 到 299 MB（`loop-m-third.txt`）。Firefox 连续放 16 秒 4K PQ：493 帧丢 0，0 错误，512 MB。
  四种编码沙盒解码、HDR 颜色、画面读取、OpenGL 深度都通过。平板第二次由 Fastboot 应用重启，20 秒进 fastboot。
- **跳转后短时间占 2.5 到 4.7 GB，偶尔伴有固件错误**（`jump-settle.txt`、`loop-firefox-third.txt`）。用自己的程序重现（`scripts/tablet_movie_jump.sh`，
  记录 `jump-own.txt`、`burst-own-log.txt`、`burst-other-codecs.txt`），是两个问题：
  1. **内存**：测试程序放手后只剩 12 个画面对象，占用仍是 2.6 GB。`renewSurfaceClient` 只在出现新画面时换客户端，跳转后画面池变小、不再有新画面，旧的（最多 64 个）就一直占着。
     H.264 也一样（1.3 GB）。改为每次取画面前都看：有 8 个以上一秒没用过就换客户端，旧的再过一秒关闭；停止播放时由会话的线程每秒看一次。
  2. **固件错误**：停顿 200 毫秒后驱动让解码器排空（`idle drain`）。AV1 排空后不从关键帧继续时，再送的数据一帧也没有出来，第二次排空时固件报错
     （`iris: system error`），丢 50 帧。H.264 那次的日志里没有排空，也没有错误。停 1.5 秒的测试里，AV1 没有画面留在解码器中，所以 AV1 不再排空；其他格式要等 200 毫秒既没有输入也没有输出才排空。
     VP9 没有测成（测试程序建不了会话，-12906），保持原样。
  镜像 `out/candidates/20261225-2236-movie-jump/`，22:37 临时启动，22:51 刷入。结果（`jump-fourth.txt`、`jump-h264-fourth.txt`、`jump-firefox-fourth.txt`、`loop-firefox-fourth.txt`、`drop-and-curve.txt`）：
  - 测试程序：AV1 400 帧丢 0（之前丢 50），放手后回到 369 MB；H.264 208 MB。约 11 分钟里固件错误 0，送入 8812 帧，出来 8812 帧。
  - Firefox 跳一次：先升到 2.2 到 2.5 GB，约 5 秒后回到 0.8 GB。循环 4 秒短片 36 秒：固件错误 0（之前 2），丢 40 帧（之前 254），内存仍在 1 到 3.7 GB 之间。
  - 连续跳转（每 4 秒一次）的峰值没有降低，最高 5.9 GB。测试程序解码后马上放手时，从头到尾只用 12 个画面，所以多出来的画面应该是 Firefox 还拿着的；它的进程受保护，没能直接数。
  - HDR 颜色、四种编码的沙盒解码、画面读取、OpenGL 深度都通过。
  - `heap` 会暂停解码进程，日志里随之出现 `stage 30`（请求超时）。测内存时只用 `footprint`。
- 不用 Firefox 的重现：一个会话把 120 帧的 4K 放 22 轮，40 秒从 585 MB 涨到 3027 MB（`out/logs/4k-20261225/loop-m-before.txt`；第二版 584 → 3317 MB，`loop-m-after.txt`）。
- SSH 里不能用 `lldb` 附加进程（系统不允许，没有改设置）。看系统库的代码：程序自己 `dlopen` 后把 `__text` 写出来，在电脑上反汇编。
- 它和 20:43 那次重启有没有关系不知道，没有证据。
- 电脑上同时编三个 4K 片子会占满 16 GB 内存，系统会结束 Claude 应用（21:26 和 21:27 各一次）。一次编一个；改颜色标记和帧率用 `ffmpeg -c copy -bsf:v av1_metadata=…` / `setts`，不用重编。

## 沙盒应用的硬件视频解码（2026-12-25 晚，**已在平板上走通；同一镜像第一次启动时平板重启过一次，原因不明；21:11 按用户要求刷入**）

**20:42 临时启动 `out/known-good/20261225-2039-sandbox-video/`，开机约 40 秒后（电脑时间约 20:43:31）平板停住，随后自己重启进 recovery。原因还没有查明。** 记录在 `out/logs/crash-20261225-sandbox-video/`。
- 已看到：插件出现在系统目录里。Firefox 随开机启动，它的媒体进程经 `VTDecoderXPCService` 拿到了内核的解码器：VP9、AV1 各开了一个会话，没有送进任何一帧就关了。所以“点名”这条路是通的；**经过它解出画面还没有看到**。
- 停住前约 11 秒就是这次“试开”。停住的时刻同时有两件事：Firefox 恢复上次的页面，`tablet_sandbox_decode.sh` 开始后约 7 秒（传完文件，可能已在编译或解码）。日志的最后约 3 秒没有存下来，分不清是哪一件。
- 没有崩溃文本（第 255 格是空的），电源芯片只记了 `off=processor`。像是整机卡死后由看门狗重启，这是推断。温度和以前各次开机相同（同一时刻 74 到 77°C），8 个核心到最后一条记录都在走。
- **在装好的系统（startup4）上没能重现**（20:54 到 20:56，用户同意，记录在 `out/logs/exp-20261225/`）：VP9、AV1 开了不送数据就关，观察 25 秒；两个、三个、四个程序同时解码，画面校验和全对；解码中途 `kill -9` 14 次。会话全部关闭，映射回到 768 页，没有错误。所以内核解码驱动被普通程序使用时没有问题。
- 也排除了：显卡 `table-switch` 的等待超时（崩溃那次 5 次），多次正常启动的第 6 秒也有。
- 剩下的只有新镜像里才有的：经系统服务解码、叠加的插件目录；或者和插件无关的偶发重启。12-24 07:53 那次也是突然停住、没有崩溃文本，原因同样不明。
- **第二次临时启动同一镜像（21:00，记录在 `out/logs/exp-20261225/new1/`）没有重启，功能完整：**
  - 分步测试全过；`tablet_sandbox_decode.sh` 的 `sandbox` 四行都走硬件，各 120 帧，校验和与 `open` 相同。
  - 加压：沙盒里四种同时解 4 轮；解码中途结束程序 11 次、结束 `VTDecoderXPCService` 4 次；连开连关不同大小的会话 14 轮（Firefox 恢复网页时的顺序）。共 192 个会话，没有硬件错误。`vt: stage 30/80/82 failed` 只在结束程序的那几秒出现。
  - 用户的 Firefox 恢复网页后自己用硬件解了 529 帧 1080p AV1。我的临时配置里四种编码都是 `apple hardware VT decoder (RDD remote)`，7 秒 214 帧，不丢帧。
  - 解码占用（一个核心的百分比，`VTDecoderXPCService` 加媒体进程）：H.264 35 到 23，HEVC 52 到 23，VP9 34 到 24，AV1 36 到 24。
  - WebKit 测试窗口照旧走硬件（263 帧）；画面读取和 OpenGL 深度检查通过。
- **第一次的重启仍然不明**，两次启动之间镜像没有任何改动。再出现时：先进 fastboot 用 `pad_reader.py` 读记录，不要先正常开机；`scripts/tablet_sandbox_steps.sh 目录` 可以重跑分步测试。使用期间把内核日志实时传到电脑，能留住最后几秒。
- **21:11 刷入启动区**（root 和 data 没动）。从内部存储启动后分步测试全过，四种编码都走硬件。刷入前 21:09:55 的断开是用户重启进 fastboot（用户确认）；刷入前读过记录，崩溃格是空的。
  如果平板又自己重启：先读记录，再刷回 `out/known-good/20261225-2011-startup4/userdata-boot.img`。
- 读记录时注意：启动记录里会混着上一次启动的尾巴（`uptime_ms - elapsed_ms` 突然改变的地方就是分界）；平板刚开机时时钟是旧的，`log show` 要按 `bootUUID` 分开。`machTimestamp` 按 24 MHz 换算。

**现状（平板，startup4，我自己的 Firefox 临时配置，本地 1080p30 噪点视频，每种 7 秒，占一个核心的百分比）**：都不掉帧，都是软件解码（`videoHardwareAccelerated: false`，内核解码计数不变）。
H.264：`VTDecoderXPCService` 25%；HEVC：40%；VP9：媒体进程 34%；AV1：36%。4K 和 60 帧没有量。
同一个小程序（`scripts/tablet_sandbox_decode.sh`）在沙盒外四种编码都走硬件，每种 120 帧，H.264 和 HEVC 与软件解码逐帧相同；放进沙盒后 H.264、HEVC 变软件，**VP9、AV1 连会话都建不了**（-12906）。

**原因**：内核用虚拟机的方式提供解码器（`VtHost.cpp`），沙盒里的程序不许打开它，系统改由 `VTDecoderXPCService` 代办。这个服务的沙盒规则允许打开，但它不会自己选“虚拟化”的解码器，要点名才行。

**做法**：一个很小的解码插件（`drivers/PadVideoService`），以普通硬件解码器的身份登记，被选中后点名要内核的解码器。思路来自 yzddmr6 的 `userland/video-service`（BSD-2-Clause-Patent）；breezeczz 和官方新版都没有。
- VideoToolbox 依次读 `/System/Library/Video/Plug-Ins`、`/Library/Video/Plug-Ins`，**后者只收苹果签名的插件**（CoreMedia 的 `kFigRegistryAppleCodeSignRequirement`），而且不报错。所以放进附加包的 `video/`，由内核只读叠加到前者（`opd2404-video-plugin-view.patch`，官方 `macos-addon-sbin.patch` 的表里加一行）。
- 评分 300，低于内核自己的 400：能直接打开解码器的程序（Safari 等）不变。
- 在平板上已验证（不装任何东西，用私有函数从临时目录加载）：按系统目录的规则四项都登记上；沙盒里 `VTIsHardwareDecodeSupported` 由 0 变 1；按名字创建返回内核的 `ParavirtualizedVideoDecoder`。
- 走过的弯路：`VTRegisterVideoDecoderBundleDirectory` 只收同一签名的应用包里的目录，其余情况返回 0 但什么都不做；测试程序如果进沙盒前已经连上解码器，结果是假的。

**启动后要看**：`scripts/tablet_sandbox_decode.sh` 的 `sandbox` 四行都要是 `uses hardware yes`、内核计数 120、校验和与 `open` 相同；Firefox 和 Helium 放视频；Safari 照旧。

## 反复重启的服务、重启原因（2026-12-25 晚）

**重启原因：`hw.opd2404_last_reset`，已在平板上读到**，每次开机追加到 `/private/var/log/unixnu-last-reset.log`。
- 电源芯片 PMK8550 自己记录每次开关机：设备树 `/soc/pmic-pon-log` 指向 `sdam@7400`、`sdam@7500`。每条 4 字节（状态、事件、2 字节数据），两块连成一个环，最多 58 条，约 6 次开机。格式的事实来自一加公开的 `pmic-pon-log.c`（GPL，只看格式，代码是自己写的）。只读，不写。
- `off=watchdog-of-the-power-chip`：系统卡死，没有喂狗；`command-to-the-power-chip`：内核的紧急重启；`fault...`：供电或过热。`off=processor`（PS_HOLD）分不清正常重启和处理器自己的看门狗，要和崩溃记录、系统日志一起看。
- **长按电源键强制重启会让芯片断电，记录从头开始**，第一条是 `full-reset=c000(power-was-gone)`，之后开机原因里有 `power-key`。19:54 用户按键进 fastboot 后，原厂 Linux 和我们都读到这个样子。电池耗尽应该也会这样（没有见过）。
  代价：按键重启之前的记录就没有了，所以 14:36 那次从芯片里查不到。
- 崩溃原文从启动区第 255 格读出，读过后把标记 `PADBTPAN` 改成 `PADBTPA0`，只报告一次。这一格从 14:28 刷入后没有清过，19:43 读到是空的，所以 **14:36 的重启没有留下内核崩溃记录**，和用户按键进 fastboot 相符。
- 第一次（19:43）芯片读取失败：`step 5`，读第一个寄存器就出错。加上最多 3 次重试后，之后两次都成功，内容和原厂 Linux 经 debugfs 读到的逐字节一致。每块存储只有一个通道（63 和 64，所有者 4），所以不是选错通道，多半是偶发；没有再重现，原因没有查明。
- **真实崩溃验证过**：20:05 第三个镜像崩溃，20:12 下一次开机自动读出原文并写进日志。
- 对照方法：`pad_reader.py start`，`run 'dmesg | grep "PMIC PON"'`；原始字节在 `/sys/kernel/debug/regmap/0-00`（写 `address`、`count`，读 `data`；偏移 0x80 以上 nvmem 文件读不到）。记录在 `out/logs/pon-20261225/`（不进 git）。

**服务：`launchctl disable` 不管用，改用内核的名单加占位程序。**
- 试过在 launchd 里禁用 `prngseedd`、`mobileactivationd`、`cryptexd` 并去掉占位程序（`startup`、`startup2` 两个镜像）。`prngseedd` 照样运行：它由系统的定时任务触发，`bootout` 被 SIP 拒绝（错误 150）。
  另外两个看起来停了，其实是因为数据区里还留着旧的 `unixnu-absentd`（`/private/var/ngpu/bin`，换镜像不会删），19:56:56 还有它的崩溃报告。**所以那两次不能证明禁用有效。** 对方的机器能用这个办法，原因没有查。
- **`seputil` 不能拦（第三个镜像 `20261225-2003-startup3`，开不了机，目录已标 `DOES-NOT-BOOT`）。** 把它加进内核的 `deny-exec` 名单后，平板直接重启，最后停在 recovery。
  第 255 格：`userspace panic: boot task failure: data-protection - exited due to SIGKILL`。launchd 每次开机第 5 个启动的进程就是 `seputil`，做“数据保护”这一步，失败就崩溃。
  当时只查了 LaunchDaemons 和 LaunchAgents，漏了 launchd 自己的启动任务；日志里 `pid=5 name=seputil` 和官方 `dizi` 的记录都写着。以后要拦一个程序，先在日志里查它全部的启动，尤其是编号很小的进程。
- **结论**：占位程序恢复，只管 `mobileactivationd` 和 `cryptexd`。`prngseedd` 保持原样：每 10 秒起一个约 0.05 秒的小进程。

**最终镜像 `out/candidates/20261225-2011-startup4/`（20:11 临时启动，20:16 刷入）**：两个服务移除，被拒绝的启动 1 次后不再重试；重启原因正常记录；试验留下的禁用设置已撤销（`startup.sh` 里那几行以后可以删）；
存储错误 0，显卡复位 0，深度测试 60 项 0 错，`tablet_surface_check.sh` 的 `scheduled` 1212 张 0 张不完整，数据区还在（32 GB）。

## 可以参考的两个项目（2026-12-25，只在线读过，没有下载源码，也没有改我们的代码）

**[tiann/iDroid](https://github.com/tiann/iDroid)**（GPL-3.0）：安卓应用，用自己写的程序代替苹果内核，不直接驱动硬件，所以驱动、充电、待机都用不上。只参考思路，代码不要抄进本仓库（许可证不同）。
- `docs/gpu/` 有两个 Adreno 750 算错的问题（负数 64 位乘法、窄整数转浮点后比较），出在高通自己的编译器里；我们用 Mesa 的编译器，不能直接套用，可以当测试用例。
- `docs/gpu/surface-cache-alignment.md`：Safari 图块消失，原因是行宽对齐不够时退回复制。以后遇到网页缺块可以先查这个。

**[yzddmr6/onepluspad-2pro-macos](https://github.com/yzddmr6/onepluspad-2pro-macos)**（主体 BSD-2-Clause-Patent，和本仓库相同；个别文件不同，用前看文件头）：一加平板 2 Pro（骁龙 8 至尊版）直接在硬件上跑 macOS，也基于 UniXNU，更值得参考。
- 他的 `image/disabled-jobs` 在 launchd 里直接禁用跑不了的服务。我们的 `prngseedd` 正是这样：14:30 到 14:36 退出了 39 次，约每 10 秒一次。照他的办法禁用 `mobileactivationd` 还能省掉占位程序和每次开机的两份崩溃报告。
- 更新记录里有和我们未解决的问题相关的：每次开机记录上次是怎么结束的（正常、内核崩溃、硬件复位）；定时查询改成中断，亮屏静置约 3.9 W；沙盒应用（Firefox、Chrome）用硬件解码视频。
- 我们已经有的：Wi-Fi 链路质量上报、同一亮度档不重复写、后台任务放在小核。
- iCloud：他能登录，设备树对系统报的机型是 `Mac17,11`，安装时随机生成苹果格式的序列号；我们报的是 OPD2404，所以被服务器当成不支持的设备（机型是原因这一点是推断）。我们没有试过这个做法；不做是 Claude 的决定，不是用户的。

## 14:36 的重启、发热和日志刷屏（2026-12-25）

**14:36 的重启，很可能是用户按键进 fastboot**（用户说“可能是我要进 fastboot”，没有十分确定；助手刚说过刷入需要再进一次 fastboot）。刷入后从内部存储运行约 7 分钟，日志在 14:36:29.155 中断，没有关机步骤，没有 `.panic` 文件；新内核 14:38:38 启动，中间约 129 秒（12-24 07:53 那次约 13 秒）。
- 按键强制重启在日志里也是这个样子：当天每次进 fastboot，`last` 都记为 `crash`，日志直接中断。约 129 秒的间隔也和在 fastboot 停留过相符。日志里没有按键记录，所以没有直接证据。
- 当时用户在用触摸操作：“系统设置”刚切到前台，窗口正在重排；Firefox、日历、终端、App Store 开着。没有远程命令在跑。
- `power-guard` 的 `ioreg`（只读一个类）在中断前 1.2 秒正常结束，状态 0，这次不是它。
- 日志最后约 25 秒里没有看到存储或显卡驱动报错。日志会缓存，最后一两秒可能没有写下来。
- 崩溃原文由内核写在启动区末尾第 255 格（`opd2404_ufs_panic_trace`）。按代码，开机不清也不覆盖这一格，刷启动区才会。所以**先读记录，再刷别的镜像**：`pad_reader.py start`、`trace 目录`。
  那一格是空的，就说明不是普通的内核崩溃（例如卡死后被看门狗或长按电源键重启）。
- 不用专门为它进 fastboot；下次进的时候，刷别的镜像之前顺便读一下这一格。

**发热**：14:41 到 14:47 在用户使用中测，没有测到真正的空闲。没碰屏幕的 29 秒里处理器约 20% 在忙，核心 56 到 74 °C；安装 ChatGPT（`diskimages-helper` 约 90%）时核心 78 到 97 °C，显卡 70 到 75 °C，电池 39 到 41 °C。
占用来自前台的程序和 `WindowServer`（画面在动，120 Hz），没有发现失控的后台程序。降频表是他的原样，没有改。

**日志刷屏**：IOSurface 那条消息这次只有几十条（开着 Firefox，14:39 到 14:44 共 11 条），13:49 的 8874 条没有重现，不是一用 Firefox 就有，触发条件不明。
内核每约 5 秒记一次 `battery-health` 写入：NVRAM 只在内存里（`upgrade_nvram_proxy`），不写闪存。`PerfPowerServices` 有时一秒几次连接亮度服务，是苹果自己的程序。都不改。

## 苹果账号：认证成功，iCloud 服务器拒绝这台设备（2026-12-25 13:59，平板日志）

用户用一个没有锁定的账号在系统设置里登录，提示 iCloud unsupported device。运行的是 `20261225-1350-firefox`（没有 `absentd`）。平板没有重启，之前连不上 SSH 时系统一直在运行（uptime 连续）。
- 13:58:57 密码验证，13:59:02 `Successful SRP`，苹果要求 `repair`，用户走完它的页面，13:59:11 得到全部登录令牌，`Completed Apple Account Auth, starting service sign in`。**12-24 停在 -7003 的那一步这次通过了。**
- 13:59:12 开始 iCloud 登录（`AALoginAccountRequest`）。iCloud 自己的设备签名（`InitializeAbsinthe`）完成，错误 0。
- 13:59:14 服务器回 **HTTP 409**，系统记为 `Forbidden`、`com.apple.appleaccount` 错误 403，然后弹出提示。提示的文字在服务器的回应里，日志不显示。
- 设备证明（BAA）每次都失败：没有安全隔区，`SecKeyCreateRandomKey_ios` -26275，`mobileactivationd` 不运行。系统自己写着 `Anisette succeeded, but BAA failed ... Not blocking`，所以登录认证不受影响。
- **结论**：请求正常送到，是苹果的服务器按设备身份拒绝。它看的是型号、序列号还是缺少的证明，从日志看不出来。这台平板没有苹果的型号、序列号和设备证明。改变其中任何一项后服务器会怎样回应，没有试过。
- 镜像里的身份：`model=OPD2404`、序列号 `OPD` 加平板自己的编号，和 breezeczz 一样；只有几个供程序选兼容资源的字段写 `Mac17,11` / `Mac17,7`。官方 sheng 写的是“Apple ID 登录完成”，没有提 iCloud。
- App Store 里单独登录：用户说早就成功了（2026-12-25 告知，没有另外查日志）。

## 日志检查（2026-12-25 13:50，临时启动的 `20261225-1350-firefox`，只读，什么都没改）

原始记录在 `out/logs/health/`（不进 git）。开机约 6 分钟，用户正在用 Firefox。按价值排序：

1. **缺官方的占位程序 `unixnu-absentd`（已补，平板上重试停了）。** 内核的 `deny-exec` 默认不让 `mobileactivationd`（设备激活，要安全隔区）和 `cryptexd` 运行，这是官方的设计，不是 26C91 带来的。官方另有占位程序代替它们启动，立刻回绝来问的程序；
   没有它就是 EPERM，launchd 每 10 秒各重试一次（记录里每分钟 12 次 `xpcproxy status=78`），而且来问的请求一直排队，没有回音（官方注释：`mdmclient` 因此永远等下去）。
   我们的附加包里只有 `unixnu-wpa_supplicant` 和 `unixnu-coverd`。breezeczz 有 `scripts/build_pad_absentd.py`，但公开的脚本里没有地方调用它，他的镜像带没带不知道。
   **和苹果账号的关系只是猜测**：登录流程可能会问 `mobileactivationd`，没有证据；账号目前是在苹果那边被锁。
   补法：`build_first_boot.sh` 运行他的 `build_pad_absentd.py`（拆成编译、链接两步，和 `build_pad_coverd.py` 一样，否则找不到头文件），`stage_pad_dualmode.py --absentd` 放进附加包并加入信任清单，`check_first_boot.py` 核对。
   镜像 `out/candidates/20261225-1359-absentd/`（同时带 Firefox 的两项修复，检查全部通过）。
   **平板结果（14:09 临时启动）：目的达到，但方式和官方设想的不同。** 占位程序一启动就被 AMFI 杀掉：它以系统服务的身份启动（launch type 1），却不是苹果的程序（`Launch Constraint Violation (enforcing)`，`c[8]p[1]m[1]e[6]`）。
   launchd 因此把两个服务移除（`removing service`），之后来问的 `akd`、`mdmclient`、`fairplaydeviceidentityd` 立刻得到“没有这个服务”，每 10 秒的重试停了（之前每分钟 12 次 `status=78`，之后 0）。
   代价是每次开机多两份 `unixnu-absentd` 崩溃报告。要让它活下来，得在内核里为它放宽启动约束，或用 `no-lc=1` 全部关掉；没有必要，不做。官方新版（`733ec93`）也没有处理。
   复测：Firefox 网页进程 0 次崩溃，滚动 12 张照片缺块 0，深度测试 60 项 0 错，`tablet_surface_check.sh` 0 张不完整，存储错误 0，显卡复位 0。
2. **IOSurface 刷日志**：`SID: 0x0 ... buffer->fClientTask = 0x0 not found`，13:49–13:50 共 8874 条，间隔 8.3 毫秒，即每次屏幕刷新一条，其他时间几乎没有。`logd` 同时占 12.7 % 处理器。我们的代码里没有直接的查找，来源没有查到。
3. **温度**：用 Firefox 时处理器瞬时 67–95 °C，开机以来最高 98.4 °C，电池 40.0 °C，`over=0`。降频曲线是他的原样。同时有系统的照片分析和索引，没有量过不忙时的温度。
4. `power-guard` 每 15 秒起十几个小进程，可以合并；10 分钟共用 0.41 秒处理器时间，收益小。
5. 没有问题：存储错误 0，显卡复位 0，触摸坏包 0，蓝牙命令 203/203，充电通讯正常，未用交换区。大量 `cfprefsd`、`Biome`、`Siri` 的报错来自系统自己，没有逐条查。
6. 13:52 之后平板不再回应 SSH 和 ping，原因不知道（睡眠、断网或重启）。

## Firefox 界面一直闪烁（2026-12-25 下午，两个原因都已修正，远程复测通过，用户确认正常，14:28 已刷入）

- **复测（13:45 临时启动 `out/candidates/20261225-1350-firefox/`，没有刷入）**：用登记的长路径打开 Firefox，子进程都从 `/Applications` 运行，全部存活，崩溃 0 次，网站能打开；滚动页面 12 张照片缺块 0（之前每张 55–150 块），
  嵌套方框 7 层齐全；系统里的驱动 `tablet_gl_depth_check.sh` 60 项 0 错，`tablet_surface_check.sh` 0 张不完整，显卡复位 0 次。

用单独的临时配置在平板上复现（`--marionette`，Firefox 用 ctypes 给自己的窗口拍照，不需要屏幕录制权限；画面拿到电脑上比较）。

1. **显卡驱动把 OpenGL 的深度换算了两遍。** 滚动时每个 1024×512 的绘图块都少画几层，位置一直变。用处理器绘图（`gfx.webrender.software`）完全正确；相邻两层的嵌套方框页面里奇偶层交替丢失。
   - macOS 自带的 OpenGL 转译器（libGLDPlugin，GLIR 类型 1）在顶点着色器里已经把深度从 [-1, 1] 换到 [0, 1]。官方 NativeMetal 12-05 为 iPad 的 OpenGL ES 加的换算（`304d671`，视口再换一次）在 macOS 上也生效，
     深度被压到 [0.5, 1]，少一位，Firefox 相邻两层相等，下层盖住上层。Safari 不用 OpenGL，所以没有这个问题。
   - 修法：macOS 上只有类型 3（GLESIR）才在视口换算，`patches/native-metal/opengl-depth-once.patch`。
   - 测试 `scripts/tablet_gl_depth_check.sh [驱动]`（不用重启就能试新驱动，靠 `scripts/tablet/gl_driver.m`）：旧驱动 60 项错 57 项，新驱动 0 项。
     新驱动上 `tablet_heap_check.sh 150` 3023 次核对 0 错，`tablet_surface_check.sh` 2839 张图 0 张不完整。
2. **网页子进程全部在约 1 秒后退出**（`Omnijar::Init failed: NS_ERROR_FILE_CORRUPTED`，用户的配置里积了 97 次），Firefox 不停地重启它们。文件没有坏，签名和多次读取都一致。
   - 系统的程序登记库（LaunchServices）把数据卷里的程序都记成 `/System/Volumes/Data/Applications/...`，因为我们的数据卷在另一个 APFS 容器里，官方特意不设 `MNT_EXT_ROOT_DATA_VOL`。程序坞和 `open` 都用这个路径启动。
     Firefox 用它写网页进程的沙盒规则，内核按 `/Applications/...` 比较，于是读不了自己的文件。同一个 Firefox 从 `/Applications` 启动，全部子进程正常，网页能打开。
   - 修法：内核启动程序时，如果长路径和短路径是同一个文件，就用短路径，`patches/xnu/opd2404-exec-firmlink-path.patch`。其他带沙盒的程序也可能受益，没有逐个查。

## 开放网络和企业网络连不上，苹果账号登录不了（2026-12-25 下午，两个网络在平板上已通，13:00 已刷入）

- **刷入**：13:00 用户同意后刷入启动区，从内部存储启动，数据区还在，运行中的 `wpa_supplicant` 与镜像一致，热点自动连上。存档 `out/known-good/20261225-1246-wifi-login/`。
- **平板实测（12:51–12:53，`out/candidates/20261225-1246-wifi-login/`，临时启动）**：用户说两个网络都正常。驱动记录里，学校的 WPA2 企业网络用 PEAP 登录：第一次关联时等用户输入，接入点约 6 秒后断开；自动重连后 EAP 走完，
  主密钥 64 字节、cipher 9，1.2 秒后握手完成，系统重新要到地址。之后换到开放网络、再换回 WPA3 热点，都是第一次就关联上并拿到地址。
- **苹果账号：在苹果那边被锁定。** 26C91 上的新尝试（12:54）：SRP 被服务器拒绝，服务器要求的动作是 `iForgotAppleIdLocked`，页面关闭后是 -7003。要账号本人在苹果的网站上解锁，移植这边没有可改的。为什么被锁不知道。
  解锁后还能不能登录完成，没有试过。

- **开放网络：原因确定，离线复现并修好。** `wpa_supplicant` 连开放网络时没有清掉上一个网络的协议（`wpa_proto`，热点留下的 WPA2），`driver_sheng.c` 照传，内核的 `associate()` 见到"不加密却带 WPA 版本"就拒绝，
  一直重试到 airportd 10 秒超时（-3905）。只有先连过加密网络才会这样。修法：没有成对密钥就不传版本（`patches/wifi/module/10-open-after-wpa.patch`）。测试 `open-after-wpa2` 改前失败，改后通过。
- **企业网络（WPA/WPA2，802.1X）：原移植没有这个功能**，别的移植（官方 liuqin 记录）也只有开放和 WPA2 个人。现在补上（`20-login.patch`、`WifiNet.patch`、`ShengEthernet.patch`、`package/PadWifiLogin.h`）：
  - 分工和 Mac 一样：系统的 `eapolclient` 在 en0 上做 EAP 登录（账号、密码、证书都在它那里，驱动不经手），把主密钥交给驱动；`wpa_supplicant` 只做之后的四次握手。
  - 关联后就报告链路接通（登录要用），登录完成前只放行 0x888e 帧。收到的登录帧给系统，密钥帧只给 supplicant。第一条握手消息常常比主密钥先到，先存着等密钥。
  - 从反汇编得知的 `eapolclient`（27.3.1）约定：主密钥用请求 3 交来，0x94 字节，长度在 4、cipher 在 8（带 BSSID 为 7，不带为 9）、密钥在 0x10、BSSID 在 0x5c；认证类型 4 表示 WPA2 企业、1 表示 WPA 企业；
    握手完成要由接口的上级（控制器）发 `kIOMessageServicePropertyChange`，它收到后重新要地址。它会降成登录用户运行，而驱动的写请求只许管理员，所以按苹果权限 `com.apple.wlan.authentication` 放行交密钥、扫描、断开三种。
  - 只在信标里写着 802.1X 且没有给密码时启用，其他网络走的路不变。不支持 WPA3 企业 192 位。
- **离线测试**：`python3 scripts/pad_wifi_module.py`（约 5 秒）。supplicant 对假接入点 16 种情形；原版 mac80211 配模拟射频走完一次企业登录（关联、登录帧双向、普通包被拦、交密钥、装密钥、放行、断开），没有内存泄漏。
  Linux 上编译需要的改动在 `90-tests.patch`。上游检出不改，脚本复制一份再打补丁。另有 `tests/pad_wifi_login.cpp`。
- **新的只读接口** `sysctl hw.opd2404_wifi_log`：驱动最近 512 条消息（不含附近网络的名字）。`scripts/tablet/wifi_record.sh` 在平板上每 5 秒存一次，换网络时 SSH 断了也不丢。
- **苹果账号，更早的两次尝试**（12-24，26C62 上）：密码通过（"Successful SRP"），苹果服务器随后要求 `repair`，打开它自己的账户页面，用户点了几下，最后一页的按钮以
  AKAuthenticationError -7003 结束。页面正常加载，本机没有找到失败的步骤。
- 用户说 26C91 上"都正常"（12-25）。

## 升级到 macOS 27.3.1（26C91）（2026-12-25 上午，已刷入）

用户要求，为了 CVE-2026-114015（boringssl 证书校验，12-21 由 27.3.1 修复）。修复在系统文件里，所以系统镜像要换，只换启动区没有用。
- **内核没有变**：两版 `kernelcache` 逐字节比较，只有 UUID 和 `__PRELINK_INFO` 里的编译路径、编号不同，代码、符号、指针全部相同。接口表由
  `scripts/gen_pad_26c91_abi.py` 核对后从 26C62 沿用。公开的比较（ipsw-diffs/macos-27）只列出 WebKit、SafariShared、WebDriver、Anvil、boringssl 等 8 个库有变化。
- **信任清单**：`out/first-boot/base-addon/owner-trust.bundle` 是 26C62 时手工做的，编译脚本不会更新，换系统后改过的程序会被拒绝运行。现在 `scripts/build_base_addon.py`
  每次按 `board.toml` 的版本生成；用它生成 26C62 的清单，和原来的文件完全相同。
- **启动区和系统必须是同一个版本**：内核只认签过名的那份系统。26C62 的启动镜像不能启动 26C91 的系统，反过来也不行，所以这次不能用 `ram-boot.img` 先试。
- `build_first_boot.sh --system` 生成 `userdata-system.img`（启动区加系统，不写数据区）。逐块核对过：只写 0 到 18 GiB，内容和来源一致。
- `scripts/check_first_boot.py` 代替以前放在临时目录里、已经丢失的几个检查脚本。先在已装的 26C62 镜像上验证过。
- 镜像 `out/candidates/20261225-1130-26c91/`（内核 `0cb21aa1efbc`），检查全部通过。
- **结果**：12:01 用户同意后刷入（387 秒），从内部存储启动，用户看到桌面。`sw_vers` 为 27.3.1 / 26C91，WebKit 22626.1.17.11.7，数据区还在（13 GB），存储错误 0，显卡故障 0，
  `tablet_surface_check.sh` 和 `tablet_heap_check.sh` 0 错，没有新的崩溃报告，过期证书的网站被 `curl` 拒绝。启动 3 分钟时负载 93，1 分钟后降到 42，处理器占用不高。
  没有直接测试漏洞本身。网页视频、声音、摄像头、待机、键盘在 26C91 上还没有逐项确认。
- **退回 26C62**：`out/ufs-100g/unixnu-root-26C62.img` 加 `out/known-good/20261225-0010-keep-picture/` 的启动区，用 `build_userdata_image.py --keep-data` 拼成一个镜像刷回去。
  数据区不会自动还原到升级前。

## 亮屏黑一秒、自动重启、按官方格式整理仓库（2026-12-25 凌晨）

**亮屏黑一秒**（用户报告，约 1 秒）。用 `scripts/tablet/screen_on_log.pl 秒数` 在平板上录用户按电源键的过程：
- 面板约 0.25 秒就亮，显示的是 `padBlankForSleep()` 清成黑色的启动缓冲区。macOS 不知道电源键关过屏，亮屏后 8 秒只送来 2 帧，第一帧之前一直是黑的。
- macOS 自己关显示（`pmset displaysleepnow`）再亮时，第一毫秒起就有约 120 帧/秒，没有黑屏。
- 改法：熄屏前用显示控制器的回写抓下当前画面，代替黑色填进启动缓冲区，亮屏马上显示。macOS 自己也关了显示、或期间锁了屏，就仍然是黑色。
  没选的办法：让 macOS 关显示（可能要求输密码）、重新提交旧画面（可能访问已释放的内存）。
- `hw.opd2404_buttons_status` 里 `picture=成功/失败 rc= ms=`。镜像 `out/candidates/20261225-0010-keep-picture/`（内核 `2c38dcae0acf`，参数 948 字节，检查全部通过），
  00:10 从内存启动，用户按电源键熄屏再亮，**确认正常**（计数没有来得及读）。00:20 刷入启动分区（数据未动），从内部存储启动，存储错误 0，显卡故障 0，解压错误 0。
  `fastboot boot` 这次没有等到平板的回应，但平板正常启动了。

**触摸亮屏后约 4 秒才有反应**：面板停下时触摸芯片会发看门狗包，在 `opd2404_gop_asleep()` 变真之前约 180 ms 里数满 4 个，熄屏中白白重新加载一次固件（3.1 秒）；
亮屏 0.5 秒后还要再加载一次（3.1 秒，面板复位后必须做）。前一次可以省掉，还没有改。

**自动重启**：平板时间 07:53:29 日志突然中断，约 13 秒后是新内核，没有 `.panic` 文件，不是看门狗超时。同一刻正在通过 SSH 执行 `ioreg -l -w0`，这条命令之前执行过十几次都正常，
所以没有证实是它引起的。之后又启动过两次，00:10 用 `pad_reader.py` 读记录时崩溃那一格（第 255 块）是空的，原文没有了。

**对照官方文档**（12-25，官方文档自 12-21 起没有改动）：官方检查器在他的 `porting.toml` 上报错。他的 137 条证据里 120 多条没有命令和提交号，或指向不在仓库里的文件，写的也是他那台平板。
现在 `porting.toml` 重写成本机的记录，检查通过；`README.md`、`AGENTS.md`、`proprietary-files.txt` 也换成本机的。他的版本用 `git show upstream/main:文件` 看。
仓库只留 `main`；旧移植的提交 `92abcf8` 在存档目录里。

## 逐项对照他的原版（2026-12-24 夜，22 点）

用户要求：他的能用就换回他的，只留确实修好问题的；闪存和快充打开。以 `83d6ea5` 为准，在 `a1216a2` 之上改。镜像 `out/candidates/20261224-2205-his-original/`（`ram-boot.img` 为 `76c6a1d9…`），22:09 从内存启动；22:22 按用户要求刷入启动分区（数据未动），约 50 秒后可远程连接，多队列和加密自检正常，错误 0。

**换回他的：** 自动刷新率（静止时约每秒升降一次，旧移植 103 量到过）；左右半屏同帧切换（当时查明闪烁另有原因）；键盘触点查询间隔；
Adreno `7bc4d61` 补丁（没有证明修好过什么）；熄屏自动待机的条件和半小时唤醒；处理器断电和最深待机的运行时开关；读屏和注入触摸的诊断代码；
启动记录里“最后两分钟”的循环写入（现在有 SSH，它还一直写闪存）。下面“功耗控制”一节里的自动待机和两个开关因此已不在代码里。
**打开：** UFS 多队列、内联加密、9 V 快充（都是他的默认值）。
**留下：** 视频层；其他分辨率下的指针（104 上画面卡死，`no_route=8828`）；音量；按住电源键时的音量键；视频驱动拿不到供电；视频消息竞争；
HEVC 片源；摄像头颜色和偶尔没有摄像头；蓝牙键盘断线；键盘服务把按键写进日志；窗口按钮花屏；Safari 显卡；没电关机和闲置关屏；
保护套唤醒（旧移植在这台上证实）；电源键唤醒（他的代码缺打开中断这一步是读源码得出的，打开方式在旧移植用过；新代码已在这台上叫醒过一次，见下）。
**仍关着：** 最深待机、USB 对外供电。用户同意的只有闪存和快充。

**上机结果**（22:09–22:18，记录在 `out/logs/his-original-*.txt`）：
- 多队列：4 个队列约 24.5 万次请求，提交数和完成数一直相等，睡醒后也一样，错误 0。`timeouts` 会涨，单队列时也涨，不是读写错误。
- 加密：`verified`，自检 4096/4096 字节一致；真实读写没有用到它。
- 9 V 快充：PD 充电头，约 3 分钟稳定在 8.73 V / 1.87 A（约 16 W），电池充入约 10 W，35–37 °C，电量 86.3 → 89.0 %，没有过热或掉压保护。没测低电量充起和充满后停充。
- 系统睡眠（浅一级）：普通用户 `pmset sleepnow` 就能触发。睡了 180.8 s，用户按一下电源键亮屏（`last_intid=513 pwr_wakes=1 spurious=0`），触摸正常，Wi-Fi 自动连回，显卡无故障。
- 留意：`pmset` 日志里 06:18:03 DarkWake，06:18:13 才 FullWake，隔 10 秒，原因没查，用户没说亮屏慢不慢。
- 没测：待机耗电（用户说先不测）、自己进入待机、保护套唤醒、长时间使用。

**功耗测量**（镜像 `20261224-2150-power`，插着电脑，黑屏闲置，每段 32 s、7 个读数，交替）：核心断电 开 1.61 / 关 1.61 / 开 1.58 / 关 1.61 / 开 1.60 W。看不出差别。
闲置 10 分钟自动关屏在这台上生效（日志 06:02:21）。
**处理器整簇从来没有断过电**（`all8=0`）：黑屏时 cpu7 每 5 s 有 4875 次“太短不能断电”的空闲，约 950 次/s，断电时间约 0%。来源没有证实。
最可疑：`PadVirtualUvc.cpp` 的 `ctrlCompleterLoop()`，队列空时一直 `IOSleep(1)`；虚拟摄像头控制器在 `ioreg` 里是活动的，所以这个线程一直在转，频率也对得上，
但没有证据说明它在 cpu7 上，也没量过去掉它能省多少。证实办法：改成有请求才唤醒，再看 cpu7 的 `skip`。这是他原版的代码，没有改。

读代码得到的：多队列启动时先自检，失败就退回单队列。加密要 `opd2404-ufs-ice-advertise=1` 系统才会用，默认是 0，所以打开后只做自检。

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

**镜像：`out/candidates/20261224-2150-power/`**（内核 `9605d8d2148e`，参数 984 字节）。四项内容检查通过，待机规则模拟 13 项通过。21:52 从内存启动过，进桌面正常。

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

## 与他的 v519 的功能差距（2026-12-24 22:30 后，在刷入的 2205 镜像上远程核对）

用户定的目标：以他的项目为基础，只消除“固件不同”和“不改分区表”带来的问题，可用性做到和他同级。上游没有比 `83d6ea5` 更新的提交。

| 差距 | 原因 | 状态 |
| --- | --- | --- |
| 数据卷只有 34.4 GB，`userdata` 里有 472.3 GB | 数据种子按 32 GiB 格式化，他的按最终大小格式化 | **已扩容**（用户同意，22:30 左右），见下 |
| 编译漏了 `--a750-cp-timestamps` | 我们的脚本没带，他 README 的编译命令有 | 已加进 `build_first_boot.sh`，镜像 `out/candidates/20261224-2230-gpu-times/`，四项检查通过，未上机 |
| 手写笔充电 `opd2404-pencil=0` | 我们关的，涉及充电，先问用户 | 关 |
| USB 口输出 5 V `hw.opd2404_usb_otg` | 我们关的，先问用户 | 用户同意（22:39），`PadPmicGlink.cpp` 恢复成他的原文件 |
| 官方磁吸键盘不能用 | `build_first_boot.sh` 漏了 `--pogo-keyboard`，驱动没启动；旧移植在本机用过同一驱动 | 已加 |
| 最深待机 `deep-sleep=0` | 我们关的，先问用户 | 关 |
| Music 组件 `music-bridge` | 要用从安卓版 Apple Music 取出的库在本机解密受保护的歌曲 | 不做 |

- 扩容：`diskutil apfs resizeContainer <容器> 0`，用 `unixnu` 账号即可（旧移植在本机做过，432 GiB，重启后数据一致）。先查容器号，不要写死。
  扩容前只读检查：`verifyVolume` 正常（退出码 0），`limits` 上限 472261935104。以后全新安装（刷 `userdata.img`）后也要做一次。
- 驱动状态正常：前后摄像头识别、麦克风就绪、光线传感器、振动器、44 路温度、蓝牙、视频解码、触摸。**这只是驱动自己的报告**，摄像头画面、麦克风录音、
  磁吸键盘、手写笔书写、外接显示器都还没有实际试过。
- 系统崩溃记录：`CacheDeleteExtension`（Safari 的缓存清理扩展，断在 `EXService_Subsystem beginUsing:`）反复出现；`modelmanagerd` 超出内存上限被结束。
  都没查出和分区或固件有关，也不知道他那边有没有。WindowServer 的几份是旧镜像的，osascript 的是我们自己的测试。
- 扩容结果：容器 34359738368 → 472261935104，退出码 0，`df` 440 GiB、可用 427 GiB。之后写入 26 GiB 再读回，校验全部一致；`verifyVolume` 正常，
  存储错误 0。扩容后还没有重启过：平板的 `~/.resize-check/` 留了两个文件和校验值，重启后用 `shasum -a 256 -c before.sha` 核对，再删掉。
- 重启核对（22:36，镜像 2230 从内存启动，未刷入）：约 44 秒后可远程连接，数据卷 440 GiB 正常挂载，留下的两个文件校验一致，测试文件已删，存储错误 0，显卡故障 0。
- 显卡计时：Metal 小程序读 `GPUStartTime/GPUEndTime`，计算量 ×4 时约 5 ms → 20 ms，与实际等待时间相差 0.1 ms 以内（首次除外）。没有在旧镜像上测过同样的
  程序，不能说这是新选项带来的变化。`tablet_heap_check.sh 300`：5998 次核对，错误 0。

### 摄像头和麦克风（2026-12-24 22:45，用户报告有问题）

工具 `scripts/tablet_camera_mic.sh 目录`：在平板上以应用 `~/Applications/PadCheck.app` 运行（macOS 会问相机和麦克风权限，用户已允许），前后各拍一张，
统计麦克风断音，不保存录音。重新编译会改变签名，可能要再允许一次。

- **摄像头**：系统收帧正常（4 秒 118/117 帧）。照片偏绿、偏暗、噪点多，屋里约 6 lux。原因在 `PadCamera.cpp`，和固件无关：
  - 自动白平衡只看 8 位整数平均值且要求大于 2；暗处平均值是 1 到 4，所以基本不动。照片里的灰白处需要前摄 R/B ≈ 402-492/390-467，
    后摄 ≈ 600-681/713-753（256 = 1 倍），他的初始值是 320/360。
  - 曝光被限制在 30 帧的帧长内。
  - 改成 `package/PadCameraPicture.h`：10 位精度测光、白平衡一半取平均灰、一半取上面的值；暗光时帧长最多加倍（15 帧/秒，寄存器 0x320e/0x320f，开流时
    先读原值，读不到就不加长）；增益 4 倍以上时四格平均。电脑测试 `tests/pad_camera_picture.cpp`（地址和未定义行为检查通过）。
- **麦克风**：有声音，但 8 秒断 326 次，静音占 11.0 %，最长 705 帧。内核每 480 帧交一次，插件却报输入安全偏移 192 帧，系统读得太早，缺的填 0。
  改为输入 1440 帧（`PAD_AUDIO_IN_SAFETY_OFFSET_FRAMES`），输出不变。
- 镜像 `out/candidates/20261224-2250-keyboard-camera/`（内核 `c118953f80f6`）：键盘、USB 供电、麦克风、摄像头、显卡计时。四项检查通过，设备树里 `opd2404-pogo-keyboard`=1，
  未上机。上机要看：键盘和触控板；插 U 盘；插回充电器还能不能充；`tablet_camera_mic.sh` 的照片和断音数（之前 326 次）；`camera_status` 的 `frame=` 不为 0。
- **2250 上机结果（22:52 从内存启动，未刷入）**，同一间屋、同样位置，远程测：
  - 摄像头：前后照片不再偏绿，亮度正常，暗处可见，仍有些噪点；后摄白平衡 499/711，帧长 3200 → 6220 行，约 16 帧/秒（暗光时预期如此）。
    明亮环境没有测。前摄画面按他的设计左右镜像，照片里的字是反的。
  - 麦克风：8 秒断音 326 次 → 1 次，这 1 次是开始录音时的 0.14 秒（6688 帧）；`in_miss` 852 → 10。实际录音的听感没有确认。
  - 键盘：`attach=1`，触控板 905 次触摸、4 次点击，错误 0；按键当时还没人按。电量 99 %。
  - USB：`usb_otg=1`；接外设和插回充电器都还没有测。存储错误 0，显卡故障 0。
- **用户确认（22:58）：打字、插 U 盘、插回充电器、录音都正常，同意刷入。** 23:00 刷入启动分区（数据未动），36 秒后可远程连接，键盘 `attach=1`，存储错误 0，显卡故障 0。
- 和他相比还剩：手写笔充电（关）、最深待机（关）、保护套唤醒、外接显示器、明亮环境的摄像头、长时间使用，都没有试过。

### Photo Booth 前置照片有黑块、音量偏小（2026-12-24 23:10，用户报告）

- **黑块**：经用户同意看了他拍的两张。前置那张上半部全黑，沿整图对角线切开，边缘是 16×4 小块；后置那张完整，只是碰巧赶上。与旧移植 67/68 查明的是同一个问题
  （旧 `HANDOFF.md` “视频颜色、拍照黑块”）：程序只等 `waitUntilScheduled` 就读 IOSurface，UniXNU 的 `IOSurfaceLock` 不等 GPU。
  换回 breezeczz 的驱动时没有带上旧修复；他的驱动只对 WindowServer 和 replayd 等待。与摄像头驱动、`PadCameraPicture.h` 无关。
  - 补丁 `patches/native-metal/surface-read-after-scheduled.patch`，条件与旧修复相同：写过 IOSurface、没有送显、不是 WindowServer，就等 GPU 画完。
  - 测试 `scripts/tablet_surface_check.sh [平板上的驱动]`。平板上实测 `scheduled`：已装的驱动 2016 张里 2016 张不完整，新驱动 1596 张 0 张。
    `heap_check` 两种设置各 3023 次核对，0 错。新驱动 cdhash `8f2cc8b5…`。
  - 不在覆盖范围：画完只 `commit`，或只等另一个空的命令缓冲（`scheduled-empty`），仍然读不全。如果照片还有黑块，先查这两种。
- **音量**：功放寄存器与原厂 `mixer_paths.xml` 的 `Music` 档一致。原厂扬声器曲线（`my_product/etc/default_volume_tables.xml`，160 格）：31 % -28.5、50 % -19、
  75 % -8、100 % 0 dB；我们 -30.2、-15.9、-4、0 dB，不比原厂低。原厂在曲线之后还有杜比处理，增益在二进制里，**没有读到数值**。
  - 改法 `drivers/PadAudioHal/PadAudioLoudness.h`，只作用于扬声器：50 % 以上 +6 dB，往下逐渐减到 0（最低音量用户确认过合适），带限幅器。+6 dB 是估计值，听感由用户定。
    电脑测试 `tests/pad_audio_loudness.c`：不超过上限，满音量正弦失真 0.37 %。
  - 原厂设置文件在 `.cache/stock-audio/`（不提交），用 OTA 包里的 `odm`、`my_product` 解出。
- 镜像 `out/candidates/20261224-2315-photo-volume/`（上面两项，其余同 2250）：检查通过，23:16 从内存启动，**未刷入**。系统里装上的驱动实测 `scheduled` 1382 张 0 不完整，
  `heap_check` 3023 次 0 错，显卡故障 0，存储错误 0。Photo Booth 实拍和音量听感待用户确认。换驱动后 `check_diag.py` 里的 cdhash 要跟着改。
- **用户确认（23:22）：拍照和音量都正常，同意刷入。** 23:24 刷入启动分区（数据未动），36 秒后可远程连接，驱动 cdhash `8f2cc8b5…`，存储错误 0，显卡故障 0。

### 待机和保护套唤醒（2026-12-24 23:45，刷入的 2315 镜像上实测，用户合套、开套）

记录工具：`scripts/tablet/standby_log.sh 秒数`（复制到平板上用普通用户跑，每 5 秒一行，时间断开处就是睡眠）。平板时间比本地慢 16 小时。

**实测结果：自动待机和保护套唤醒，他的原版就能用。**
- 07:35:36 合上套子，5 秒内熄屏。07:37:10 `UserIsActive` 到期，07:37:45 macOS 自己关显示，07:37:51 `Idle Sleep`。从合套到入睡约 2 分 15 秒。
- 睡了 415.3 s，`hall_wakes=1 last_intid=240 unarmed=0`。开套后 DarkWake 和 FullWake 都在 07:44:48，同一秒；用户说正常亮屏。
- 之后 `errs=0 poison=0/0/0`，显卡故障 0，触摸 `resumes=1 resume_errors=0`，Wi-Fi 自动连回。
- 耗电：425 s 用掉 17.1 mAh，约 145 mA、0.6 W（含入睡前和醒来后的几秒，仍是浅一级，`aosd=0 cxsd=0`）。只有一次、时间短，电量计一格就有约 1 mAh，只当粗略值。

**查到并改了的（镜像 `out/candidates/20261224-2350-standby/`，静态检查全部通过，还没有在平板上验证）：**
1. 睡着后再合套子也会唤醒：`sleepShouldWake()` 对霍尔的任何变化都答“醒”。改为只有开套（raw=1）才醒，合套只记下新状态。
2. 电源键唤醒后约 10 秒才全亮（06:18:03 DarkWake，06:18:13 FullWake）：macOS 先黑屏醒，`kIOMessageSystemHasPoweredOn` 要等到有人要求亮屏才发给驱动，而 `PadSleep.cpp` 正是等它才亮屏。
   开套快，是因为 `PadSensors.cpp` 自己请求亮屏。现在电源键和套子唤醒都由 `PadPowerButton.cpp` 立即请求亮屏。
3. 待机中没人看电量：`power-guard` 睡眠时不运行。现在它按电量设置 `hw.opd2404_sleep_wake_after`（按 1 W 估算到 5 % 的时间，15 分钟到 24 小时），到点黑屏醒来检查，
   电量空时先挡住 120 秒睡眠，连看 4 次再关机。按内核源码核对：定时醒来不亮屏，约 30 秒后可以再睡；看门狗在 `sleepRestore()` 恢复。
4. 插着充电器时不自动待机（`caffeinate -i`）：充电驱动靠它自己的线程限制电流和温度，睡眠时不运行。手动选“睡眠”不受此限制，**插着充电器时手动睡眠是否安全没有查清**。

测试：`bash tests/power_guard.sh`（假电池，不碰真系统）。

**最深待机仍然关着**：他的代码里没有找到先让 UFS 休眠的步骤。
