# Fire fingerprint boot loop on crDroid 17.0

The Dec 30 log contains 28 system_server FingerprintHandler crashes.
The Xiaomi service failed every module lookup, advertised POWER_BUTTON
and returned EX_ILLEGAL_STATE during createSession for startup cleanup.

Vendor d8afd7e installs fingerprint.fpc.so and fingerprint.goodix.so.
libhardware looks for fingerprint.<class>.<variant>.so. Ship default
aliases alongside the originals. At registration, retry opening the
side sensor before publishing it. If discovery still fails, report an
empty list for that registration. Fingerprint unlock may remain unavailable
until a reboot after the underlying failure is fixed.

From the ROM root after the usual fire lunch, run

    bash device/xiaomi/fire/patches/fire-hardware/apply.sh
    m bootimage vendorimage -j8
    ls -l "$ANDROID_PRODUCT_OUT"/vendor/lib64/hw/fingerprint*.so

Check both default links and their targets. Test the matching vendor
and boot builds. Verify sys.boot_completed reaches 1, system_server PID
stays stable, and logcat shows an opened fingerprint HAL. Test enrollment,
unlock after sleep and a cold reboot. If detection fails, collect logcat
with the module lookup codes, vendor file list and SELinux denials.

Checked fresh, previously patched and repeated application against
hardware/xiaomi 88ddc61 and vendor d8afd7e target files. Full ROM build
and device verification are pending.

## Restoring the build server

The MT6768 overlay edit from the server reproduces device.mk blob
7b741a6 on base 131620297. It is included alongside the fingerprint
packages. Do not reapply fire-overlay-backup.patch.

The previous ~/rebuild is preserved as tools/rebuild with automatic
log/cache directory creation and a JOBS override (default 128). It needs
a synced crDroid 13 tree at ~/fire-build/crdroid13, the fire-touch-6.12
branch in kernel/xiaomi/fire, device-fire-17.0 in device/xiaomi/fire,
the matching vendor and hardware repositories and /usr/bin/ccache.
After restoring the sources and other ROM patches, run from the ROM root

    bash device/xiaomi/fire/patches/fire-hardware/apply.sh &&
    JOBS=8 bash device/xiaomi/fire/tools/rebuild

Adjust JOBS to the available CPU and memory. Outputs are boot.img and
vendor.img under out/target/product/fire. The wrapper passed bash -n.
The recovered tree has not been rebuilt on a replacement server.

## Power hint ordering on 6.12

libperfmgr FileNode::Update picks the first active value in array order.
Keep the strongest minimum first (lower index means faster on GED).
Simulated concurrent LAUNCH and INTERACTION now selects LAUNCH for both
uclamp nodes, GPU boost and DRAM. All individual actions, timeouts and
idle defaults are unchanged. init.cgroup.rc selects schedutil on both
clusters, matching the kernel config. This build has no sugov_ext.

## Experimental 6.12 video and gaming configuration

Pair fire-vdec-fpsgo-17.0 with the kernel branch fire-vdec-6.12-wip.
Use kernel/fire_defconfig and rebuild both boot and vendor. The 6.12
configuration builds FPSGO V3 in. Do not load a 6.6 fpsgo.ko. The V1
decoder requires the userspace VCU service. Protected video is unsupported.

Lineage libperfmgr handles the standard AIDL Power HAL modes. The separate
MediaTek HIDL stub does not provide proprietary gaming policy. This setup
does not add another IPower service or enable new ADPF sessions.
The Fire DVFSRC devfreq driver accepts a minimum in Hz. Its screen-on
vote may already request the highest DRAM step. Check actual frequencies
before attributing any improvement to a hint.

Run python3 tools/check-fire-power.py to simulate overlapping modes.
Run bash tools/check-fire-game.sh on an ADB host. Wait five seconds,
launch a recognized game, then return home after 15 seconds. Compare the
two Power HAL dumps and sampled floors. GAME requests 25 percent minimum
utilization for top-app. GAME_LOADING requests 50 percent, CPU floors
of 1500/1710 MHz and GED index 22 for up to three seconds. LAUNCH may
temporarily override these values. Verify release after all votes expire.
Missing dump entries or inaccessible nodes require investigation. Compare
FrameTimeline, thermal status and battery drain over identical 10-minute
runs. The profile simulation cannot measure frame times or verify writes.

## Fire USB DMA follow-up

The prebuilt Android DT table contains one FDT at offset 64. Replaced
only swiotlb=noforce in /chosen/bootargs with equal-length whitespace.
Decompiling both embedded FDTs confirmed the rest of the tree is identical.
The ROM config has ZONE_DMA32, SWIOTLB and SWIOTLB_DYNAMIC enabled. Let
arm64 allocate bounce memory when RAM extends beyond the DMA limit.
This has a RAM cost shared across devices. The MUSB mask remains 32 bits.

Rebuild boot with this DTB. Check the live command line for a bootloader
override and kernel logs for software IO TLB allocation and MUSB DMA
overflow. Repeat large ADB transfers and compare hashes. Test fastbootd
stage separately without flashing. The previous successful stage test did
not test writes or identify the recovery kernel.

## LITTLE policy selection

MT6768 and 6768_v7 use 1700000 kHz for the early boot floor, LAUNCH
and DISPLAY_CHANGE. Only a policy0 cpuinfo_max_freq of 1800000 selects
powerhint-g75.json via libinit before Power HAL startup. Missing or
unreadable sysfs falls back to 1700000. Neither profile caps CPU frequency.
The Soong rule derives the G75 file from the common JSON. Run
python3 tools/check-fire-power.py to compare both configurations.

Include updated libinit in the ROM for automatic G75 selection. On older
systems without the new init code the base profile still works. Verify
getprop vendor.powerhal.config and policy0/cpuinfo_max_freq on the device.
Both profile tests and a host selection test passed. ROM packaging and
on-device startup have yet to be verified.
