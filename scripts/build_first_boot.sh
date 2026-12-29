#!/bin/bash
# Build the first-boot files of the macOS-only installation. Host only; writes to no device.
# Results: out/first-boot/carrier/boot.img (fastboot boot) and one of these for `fastboot flash userdata`:
#   userdata.img         everything, erases the data on the tablet. Only without an option: 16 GB, and needed for a new installation only.
#   userdata-system.img  with --system: boot volume and macOS itself, for another macOS build. The data stays.
#   userdata-boot.img    always: the boot volume. macOS and the data stay.
# UNIXNU_PAD_AWDL=1 before the command: AirDrop. Another Wi-Fi module (software AWDL) and awdl=1; the normal build does not contain it.
# The native display needs evidence/direct-ufs-gop-device.json from a real boot of this tablet.
set -euo pipefail
cd "$(dirname "$0")/.."
source private/env.sh
AWDL_KERNEL= AWDL_ARG=
[ "${UNIXNU_PAD_AWDL:-0}" != 1 ] || { AWDL_KERNEL=--awdl; AWDL_ARG="--kernel-arg awdl=1"; }
export PATH="$UNIXNU_TOOLCHAIN/bin:$PATH"
python3 scripts/check_source_pins.py
# The colour calibration of the panel from this tablet's vendor partition (/etc/display). prepare_pad_dpu.py expects this file name, and
# PadDpuColor.inc does not compile without it.
cp ../inputs/firmware/display/qdcm_calib_data_Dual_dsi_csot_nt36532_video_mode_panel_with_DSC.json out/android-qdcm-nt36532.json
if [ "${1:-}" = "" ]; then
    python3 scripts/build_pad_firmware_probe.py --header-version 4 --output out/first-boot/carrier/boot.img \
        --ufs-boot --ufs-ready-fix --ufs-read-check --ufs-fat-check --handoff-watchdog boot --keep-firmware-display \
        --claim-scanout-clocks --claim-scanout-supplies --no-charger-adsp
    python3 scripts/build_pad_firmware_probe.py --header-version 4 --output out/first-boot/ram-carrier/boot.img \
        --ufs-boot --ufs-ready-fix --ufs-read-check --ufs-fat-check --handoff-watchdog boot --keep-firmware-display \
        --claim-scanout-clocks --claim-scanout-supplies --no-charger-adsp --ram-payload
fi
# --kernel and --system keep the firmware, --payload-only also keeps the kernel. The firmware must match no kernel in particular.
if [ "${1:-}" != --payload-only ]; then
    ADRENO=.cache/pad-metal-linux/adreno740-0bd6c5e
    # --dpu-commit-active: the frame queue with hw.opd2404_dpu_reuse_layout (docs/caihong-dpu.md). Without it every frame programs the whole
    # display pipeline again.
    # --dpu-fence-gate: a frame whose drawing has finished goes to the display from the GPU thread.
    # --a750-cp-timestamps: the GPU times of the Metal performance display come from it.
    # shellcheck disable=SC2086
    python3 scripts/build_pad_storage_kernel.py $AWDL_KERNEL --direct-ufs --edge-scheduler --gop-display --dpu-commit-active --dpu-fence-gate --a750-graphics \
        --a750-cp-timestamps --a750-upstream $ADRENO --iris33 --wifi-stack --bluetooth
fi
# The Metal driver: breezeczz's v505 source (branch pr/v505-compute-ssbo-reorder-and-batch-lut of breezeczz/NativeMetal) plus
# patches/native-metal/shader-writes-before-render-target.patch. Without it old pictures come back in memory that is used again, which garbled
# the window buttons while they grow under a finger.
METAL=out/gpu-a750-inputs/linux-native-metal-r3
# The shader compiler in it needs patches/mesa/opd2404-a7xx-ir3-quirks.patch (three hardware faults of the Adreno 7xx). The revision
# string of the shader cache does not name that patch, so patches/native-metal/ changes it: the tablet must not reuse older shaders.
WORK=$PWD/.cache/pad-metal-linux
MESA=$WORK/upstream-20261126-stage/.cache/mesa-work
if ! grep -q flat_ei_quirk $MESA/src/freedreno/common/freedreno_dev_info.h; then
    git -C $MESA apply $PWD/patches/mesa/opd2404-a7xx-ir3-quirks.patch
    PATH=$WORK/mesa-venv/bin:$PATH ninja -C $WORK/r3-mesa-macos27 $(python3 -c "import sys; sys.path.insert(0, 'scripts')
from build_pad_native_metal_r3 import MESA_COMPILER_LIBS; print(*MESA_COMPILER_LIBS)")
    rm -f $METAL/plugin-build.json
fi
if ! grep -q ir3quirks $WORK/native-metal/cpp/air-to-nir/src/air_to_nir_cabi.cpp; then
    git -C $WORK/native-metal apply $PWD/patches/native-metal/caihong-cache-revision.patch
    rm -f $METAL/plugin-build.json
fi
if ! grep -q split_off_outside $WORK/native-metal/rust/metal-plan/src/sync.rs; then
    git -C $WORK/native-metal apply $PWD/patches/native-metal/shader-writes-before-render-target.patch
    rm -f $METAL/plugin-build.json
fi
# Pictures that Photo Booth saves were black where the GPU had not drawn yet.
if ! grep -q 'Photo Booth stills' $WORK/native-metal/objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm; then
    git -C $WORK/native-metal apply $PWD/patches/native-metal/surface-read-after-scheduled.patch
    rm -f $METAL/plugin-build.json
fi
# Firefox: neighbouring layers of a page had the same depth, because OpenGL's depth was converted twice.
if ! grep -q nm_v2_gl_clip_depth $WORK/native-metal/objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm; then
    git -C $WORK/native-metal apply $PWD/patches/native-metal/opengl-depth-once.patch
    rm -f $METAL/plugin-build.json
fi
# HDR movies (most 4K videos of web sites) were black: macOS reads them in two pixel formats the driver did not know.
if ! grep -q nm_v2_is_rgb_420_2plane $WORK/native-metal/objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm; then
    git -C $WORK/native-metal apply $PWD/patches/native-metal/hdr-movie-formats.patch
    rm -f $METAL/plugin-build.json
fi
[ -f $METAL/plugin-build.json ] || python3 scripts/build_pad_native_metal_r3.py --source .cache/pad-metal-linux/native-metal
python3 scripts/build_pad_coverd.py
# Takes the place of mobileactivationd and cryptexd, which the kernel does not start (deny-exec): launchd then stops trying.
# Never add seputil (prngseedd): launchd needs it for the "data-protection" step of every start and panics without it.
python3 scripts/build_pad_absentd.py
python3 scripts/build_base_addon.py
# The boot shim plus the Wi-Fi firmware, the network service and the CoreAudio plug-in for the speakers.
python3 scripts/build_pad_audio_hal.py
# Hardware video decoding for programs in a sandbox (Firefox, Chromium, apps from the App Store).
python3 scripts/build_pad_video_service.py
# Fastboot.app: one tap restarts the tablet into fastboot.
python3 scripts/build_pad_fastboot_app.py
python3 scripts/build_pad_wifi_addon.py --firmware ../inputs/firmware/wifi --metal out/first-boot/base-addon/runtime.json --stock-amss \
    --ssh-key .cache/ssh/tablet.pub --audio-hal out/power-caihong/audio-hal --video-service out/power-caihong/video-service \
    --fastboot-app out/power-caihong/fastboot-app \
    --video-firmware ../inputs/firmware/video/vpu33_4v.mbn --output out/first-boot/wireless
# Without --stay-in-macos nothing feeds the firmware's 32 second watchdog and every boot ends in a reset.
# UFS multi-queue, inline encryption and 9 V charging are on by default, as the owner agreed. deep-sleep=0: system
# sleep keeps the main supply on, because nothing stops the storage link before it goes. Ask the owner before removing it.
# WindowServer aborts without a Metal device. --gpu-stock-dvfs is required: without it the GPU firmware refuses the clock table.
# offline-key-events, aks and aks-sls start the AppleKeyStoreState service (porting.toml, keystore-state). Without it every program is told
# that the device is locked: desktop widgets refuse to load and the keychain stores nothing. opd2404-a750-smmu-observe=1 is already the
# default together with the GPU; leaving it out makes room on the command line.
# Without --dpu-scanout 2 the display refuses every frame of more than one layer (desktop plus pointer) and WindowServer hangs. The
# three display options belong together.
# --pogo-keyboard: without it the driver of the official magnetic keyboard never starts.
python3 scripts/build_pad_storage_payload.py --direct-ufs --edge-scheduler --cpu-count 8 --graphics-console-trace \
    --stay-in-macos --panic-screen \
    --dpu-scanout 2 --dpu-vblank --panel-120hz --touch-transport --pogo-keyboard \
    --a750-graphics --gpu-stock-dvfs --a750-metal-runtime out/first-boot/wireless/build.json --wifi-pcie 4 --kernel-arg apfs-boot-shim=1 \
    --kernel-arg opd2404-pencil=0 --kernel-arg deep-sleep=0 $AWDL_ARG \
    --kernel-arg acm_fastsim=1 --kernel-arg offline-key-events=1 --kernel-arg aks=1 --kernel-arg aks-sls=3 \
    --drop-kernel-arg serial=3 --drop-kernel-arg opd2404-a750-smmu-observe=1 \
    --drop-kernel-arg armcpu-diagnostics=1 --drop-kernel-arg opd2404-page-diag=1 --drop-kernel-arg opd2404-scanout-capture=1
# Last assembly step: the Metal driver, the keyboard cover service, the larger NVRAM and the policy of a Mac (not an iPad) for programs.
STAGED=out/first-boot/staged
rm -rf $STAGED out/first-boot/stage-parent
mkdir -p out/first-boot/stage-parent
python3 - <<'EOF'
import json, os
from pathlib import Path
record = json.loads(Path("evidence/direct-ufs-graphics-console-trace-build.json").read_text())
record.setdefault("charger_profile", {})
parent = Path("out/first-boot/stage-parent")
os.link(record["boot"], parent / "boot.fat")
(parent / "payload-build.json").write_text(json.dumps(record, indent=2) + "\n")
EOF
python3 scripts/stage_pad_dualmode.py --parent $PWD/out/first-boot/stage-parent --coverd $PWD/out/power-caihong/coverd \
    --absentd $PWD/out/power-caihong/absentd \
    --gpu-bundle $PWD/$METAL --output $PWD/$STAGED
case "${1:-}" in
    "") python3 scripts/build_userdata_image.py --boot $STAGED/boot.fat ;;
    --system) python3 scripts/build_userdata_image.py --boot $STAGED/boot.fat --keep-data --output out/first-boot/userdata-system.img ;;
esac
# For later boots: replaces only the boot volume, root and data on the tablet stay.
python3 scripts/build_userdata_image.py --boot $STAGED/boot.fat --boot-only --output out/first-boot/userdata-boot.img
# The same kernel and add-ons in one image for `fastboot boot`, to try a build without flashing the boot volume.
python3 scripts/build_ram_boot.py --fat $STAGED/boot.fat
