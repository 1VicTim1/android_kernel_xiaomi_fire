#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0
# Run from a host with adb after reproducing the issue in Android.
set -eu
if [[ ${1:-} == --pstore ]]; then
    # Read as root before another reboot. Do not mount, clear, or read pmsg.
    adb shell -T 'su -c "sh -s"' <<'PSTORE'
set -eu
[ "$(id -u)" = 0 ] || { echo "Root required" >&2; exit 1; }
echo "kernel=$(uname -r) bootreason=$(getprop ro.boot.bootreason)"
grep ' /sys/fs/pstore ' /proc/mounts || echo 'pstore not mounted'
for path in /sys/module/pstore/parameters/backend /sys/module/ramoops/parameters/*; do
    if [ -r "$path" ]; then echo "$path=$(cat "$path")"; fi
done
echo '== Current boot registration =='
dmesg | grep -iE 'ramoops|pstore:|reserve_mem:' | grep -v 'command line:' || true
found=0
for f in /sys/fs/pstore/console-ramoops* /sys/fs/pstore/dmesg-ramoops*; do
    [ -r "$f" ] || continue
    found=1
    echo "== $f ($(wc -c < "$f") bytes) =="
    cat "$f"
    echo
done
if [ "$found" = 0 ]; then
    echo 'No readable ramoops console or oops record. Compare registration and mem_address across boots.'
fi
PSTORE
    exit
fi
adb shell sh <<'ANDROID'
echo "Kernel $(uname -r)"
echo "Boot complete: $(getprop sys.boot_completed)"
echo 'Display and suspend history (pstore may belong to an older kernel)'
wake='dvfsrc|spmfw init|DRAM type=|dram step|ramoops|pstore: Registered|fire-panel|fire-pm:|PM: (suspend|resume|failed)|dpm_run_callback|musb.*(timeout|fail|error)|mtk_dsi.*(timeout|fail|error)'
for path in /proc/device-tree/reserved-memory/*/compatible; do
    if [ -r "$path" ] && grep -aq ramoops "$path"; then echo "ramoops DT: $path"; fi
done
echo "Boot reason: $(getprop ro.boot.bootreason)"
for path in /sys/module/pstore/parameters/backend /sys/module/ramoops/parameters/pm_trace \
            /sys/module/pstore_blk/parameters/best_effort /sys/module/pstore_blk/parameters/blkdev \
            /sys/power/mem_sleep /sys/devices/system/cpu/cpuidle/current_driver \
            /sys/power/suspend_stats/* /sys/power/pm_wakeup_irq /sys/power/wakeup_count; do
    if [ -r "$path" ]; then echo "$path=$(cat "$path")"; fi
done
echo 'CPU idle counters since boot (s2idle fallback uses ordinary usage)'
for state in /sys/devices/system/cpu/cpu[0-9]*/cpuidle/state*; do
    [ -r "$state/name" ] || continue
    printf '%s' "$state"
    for attr in name disable latency usage rejected s2idle/usage; do
        if [ -r "$state/$attr" ] && read -r value < "$state/$attr"; then
            printf ' %s=%s' "$attr" "$value"
        fi
    done
    echo
done
previous=0
for path in /sys/fs/pstore/console-* /sys/fs/pstore/dmesg-*; do
    [ -r "$path" ] || continue
    echo "$path"
    previous=1
    grep -aiE "Linux version|Kernel panic|watchdog|blocked for more than|$wake" "$path" | tail -100
done
[ "$previous" = 1 ] || echo "No readable previous pstore console or crash log"
if dmesg >/dev/null 2>&1; then
    dmesg | grep -iE "$wake" | tail -100
else
    logcat -b kernel -d -v threadtime | grep -iE "$wake" | tail -100
fi
if [ -r /proc/config.gz ]; then
    zcat /proc/config.gz | grep -E '^CONFIG_(HW_RANDOM_FIRE_SEC|FIRE_CHARGER|FIRE_TOUCHSCREEN_FT8720|MTK_FINGERPRINT_SUPPORT|GOODIX_FINGERPRINT|FPC_FINGERPRINT|FIRE_MTK_SOUND|SND_SOC_MT6358|NXP_NFC_PN8XT|FIRE_MTK_CCCI|MTK_NET_CCMNI|FIRE_MTK_CONN|CFG80211|USB_INVENTRA_DMA|MUSB_PIO_ONLY|SWIOTLB|FIRE_MTK_VDEC|VIDEO_MEDIATEK_VCU|MTK_FPSGO_V3)='
fi
echo 'Boot slot, hint configuration and DMA options'
getprop ro.boot.slot_suffix
echo "Power HAL config property: $(getprop vendor.powerhal.config)"
for path in /vendor/etc/powerhint.json /vendor/etc/powerhint-g75.json; do
    if [ -r "$path" ]; then sha256sum "$path"; fi
done
echo "VCU service: $(getprop init.svc.v3avpud)"
for path in /sys/devices/system/cpu/cpufreq/policy*/cpuinfo_max_freq; do
    if [ -r "$path" ]; then echo "$path=$(cat "$path")"; fi
done
for prop in r-fg-value car-tune-value; do
    path=/proc/device-tree/pwrap@1000d000/mt6358-pmic/mtk_gauge/$prop
    if [ -r "$path" ]; then echo "$prop (big endian hex)=$(od -An -tx1 "$path")"; fi
done
if [ -r /proc/cmdline ]; then
    tr ' ' '\n' </proc/cmdline | grep '^swiotlb=' || echo 'No explicit swiotlb option'
fi
echo "Device $(getprop ro.product.device), uptime $(cat /proc/uptime)"
echo 'Thermal zones and cumulative CPU counters (compare two snapshots)'
for zone in /sys/class/thermal/thermal_zone*; do
    [ -r "$zone/temp" ] && [ -r "$zone/type" ] || continue
    echo "$zone $(cat "$zone/type")=$(cat "$zone/temp")"
done
grep '^cpu' /proc/stat
for policy in /sys/devices/system/cpu/cpufreq/policy*; do
    [ -r "$policy/stats/time_in_state" ] || continue
    echo "$policy frequency and ticks"
    cat "$policy/stats/time_in_state"
done
echo 'Boot, firmware RNG and power'
for path in /sys/class/misc/hw_random/rng_current /sys/class/misc/hw_random/rng_quality \
            /sys/touchpanel/double_tap /sys/touchpanel/wake_status \
            /sys/class/power_supply/battery/temp /sys/class/power_supply/usb/voltage_now \
            /sys/class/power_supply/usb/current_max /sys/class/power_supply/usb/voltage_max \
            /sys/class/power_supply/usb/online /sys/class/power_supply/usb/usb_type \
            /sys/class/power_supply/battery/current_now /sys/class/power_supply/battery/charge_counter \
            /sys/class/power_supply/battery/voltage_now /sys/class/power_supply/battery/status \
            /sys/class/typec/port0/port_type /sys/class/typec/port0/orientation; do
    if [ -r "$path" ]; then echo "$path=$(cat "$path")"; fi
done
grep -i 'fire-charger' /proc/interrupts
dmesg 2>/dev/null | grep -Ei 'fire-sec-rng|crng init done|fsck on /metadata|prng_seeder|fire-charger|charger IRQ unavailable|husb311 cc=' | head -40
logcat -b events -d -v brief | grep -E 'boot_progress_enable_screen|wm_boot_animation_done' | tail -2
logcat -b all -d -v brief | grep -Ei 'HWRNG read failed|fsck on /metadata|crng init done|fire-sec-rng' | head -12
dumpsys gfxinfo com.android.systemui | grep -Ei 'total frames rendered|janky frames|percentile:' | head -8
echo 'Touch, fingerprint and vibrator'
grep -Ei 'fts_ts|fpc|goodix|fingerprint' /proc/interrupts
grep -Ei 'focaltech|fts_ts|fpc|goodix|fingerprint' /proc/bus/input/devices
ls -l /dev/goodix_fp /sys/bus/spi/devices/*/clk_enable /sys/class/leds/vibrator/
for attr in state activate duration; do
    path=/sys/class/leds/vibrator/$attr
    if [ -r "$path" ]; then echo "$attr=$(cat "$path")"; fi
done
if [ "$(getprop ro.bootmode)" = recovery ] || [ -n "$(getprop ro.twrp.version)" ]; then
    echo 'Recovery: saved logs from previous boots, if available'
    for log in /sys/fs/pstore/console-ramoops* /sys/fs/pstore/dmesg-ramoops*; do
        [ -r "$log" ] || continue
        echo "$log"
        grep -aiE 'Linux version|fire-fts|fire-touch|fts-rate using|goodix|fpc1542|vibr|pn557|nq-nci|asoc|mt6358|ccmni|fire-md1|ccci.*(fail|error|HS1|HS2|MD1 boot|md_state change)' "$log" | tail -180
    done
    exit 0
fi
echo 'Android wake state and recent display requests'
dumpsys -t 3 power | grep -E 'mWakefulness=|mLast(Wake|Sleep)Time=|mIsPowered=|mPlugType=|Display Power:' | head -20
logcat -d -b system -b events -v threadtime |
    grep -iE 'screen_toggled|power_screen_state|PowerManagerService.*(waking up|sleep|powered)|DisplayPowerController.*(doze|screen state)|BatteryService.*plug' |
    tail -60
echo 'Audio and NFC'
cat /proc/asound/cards /proc/asound/pcm
ls -l /dev/nq-nci
dumpsys nfc | grep -iE 'mState=|mIsNfcEnabled|mIsHalBound' | head -10
echo 'Live DRAM controller properties (big-endian cells)'
for prop in dram_type freq_step; do
    path=/proc/device-tree/dramc@1022a000/$prop
    if [ ! -r "$path" ]; then
        echo "$prop unavailable"
        continue
    fi
    printf '%s:' "$prop"
    od -An -v -tu1 "$path" | while read -r bytes; do
        set -- $bytes
        while [ "$#" -ge 4 ]; do
            printf ' %d' "$((($1 << 24) | ($2 << 16) | ($3 << 8) | $4))"
            shift 4
        done
    done
    echo
done
echo 'MD1 boot and hardware events'
for prop in vendor.mtk.md1.status vendor.ril.mtk gsm.version.baseband; do
    echo "$prop=$(getprop "$prop")"
done
for slot in slot1 slot2; do
    for iface in data.IRadioData modem.IRadioModem sim.IRadioSim network.IRadioNetwork voice.IRadioVoice messaging.IRadioMessaging; do
        service check "android.hardware.radio.$iface/$slot"
    done
done
service check phone
service check isub
echo "Global mobile_data=$(settings get global mobile_data)"
# The brief warning log below omits informational boot diagnostics.
pattern='fire-gauge: R_FG|software IO TLB|swiotlb|musb.*DMA addr|ccci.*(HS1|HS2|MD1 boot|md_state change|md-vmodem)|fire_vibrator|leds/vibrator|leds vibrator|pn8xt_nfc_pwr|nfc_dev_ioctl|NfccReset'
if ! dmesg 2>/dev/null | grep -iE "$pattern"; then
    logcat -b kernel -d -v brief | grep -iE "$pattern" || echo 'Kernel events unavailable'
fi
echo 'Mobile data and Wi-Fi'
getprop gsm.sim.state
getprop gsm.network.type
dumpsys telephony.registry | grep -E 'mDataConnection(State|NetworkType)='
dumpsys wifi | grep -E 'Wi-Fi is |mWifiState |Supplicant state:|mLastScanFailureReason' | head -15
for net in /sys/class/net/ccmni* /sys/class/net/wlan*; do
    [ -d "$net" ] || continue
    echo "${net##*/} state=$(cat "$net/operstate") rx=$(cat "$net/statistics/rx_packets") tx=$(cat "$net/statistics/tx_packets")"
done
echo 'Recent driver and service errors (review before sharing)'
logcat -b main -b system -b radio -b kernel -d -t 4000 -v brief '*:W' |
    grep -iE 'fire-fts|fire-touch|goodix|fingerprint|fpc1542|vibr|fire-md1|pn557|nq-nci|nfc|asoc|mt6358|audiohal|audioflinger|ccci|ccmni|DataNetworkController|wlan|wmt|WifiNative|WifiClientModeImpl|supplicant' |
    tail -100
ANDROID
