#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0
# Run from a host with adb after reproducing the issue in Android.
set -eu
adb shell sh <<'ANDROID'
echo "Kernel $(uname -r)"
echo "Boot complete: $(getprop sys.boot_completed)"
if [ -r /proc/config.gz ]; then
    zcat /proc/config.gz | grep -E '^CONFIG_(FIRE_MTK_SOUND|SND_SOC_MT6358|NXP_NFC_PN8XT|FIRE_MTK_CCCI|MTK_NET_CCMNI|FIRE_MTK_CONN|CFG80211)='
fi
echo 'Audio and NFC'
cat /proc/asound/cards /proc/asound/pcm
ls -l /dev/nq-nci
dumpsys nfc | grep -iE 'mState=|mIsNfcEnabled|mIsHalBound' | head -10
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
    grep -iE 'pn557|nq-nci|nfc|asoc|mt6358|audiohal|audioflinger|ccci|ccmni|DataNetworkController|wlan|wmt|WifiNative|WifiClientModeImpl|supplicant' |
    tail -100
ANDROID
