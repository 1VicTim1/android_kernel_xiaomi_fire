#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0
# Read-only. Run from an authorized adb host just after boot.
set -eu
adb wait-for-device
shell=(sh)
if [[ ${FIRE_ROOT:-0} == 1 ]]; then
    shell=(su -c sh)
fi
adb shell "${shell[@]}" <<'ANDROID'
echo "kernel=$(uname -r) slot=$(getprop ro.boot.slot_suffix) uptime=$(cut -d' ' -f1 /proc/uptime)"
pattern='fire-auxadc:|CCISM|fire-md1:|SPM MD1 clock|MD1 clock request|MT6768 MD1 SPM|md source (request|requeset|release|ack|settle) fail|spmfw init|DRAM type=|dram step|dvfsrc.*(init:|start:|unrecognized|bootloader)|MD1 boot|md-vmodem|md_state change|HS1|HS2|send runtime data|CCIF_CLK_RELEASE|early exception detected|TX:ERR rbf write'
echo '== First MD1 boot, current kernel =='
for attr in spm_boot md1_boot ccif_boot; do
    found=0
    for f in /sys/bus/platform/devices/*/"$attr"; do
        if [ -r "$f" ]; then
            echo "$f"
            cat "$f" && found=1
        fi
    done
    [ "$found" = 1 ] || echo "$attr unavailable"
done
echo '== First HS1 request trace =='
if [ -r /proc/fire_md1_requests ]; then
    cat /proc/fire_md1_requests
else
    echo 'Trace unavailable. Requires a kernel with the trace and a permitted root shell.'
fi
echo '== First HS2 queue details =='
if [ -r /proc/fire_md1_details ]; then
    cat /proc/fire_md1_details
else
    echo 'Queue detail trace unavailable. Requires a kernel with the detail trace and a permitted root shell.'
fi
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
dt_root=/sys/firmware/devicetree/base
[ -d "$dt_root" ] || dt_root=/proc/device-tree
# Follow the /proc/device-tree symlink and compare relative paths only.
(
    cd "$dt_root" || exit 1
    find . -type d 2>/dev/null | while IFS= read -r node; do
        case "$node" in
            ./reserved-memory/*) props="reg size alignment alloc-ranges no-map reusable" ;;
            */MD1-SIM*-HOT-PLUG-EINT*|*/MD1_SIM*_HOT_PLUG_EINT*)
                props="interrupts debounce sockettype dedicated src-pin src_pin status" ;;
            */md_attr_node*|*/md-attr-node*) props=attributes ;;
            */*ccci*|*/*ccif*|*/*dvfsrc*|*/*vmodem*|*/*md1*|*/*mdauxadc*)
                props="status reg interrupts md-vmodem-supply dvfsrc-vcore-supply io-channels regulator-min-microvolt regulator-max-microvolt" ;;
            *) continue ;;
        esac
        echo "dt-node:${node#./}"
        if [ "$props" = attributes ]; then
            for f in "$node"/*; do
                [ -f "$f" ] && [ -r "$f" ] || continue
                [ "$(wc -c < "$f")" = 4 ] || continue
                echo "dt:${f#./}=$(od -An -tx1 "$f" | tr -d '[:space:]')"
            done
        else
            for prop in $props; do
                f=$node/$prop
                [ -r "$f" ] || continue
                echo "dt:${f#./}=$(od -An -v -tx1 "$f" | tr -d '[:space:]')"
            done
        fi
    done
) | LC_ALL=C sort
for f in /sys/module/*/parameters/spmfw_idx /sys/bus/platform/devices/*/dram_level; do
    if [ -r "$f" ]; then echo "$f=$(cat "$f")"; fi
done
echo "vendor=$(getprop ro.vendor.build.fingerprint)"
echo "board_id=$(getprop ro.boot.board_id) vendor_device=$(getprop ro.product.vendor.device)"
echo "rpcd=$(getprop init.svc.ccci_rpcd)"
echo "md1_status=$(getprop vendor.mtk.md1.status)"
if [ -r /proc/interrupts ]; then
    grep -iE 'CCIF_AP_DATA|CLDMA|MD_WDT' /proc/interrupts || true
fi
for iface in /sys/class/net/ccmni*; do
    if [ -r "$iface/operstate" ]; then
        echo "${iface##*/} state=$(cat "$iface/operstate") rx=$(cat "$iface/statistics/rx_packets") tx=$(cat "$iface/statistics/tx_packets")"
    fi
done
echo "mdinit=$(getprop init.svc.ccci_mdinit)"
if [ -r /vendor/bin/ccci_mdinit ]; then sha256sum /vendor/bin/ccci_mdinit; fi
echo "baseband=$(getprop gsm.version.baseband)"
echo "network=$(getprop gsm.network.type)"
echo "sim_state=$(getprop gsm.sim.state)"
echo "boot_completed=$(getprop sys.boot_completed)"
ANDROID
