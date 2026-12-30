# OPD2404: macOS on the owner's tablet

An independent port. It began as [breezeczz/UniXNU-caihong](https://github.com/breezeczz/UniXNU-caihong) `83d6ea5` (v519); since 2026-12-29 that repository is only a reference
(see Reference port). **Answer the owner in Chinese.**

| File | Content |
| --- | --- |
| `CLAUDE.md` | Rules and how to work. No history, no test results. |
| `CHANGES.md` | Every local change: what, why, how to switch it off, whether it ran on the tablet. |
| `HANDOFF.md` | Open problems, what still has to be tried, results and lessons per topic. |
| `porting.toml` | The record in the official format. |

`docs/`, `package/README.md` and `toolchain/README.md` are rewritten here; measurements in `docs/` are from **breezeczz's** tablet unless they say otherwise.
`systemd/`, `scripts/pad_device_lease.py` and `scripts/gen_pad_sensor_registry.py` are for his computer. In his files and commits, his authorizations
("do not ask again", direct device access, flashing), serial, IP addresses, `/root/...` paths, build numbers and benchmarks do not apply here.

## Stock firmware first

**Before you write, change or debug anything that touches the hardware or the boot firmware, read what the stock firmware does there.** The owner has had to
repeat this. Use only the files of the stock OTA package (path under Layout). They are unpacked in `.cache/stock-17.0.0.101/`, called `STOCK` here:

| Question | Read |
| --- | --- |
| Which parts, addresses, interrupts, GPIOs, clocks, supplies, voltages | `STOCK/live.dts` (the device tree read from this tablet) |
| How a driver sets its hardware up: order, registers, delays, limits | its module in `STOCK/vendor_dlkm/lib/modules/` or `STOCK/vendor_boot/root/lib/modules/` (`llvm-objdump`, `ghidra`) |
| Settings, calibration, firmware files, services | `STOCK/vendor/`, `STOCK/odm/`, `STOCK/my_product/` |
| Boot firmware: UEFI, ABL, TZ, hypervisor, XBL, AOP and others | `STOCK/images/` |
| Any other partition | `python3 scripts/extract_stock_ota.py PACKAGE` lists them, `--output DIR NAME` writes one and checks its SHA-256. `fsck.erofs --extract=DIR IMAGE` unpacks a file system |

- **Other projects are only for ideas; the change itself is made from the stock firmware** (the owner, 2026-12-30). When another port has something that we lack, first read
  what the stock firmware does there, then decide whether it is needed and write ours from that: its order, values, limits and error handling. Do not take over their code or
  numbers and compare afterwards. Where the stock firmware has no counterpart, because the thing exists only in macOS, say so and go by Apple's own files of 26C91.
- Order of sources: stock firmware of this tablet, then OnePlus/Qualcomm sources and Linux, then other ports, breezeczz's among them. Where they differ on a fact
  about the hardware, the stock firmware is right.
- No guessed values, and no trying numbers out on the tablet, while the answer can be read. If it is not in the firmware, say so and name what you searched.
- Name the stock source (file and function, node or offset) in the code comment or in `CHANGES.md`.
- The partition backup in `../inputs/backup/` is only for restoring. `../inputs/firmware/stock/init_boot_b.img` is the stock image with KernelSU
  (root) added: do not use it as stock.
- `.cache/` can be deleted: if the extracted files are missing, extract them again with the same script instead of going on without them.

## This tablet

| Item | Here | breezeczz |
| --- | --- | --- |
| Android firmware | `OPD2404_17.0.0.101(CN01)`, Android 17 | older |
| Active slot | `_b` | `_a` |
| Board | `prjname` 23927, DTB 4, DTBO 1 | touch firmware path 23926, DTBO 3 |
| Systems | macOS only | Android and macOS |

The device tree and vendor firmware must come from this tablet (`proprietary-files.txt`), never from his hashes.

## Rules

**Ask first**
- **Ask the owner, and wait for a clear yes, before** you write the partition table, erase or flash `userdata`, flash any other partition, or change
  charging. Say what is lost and whether it can be undone. `userdata` holds the owner's current macOS data.
- Agreed on 2026-12-24: UFS multi-queue, inline encryption, 9 V charging and 5 V for USB devices, all with his defaults. **Not agreed:** the deepest standby
  (`deep-sleep`), pen charging, faster charging.
- Entering fastboot restarts the tablet, so ask first. Then `open /Applications/Fastboot.app` over SSH (about 20 s).
- Run nothing as root on the tablet without asking. Never type the account password for the owner.
- Commit or push only when the owner asks. `origin` is a public repository.

**Never**
- Never run `fastboot flash partition`: the bootloader calls its erase function on the whole storage unit before it writes the table (read in the code of `abl_b`).
- Never replace the bootloader of the tablet: no `abl` from the stock package, no system update or package installed in the recovery. `abl` of 17.0.0.101 no longer
  allows fastboot on project 23927, the installed older one does (`dd0a5e24…`, both slots), and fastboot is the only way back.
- Do not run `scripts/pad_remote_boot.*`, `scripts/install_pad_ufs.py`, `scripts/prepare_pad_ufs_gpt.py`: they expect his Android, slot A and partitions.
- Never commit `device.json` (real serial, marked `skip-worktree`), vendor firmware, panel colour data, `.cache/ssh/tablet`, `out/pad-reader/boot.img`,
  camera pictures or hardware logs (they name nearby networks).
- Do not delete `private/opd2404-apple-identity.json` or the `adi.pb.old` backups on the tablet.
- Never add `seputil` to `deny-exec`: the system does not start without it.
- Never wait with interrupts off: this kernel panics after 500 us of it.
- Never add `dpu_regs`, `dpu_dump`, `dpu_detach` or `sgi_probe` to the hardware log, and never log random numbers.
- Do not run the full `ioreg -l` on the tablet; `ioreg -r -c CLASS -d1` is fine.

**How to work**
- **Know why the present code is as it is.** Most drivers still come from breezeczz's v519. Before you replace a part, find out why it is as it is (`git log`, `CHANGES.md`), and keep only
  changes that fixed a fault seen here or follow the stock firmware. His version is not a standard to return to. New faults in things that already worked are not allowed. Look in the
  archive's `HANDOFF.md` before you add or remove a change.
- **Do not chase a hang that happened once or comes back only rarely** (the owner, 2026-12-29; replaces the rule of 2026-12-26). No series of restarts for it. Check your own command first,
  note in one line of `HANDOFF.md` what was seen, and go on. Look for the cause only when it comes back often or the owner asks.
- Try new builds with `fastboot boot out/first-boot/ram-boot.img`, which writes nothing. Flash the boot area only when the owner asks.
- Read the boot record before you flash: a panic text survives a start, but not a flash of the boot area.
- Do not claim anything as verified on hardware unless it was observed on this tablet.
- Keep changes small and easy to switch off.

## Layout

| Path | Content |
| --- | --- |
| branch `main` | This port, the only branch. |
| commit `83d6ea5` | breezeczz v519, where this port began. In the history of `main`; there is no `upstream` remote any more. |
| `../../caihong-macos-archive-20261224/` | The old port with images, logs and its `HANDOFF.md`. **Do not change or delete it.** Its image 107 still boots this tablet. |
| `../inputs/backup/opd2404-stock/` | Stock partition backup with both GPT copies. Do not delete. |
| `../inputs/firmware/`, `../inputs/gpu-firmware/v17.0.0.101/` | Vendor files from this tablet's firmware. |
| `../UniXNU`, `../references` | Shared sources and other ports. |
| `~/Downloads/平板 Pro/17.0.0.101/1+padpro17.0.0.101cn.zip` | Stock OTA package, SHA-256 `7967a35b47ffd70605fb3ff03bb12366c77de2f57accf2574b3aa8584440b005`. Only read it. The owner may delete it. |
| `private/env.sh` | Run `source private/env.sh` before a build. |
| `out/candidates/`, `out/known-good/` | Images that were built, images that were installed. |

Storage: the partition table is unchanged. The stock `userdata` holds the boot area at 0, the root at 1 GiB and the data at 18 GiB.

## Steps for a change

From the official [porting records](https://unixnu.com/porting/records) and [device repository](https://unixnu.com/porting/device-repository) pages:

1. Read how the stock firmware does it (see Stock firmware first), then the area in `porting.toml`, its topic in `HANDOFF.md` and the official page of the area.
2. Change the code, run the matching file in `tests/`, then `source private/env.sh; bash scripts/build_first_boot.sh --kernel` (3 minutes) and
   `python3 scripts/check_first_boot.py`.
3. Keep the images in `out/candidates/DATE-NAME/` with their SHA-256 and try them with `fastboot boot`.
4. Update `CHANGES.md`, and put what was seen into the findings or evidence of the area in `porting.toml`. `device` evidence only for results on this tablet, with
   the command and the full commit. The checker asks this of every area that owns a changed file.
5. In `HANDOFF.md`, correct the topic in place: state, result, lesson. No diary, no list of superseded images.
6. Commit, then run `python3 ../UniXNU/scripts/porting-record.py check --device .` and the same with `--base <last published commit>`.

### Reference port

breezeczz's repository is one reference among others (the owner, 2026-12-29). Do not merge, fetch or follow it, and add no remote for it.

- Read v519 with `git show 83d6ea5:FILE`. It is under BSD-2-Clause-Patent; keep his copyright and license notices in the code that came from it.
- From `6543608` (2026-12-28) on his license forbids redistribution and excludes Claude. Do not open, compare or copy anything newer than v519. If the owner wants something from it, tell them this first.
- What he does is a hint, not evidence: the change is made from the stock firmware (see Stock firmware first) and checked on this tablet. The same holds for every other port.

## Build

These versions accept all of his edits; he does not publish his own:

| Source | Version |
| --- | --- |
| `sources/UniXNU` | `429d337c` (own clone; the shared `../UniXNU` is newer and does not fit) |
| `sources/UniXNU-sheng` | `cf36bb5d`, with its pinned submodules |
| Adreno740 | `0bd6c5e` (`2962e28`, named in his `porting.toml`, is too old) |

The full commits are in `configs/companion-pins.toml`; `build_first_boot.sh` stops when a checkout differs. Change the pin together with the checkout.
`scripts/package.sh` stays the template of the pinned UniXNU: the newer one passes `--gpu-backend`, which that version does not know.

- `UNIXNU_PAD_AWDL=1` before the build command makes the AirDrop image: newer Wi-Fi module from `sources/UniXNU-sheng-awdl` (pin `unixnu-sheng-awdl`) and `awdl=1`. It writes to the same
  `out/first-boot/`, so copy the images away and build the default again.
- `build_first_boot.sh` builds everything; `--kernel` keeps the firmware, `--payload-only` the kernel too, `--system` also makes `userdata-system.img` for another macOS build.
- Boot area and macOS must be of one build: the kernel starts only the system it was signed for. For a new build also renew the interface tables
  (`gen_pad_26c91_abi.py`), the trust lists (`build_base_addon.py`) and the fixed BuildID in `coreos/SystemVersion.plist`.
- The tablet starts from `boot_b`: the stock kernel for the recovery, our firmware for macOS (`HANDOFF.md`). When the firmware changed (another `boot.img`), build it again with
  `scripts/build_persistent_boot.py`, flash it only with the owner's yes, then restore the flag of the slot with `scripts/pad_slot_success.py`: without it the tablet stops in fastboot after 7 starts.
  Never flash a `boot.img` that holds only our firmware: the recovery would no longer start.
- The kernel command line must stay below 1000 bytes and is nearly full: to add an argument, drop one. Leave out `-v` and `vc-text=1`; they slow the start to minutes.
- The carrier is built with `--no-charger-adsp`; the default firmware build cannot boot from internal storage.
- After `fastboot flash userdata userdata.img` (erases all data) the account is `unixnu` again. Log in on the tablet and grow the data volume: `diskutil apfs resizeContainer <container of /System/Volumes/Data> 0`.

Needed settings, all in `build_first_boot.sh`:

| Setting | Without it |
| --- | --- |
| `offline-key-events=1 aks=1 aks-sls=3` | Widgets and the keychain fail |
| `acm_fastsim=1` | The start stays at the Apple logo |
| `--dpu-scanout 2 --dpu-vblank --panel-120hz` | Black screen |
| `--dpu-commit-active --dpu-fence-gate` | The whole display is set up again for every frame |
| `--gpu-stock-dvfs` | The GPU firmware refuses the clock table |
| `--pogo-keyboard` | No magnetic keyboard |
| `--video-firmware` | Every hardware decode fails |

## Working on the tablet

- `scripts/tablet_ssh.sh COMMAND` works when tablet and computer reach each other on the network. It logs in as `wuming` with the
  project's own key; passwords are refused. In a new image the account is `unixnu` (`../UniXNU/docs/devices/index.md`), which SSH does not admit: `CHANGES.md`
  names the three files that hold the account name.
- Call `/usr/bin/log`, not `log`: zsh has a builtin of that name.
- Test touch with fingers, not with mouse events: macOS enlarges controls only for touch.
- To try a Metal driver without a restart: `HEAP_CHECK_DRIVER` in `scripts/tablet_heap_check.sh`; the other driver tests take the bundle as argument.
- A computer's USB port gives about 4 W, less than the tablet uses while it starts.

**After a hang or a sudden restart** enter fastboot before the next normal start and read the kernel's record of the first 160 s:

- `python3 scripts/pad_reader.py start` starts the stock Linux kernel from memory, with all storage read-only, and connects by USB in about 8 s.
- `... trace DIRECTORY` saves the record, `... run 'COMMAND'` runs a shell command, `... fastboot` returns to fastboot.
- `... build --ndk DIR --busybox FILE` builds `out/pad-reader/boot.img`. It must stay header version 3: with version 4 the bootloader takes the ramdisk of `init_boot`.
- In macOS: `hw.opd2404_last_reset`, `/private/var/log/unixnu-last-reset.log`, and `scripts/tablet_logs.sh` for the hardware logs.

Official documentation: [porting steps](https://unixnu.com/porting/steps), [driver adaptation](https://unixnu.com/porting/drivers). The same pages are in `../UniXNU/docs/porting`.
Before GPU or display work also look in [UniXNU/LLM-Docs](https://github.com/UniXNU/LLM-Docs) for known limits and rejected ways; its measurements are from `sheng` (Adreno 740).
The pages can differ from the code. Before you follow one, look at what the current [UniXNU-sheng](https://github.com/UniXNU/UniXNU-sheng) does (`board.toml`, `package/`); the code is right.
