#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0
# Read-only. Run from an authorized adb host just after boot.
set -eu
adb wait-for-device
adb shell sh <<'ANDROID'
echo "kernel=$(uname -r) slot=$(getprop ro.boot.slot_suffix) uptime=$(cut -d' ' -f1 /proc/uptime)"
pattern='spmfw init|DRAM type=|dram step|dvfsrc.*(init:|start:|unrecognized|bootloader)|MD1 boot|md-vmodem|md_state change|HS1|HS2|send runtime data|CCIF_CLK_RELEASE|early exception detected|TX:ERR rbf write'
echo '== First MD1 boot, current kernel =='
for attr in spm_boot md1_boot; do
    found=0
    for f in /sys/bus/platform/devices/*/"$attr"; do
        if [ -r "$f" ]; then
            echo "$f"
            cat "$f" && found=1
        fi
    done
    [ "$found" = 1 ] || echo "$attr unavailable"
done
echo '== Current boot only =='
if dmesg >/dev/null 2>&1; then
    dmesg | grep -iE "$pattern" || echo 'No matching dmesg records'
else
    echo 'dmesg unavailable; checking kernel logcat'
    logcat -b kernel -d -v threadtime | grep -iE "$pattern" || echo 'No matching logcat records'
fi
echo '== Live DT, big-endian hex =='
for name in dram_type freq_step; do
    f=/proc/device-tree/dramc@1022a000/$name
    if [ -r "$f" ]; then echo "$name=$(od -An -tx1 "$f")"; else echo "$name unavailable"; fi
done
for f in /sys/module/*/parameters/spmfw_idx /sys/bus/platform/devices/*/dram_level; do
    if [ -r "$f" ]; then echo "$f=$(cat "$f")"; fi
done
echo "vendor=$(getprop ro.vendor.build.fingerprint)"
echo "mdinit=$(getprop init.svc.ccci_mdinit)"
if [ -r /vendor/bin/ccci_mdinit ]; then sha256sum /vendor/bin/ccci_mdinit; fi
echo "baseband=$(getprop gsm.version.baseband)"
echo "network=$(getprop gsm.network.type)"
echo "sim_state=$(getprop gsm.sim.state)"
echo "boot_completed=$(getprop sys.boot_completed)"
ANDROID
