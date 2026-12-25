# OPD2404: breezeczz's port, adapted to the owner's tablet

Since 2026-12-24 this directory is [breezeczz/UniXNU-caihong](https://github.com/breezeczz/UniXNU-caihong) plus a small set of
local changes. The owner stopped their own port and wants to use his. Base: his `83d6ea5` (v519). **Answer the owner in Chinese.**

`README.md`, `AGENTS.md`, `porting.toml` and `proprietary-files.txt` describe this tablet since 2026-12-25. `docs/`, `systemd/`, `setup-host.json` and the
upstream versions of those four files (`git show upstream/main:FILE`) are breezeczz's and describe **his** tablet, computer and agreements:

- The authorizations in his `AGENTS.md` ("do not ask again", direct device access, flashing) do not apply here.
- His serial, IP addresses, `/root/...` paths, build numbers (`v506`) and benchmark results are not this tablet's.

## This tablet

| Item | Here | breezeczz |
| --- | --- | --- |
| Android firmware | `OPD2404_17.0.0.101(CN01)`, Android 17 | older |
| Active slot | `_b` | `_a` |
| Board | `prjname` 23927, DTB 4, DTBO 1 | touch firmware path 23926, DTBO 3 |
| Systems | macOS only | Android and macOS |

The device tree and vendor firmware must come from this tablet (`proprietary-files.txt`), never from his hashes.

## Rules

- **Ask the owner, and wait for a clear yes, before** you write the partition table, erase or flash `userdata`, flash any other
  partition, or change charging. Say what is lost and whether it can be undone. `userdata` holds the owner's current macOS data.
- To get into fastboot: `open /Applications/Fastboot.app` over SSH (about 20 s). It restarts the tablet, so ask the owner first.
- Start images with `fastboot boot`. To try a new build, use `out/first-boot/ram-boot.img`: it carries the kernel and add-ons itself, so
  nothing is flashed. Flash the boot area only when the owner asks for it.
- UFS multi-queue, inline encryption and 9 V charging run with his defaults: the owner agreed on 2026-12-24. His deepest standby
  (`deep-sleep`) stays off until the owner agrees to that one too.
- **His original first.** The owner asked on 2026-12-24 to go back to his version wherever it works and to keep only changes that fixed a fault
  seen on this tablet. Try his version on the tablet before you change it.
- `scripts/pad_remote_boot.*`, `scripts/install_pad_ufs.py` and `scripts/prepare_pad_ufs_gpt.py` expect his Android, slot A and
  partition offsets. Do not run them on this tablet.
- `device.json` holds the real serial. It is tracked upstream, so it is marked `skip-worktree` here. Never commit it. `origin` is a
  public repository.
- Do not mark anything as verified on hardware, and do not write a record that claims it, unless it was observed on this tablet.
- Commit or push only when the owner asks.

## Layout

| Path | Content |
| --- | --- |
| branch `main` | This port, the only branch. |
| `upstream/main` | breezeczz. Pushing to it is disabled. |
| `../../caihong-macos-archive-20261224/` | The complete old workspace: code with uncommitted work, images, logs, `HANDOFF.md`. **Do not change or delete it.** Its images still boot this tablet (107 is the one the owner confirmed). |
| `../inputs/backup/opd2404-stock/` | Stock partition backup, including both GPT copies. Do not delete. |
| `../inputs/firmware/`, `../inputs/gpu-firmware/v17.0.0.101/` | Vendor files from this tablet's firmware. |
| `../UniXNU`, `../references` | Shared sources and other ports. |
| `private/env.sh` | Run `source private/env.sh` before a build. |

The stock OTA package is `~/Downloads/平板 Pro/17.0.0.101/1+padpro17.0.0.101cn.zip` (SHA-256
`7967a35b47ffd70605fb3ff03bb12366c77de2f57accf2574b3aa8584440b005`). Only read it. The owner may delete it at any time.

## Local changes

- **No partition table change.** The owner rejected his `unixnu-boot`, `unixnu-root` and `unixnu-data` partitions. All three live
  in the stock `userdata` at fixed offsets: boot at 0, root at 1 GiB, data at 18 GiB.
  - `build_pad_source_storage.py`: the kernel cuts `userdata` into these ranges.
  - `PadProbeResetDxe.c`: the firmware accepts the stock `userdata` entry (number 14) as the boot volume.
  - `scripts/build_userdata_image.py`: joins the three images into one sparse image.
- The data image is formatted at 32 GiB. On 2026-12-24 the volume on the tablet was grown to the whole range (472 GB, the owner agreed), online and as
  `unixnu`: `diskutil apfs resizeContainer <container of /System/Volumes/Data> 0`. Do it again after every `fastboot flash userdata userdata.img`.
- Never run `fastboot flash partition`. This tablet's bootloader calls its erase function on the whole storage unit before it
  writes a new table (read from the code of the stock `abl_b`), which would also remove `persist` and the other partitions there.
- `scripts/*.py`: his serial is replaced by `bound_serial("adb")`, which reads `device.json`.
- **Apple 账号/iCloud 身份与系统名**（2026-12-26 用户在平板上确认 iCloud 登录成功）：ADT 沿用 profile 的 Mac17,11 根身份；`scripts/pad_adt_identity.py` 在 `private/opd2404-apple-identity.json` 保存每台平板自己的 10 位序列号和 17 位 MLB，并写入 V3 NVRAM 的 MLB/ROM；ECID、IOPlatformUUID、Wi-Fi/蓝牙地址和 Keychain 不变（`unique-chip-id` 没改）。Apple GSA 对 `X-MMe-Client-Info` 里的 `<macOS;...>` 返回 503，所以附加包带 `coreos/SystemVersion.plist` 和 `.SystemVersionPlatform.plist`（ProductName 改 `Mac OS X`，BuildID 现在固定为 26C91 的，换版本要更新），内核 `patches/xnu/opd2404-os-name-view.patch` 把 `/private/var/ngpu/coreos` 只读 union 到 `/System/Library/CoreServices` 与 `/System/Volumes/Preboot/Cryptexes/OS/System/Library/CoreServices`。已刷入启动区并验证从内部存储启动（`out/known-good/20261225-2356-icloud-osname2/`）。不要删除身份文件和 `adi.pb.old` 备份。
- Another macOS build: `scripts/build_first_boot.sh --system` makes `userdata-system.img` (boot volume and macOS, the data stays). The kernel starts only the
  system it was signed for, so boot volume and system must be of one build. `scripts/build_base_addon.py` renews Apple's trust lists for the build in
  `board.toml`; without that, changed programs are refused. After every build: `python3 scripts/check_first_boot.py`.
- `scripts/build_first_boot.sh`: builds everything for the first boot. `--kernel-arg` and `--edge-scheduler` were added to
  `build_pad_storage_payload.py` for it, and `build_pad_display.py` supplies stand-ins for the modules that build leaves out.
- `PadAdsp.cpp`, `PadAdspFirmware.*`: from the old port. They start the audio DSP, which battery level, charging and speakers need, with
  the firmware read from the tablet's own `modem_b`.
- `scripts/build_ram_boot.py`, `PAD_RAM_PAYLOAD`, `PadInitrdDxe.c`: the image for a start without flashing. Header version 3.
- `PadAudioPlugIn.c`: volume range -63.5 dB instead of -36 dB and half level at first; the owner found his too loud and this one right.
- `board.toml`: `-v` and `vc-text=1` removed. They slowed the boot of this tablet to minutes.
- **Do not break what the old port had working.** breezeczz's project stays the base, and the owner allows parts of the old port (said on
  2026-12-24). What they reject is new faults, above all in things that already worked. Before you add or remove a local change, look in the
  archive's `HANDOFF.md` for whether the owner had confirmed it there. What was removed is listed in `HANDOFF.md`.
- Metal bundle: breezeczz's (his script, his v505 source `1328cea` in `.cache/pad-metal-linux/native-metal`), as the owner asked on 2026-12-24, with
  `patches/native-metal/shader-writes-before-render-target.patch`, `patches/mesa/opd2404-a7xx-ir3-quirks.patch` and
  `patches/native-metal/caihong-cache-revision.patch`. Drop the first patch when the driver has the fix. To try a new driver without a restart:
  `HEAP_CHECK_DRIVER` in `scripts/tablet_heap_check.sh`.
- `patches/native-metal/surface-read-after-scheduled.patch`: a program that draws a picture and reads it at once gets all of it. Without it Photo Booth saves
  pictures with black parts. The old port had this fix; keep it whenever the driver changes. Test: `scripts/tablet_surface_check.sh`.
- `patches/native-metal/opengl-depth-once.patch`: OpenGL's depth was converted twice on macOS, so neighbouring layers of a Firefox page tied and
  flickered. Test: `scripts/tablet_gl_depth_check.sh [BUNDLE]`. Drop it when the driver has the fix.
- `patches/native-metal/hdr-movie-formats.patch`: HDR movies (many 4K videos of web sites) were black, because the driver did not know the two pixel formats macOS reads
  them in. Test: `scripts/tablet_hdr_check.sh [BUNDLE]`. Drop it when the driver has the fix.
- `patches/iris33/opd2404-guest-surfaces.patch`: a movie that is played again no longer keeps 150 MB (4K) each time in the decoding service. Since the image
  `20261225-2236-movie-jump` it also gives back the pictures of a jump after about two seconds, and AV1 is no longer drained at a stop (it lost 50 pictures). Firefox itself holds up to 5.9 GB of pictures for some seconds while one jumps again and again. Test: `scripts/tablet_movie_jump.sh MOVIE`.
- `patches/xnu/opd2404-exec-firmlink-path.patch`: programs that LaunchServices starts as `/System/Volumes/Data/Applications/...` run as `/Applications/...`, as
  on a Mac. Without it Firefox's web processes cannot read their own files and end after a second.
- `patches/xnu/upstream-macos-gpu-bundles-sandbox-map.patch`: official UniXNU patch (2026-12-21), unchanged. Our UniXNU is older than it. Apple's sandbox
  rules do not let `com.apple.WebKit.GPU` load a driver from `/Library/GPUBundles`, so Safari drew without the GPU. The patch skips that one check
  for the driver's own protected files; the code signature is still checked. Off with `gpu-bundle-mmap=0`. Drop it when `sources/UniXNU` has it.
- Taken from the old port on 2026-12-24 (list with reasons in `HANDOFF.md`): power votes that free their slot, two `patches/iris33/` fixes,
  no volume keys while power is held, the Bluetooth keyboard link, pointer at other resolutions, camera colours and port power, `package/power-guard/` (shuts down at an empty battery, screen off when idle),
  Its USB host work was left out: his v519 has one that worked on his tablet. USB devices get 5 V with his default since the owner agreed on 2026-12-24.
- `PadUfsBootTrace.inc`: his restart of the tablet after 60 s without Wi-Fi is off (`resetWithoutWifi`).
- Panel colour data (`PadDpuColor.inc` needs it) comes from this tablet's `vendor.img`: `../inputs/firmware/display/`. Never commit it.
- Never wait with interrupts off: this kernel panics after 500 us of it (the old port had that check switched off on its command line).
- `build_first_boot.sh` ends with his `stage_pad_dualmode.py` (keyboard cover service, NVRAM size, the policy of a Mac for programs).
- `unixnu-absentd` (UniXNU's own, built by his `build_pad_absentd.py`, added with `stage_pad_dualmode.py --absentd`): takes the place of `mobileactivationd` and
  `cryptexd`, which UniXNU's kernel refuses to start (`deny-exec`). Without it launchd tries again every 10 s. On the tablet AMFI kills it at once (launch constraint) and launchd then
  removes both services, which has the same effect: no retries, clients are refused at once. Its crash reports at every start are normal.
- **Never add `seputil` to `deny-exec`**: the system does not start without it (boot task `data-protection`). `prngseedd` uses it too and ends every 10 s for want of a
  Secure Enclave; that stays as it is. `launchctl disable` does not stop it either (`HANDOFF.md`).
- `PadLastReset.inc`, `PadPowerLog.h` (test `tests/pad_power_log.cpp`): `hw.opd2404_last_reset`, why the tablet started again. It holds the power chip's own log of the
  last starts (only read; in words and as raw bytes) and the panic text of the last session. The panic record is marked as read (`PADBTPAN` becomes `PADBTPA0`) and
  stays readable with `pad_reader.py`. A restart forced with the power key empties the chip's log: it then begins with `power-was-gone`.
- `package/startup/` (root, once at every start; test `tests/startup.sh`): adds that value to `/private/var/log/unixnu-last-reset.log`.
- `package/fastboot-app/` (Fastboot.app), `PadFastboot.inc`: one tap restarts the tablet into fastboot. The app counts down 5 s, sets `hw.opd2404_restart_to_fastboot`
  (administrators, holds ten minutes) and asks macOS for an ordinary restart; the kernel writes the mark in its last step. `startup.sh` installs each version once.
- `package/remote-login/`, `scripts/tablet_ssh.sh`: SSH with the key `.cache/ssh/tablet` only (never commit it). Works when the tablet and
  the computer reach each other on the network.
- `PadTouchGpio.inc`: accepts this tablet's touch firmware (0x1d, his is 0x1e). `evidence/opd2404-touch-transport.json` names the file.
- `scripts/pad_reader.py`: reads the boot record over USB, see below.
- Movies in web pages. WindowServer gives a movie to the display as a layer of its own and resends a refused frame forever, so one refused
  layer froze the whole screen:
  - `PadDpuPlanes.h` (`fitVideo`), `PadDpuVideo.inc`: accept the software decoder's surfaces, whose plane sizes overlap, and odd crops.
    Movies may be enlarged 8 times (4 before), enough for 360p on the whole screen.
  - `PadDpuScanout.inc`: a movie layer that still cannot be shown is left out (black area) instead of refusing the frame. The boot record
    line `video-layer` counts these and gives the reason. The same goes for a movie turned in a way the display cannot do.
  - `build_pad_wifi_addon.py --video-firmware`: puts the tablet's `vpu33_4v.mbn` into the image. Without it every hardware decode fails
    (`fw_rc=-2` in the record; `rpmh=7` there is normal).
- `drivers/PadVideoService/`, `patches/xnu/opd2404-video-plugin-view.patch`: hardware video decoding for programs in a sandbox (Firefox, Chromium, App Store).
  VideoToolbox's decoding service uses our decoder only when it is asked for by name; the plug-in does that. It must appear in `/System/Library/Video/Plug-Ins`:
  from `/Library/Video/Plug-Ins` only what Apple signed is taken, without a message. Test: `scripts/tablet_sandbox_decode.sh`.
  Works on the tablet (2026-12-25, Firefox and a sandboxed test, all four codecs). The first start of that image ended in a restart after
  about 40 s without a panic text; the second did not, and nothing repeated it. Cause open; installed at the owner's wish (`HANDOFF.md`).
- `PadAudioLoudness.h`: up to 6 dB more for the speakers, with a limiter, in place of the gain Android's Dolby adds. Test: `tests/pad_audio_loudness.c`.
- `PadAudioPlugIn.c` also keeps the volume over a restart. Its input waits 1440 frames instead of 192: the microphone had gaps.
- `PadCameraPicture.h` replaces his picture conversion, exposure and white balance (green, dark and noisy pictures in a dim room). Test:
  `tests/pad_camera_picture.cpp`. `scripts/tablet_camera_mic.sh DIRECTORY` takes a picture with each camera and counts the gaps of the microphone; it needs the
  owner's permission on the screen. Look at the pictures only for this purpose and never commit them.

- `PadDpuScanout.inc` (`padBlankForSleep`), `PadDpuVblank.inc`, `PadLegacyDisplay.cpp`: the picture is kept when the power key, the cover or `power-guard`
  turns the screen off, and shown at once when it is on again. macOS does not know that the panel was off and sends no new frame, so the screen
  stayed black for about a second. Black remains when macOS turned its display off itself or the session was locked meanwhile.
  `picture=kept/failed` in `hw.opd2404_buttons_status`. The owner confirmed it on 2026-12-25.

- `patches/wifi/module/`, applied by `scripts/pad_wifi_module.py` to a copy of sheng's pinned `Ath12kWifi` (never edit the checkout):
  - `10-open-after-wpa.patch`: an open network can be joined after an encrypted one.
  - `20-login.patch`, `PadWifiLogin.h`: WPA/WPA2 Enterprise. macOS's `eapolclient` logs in over en0 and gives the driver the master key, wpa_supplicant does
    the key handshake. Active only when the beacon asks for 802.1X. Seen on the tablet on 2026-12-25 with a WPA2 network (PEAP). Tests, 5 s, no hardware: `python3 scripts/pad_wifi_module.py`.
- `hw.opd2404_wifi_log`: the driver's last 512 messages. `scripts/tablet/wifi_record.sh` keeps them on the tablet while SSH is cut by a change of network.

Keep local changes small so that his updates merge easily: `git fetch upstream && git merge upstream/main`. The four files named at the top stay ours in
a conflict; read his changes to them first.

## Steps for a change

From the official [porting records](https://unixnu.com/porting/records) and [device repository](https://unixnu.com/porting/device-repository) pages:

1. Read the area in `porting.toml`, `HANDOFF.md` and the official page of the area.
2. Change the code, run the matching file in `tests/`, then `source private/env.sh; bash scripts/build_first_boot.sh --kernel` (3 minutes) and `python3 scripts/check_first_boot.py`.
3. Keep the images in `out/candidates/DATE-NAME/` with their SHA-256 and try them with `fastboot boot ram-boot.img`. Flash only when the owner asks.
4. Put what was seen into the findings or evidence of the area: `device` evidence only for results on this tablet, with the command and the full commit.
   The checker asks this of every area that owns a changed file. The process goes into `HANDOFF.md`.
5. Commit, then run both checks:
   `python3 ../UniXNU/scripts/porting-record.py check --device .` and the same with `--base <last published commit>`.

## Build inputs

He does not publish his base images or source versions. These versions accept all of his edits:

| Source | Version |
| --- | --- |
| `sources/UniXNU` | `429d337c` (own clone; the shared `../UniXNU` is newer and does not fit) |
| `sources/UniXNU-sheng` | `cf36bb5d`, with its pinned submodules |
| Adreno740 | `0bd6c5e` (`2962e28`, named in his `porting.toml`, is too old) |

Files for the tablet: `out/first-boot/carrier/boot.img` (`fastboot boot`) and `out/first-boot/userdata.img`
(`fastboot flash userdata`, erases all macOS data on the tablet). They belong together. The
carrier is built with `--no-charger-adsp`; the default firmware build cannot boot from internal storage.

## State on the tablet (2026-12-24)

How each point was found, and the test images, are in `HANDOFF.md`. **Read it before you work on an open problem. Write investigation notes
there, not here**; this file keeps only rules, differences and current conclusions.

- **Goal set by the owner on 2026-12-24:** as usable as his v519 on his tablet. Fix what differs because of the firmware and the kept partition table.
  The list of differences is in `HANDOFF.md`.
- **Installed since 2026-12-26 00:19:** `out/known-good/20261225-2356-icloud-osname2/` (Apple/iCloud login: Mac17,11 identity, V3 NVRAM, AuthKit `Mac OS X` SystemVersion override) on macOS 27.3.1 (26C91). Before it `20261225-2236-movie-jump/` (jumps in 4K movies), `20261225-2214-hdr-fastboot3/` (HDR movies, Fastboot.app), `20261225-2039-sandbox-video/` (hardware video decoding for programs in a sandbox), `20261225-2011-startup4/` (records why the tablet restarted; go back to it if the tablet restarts by itself), `20261225-1359-absentd/` (Firefox, the stand-in for blocked services),
  `20261225-1246-wifi-login/` (open and WPA Enterprise networks) and, for CVE-2026-114015, `20261225-1130-26c91/`. The `userdata-boot.img` of these fits this system only; the images named below belong to 26C62 and need its system back first (`HANDOFF.md`).
- **Before that, on 26C62:** `out/known-good/20261225-0010-keep-picture/`: his defaults for UFS multi-queue, encryption, 9 V charging and USB power, plus
  the magnetic keyboard, camera, microphone, Photo Booth and speaker level fixes, the standby changes and the kept picture. To install a boot area: `fastboot flash userdata userdata-boot.img` (root
  and data stay), then `fastboot boot boot.img`. Earlier ones, kept to go back: `20261224-2315-photo-volume`, `20261224-2250-keyboard-camera`, `20261224-2205-his-original`, `20261224-2129-safari-gpu`.
- **Works, seen by the owner:** Photo Booth pictures, speaker level, magnetic keyboard, USB devices, charging after them, microphone, desktop, touch, Wi-Fi, battery level, 5 V charging, speakers, Bluetooth (kind of device not said), screen
  off and on with the power key, web video, window buttons, the control bar of bilibili movies in Safari.
- Tests for the last two: `scripts/tablet_heap_check.sh`; `scripts/tablet_web_probe.sh` (a page in a window of its own, what WebKit draws and what
  the screen shows) and `scripts/tablet/web_layers.html` with `scripts/show_web_layers.py`. Test touch with a finger, not with mouse events:
  the owner has no mouse or keyboard, and macOS enlarges controls only for touch.
- **Power** (measurements and open points in `HANDOFF.md`, tool `scripts/tablet_power.sh`):
  - Idle cores losing their power, system sleep and its timing are his. macOS decides when to sleep.
  - `deep-sleep=0`: his deepest standby takes the main supply away while the storage link still runs. No step that stops the link first
    was found in his code.
  - Standby on its own and waking with the cover work with his code (23:37 to 23:44, on battery: asleep about 2 minutes after the cover was closed,
    awake in the second it was opened, about 0.6 W). Tool: `scripts/tablet/standby_log.sh`.
  - Installed, but not yet tried on the tablet: closing the cover over a sleeping tablet no longer wakes it; the power
    key turns the screen on at once (10 s before); `power-guard` has the kernel wake the tablet with a dark screen to look at the battery, and
    keeps it awake while a charger is connected, because the charging driver does not run in sleep. Test: `tests/power_guard.sh`.
  - `PadSleep.cpp`: the cover's interrupt target is at bit 8 on this chip, and the power key's interrupt (INTID 513) has to be turned on; both
    from the old port, where they woke this tablet. The power key did so here too (22:18, sleep of 181 s); the cover too (23:44).
- **Open: a sudden restart** on 2026-12-24 (07:53:29 on the tablet's clock), in the moment `ioreg -l -w0` ran over SSH. The panic text was gone two starts later. Do not run the full
  `ioreg -l`; `ioreg -r -c CLASS -d1` is fine. The restart on 2026-12-25 at 14:36:29 was probably the owner
  entering fastboot (`HANDOFF.md`). The kernel's crash slot (block 255 of the record) survives a start but not a flash of the boot area: read the record before you flash.
- Touch answers about 4 s after the screen is turned on: the controller needs its firmware again. One of the two loads is useless, see `HANDOFF.md`.
- On the tablet call `/usr/bin/log`, not `log`: zsh has a builtin of that name.
- **Not a fault of the tablet:** some web page elements do not load because the network blocks their hosts.
- **Not confirmed:** colours and full screen of movies, the saved volume, Bluetooth audio, long use, low battery (macOS
  does not power off at 0 %, note from the old port), power use in a long standby, sleep chosen by hand with a charger connected.
- Needed settings, all in `scripts/build_first_boot.sh`:
  - `offline-key-events=1 aks=1 aks-sls=3`: his key store service. Without it widgets and the keychain fail.
  - `acm_fastsim=1`: without it the boot stays at the Apple logo.
  - `--dpu-scanout 2 --dpu-vblank --panel-120hz`: without them the screen goes black.
  - `--dpu-commit-active --dpu-fence-gate`: his frame queue, and finished frames passed on from the GPU thread. Image 107 had both.
  - The A750 Metal bundle with `--gpu-stock-dvfs`.
- The kernel command line must stay below 1000 bytes and is nearly full: to add an argument, drop one.
- The account is `unixnu` with the default password of the UniXNU documentation (`../UniXNU/docs/devices/index.md`). Never type it for the
  owner; run nothing as root on the tablet without asking.
- After the screen was off, his v519 may ask for the login password (`aks-screen-lock`, on by default).
- A computer's USB port gives about 4 W, less than the tablet uses while it starts, so the level can fall there.
- The system stays awake (`sleep-disabled = 1` in `board.toml`) and macOS never turns the screen off on its own (`opd2404-keepawake`);
  `package/power-guard/` does it after the time set in System Settings (seen on the tablet: 10 minutes).

## Reading a boot record

The owner does not take photos of the screen. The kernel writes a record of the first 160 seconds to the
end of the boot area. With the tablet in fastboot:

- `python3 scripts/pad_reader.py start` starts the stock Linux kernel from memory, with all storage read-only, and connects by USB in about 8 s.
- `... trace DIRECTORY` saves the record, `... run 'COMMAND'` runs a shell command, `... fastboot` returns the tablet to fastboot.
- `... build --ndk DIR --busybox FILE` builds `out/pad-reader/boot.img`. It contains vendor files: never commit it. It must stay header
  version 3: with version 4 the bootloader takes the ramdisk of `init_boot` instead.

## Documentation

Official: [porting steps](https://unixnu.com/porting/steps), [driver adaptation](https://unixnu.com/porting/drivers). The same pages are in `../UniXNU/docs/porting`; on
2026-12-25 they were identical to the published ones.
