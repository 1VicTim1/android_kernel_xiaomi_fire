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
a synced crDroid 13 tree at ~/fire-build/crdroid13, the 6.12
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

Pair device-fire-17.0 with the kernel branch 6.12.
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

## Lineage Power HAL, MTKPower and FPSGO

Use kernel branch 6.12 and device-fire-17.0. The independent 6.12-GKI
branch retains the staged module port. Previous work is under archive/
tags. GitLab kernel ca830942b and device 17.0 b6697af65 were already
ancestors. Do not mix in the 16.0-gki product.

From a synced crDroid 17.0 tree with vendor/xiaomi/fire d8afd7e and
hardware/mediatek lineage-24.0, install curl and patchelf. From the ROM
root, before building, run the following after normal environment setup
and lunch for lineage_fire userdebug.

    bash device/xiaomi/fire/patches/fire-hardware/apply.sh
    m -j8 libgui libmtkperf_client vendor.mediatek.hardware.mtkpower@1.2-service.fire
    m -j8 bacon

The patch helper also runs from patches/apply-patches.sh. It fetches
only the 64-bit OS2.0.209.0.VMXMIXM libpowerhal.so from gadgetn1k's
GitLab dump at 289bed2a, checks its pinned SHA-256, caches the original
and applies the same tinyxml2-hos2 dependency fix as extract-files.py.
For offline preparation set FIRE_POWERHAL_SOURCE to the original ELF.
Keep local vendor binaries out of commits. Use a clean product output
when switching services. The old boot/vendor-only rebuild misses system
and possibly system_ext. Inspect the final package for obsolete init rc
files and the old stub executable before device testing.

Lineage libperfmgr is the only android.hardware.power.IPower/default.
The combined Xiaomi service also registers IPower and is excluded.
The Fire HIDL 1.2 IMtkPower and IMtkPerf service derives from Lineage
hardware/mediatek 18ef5b3 and directly uses the OS2 backend for locks,
scenario requests, app state and system information. The two optional
callback registration APIs return EOPNOTSUPP. No independent MTK AIDL
V2 server is advertised. Clients requiring AIDL only need separate work.
The vendor perf client has HIDL fallback. Direct requests containing
Lineage's foreground/top-app uclamp floors or GED margin are rejected
to avoid competing writers. These nodes also stay out of MTK scenarios.

Lineage GAME changes vendor.fire.fpsgo. MTKPower votes for resource
0x02004300 while active and releases on exit. This is a global composer
gate during GAME, not a per-PID allowlist. GAME_LOADING remains a separate
timed request that depends on Android or the game signaling loading.
No permanent CPU or GPU floor was added. libgui sends buffer events for
app UIDs through the existing MediaTek proc_perfmgr policy. EGL is used
as the SurfaceFlinger queue heuristic. Offscreen EGL producers may also
match. The client uses the cached buffer ID and the 40-byte ioctl ABI.

Validation performed outside a full Android checkout

* Applied the hardware patch set twice to clean target files. Parsed BP
  files with bpfmt and verified no duplicate XML control paths or empty
  MTK scenarios. The power profile tests passed for both CPU variants.
* Generated HIDL 1.2 and Android Power V2 NDK headers, compiled the
  service objects for arm64, linked relocatably and checked all seven
  backend exports. Compiled Client.cpp and the isolated FPSGO helper
  with NDK r26 for arm and arm64. Full Soong linking, SELinux compilation,
  VINTF compatibility and handset performance remain unverified.

Hardware acceptance on a matching userdebug ROM

    adb shell getprop init.svc.vendor.fire-mtkpower
    adb shell service list | grep android.hardware.power.IPower
    adb shell lshal | grep -E 'IMtkPower|IMtkPerf'
    bash device/xiaomi/fire/tools/check-fire-game.sh
    adb logcat -b all -d | grep -E 'GAME FPSGO|MTKPower backend|FPSGO open|FPSGO ioctl|avc: denied|CANNOT LINK'

Start at home, launch a recognized game and return home within the
30-second capture. Expect a single platform service, running MTKPower,
a positive acquire handle, composer control 0/1/0 and a release. Check
render threads and frame times in a repeatable scene. Restricted shell
access to sysfs is inconclusive. Use a permitted userdebug trace to
verify actual frame processing and DRAM requests. Check screen off/on,
audio, camera, thermals and idle floors. No FPS gain is established yet.

### USB input budget (crDroid 17.0)
Run device/xiaomi/fire/patches/apply-patches.sh before building. The
system/core healthd patch reads usb/current_max and usb/voltage_max for
Fire USB. Missing limits give no estimate. Rebuild boot and vendor with
the new kernel and Health service. Check dumpsys battery against usb/uevent.
A type 5 laptop at a 500 mA limit should report 500000 and 5000000,
even when battery/current_now is negative. These are nominal limits.

### Updating fire and heat builds
Re-run bash device/xiaomi/fire/patches/apply-patches.sh from the ROM root.
The helper recognizes the older fire-only display and USB patches. Build
and install the ROM including services.jar, SystemUI, Health and boot.
The lock screen marks USB input limits separately from actual battery draw.

Check AOD from an unlocked app, the PIN prompt and the lock screen.
Verify the clock, authentication on wake and rapid sleep/wake cancellation.
With double tap enabled, check /sys/touchpanel/wake_status after 80 seconds
in DOZE. Expect armed=1 and irq_wake=1 away from the proximity sensor.
Verify a covered call does not arm wake gestures.
