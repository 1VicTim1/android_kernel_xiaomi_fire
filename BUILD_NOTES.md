# Fire 6.12 monolithic — FT8725, panel 0d

Base: GitLab gadgetn1k/android-kernel-xiaomi-fire-6-12 main 760867cb7.
The WIP commit reports dead touch at boot. Earlier idle failures are a
separate symptom. See the expdb findings below. The new probe fallback still needs hardware testing.

## Reference

MoonL1ght-Team/android_device_xiaomi_fire-kernel branch 17.0, kernel 6.6.58.
In vendor_dlkm/fts_8720.ko, fts_ts_probe sets mode 0 and 8 bits before
spi_setup without replacing max_speed_hz. The inspected dtbo.img overlay
shares the Novatek/FTS node, reset GPIO 22, IRQ GPIO 2, 9600000 Hz.
In vendor_ramdisk/spi-mt65xx.ko, mtk_spi_prepare_transfer skips setup
when CFG0[31:16] is nonzero. Otherwise it encodes 2*sck_time - 1.
The FTS recovery worker checks D0 and boot ID before reload in both trees.
The read retry count (3) and delay (150 us) agree. This comparison does
not establish runtime pin state, panel selection or clock on a given phone.

## Recommended build for touch testing

Use the same ROM and device configuration as the last bootable build.
Build only the boot image if the matching Android tree is available.
From the ROM root the checkout belongs at kernel/xiaomi/fire. Set these
in the active device BoardConfig for the monolithic build:

    TARGET_KERNEL_SOURCE := kernel/xiaomi/fire
    TARGET_KERNEL_CONFIG := gki_defconfig fire_6_12.config
    BOARD_KERNEL_IMAGE_NAME := Image.lz4

The .config name is a tracked symlink to fire_6_12.fragment for Lineage
kernel.mk versions that filter fragments by extension. Check the source
build is selected and no prebuilt override is active. After the usual
envsetup and lunch, run `m bootimage`. Check the generated kernel .config
for the same options as the standalone build. Retain the matching DTB,
DTBO, ramdisk, vendor firmware and signing configuration. The device tree
is external and this ROM target was not built in this workspace.

For a standalone build on Linux x86-64, the helper searches parent
directories for the ROM prebuilts tree. A checkout under kernel/xiaomi/fire
does not require lunch for this helper. For a separate checkout, export
ANDROID_BUILD_TOP=/absolute/path/to/crdroid13. The preferred Clang and Rust
releases are read from build.config.constants (r536225 and 1.82.0.p2).
Other installed versions may be selected if these are absent. Check the
versions printed at startup. Tools missing from the ROM must be supplied
by the host. For Debian/Ubuntu the common host dependencies include
build-essential, bc, flex, bison, libssl-dev, zlib1g-dev, libelf-dev,
libdw-dev, lz4 and dwarves. Rust needs its matching library sources and
bindgen needs libclang. The helper checks tool availability before merging
the configuration. Expected VT, ZRAM and RFKILL redefinitions reflect
deliberate overrides in fire_6_12.fragment.

From the kernel root use:

    JOBS=4 ./scripts/build-fire.sh check
    JOBS=4 ./scripts/build-fire.sh image

Use FIRE_OUT to select a dedicated output directory (default ../out-fire-6.12).
The image target produces arch/arm64/boot/Image.lz4 under that directory.
It must be packaged into a matching boot.img before use. Do not write
Image.lz4 directly to boot. Start with no extra FireTouch cmdline switches.
The fixed spi66 test bypasses the new fallback.

## Build check

Use an arm64 kernel build environment with LLVM 19, Rust, bindgen, lld,
flex, bison, lz4, libelf and OpenSSL development headers. The driver check
used Clang 19.1.7, rustc 1.85.1 with rust-src and bindgen 0.71.1. In this workspace
source /workspace/env.sh first. From the repository root run

    export ARCH=arm64 LLVM=1 LLVM_IAS=1
    out=/workspace/lab-touch-build
    mkdir -p "$out"
    bash scripts/kconfig/merge_config.sh -m -O "$out" arch/arm64/configs/gki_defconfig fire_6_12.fragment
    make O="$out" -j6 olddefconfig
    grep -E '^CONFIG_(SPI_MT65XX|FIRE_TOUCHSCREEN_FT8720|EXTRA_FIRMWARE)=' "$out/.config"
    make O="$out" -j6 drivers/spi/spi-mt65xx.o drivers/mtk-vendor/drivers/input/touchscreen/focaltech_FT8720/

Both drivers built in (=y), EXTRA_FIRMWARE empty. Object and archive
build passed. Do not run prepare concurrently in the same output tree.
Full Image.lz4 and boot image have not been built in this check.

## Isolating the failure

Keep panel, DTBO, vendor files and boot environment constant. Test default
first, then vary one kernel command-line option per cold boot.

| Test | Kernel parameters | Behavior |
|---|---|---|
| A | none | Mode 3 with existing calibration, no WIP CS write |
| B | fts_8720.spi66=1 | Fixed mode 0, DT speed, no CS write |
| C | fts_8720.spi66=1 spi_mt65xx.fire_fts_cs=1 | B plus 6.6-style CS initialization |
| D | spi_mt65xx.fire_fts_cs=1 | A plus CS initialization, first transfer may be 1 MHz |

Only C combines all three observed 6.6 settings. The read-only switches
were verified in compiled objects. Check fire-fts messages for actual
mode, Hz and CS. The CS log is emitted only for matching hardware.
For a minimal regression test apply only the first commit to 760867cb7.

Capture once after boot and again after failure with an authorized ADB
shell. Kernel logs may require an engineering build with log access.

    adb shell 'dmesg | grep -iE "fire-fts|fire-touch|focaltech|fts[_ -]|fts-dl|fts-rate"' > touch.log
    adb shell 'ls -l /vendor/firmware/focaltech* /odm/firmware/focaltech*; cat /proc/tp_info'
    adb shell 'grep -iE "fts|touch" /proc/interrupts; getevent -pl'
    adb shell getevent -lt

Check cold start, multitouch, 5 minutes idle with screen on at each
available refresh rate, 20 lock/unlock cycles, rapid blank/unblank,
gestures and proximity during calls. Repeat interrupt counts after taps.

* No probe or boot ID failure — check panel selection, SPI binding, reset,
  power and actual DT. The 6.12 speed sweep only runs after identification.
* 0d expects focaltech_8725_2_fw.bin. An absent file leaves no built-in
  payload. The first six attempts are unchanged. A later unblank retries
  full initialization once if no image was cached.
* Boot download and validation should both return 0. Check transfer,
  status and CRC separately. A queued recovery may skip a stale EF report.
* If validation succeeds but interrupt counts freeze, check INT low and
  ESD reset logs. A persistent low now gets health checks after one drain.
  If interrupts increase, compare input events with SPI errors.
* Display reload holds a separate IRQ reference through recalibration.
  Power-down waits for in-flight reload. Measure blanking latency on
  failing SPI links. A long calibration may delay screen-off.

## FT8725 boot ID failure in expdb

The retained FTS records span attempts 5 through 13 (46–128 s).
There are 81 identical 0e 4b a6 8e frames and 27 exhausted reads of
register 90 (status 06, spi=0). For 87 25 the driver's reflected CRC
(init ffff, polynomial 8408) is 47d3, low byte first. The complete
87 25 d3 47 frame shifted left by one bit gives exactly 0e 4b a6 8e.
This supports a sampling/framing issue, without identifying its physical cause.
The GED Oops identifies itself as 6.6.143 and cannot diagnose a 6.12 reboot.

On normal mode 3 only, after all three initial ID reads fail with at
least two shifted responses, retry identification at up to 24 supported
SPI settings. Require CRC and chip table match. Restore timing on exhaustion.
The extra resets may delay failed probes. No new cmdline options.
Rebuild the same targets above. FTS archive built and simulated tests
passed for normal ID, no response, fixed mode, exhausted search and recovery.
Full image and hardware remain untested. Watch for "shifted boot ID",
"boot ID 8725 recovered", "boot download 0", "boot validation 0".
Repeat cold boots on 0d and regression-test 0c and idle separately.

## FT8725 firmware transfer after successful probe

The supplied recovery log (ce53d317534a, boot_a header v3) shows timing
20 (1 MHz, sample 1, tick 2) recovering ID 8725 at 7.096 s. The driver
then read focaltech_8725_2_fw.bin (270336 bytes). Both 24-setting sweeps
failed. 138 ECC completion reads failed after retries. The Android boot
console was absent. This log does not diagnose Android adbd or idle stalls.

For FT8725 identified through the shifted-ID fallback, first try the
successful probe timing for firmware. After normal CRC retries fail, try
one bit earlier using the actual last dummy bit and both received CRC
bytes. Reject a bad CRC. Rate calibration still uses native frames.
A doubled firmware ECC may pass the transport CRC. Recalculate on the
IC up to eight more times and require exact equality to the host ECC.

The driver check passed with Android prebuilts. In a host harness the
driver routines recovered 0e4ba68e, 4a41fa and the 92-byte shifted EF
report with the leading bit set. The previous dummy byte was absent from
the log, so this bit is an assumption to verify on hardware. Tests also
covered bad CRC, wrong leading bit, SPI/status errors and persistent ECC
mismatch. No full boot image or hardware run was performed here.

Use the ROM bootimage target with default cmdline. Do not use the v2
recovery ZIPs on a v3 image. Look for fire-fts: early RX (leading and
crc), boot download 0 and boot validation 0. Check touch events after
cold boot and after repeated idle and display power cycles separately.

## fire-touch-6.12 audio, NFC and connectivity

The device fragment now enables the MT6768 audio stack and PN557 NFC.
JOBS=4 scripts/build-fire.sh check passed after olddefconfig with LLVM 19.
It checks the connectivity configuration and builds the SPI, touch, NFC,
CCMNI, headset detection and audio targets. Kconfig still warns about
duplicate types for SND_SOC_MEDIATEK and SND_SOC_MTK_BTCVSD.
No complete boot image or handset test was performed here.

Build with m bootimage from the configured ROM tree. On Android check
speaker playback, headset detection, NFC tag reading, mobile data with
Wi-Fi off and repeated Wi-Fi reconnects. After reproducing a failure run
scripts/fire-hw-report.sh > fire-hw.txt on the host with authorized adb.
Review the report for personal information before sharing. The script
has not been exercised on a phone. Mobile data and Wi-Fi remain under
investigation.

## Two-device Fire follow-up

The report showing 4b1119f65 predates audio and PN557 enablement. Retest
both on the updated boot image. Goodix and FPC now build together because
FPC identifies the shared SPI sensor before Goodix probes. FPC uses runtime
PM during HAL clock requests. Vibration waits for its regulator and PN557
preserves deferred GPIO probing. FT8725 checks readiness on normal unblank
and retries calibration on timeout. CCMNI uses the modem generation when
mdhif-type is absent and can read CLDMA capability from mddriver.

JOBS=4 scripts/build-fire.sh check passed with the standalone LLVM 19
environment after olddefconfig. The two existing audio Kconfig type
warnings remain. No full boot image, phone or adb report run here.

Use the same boot image on both phones. Check cold boot, touch before and
after ten screen cycles and idle, fingerprint enrollment/unlock, short and
long vibrations, NFC tag reading, speaker and microphone. With Wi-Fi off,
check mobile data and compare CCMNI counters before and after a download.
Capture scripts/fire-hw-report.sh separately for each phone. If Android
adb is unavailable, run it in recovery immediately after the failure with
pstore mounted and readable. Recovery live device state belongs to recovery.

## HS2 and audio follow-up (device diagnostics on 0a6f1f4b5)

Android on S98029AA1 reached the 240-byte HS1 query and later timed out
at HS2. The old send result did not cover preparation or a busy SRAM
channel. Check HS1 length/prepare, runtime size, CCIF packet/result, and
whether READY follows. Check SIM registration and data separately.
If preparation or send fails, the existing exception handler can still
print HS2_FAIL. Use the preceding error to identify the failed stage.

The AW profile control helper had no caller. Check mixer registration
and Off -> Music -> Off with low-volume playback. Capture any remaining
Lineout Volume failures. Verify FT8725 across sleep and ten unblank cycles
on both units. Raw frame dumps and per-retry CRC prints were removed, so
compare input delivery and final read failures, not old retry line counts.

Built the eccci, aw87xxx, mt6768 and focaltech_FT8720 directories with
arm64 LLVM 19 against the existing check configuration. Neither a full
boot image nor a hardware run was performed. NFC variant selection, the
fingerprint AIDL session crash and transient vibrator trigger conflict
require separate Android changes.

## Fire 53f7dfcb8 follow-up — vibrator, MD1 and MUSB

The Dec 30 archive shows a duplicate vibrator/activate at 8.573 s.
System init still writes transient even with the vendor write removed.
Only the Fire vibrator sets LED_SYSFS_DISABLE. The generic LED brightness
and trigger stores now return EBUSY. Native state, duration and activate
are independent device attributes. An init warning about the rejected
trigger is possible. The duplicate file warning and lost controls should
be gone. Check short and long haptics and that the motor stops.

The 6.6.58 vendor_dlkm ccci_md_all.ko in MoonL1ght-Team's
android_device_xiaomi_fire-kernel 17.0 uses a 172-byte multi-MPU packet
on HIF 1, as observed here. The ccci_ccif.ko FS/RPC sequence assertion
also matches the HS2 wait state. In the failing run all 23 CCIF samples
show 140 interrupts and none on q0. This does not prove a lost interrupt.
After 50 and 250 polling iterations waiting for HS2, check normal queues
0/1/4 and schedule their existing worker only for unread data. There is
no forced READY, timeout extension or new voltage request. Capture MD1
boot, HS2 wait, HS2 q and HS2 requeued lines. RX read != write means
pending host work. TX read != write means the modem has not consumed
the entire ring at the instant sampled. Compare VMODEM at HS1 and while
waiting with the timeout dump. Empty rings and no requeue rule out
this recovery path at those sample times. Check for real HS2, READY,
RadioData service, SIM registration and data with Wi-Fi off.

MUSB changes backport Linux a21aced0fc77 and 0a3f238ecbc5. An OUT
request must not flush an already acknowledged RX packet. Check repeated
ADB transfers with matching hashes and USB after suspend/resume. Test
unpaced fastboot stage with a small disposable file only after verifying
fastbootd uses the updated kernel and getvar is-userspace returns yes.
Stage support and the kernel used by recovery must be checked separately.
No USB timing change in the host tool is required by the patch.

Local checks with Android clang 19 r536225 and Rust 1.82.0-dev used
gki_defconfig + fire_6_12.fragment and olddefconfig via
scripts/build-fire.sh check. MUSB gadget, MediaTek glue, PIO and CCIF
are built in. Target compilation and an ld.lld -r link of MUSB, ECCCI
and fire_vibrator.o passed. Two existing ASoC Kconfig type warnings
remain. No full Android image build or device run here.

For a device already on the matching fingerprint-fixed vendor, after
the usual fire lunch run m bootimage. After a cold boot wait 55 seconds
and run bash scripts/fire-hw-report.sh > fire-hw.txt from the kernel
tree on the ADB host. Review logs before sharing. Kernel access may be
restricted on user builds. No SELinux relaxation is needed.

## Fire firmware RNG, SYV690 and Type-C follow-up

Baseline 53f7dfcb8, Android 17. One boot showed CRNG ready at 7.231 s,
metadata fsck reporting 5703 ms at 7.241 s, and an HWRNG seeder failure
at 8.500 s. Timing alone does not establish where fsck waited.

* The paired MT6768 DTB declares arm,sec-rng with a 16-bit method-fid
  0x26a and quality 900. The SMC32 convention and magic match the
  [6.6.58 Fire module](https://github.com/MoonL1ght-Team/android_device_xiaomi_fire-kernel/blob/3ec6fc84a30c343821b7db3051e1cb51a8153b60/vendor_ramdisk/sec-rng.ko)
  and the [MediaTek driver](https://github.com/zhaoqing412/android_kernel_modules_xiaomi_mt6895-6.12/blob/main/kernel_device_modules-6.12/drivers/char/hw_random/sec-rng.c).
  The built-in driver rejects invalid or repeated blocks. It exposes no
  debug readout and leaves the kernel entropy readiness checks in place.
* SYV690 uses the overlay's syv690,intr_gpio descriptor (pin 102).
  The IRQ queues I2C work. A newly online charger reporting no charge
  state gets up to four additional samples spaced 250 ms apart. The
  5 s poll remains as backup. USB notifies on cable changes and the
  battery also notifies on charge state and fault changes. Periodic
  battery sampling remains at 10 s. Input limits and gauge scale are unchanged.
* HUSB311 tracks orientation, role and attachment instead of publishing
  every raw DRP toggle. This does not implement new power role controls.

ARM64 object checks with Clang 19 and device/xiaomi/fire/kernel/fire_defconfig
passed for hw_random, Fire board drivers, MUSB and ECCCI. Both the ROM defconfig
and gki_defconfig plus fire_6_12.fragment enabled HW_RANDOM_FIRE_SEC,
FIRE_CHARGER and MEDIATEK_MT6359_AUXADC after olddefconfig. The existing
SND_SOC_MEDIATEK and SND_SOC_MTK_BTCVSD Kconfig type warnings remain.
Host simulations exercised invalid and repeated RNG returns, charger
transitions, partner registration failure and 2125 alternating 0x20/0x30
CC readings. Only the initial orientation was published in that sequence.

Run scripts/fire-hw-report.sh after each of five cold boots per build.
Compare medians for CRNG, metadata fsck, enable_screen and boot animation
completion. Look for fire-sec-rng in rng_current and absence of seeder
timeouts. Missing logs count as unknown. Compare SystemUI frames over
matching workloads without bugreport. Check MD1 HS2/READY separately.
Test ten USB plug cycles with screen on and off, compare charger interrupt
counts and timestamps against battery_status, then check both orientations,
OTG, suspend/resume and ADB. Verify current limits with independent hardware.
The build checks do not establish device performance or USB reliability.

## CPU frequency transition overhead

Under fire.lock, reuse the immediately preceding VPROC read when entering
fire_buck_set. The next step still resamples the rail after writes.
No OPP, settling delay, voltage verification or thermal change.

Compiled fire_cpufreq.o with Clang 19 against the ROM config. Host PMIC
simulation compared all three segments, four tracking combinations,
16 x 16 initial cluster steps and 16 targets for either cluster. In 98,304
cases write order, PLL settings and requested delays matched. Read calls
fell from 1,013,276 to 909,108 with instantaneous mock readback. This is
not an on-device latency measurement. Check for regulator errors and
compare CPU frequency traces, temperature and frame deadlines on hardware.

## Experimental Fire VDEC and FPSGO V3 for the monolithic ROM

Pair with device branch device-fire-17.0. Fire DT selects
mediatek,mt6768-vcodec-dec (IPM 1) and mediatek-vcu. VCU and the V1
decoder use the following donor together with the FPSGO V3 controller.

* Xiaomi-MT689x-Android-Mainline-kernel/kernel_device_modules-6.12 at 0c11e2bfe6d157ce265eb5316055e593cb9b1138
* Mayuri-Chan/MTK_kernel_device_modules_6.6 at 3b31307ea54d689cecab0f231d43208959287cd1 for the V3 ioctl interface

Fire uses VCU with zero decoder GCE threads. The decoder waits for
the primary VCU and the VENC IOMMU companion cannot replace it.
No encoder or VCP port is included. Protected sessions return
EOPNOTSUPP on this target without a trusted memory and secure CMDQ
backend. Validate regular video first. Do not reuse the 6.6 modules.

The frame governor attaches after CPU policy initialization. The CPU
controller uses CPUFreq QoS and hardware maxima. Fire CPUFreq retains
control of the shared CCI rail. DSU sport requests are unsupported.
No vendor VIP/DPT scheduler hooks are assumed. The working AIDL Power
HAL configuration is in the device tree. Active frame input from
userspace still needs confirmation on hardware.

Use the existing LLVM 19 and Rust 1.85.1 environment with cpio, lz4
and gzip available. Set DEVICE_FIRE to the absolute device tree path.
Use a fresh output directory and run from the kernel root.

```bash
export ARCH=arm64 LLVM=1
OUT=$(mktemp -d)
cp "${DEVICE_FIRE:?}/kernel/fire_defconfig" "$OUT/.config"
make O="$OUT" olddefconfig
bash tools/fire-media-link.sh "$OUT"
make O="$OUT" -j"${JOBS:-3}" Image.gz Image.lz4
```

The ROM config retained FIRE_MTK_VDEC, VIDEO_MEDIATEK_VCU, MTK_FPSGO_V3
and MTK_PERFORMANCE_MODULE. A relocatable link of 12 decoder, 2 VCU,
16 performance and 4 companion objects passed the selected symbol checks.
This test leaves ordinary kernel dependencies for the final vmlinux link.
The Android build and handset tests are separate.

Run bash tools/fire-video-check.sh on an ADB host during normal playback
and again during a stall. Compare the active Codec2 instance, errors,
V4L2 names and Power HAL dumps alongside YouTube codec, buffer health and
dropped frame counts. Verify AVC and VP9 separately from software AV1.
Check seek, suspend/resume and screen rotation. Run the device tree's
tools/check-fire-game.sh for mode transitions and return to idle.

## Fire HS2 follow-up after build 37

The earlier slot B logs show HS1 success and no pending Q0, Q1 or Q4
RX entries in two samples. Reproduce on a matched boot and vendor pair.
The AP now builds the feature response in RAM, writes it through the
CCIF word accessors and checks header and payload before notification.
A mismatch aborts the send. Check for HS1 SRAM mismatch or header mismatch.

After boot run bash scripts/fire-hw-report.sh from an ADB host. Capture
kernel messages early if Android restricts access. Compare VMODEM status
with programmed_uV at HS1 and during waits of 100/250/500/1000/5000 ms.
A negative programmed value means the selector was unavailable. No new
voltage writes or timeout extensions. Check READY, baseband, SIM and data
registration before concluding that HS2 recovered. The four changed
CCCI objects compiled and linked relocatably with the paired ROM config.
Full boot and modem operation still require a handset test.

## MT6358 calibration on the VDEC branch

Paired device tree 9ff1c7bcc contains r-fg-value=10 and
car-tune-value=100 under mediatek,mt6358-gauge. The single overlay
contains no override. The old fixed 5 milliohm multiplier doubled the
reported current and charge delta relative to that DT. Use DT calibration
for both, with the old defaults for missing data. The 6.6.58 module
mt6358_battery.ko uses complemented negative current and CAR magnitudes.
No charge voltage, current limit or PMIC programming change.

Verified the ARM64 gauge object with the ROM config. A host UBSan check
covered 16-bit samples and 21-bit counters at 5/10 milliohms and
50/100/150 percent. Confirm the live fire-gauge calibration log and
compare signed battery current_now with changes in charge_counter over
a steady ten-minute interval. The physical shunt still needs confirmation.
USB input current includes system load and is not battery current.

## SYV690 USB reporting

Expose usb_type alongside online, and notify on a change of VBUS_STAT
even if VBUS stays present. A host test covered all eight REG0B values
with and without a cable. The ARM64 battery, charger and gauge objects
compiled and linked relocatably against the ROM config. Check the active
bracketed type in /sys/class/power_supply/usb/usb_type on a computer,
wall supply and after disconnect. Unknown remains valid when the charger
cannot complete BC1.2. No D+/D- switch or input limit changes.

## Black screen after disconnect during DOZE

BLACK_SCREEN.zip identifies 7ffd25f0dcfe. At 21:54:16.598 Android
recorded unplug and a wake request. It reported ON 28 ms later. The
last sensor event followed 2 ms later. No current crash dump was in
the archive. A framework ON event cannot establish panel or kernel
health. The previous build ID is unavailable in this local history.

* Both M19A panels now return the original DSI error without turning
  the backlight on or notifying touch of successful initialization.
  Rollback clears the sticky error, leaves prepared false, and respects
  proximity and gesture bias retention. The DSI host releases power
  acquired by preconfig on panel preparation failure.
* The shared backlight code identifies LM3697 by DT compatibility,
  including the fourth entry on 0B. Register transfers make at most
  three attempts each. A failed read cannot become an 8-bit register
  value. A failed restore keeps the saved state for the next worker.
  Brightness work is gated while blanked. No continuous retry loop.
* SYV690 now hands off the USB wake hold after power supply notification.
  A post-suspend timer cannot replace the indefinite plugged-in hold.
  These are fixes to observable code paths, not proof of the lockup cause.

Validated with the device 9ff1c7bcc fire_defconfig and olddefconfig.
Both panel drivers, mtk_dsi and fire_charger compiled and linked with
ld.lld -r. Existing mtk_dsi warnings about shift precedence and unused
variables remain. Host fault injection with mocked GPIO/DSI/I2C covered
all gesture/proximity combinations, failure followed by successful init,
duplicate calls, transient and persistent I/O errors, a partial KTD
restore, and queued brightness while blanked. No full boot image or
hardware run here.

Test with the paired vendor already installed and the updated boot kernel.
Check uname -r first. Compare wake with the power key while USB stays
connected and unplug after a similar 30–35 minutes in DOZE. Check touch,
brightness changes, gestures and proximity after a call. On an ADB host
run bash scripts/fire-hw-report.sh > fire-wake.txt 2>&1. If possible use
a previously authorized wireless ADB session to capture logs across unplug.
Compare fire-pm, PM suspend entry/exit, fire-panel and Android screen events.
The PM notifier also runs on aborted suspend. A DSI doze switch can skip
panel prepare. A missing USB session alone does not establish a kernel hang.
PSTORE_RAM and PSTORE_CONSOLE are enabled. No explicit ramoops node was
found in the paired base DTB or overlay. Check the live tree and registered
backend before relying on persistence. No reserved memory was reassigned.

## MD1 follow-up after FIRE_RADIO.zip

The report identifies 9969c5ad3, slot A. ECCCI was unchanged through
fd6f08232. At 13.682142 s both VMODEM readings were 750000 uV.
The send returned 0 at 13.682243 s. At 13.800891 s both readings
were 500000 uV with the regulator still enabled. This bounds the
observed change to 118.749 ms and does not identify a writer.
Control RX remained empty and both ring cursors matched on Q1 and Q4
at 1014 and 5006 ms. RPC 13/13 and FS 126/135 are transport counts,
not a guarantee of successful operations. HS2 timed out at 50.048760 s.

The first MD1 power-on on generation 6293 arms a two-second regmap
trace for the VMODEM selector only. Check watch ret=0 and compare
selector 40 (750 mV) with 0 (500 mV) on the MT6358. Up to eight
successful writes include monotonic timestamps and kernel symbol names.
An empty trace cannot exclude a different regmap, bulk transfers, firmware
or hardware changes. The trace does not change voltage requests.
Sampling targets 5/10/20/50/100 ms on an independent worker. Use the
actual HS1+ offsets as scheduling can delay a sample. Later samples
remain in the FSM. Check HS2 fs/rpc rx/tx for the last two header sequence
numbers and lengths in each direction. RX result is the dispatch return,
TX result is bytes written or an error. Neither is a modem operation result.
No FS/RPC payloads are logged by these additions.

Compiled ECCCI and linked relocatably with regmap.o against device
9ff1c7bcc after olddefconfig. The standalone build-fire.sh check passed
and a host test verified the bounded histories and state filtering.
Full image and handset validation remain pending. After a cold boot run
bash scripts/fire-hw-report.sh > fire-radio-next.txt 2>&1 from an ADB
host around 60 seconds after power on. Check for READY, non-empty
baseband, Radio services, SIM state and working calls/data. Compare
against a working 6.6 run before changing any regulator policy.

## 6.12 monolithic and device-fire-17.0

GitLab main ca830942b is already included. The separate 6.12-GKI
branch preserves the staged GKI work and is not the ROM kernel.
For the paired Android patch preparation and tests see BUILD_NOTES.md
in device-fire-17.0. Updating boot alone cannot update libgui or the HALs.

The Fire DTB at kernel/dtb/fire.dtb (DT table entry at 0x40) requests
boost-dram 2 and fpsgo-perf-bw. The ROM config after olddefconfig has
MTK_FPSGO_V3=y, INTERCONNECT=y, INTERCONNECT_MTK unset and
MTK_DVFSRC_STUB=y. FBT cannot derive a nonzero peak through the real
MTK_DVFSRC helper here. The probe now logs the path error and actual
peak, and reports failed interconnect votes. No bandwidth or voltage
was guessed. Check dmesg for FBT DRAM and fpsgo-perf-bw separately
from frame processing. The existing Lineage DRAM floor is independent.

Recompiled fbt_cpu_platform.o with Android clang r536225, ARCH=arm64
LLVM=1 and the ROM config. The two existing audio Kconfig warnings
remain. This was an object build. Full ROM and hardware tests are pending.

The STUB suffix is historical. The Fire driver starts firmware and
holds the top DRAM request while the display is active to prevent
underruns. Devfreq registration depends on successful firmware startup
and the bootloader-provided 3600/2400/1534 table. min_freq is a floor,
not a measurement. Inspect /sys/class/devfreq/mtk-dvfsrc-devfreq/device/dram_level
and screen_idle under the same device directory on a userdebug build.
The in-tree MT8183 and MT8195 interconnect drivers do not target MT6768.
Do not add another driver that writes the shared VCORE/DRAM register.

## Battery cutoff and charger-mode restart

Run python3 scripts/fire-test-battery.py with a host C compiler. Simulating
6% stored, two low readings (3390 and 3380 mV) and a 3691 mV charger
restart at +500 mA reproduced 0% at cutoff, 6% in RTC and 6% on restart.
The updated driver reports 0%, saves 0% and presents the existing 1%
minimum after restart. A failed RTC save retries on the next poll if
the system remains up. A sudden PMIC cutoff can still prevent a save.
The ADC and charger inputs are simulated. The battery, gauge and charger
objects compiled for arm64. No cutoff or charging thresholds were changed.

On the next naturally occurring charger boot compare fire-battery boot
logs, RTC and capacity if available. A bootloader screen may use its own
estimate. No deep discharge is needed for testing. Measure elapsed time
and actual supply current independently before drawing battery life
conclusions from Android percentages.

## MT6768 SPM profile selection

Compared Xiaomi 6.6.58 dvfsrc-opp-mt6768.ko (SHA256
04030c3c05603f4828d339586b93aaa07a373081de2774453f9a0e6acb967d2f),
MTK_INTERNAL_SPM.ko and mtk_dramc.ko from gadgetn1k/redmi-fire-dump
289bed2a2301f0fe413ff13080c7a5520aea628f. Firmware selection uses
dram_type and freq_step[0] from the live mediatek,common-dramc node.
The pairs (5,3200), (6,3600), (6,3200), (3,1866) select 0,1,2,3.
Send only the first three rates in order before SPM init and DVFSRC
init/start. Keep the existing spmfw_idx override, now defaulting to -1
for auto. Type zero with the exact legacy 3600/2400/1534 table keeps
index 1. Unrecognized or incomplete auto input retains bootloader state
without SMC calls or software VCORE/devfreq registration. Check for that
warning if modem startup or an MMC supplier fails. Optional DRAM scaling
stays limited to the known profile and successful firmware calls.

Run python3 scripts/fire-test-spm.py and build
drivers/soc/mediatek/mtk-dvfsrc-stub.o using the ROM config. Host tests
and arm64 compilation passed. Check DRAM type, steps, selected firmware,
SMC results, HS2 and display resume on hardware. No voltage or VMODEM
policy changes. The link to the modem timeout remains unconfirmed.

### SYV690 input policy
Probe, detach, SDP and unidentified sources cap REG00 at 500 mA or a
lower detected/DT limit. Only CDP/DCP may use up to 1500 mA within DT.
Unknown wall adapters may charge slowly until BC1.2 routing is verified.
No DP/DM forcing. USB current_max and input_current_limit report REG00
readback in uA. voltage_max is the nominal 5 V USB budget, voltage_now
is the VBUS ADC in uV. There is no measured input current.
Run python3 scripts/fire-test-input.py and python3 scripts/fire-test-battery.py.
Both host tests and arm64 charger, gauge and battery object builds passed.
Check cold plug, CDP/DCP to laptop replug, OTG and unplug on hardware.
Compare usb/uevent with a data-capable USB meter and fire-charger logs.

### MD1 VCORE vote lifetime
The boot vote now uses regulator_get/put consistently and checks the voltage
request. Failure, early exception and forced stop release the vote and wake
hold. Only successful HS2 may run the existing VMODEM restore. Duplicate
starts on READY no longer release CCIF twice. No voltage or timeout changes.
Arm64 ROM-config builds passed for ccci_fsm, modem_sys1, md_sys1_platform,
ccci_hif_ccif and mtk-dvfsrc-stub. Run python3 scripts/fire-test-md-vcore.py
for mocked regulator failures and repeated starts. Verify airplane mode
cycles, registration and suspend after a failed start on hardware. This
addresses cleanup and retry correctness, not a proven first-HS2 cause.

### Retain DVFSRC probe results for paired boots
Read /sys/bus/platform/devices/*/spm_boot. The selected firmware index,
live DRAM inputs and hexadecimal SMC return codes survive log rotation
until reboot. A disabled/skipped probe is labelled explicitly. A step
return code is meaningful only if sent=1. No SMC arguments changed.
The arm64 object and scripts/fire-test-spm.py passed, including injected
failures at all six firmware calls.

### Pair the first MT6768 MD1 handshake across devices
Run bash scripts/fire-hs2-pair.sh with one authorized device at a time
and compare the same kernel and vendor build on both phones. The read-only
md1_boot attribute on mddriver preserves the first attempt through READY,
failure or abort. Times are monotonic microseconds. The SPM_DVS_LEVEL
field at sleep + 0x6b4 bits 23..16 matches Xiaomi fire-t-oss and the k68
6.6 header. Treat this as a raw level. Negative values mean unavailable
or read error. The PMIC samples are sequential register reads, not a
simultaneous measurement. READY is sampled before post-start PMIC sync.
No SPM writes, forced READY, VMODEM changes or timeout extensions.
Compare spm_boot, active/programmed selectors, enable state and radio
registration. A matching 500 mV sample with READY would weaken the
voltage-only hypothesis. Check CCIF control and FS/RPC logs independently.
The arm64 ECCCI built-in archive and partial link passed. Script syntax
and mocked adb collection passed. Hardware validation is pending.

### Cross-version VMODEM and SPM source comparison
The Redmi 12 Inferno 4.19.325 tree has MT6768 CCCI call
vmd1_pmic_setting_on() before MD start. Its MT6358 implementation restores
the previously captured VMODEM VOSEL and compares the PMIC DA selector. The
same tree defines SPM_DVS_LEVEL at SPM base + 0x6b4, with VMODEM level in
bits 23..16. The secure spm_dvfs_pwrap_cmd() path is used by Helio DVFSRC
VCORE OPP updates; no direct call from the MT6768 MD1 power-on path was
found. This supports reading SPM_DVS_LEVEL during the failure, but does not
prove that this command controls the observed VMODEM selector.

The checked out MoonL1ght-Team 6.6 branch has no MTK vendor ECCCI or MT6768
SPM implementation. The referenced 6.6 vendor module dump remains useful
for behavioral comparison, but cannot establish source-level control flow.
The 6.12 fork now records active and programmed PMIC selectors alongside
SPM level through HS2, preserves the first handshake in mddriver/md1_boot,
and releases the MD VCORE vote on failed start. A PMIC/regmap write count
of zero still cannot see secure firmware, SPM/PMIC_WRAP, or MD-originated
changes. No new root cause or safe VMODEM policy change is established.

### 6.6 Fire module reverse engineering (binary)
Inspected the AArch64 modules from the 6.6 Fire dump at GitLab commit
`289bed2a2301f0fe413ff13080c7a5520aea628f` (vermagic
`6.6.58-android15-8-g33c1ba9ffede-4k`). SHA-256:

| Module | SHA-256 |
| --- | --- |
| `ccci_md_all.ko` | `01a34314a871a004c0df02712284ac8dc059dba0597054069926fcb5b2687408` |
| `MTK_INTERNAL_SPM.ko` | `bdc196007944210ad32f0f7aa675bfd82fa7148c99f02d535ed11d20426082a1` |
| `dvfsrc-opp-mt6768.ko` | `04030c3c05603f4828d339586b93aaa07a373081de2774453f9a0e6acb967d2f` |
| `mtk_dramc.ko` | `c23b7492f02dcd7a62e4e2e72b8016c12b8b9ec77804fb37fe82d16b6dd8775e` |

`ccci_md_all.ko`'s `md_cd_power_on()` has regulator set/sync/get-voltage
paths and several direct `__arm_smccc_smc()` calls. The module also contains
the corresponding Vmodem/Vsram set and sync diagnostics. Therefore, a zero
Linux regmap-write count cannot establish that the CCCI boot path made no
power-control request. The SMC call sites are confirmed by relocations, but
their full firmware command semantics and effects are not decoded here.
`md_cd_vcore_config()` also has a regulator-based path that enumerates voltage
steps and programs/reads back its selected regulator; the exact branch depends
on platform and hold state. This is separate evidence from the 4.19 source
comparison and should not be collapsed into a claim that one interface owns
all VMODEM changes.

In `dvfsrc-opp-mt6768.ko`, probe queries the three DRAM frequency steps and
passes them to SMCCC service `0xC2000506` with subcommand 16, then selects an
SPM profile from DDR type and the first frequency and requests SPM DVFSRC init
via `0xC200022A` with subcommand 0. At offset 0x54 the frequency loop adds
0x2dc to the base service ID before the call at 0x6c. The profile call at
0x138 uses the unmodified ID. Run scripts/fire-test-spm.py to check both
service IDs and VSCP registration with CM4 disabled and enabled. Probe does not check the SMC return before returning
success. Unsupported type/rate combinations leave profile `-1`, which is
still passed to firmware. This is a confirmed defensive gap in the 6.6
binary, not proof that Fire's supported DRAM table takes that path. The 6.12
source implementation validates the profile and SMC status; retain that
behavior rather than copying the 6.6 probe weakness.

`MTK_INTERNAL_SPM.ko` exports `spm_dvfs_pwrap_cmd()`, which submits its two
arguments to SMCCC service `0xC2000226` (subcommand 3). It also imports CCCI
callbacks for MD sleep and source-clock requests. The symbol/API evidence
establishes an SPM secure-firmware path, but does not show that the DVFSRC
command is the same operation as CCCI's MD1 startup SMCs or the VMODEM selector
readback. Keep the current 6.12 passive HS2 sampling and avoid inferring a
voltage fix from selector readings alone.

### MT6768 modem AUXADC
MoonL1ght 17.0 vendor modules (61aa403) use calibrated ADC codes for
MD RPC. Fire DT selects mt6765-auxadc, channel 2, NVMEM offset 0x1a8,
enable bit 20, gain and offset at bits 10 and 0. Restore the 6.6 trim
formula with per-device state and saturation to the 12-bit range. Derive
BOOT_INFO millivolts from the same sample. Missing/disabled trim retains
nominal gain. A deferred supplier defers probe. Other processed AUXADC
users, including board NTCs, see the calibration. The die controller
continues using its original locked sample and separate calibration.
Run python3 scripts/fire-test-md-adc.py. Host arithmetic and failure tests,
arm64 ADC/board thermal/ECCCI builds and partial link passed. On hardware
compare fire-auxadc, board temperatures, MD1 HS2 and LTE on both units.
The earlier 658 mV sample was already above the 100 mV phone threshold.
This corrects precision and calibration without assuming a specific RF ID.

### MD1 GPIO RPC on dynamic pinctrl bases
Fire DTBO fragment 47 maps FDD straps 37/36/20/24 and SIM hotplug
47/46 as chip offsets. Paris pinctrl uses a dynamic Linux base. Resolve
numeric MD requests through gpio_usage_mapping; combined name/value
queries already have Linux GPIOs. Unmapped MD offsets return FS_FUNC_FAIL.
Run python3 scripts/fire-test-md-gpio.py. Both RPC formats passed with
mock bases 0, 512 and 1024. Rebuilt arm64 ECCCI and checked partial
link with AUXADC and board thermal. Verify both SIM slots, LTE attachment,
mobile data and airplane-mode recovery. Actual RPC mix on a failing boot
is unknown. Neither this nor ADC trim proves the cause of the HS2 timeout.

### HUSB311 Type-C current on Fire

The previous SYV690 policy capped a type 5 input at 500 mA even when
the USB-C source advertised 1.5 A or 3 A. On the built-in Fire target,
accept two matching sink Rp samples on one CC pin with VBUS present.
Require PG, VBUS_GD, no charger fault and 4.5–5.5 V for this additional
path. Keep the 1500 mA and DT ceilings. Default USB and unknown sources
without a valid Rp vote retain the previous policy. No PD negotiation,
DP/DM switching, charge voltage or thermal settings changed.

HUSB311 polls every 30 ms during elevated Rp instead of 300 ms. A loss
or read error revokes the vote, with a 90 ms delayed-work fallback for
missing updates. Verify timing and overhead on hardware.

ARM64 fire_husb311, fire_charger and fire_battery objects and all six
scripts/fire-test-*.py passed. Test both cable orientations, cold plug,
C-to-C to laptop swap, USB data, suspend and detach. Compare a USB meter
with /sys/class/typec/port0/power_operation_mode, usb/input_current_limit
and signed battery/current_now under /sys/class/power_supply. Verify
return to <=500000 uA on a default USB type 5 source. No device test yet.

### SYV690 wired charger identification

Fire PN 1 uses the two DTBO switch pins 158/159 to route D+/D- to the
charger for BC1.2. For unknown inputs at 4.5–5.5 V with PG, VBUS_GD,
no fault and no elevated Type-C vote, allow one retry two seconds after
attachment. The MT6768 MUSB guard skips an enumerated or suspended host
connection, host mode and an absent controller. Return both lines to USB
on success, timeout and I2C error. No new PD or high-voltage requests.
Keep the previous board and unknown-port current limits.

All seven scripts/fire-test-*.py passed including mocked switch and
timeout paths. ARM64 charger, HUSB311, battery and MUSB objects linked
together with ld.lld -r. Hardware testing remains pending. Test laptop
ADB and fastbootd, suspend, replug, a USB-A DCP, a C-to-C adapter and
the soldering iron supply. Check fire-charger BC1.2 retry, type, iinlim
and USB meter readings. A host starting enumeration during the brief
switch window may have to retry. An existing USB connection must survive.

### MT6768 MD1 SPM fallback

Fire 6.6 MTK_INTERNAL_SPM.ko registers sleep and clock callbacks missing
from the monolithic port. On MT6768 gen 6293 with the sleep resource at
0x10006000, use built-in equivalents when no external provider is present.
spm_is_md1_sleep at 0x8250 tests PCM_REG13_DATA bit 2 clear. The flight
mode stop path uses this check. spm_ap_mdsrc_req at 0x82b0 and Inferno
mt6768/mtk_spm_utils.c agree on service 0xc2000223, the optional 3 ms
settle when bit 3 is clear and up to 10 ms for ACK at 0x430 bit 4.
Keep CCCI as the primary clock service. Pair nested fallback requests
with a final SPM release and poll outside the spinlock.

Build and device validation pending. Check dmesg for "MT6768 MD1 SPM"
on first start and "using SPM" on a rejected primary clock request.
Compare md1_boot and LTE registration across cold boots on both phones.
Cycle airplane mode and check for sleep timeouts, clock ACK timeouts
and radio recovery. Register dumps can request clocks after a failure.
A fallback message after HS2 timeout does not establish causality.

### MD1 integration review against Inferno 4.19 and Fire 6.6.58

Compared device-fire-17.0 at 5fab0e8db with MoonL1ght-Team
android_device_xiaomi_fire-kernel at 3ec6fc84a30c343821b7db3051e1cb51a8153b60.
The decoded base trees differ only in chosen bootargs (swiotlb=noforce
removed). Decoded first overlays match. MD gen 6293 uses CCIF and CLDMA
with 512 bytes of CCIF SRAM, IRQs 164/165 and 180, watchdog 75 and
scp-sys-md1-main. Inferno uses the same IRQ numbers with different CCIF
and watchdog polarity flags. Keep the 6.6 DT interrupt configuration.
The sleep resource at 0x10006000 covers PCM_REG13_DATA, AP_MDSRC_REQ
and SPM_DVS_LEVEL. DT requests VMODEM 750000 uV and MD ADC channel 2.

* Inferno clk-mt6768-pg.c and 6.6 clk-mt6768-pg.ko at 0xbe4..0xbfc
  wait for bit 0 to clear at both 0x180 and 0x184 after MD1 power down.
  Restore the wait with a 100 ms limit matching power up. Check for
  fire-md1 power off ack timeouts on airplane mode and rapid restarts.
* Both older FSMs mark HS2 before broadcasting READY (6.6 offset 0x15b94).
  In 6.12 a rejected READY could still complete start and run the success
  path. Clear the flag per attempt and require an accepted transition.
  This cannot replace a missing HS2 response.
* 6.6 also supplies ccci_fsm_scp.ko and PBM/MDPM integration. The 6.12
  built-in configuration lacks the SCP IPI bridge and PBM notifications.
  The SCP READY exchange in ccci_fsm_scp_c.c runs after modem readiness.
  Neither gap has been tied to the reported timeout. Do not advertise
  SCP shared memory without the matching endpoint.
* The device tree lists ccci_mdinit, ccci_rpcd, their init files and
  libccci_util. Board props map S98029AA1/BA1 to heat and S98019 variants
  to fire. Compare the live values and service states, not just build props.

Run bash scripts/fire-hs2-pair.sh after cold boot and again after toggling
airplane mode. Compare the preserved first attempt with current logs,
IRQ counts, SIM state, baseband and CCMNI packet deltas during LTE traffic.
Use the same kernel and matching vendor on both devices. A missing counter
can also reflect Android permission restrictions. Test calls, mobile data,
SIM hotplug and suspend/resume on hardware.

MT6768 now acquires scp-sys-md1-main and the DT-declared md-vmodem
supply before unmanaged mappings. Propagate probe errors, including
-EPROBE_DEFER, instead of treating a missing clock as a successful
no-op or permanently skipping a deferred rail. No voltage changes.
If MD1 is absent, check deferred devices and provider errors first.

Verified gki_defconfig plus fire_6_12.fragment after olddefconfig.
ECCCI, CLDMA, CCIF, CCCI devices and CCMNI are built in. ARM64 builds
and a relocatable link of ECCCI, ccci_util, CCMNI, fire_scpsys_clk
and mtk-dvfsrc-stub passed. This does not verify the full kernel link.
The MD GPIO, ADC, VCORE and SPM host checks passed. Temporary host
harnesses checked premature, valid and duplicate HS2 and simulated
delayed and stuck secondary power acknowledgements. No handset run.

### MT6768 MDPM v1, PBM and SCP binary review

Reference binaries are in vendor_dlkm of MoonL1ght-Team
android_device_xiaomi_fire-kernel at 3ec6fc84a30c343821b7db3051e1cb51a8153b60.
All four appear in modules.load. Offsets below are relative to .text.

| Module | SHA-256 |
| --- | --- |
| mtk_mdpm_v1.ko | 87078963078aa521d27daa4ec87b14e1d1a5dd8d3793ebf947c14309287c756d |
| mtk_pbm.ko | 4046813ff64f773b5e7746ff581fe57b2aa1747b37e9412886bc35e8aaeedb95 |
| ccci_fsm_scp.ko | f0ad4577b1ee1cec9f568e4483ce1e134de8db4ad5a09fff73452507db34ac43 |
| scp.ko | 1ae790aa9096d231b3a882cf41f52bf9b8bbb817fe87673b07287e90923986af |

The 6.6 CCCI runtime sender calls init_md_section_level at 0x27768
before ccci_hif_send_data at 0x27774. In 6.12 without CONFIG_MTK_PBM
the old path left the DBM thresholds zero. Restore the six packed words
for MT6768 gen 6293 before the existing write barrier. Inferno's
mdpm_v1/mt6768 tables pack six 5-bit values per word and reproduce the
stores in init_md1_section_level at 0xbac and 0xbd4.

Use the 4.19 get_smem_start_addr convention. The DBM region starts at
65360 and spans 176 bytes, including two 8-byte guards. The 6.6 module's
md1_6293_noncacheable table and 6.12 agree. The 6.6 instruction at
0x27754 advances x1 by 32 bytes. Adding offsets 0x8c and 0x90 would
reach the tail guard and the next region on this layout. Use a byte
offset of 8. Payload indices 20..23, 35 and 36 correspond to DBM byte
offsets 88, 92, 96, 100, 148 and 152. No voltage or RF limits changed.

The separate PBM policy gets modem on/off notifications through
kicker_pbm_by_md (0x48c), reads get_md1_power (0x178c) and depends on
DLPT notifications and CPU frequency QoS. The full policy remains absent.
The 6.6 SCP state worker checks READY (4) at 0xc48 before setting up
SCP memory and sending message 0x119 at 0xd30, consistent with Inferno.
The 6.12 bridge requires an SCP IPI provider and ready notifications.
No such provider is wired into this build. The READY exchange cannot
explain a prior timeout by itself. Earlier feature negotiation differs.

ARM64 ECCCI, ccci_util and CCMNI build and relocatable link passed.
A temporary host harness checked all 176 bytes, neighboring sentinels,
a short region and another platform. Compare the first HS1/HS2 result
with the preceding kernel on the same handset using fire-hs2-pair.sh.
Check mobile data and airplane-mode recovery. Hardware impact unknown.

### CM4 and MDPM import checkpoint

Imported GPL MediaTek CM4 v01, MDPM v1 MT6768 and the PBM interface from
Mayuri-Chan/MTK_kernel_device_modules_6.6 at
3b31307ea54d689cecab0f231d43208959287cd1 under drivers/misc/mediatek.
Adapted 6.12 platform callbacks and built-in CCCI linkage and provided
the VSCP regulator from the same revision's MT6768 DVFSRC definitions.
This checkpoint leaves both new options off in the shipping fragment.
The combined objects still need a PBM consumer and SPM status provider.

### Fire 6.12 — CM4 and modem power integration checkpoint

The monolithic fire_6_12.fragment enables FIRE_SCP_CM4 and FIRE_MD_POWER.
The CM4 v01 and MDPM v1 sources are adapted from Mayuri-Chan/MTK_kernel_device_modules_6.6
at 3b31307ea54d689cecab0f231d43208959287cd1. The SCP path depends on
bootloader firmware, reserved memory, EMI protection and working VSCP/DVFSRC.
The CCCI bridge uses the SCP notifier. Verify the SCP ready event and CCISM
exchange separately from the MD1 HS1/HS2 handshake.

MDPM reads SPM offset 0x43c bits 7..0 and the DBM shared memory. Fire PBM
uses the signed gauge current and DT imix_r estimate in place of a separate
loaded voltage measurement. This is an experimental budget model. At up to
15% charge during discharge it requests CPU frequency QoS ceilings and a
GPU LIMIT_PBM cap every 200 ms. Check /sys/kernel/fire_pbm and
/proc/mdpm/mdpm_power on device. Verify caps clear on a charging sample,
above 15%, or after 25 seconds without fresh samples. Compare cold boot,
airplane mode recovery, suspend/resume and LTE traffic on both devices.
Capture early kernel logs including SCP, CCISM, MD1 and HS2. No forced
VMODEM voltage change. Legacy SPM resource voting parity remains unverified.

Verified both symbols after olddefconfig. ARM64 LLVM targeted compilation
and ld.lld -r of SCP, MDPM, CCCI, CCMNI, CCCI utilities, DVFSRC and Fire
power/EMI objects passed. This does not check the final vmlinux link,
firmware behaviour or handset stability. No device flashed.

### HUSB311 VBUS detection and USB supply type

Start VBUS detection (TCPCI command 0x33) before LOOK4CONNECTION and
check every setup write. SYV690 type 5 can coexist with confirmed Type-C
current. Report that case as USB_TYPE_C and notify on changes even if
the current limit stays constant. Report HVDCP as a dedicated port.
No UI changes. Host tests exercise setup failures and USB reporting.
All seven tests and ARM64 battery, charger, HUSB311 and MUSB partial link
passed with CM4 and MD power enabled. On hardware check port0 power mode,
usb/usb_type and usb/input_current_limit together on each cable orientation.

### Second BC1.2 attempt and 5 V dedicated sources

Allow two detection windows per attachment, two seconds apart. A failed
power-good check in the first window can recover in the second. Stop on
an active USB connection, confirmed Rp or known BC1.2 type. Treat SYV690
type 4 at 4.5–5.5 V with PG, VBUS_GD and no faults as a dedicated supply
within the 1500 mA ceiling. No HVDCP negotiation. Unconfirmed type 5/6
sources still use <=500 mA. The same type 5 appeared on both laptop and
wall power. Check both cases with a USB meter, plus unplug during retry.
Seven host tests and ARM64 partial link passed. No device test yet.

### MD1 handshake timeout state

A timeout set curr_state to CCCI_FSM_EXCEPTION while md_state remained
BOOT_WAITING_FOR_HS1 or BOOT_WAITING_FOR_HS2. The public state getter
therefore kept returning MD_STATE_BOOTING. Publish EXCEPTION through the
normal port, HIF and kernel receiver path after the existing dumpers have
read the original handshake stage. This does not supply a missing HS2.
Device check pending. On a timeout compare md1_boot, the exception event
and the state reported to Android. Check a fresh radio start after stop.

### CM4 shared memory setup after READY

Reset CCISM initialization on modem state loss and SCP stop, even if work
items coalesce. Release previously enabled CCIF2 clocks on partial failure.
Clear the initialization flag on send error and allow up to three attempts
while MD is ready and SCP is available. This path follows HS2. Check on a
cold boot and airplane-mode restart. Compilation and device checks deferred.

### MD1 request history during the first HS1 handshake

After boot run `bash scripts/fire-hs2-pair.sh > fire-hs2.txt` on an
authorized adb host. Reading `/proc/fire_md1_requests` requires a root
shell with SELinux permission. Compare captures from both phones on the
same build. The last 512 FS, RPC and control events from the first HS1
attempt freeze on success, failure or abort and survive modem retries
until the next phone reboot. Times are microseconds from HS1.

RX records port dispatch, TX records the CCIF ring write. A TX byte
count matching the length does not prove modem consumption. A result of
-115 means completion was not observed at capture time. Opcode 0000 on
FS can be a continuation. Compare slot and opcode across directions,
without assuming the last event caused a timeout. No packet bodies are
stored. Build and device validation deferred.

### MT6768 CCIF boot TX notifications

The 4.19 and 6.6 paths coalesce notifications while the channel is busy.
If MD has sampled the old producer position and no further packet follows,
the final response can remain unread. Remember a skipped ring notification
under the TX lock. At the existing 1 s and 5 s HS2 checks for gen 6293,
retry on normal control, RPC and FS queues with unread data and a free
channel. Never replay a packet or force-clear BUSY. Switching rings or
resetting the queue drops the pending flag. SRAM retains its error path.
Compare "HS2 notified pending TX" and TX read positions with the first
handshake trace. This possible race has not been confirmed on hardware.

### CCIF receive wakeups

Queue the per-ring work item even if it is running. The workqueue
serializes that item and coalesces pending requests. This removes the
separate busy flag which could stay set on early return without per-MD
data. Compare first HS1 traces and Q0 IRQ counts on the new build.
A zero Q0 interrupt count cannot be explained by worker scheduling alone.
Validation pending.

### CCIF shared RX memory

Order header and payload reads after observing the MD producer cursor.
Finish reads before returning space to MD. Linux queue locks alone do
not synchronize the modem. No wire format or ring size changes. Check
for bad header/footer messages during startup and sustained traffic.
Validation pending.

### Fire SYV690 attachment and BC1.2 classification

Start detection at the first valid 5 V sample. Re-arm on HUSB311 sink
attachment, including a cable swap missed by VBUS polling. Wait for
REG0B classification after FORCE_DPDM before releasing CB1/CB2 (up to
500 ms). Keep two actual attempts, with no attempt consumed on missing
PG, an unprobed controller, host mode or active gadget. No change to
IINLIM policy or high voltage negotiation.

Host BC1.2, battery and input tests passed, including unplug, unresolved
type, active gadget and register errors. ARM64 charger, HUSB311, battery
and MUSB objects compiled and linked together. Hardware pending. Compare
wall -> laptop -> wall, also during ADB. Inspect fire-charger BC1.2 ret
(-11 controller pending, -106 active gadget, -110 timeout), subsequent
type and IINLIM, usb_type and charge_counter over five minutes.

### MD1 HS2 queue recovery and first-boot evidence

The paired report's modem trace is from adb15361b-dirty. Its equal RX/TX
cursors at 1 and 5 seconds do not establish a lost notification. The
55101c5fc attachment covers USB power only. Do not infer firmware identity
from P58 alone or change VMODEM based on this comparison.

Serialize the BUSY test, claim and TCHNUM write with the CCIF access
gate. Preserve an unsent ring notification across gated access. During
HS2 wait check the normal control, RPC and FS queues every ~100 ms in
the first second and ~500 ms thereafter, including waits extended by FS.
Retry only a skipped notification with unread data. No payload replay.
The last pre-recovery sample for the first handshake is retained in
ccif_boot. accessible=0 means MMIO was gated. last_ms=0 means no sample.

ARM64 ECCCI build and partial link with SCP, MDPM and Fire power passed.
Host tests for CCIF, ADC, GPIO, VCORE and SPM passed. No full boot or
device test. After cold boot run bash scripts/fire-hs2-pair.sh from a
host with adb and compare ccif_boot, md1_boot, spm_boot, READY, baseband,
SIM registration and LTE data. The optional detailed request trace still
requires a permitted root shell. No SELinux changes.

### MT6768 reference recheck (Inferno f267ca0f7 and Fire 6.6 modules)

Inferno sets SRCCLKENA after powering the domain. Fire 6.6 ccci_md_all.ko
writes 0x21 at offset 0xf0c before clock enable (0x2c754..0x2c798,
0x2cdf0..0x2ce00). Keep the 6.6 order. The 6.12 ECCCI object uses the
legacy clock path via local Kbuild flags. The PLL divisors match Inferno.
Reuse a managed watchdog mapping across starts, preserving the 4.19
WDT key 0x55000030. Check the PLL pointer before mapping the filter.
Test cold boot, repeated airplane-mode cycles and modem restart.

6.6 ccci_auxadc.ko reads raw and processed samples separately. 6.12
uses one calibrated code for RPC and its mV conversion for BOOT_INFO.
Both use the 100 mV threshold (6.6 ccci_md_all.ko 0x160f4). DT overlay
selects ADC 2 and FDD pins 37, 36, 20, 24. Compare actual samples on
AA1 and BA1 before changing board detection. The paired archive has
two stock image hashes but lacks the active port MD1 image hash.

ARM64 ECCCI build and partial link plus five modem/SPM tests passed.
Three charger tests also passed. SYV690 CB1/CB2 routing, FORCE_DPDM
and the 2 s retry match Inferno. 6.12 bounds the status wait, returns
the lines to USB and does not request HVDCP. Check wall power with
the fca3c8bdb changes on device. No confirmation of HS2 or DCP yet.

## Fire SYV690 fast charging, fixed PD and HVDCP

Reference material from MoonL1ght-Team/android_device_xiaomi_fire-kernel
3ec6fc84a30c343821b7db3051e1cb51a8153b60 includes the 6.6 SYV690 and
rt1711h modules. The stock HVDCP worker checks charger type 4 and VBUS,
then programs VINDPM code 0x34. The board DT supplies the 9 V / 2 A sink
PDO, 10 V ceiling and AC limits of 2 A input and 2.3 A battery current.
The SYV690 overlay USB defaults are 1500/1550 mA. The 4.19 driver also
uses the DP/DM switch and charger detection bits.

* HUSB311 (2e99/0311) with the matching legacy PD data and IRQ uses
  Linux TCPCI/TCPM as a fixed 5/9 V sink in the gadget build. Other IDs
  keep legacy CC detection. No PPS, 12/20 V request or source mode.
* SYV690 PN1 attempts HVDCP on a dedicated adapter after BC1.2 when
  USB data is idle and there is no PD or elevated Type-C advertisement.
  Check type 4 and 8.0–9.9 V before using the elevated HVDCP budget.
  Limit PD draw by the contract and check measured VBUS. Ramp the input,
  back off on voltage regulation and verify programmed current limits.
  The battery register rounds 2300 down to 2240 mA. Voltage settings
  for the cell are unchanged. Input capability is not battery power.
* The conservative thermal policy permits high current from 15 to below
  42 C with hysteresis. Pause at or below 0 C, at or above 45 C, with
  missing/stale NTC data or above 9.9 V input. Verify NTC calibration
  against a known good build before sustained charging tests.

Use the existing gki_defconfig and fire_6_12.fragment. Verified built-in
FIRE_CHARGER, MEDIATEK_MT6359_AUXADC, TYPEC_TCPCI and TYPEC_TCPM.
Built the ARM64 Fire directory, MediaTek MUSB and TCPM objects, checked
Fire archive membership and a partial ld.lld link. All ten host tests
passed via `for t in scripts/fire-test-*.py; do python3 "$t" || exit 1; done`.
These include simulated charger I/O and Linux TCPM request selection.
No full boot image or hardware verification in this run.

### Hardware checks

Rebuild bootimage in a configured Android shell. With a cool battery
at 20–50%, test each source separately for two minutes with the screen
off, then reconnect ADB without rebooting and save the last 40 samples.

    adb shell 'cat /sys/bus/i2c/devices/*-006a/charge_history'
    adb shell 'dmesg | grep -Ei "fire-charger|fire-pd|HUSB311|TCPM"'

Use a userdebug root shell if required. For a USB-C PD adapter offering
9 V expect pd_mv 9000. For a compatible USB-A HVDCP adapter expect hv 1.
Both require measured vbus_mv near 9000 and fault 0. Check temp_dc in
tenths of a degree, reg13 bit 7 for voltage regulation (-1 unavailable)
and compare ichg_adc_ma with ichg_set_ma. iinlim_ma is a limit. Measure
actual input watts with a protocol-compatible USB meter. Check fallback
to 5 V, unplug/replug, both cable orientations, suspend/wake and ADB
enumeration on a data port. Stop on abnormal heat, voltage or faults.

## Fire sleep and first MD1 boot capture

Build the device branch's kernel/fire_defconfig or gki_defconfig with
fire_6_12.fragment. Both extend the kernel command line with a named
memblock allocation (2 MiB aligned to 2 MiB). Ramoops uses 1 MiB for
console, 512 KiB for pmsg and two 256 KiB oops/panic records. This does
not require a DTB edit, a fixed physical address or a write to expdb.

    bash scripts/fire-hw-report.sh --pstore > before.txt
    # After the next reboot, before rebooting again:
    bash scripts/fire-hw-report.sh --pstore > after.txt

Use an authorized root shell via su. Check for backend=ramoops, a nonzero
mem_size and the same mem_address on both boots. A first boot can have
no prior records. RAM retention depends on the reset type, bootloader
and memory layout. A power cut or memory wipe can lose the entire log.
If needed, run scripts/fire-sleep-log.sh before unplugging as a separate
file-based fallback. No panic is necessary for the RAM console.

ramoops.pm_trace=1 records suspend_resume events directly in the console
zone while printk consoles can be suspended. Look for the last ramoops-pm:
line, including machine_suspend and dpm_resume_noirq begin/end. A missing
end narrows the stage but does not identify a driver. The mono_us clock
excludes time in suspend. Treat the captured console as a private log.

    bash scripts/fire-hs2-pair.sh --root > port.txt
    # Collect stock.txt on the reference handset with the same script.
    bash scripts/fire-hs2-pair.sh --diff stock.txt port.txt

MD_SIM_TYPE now registers on the CCCI system port without requiring an
SCP probe. The first receipt is logged without the type. This is separate
from getting an HS2 response. In fire_md1_requests, match RPC slots and
opcodes to the request detail (sim=0 means unknown). The FS 0x1022 first
scalar is a candidate only when the reply begins with a recognized header.
The vendor operation result before fragmentation is not available here.
Transport rc remains the CCIF result. In fire_md1_details, us uses the
same HS1 origin as the request trace, ms counts from the HS1 reply and
valid is a bitmask of sampled queue IDs. last_tx_read_change_ms is the
last observed movement between valid samples (zero if unseen), not an
acknowledgement of the operation. Compare both reports through READY,
radio service startup, network registration and data.

## Fire MD1 startup profiles

Build with the usual Fire device config. To allow Magisk to select a
saved profile before the first MD1 start, add this line once to the
Fire BoardConfig after the existing BOARD_KERNEL_CMDLINE assignment.

    BOARD_KERNEL_CMDLINE += ccci_md_all.fire_md_wait_profile=1

The modem waits up to eight seconds for a profile on its first start
with that flag. Without it, a Magisk hook that runs after MD1 starts
will configure the next modem restart. Keep the existing NV partitions.

From an authorized ADB host with root access:

    bash scripts/fire-md-profile.sh show
    bash scripts/fire-md-profile.sh set 31
    bash scripts/fire-md-profile.sh reset

The vendor modem service handles the reset request. Check dmesg for a
new "start profile=" line to confirm it actually restarted. For a cold
boot, run "save 31" before rebooting. This installs a Magisk
post-fs-data script and writes the selection to /data/adb/fire-md-profile.
Use "save 0" to return to the baseline on the next boot. On the same
boot, "set" changes the next MD1 start without overwriting the saved value.

The mask is the sum of the desired switches.

  * 0 baseline
  * 1 bounded MT6358 VMODEM selector test with the existing 750 mV DT vote
  * 2 cellular oscillator output XO_CEL
  * 4 INFRA AES and modem temperature clocks
  * 8 temporary SPM source clock request during the handshake
  * 16 report the modemfixed external 32 kHz crystal assumption
  * 31 all five changes

The legacy fire_vmodem_hs2 flag still enables the VMODEM experiment.
Leave it disabled when comparing masks. The current regulator already
writes ELR0 and reads DBG0, and the FSM already holds VCORE through HS2.
The profile does not select SCP firmware or change the RF RPC ABI.

Collect a fresh report with bash scripts/fire-hs2-pair.sh --root after
each attempt. Its sysfs and proc snapshots describe the first boot.
Use dmesg's latest start profile, voltage samples and outcome after an
in-place reset. Compare against a baseline boot on the same handset.
