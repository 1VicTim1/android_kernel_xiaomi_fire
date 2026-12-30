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
