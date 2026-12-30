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

After rebuilding vendor, check actual writable nodes and Power HAL errors.
The kernel uses a DVFSRC stub, so no DRAM increase can be inferred from
the requested floor. Compare app launch time, SystemUI FrameTimeline and
frequency traces over repeated taps and a ten-minute run, recording
thermal status and checking that floors return to idle after boosts expire.
