#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0
# Run from a host with adb after reproducing the issue in Android.
set -eu
adb shell sh <<'ANDROID'
echo "Kernel $(uname -r)"
echo "Boot complete: $(getprop sys.boot_completed)"
if [ -r /proc/config.gz ]; then
    zcat /proc/config.gz | grep -E '^CONFIG_(FIRE_TOUCHSCREEN_FT8720|MTK_FINGERPRINT_SUPPORT|GOODIX_FINGERPRINT|FPC_FINGERPRINT|FIRE_MTK_SOUND|SND_SOC_MT6358|NXP_NFC_PN8XT|FIRE_MTK_CCCI|MTK_NET_CCMNI|FIRE_MTK_CONN|CFG80211)='
fi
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
echo 'Audio and NFC'
cat /proc/asound/cards /proc/asound/pcm
ls -l /dev/nq-nci
dumpsys nfc | grep -iE 'mState=|mIsNfcEnabled|mIsHalBound' | head -10
echo 'MD1 boot and hardware events'
getprop vendor.mtk.md1.status
service check android.hardware.radio.data.IRadioData/slot1
service check phone
# The brief warning log below omits informational boot diagnostics.
pattern='ccci.*(HS1|HS2|MD1 boot|md_state change|md-vmodem)|fire_vibrator|leds/vibrator|leds vibrator|pn8xt_nfc_pwr|nfc_dev_ioctl|NfccReset'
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
