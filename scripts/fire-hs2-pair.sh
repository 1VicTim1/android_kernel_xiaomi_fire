#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0
# Read-only. Run from an authorized adb host just after boot.
set -eu
# ANDROID_SERIAL selects one phone. FIRE_ROOT=1 uses su on rooted builds.
# Compare saved DT reports with: bash scripts/fire-hs2-pair.sh --diff first.txt second.txt
if [[ ${1:-} == --diff || ${1:-} == --compare ]]; then
    [[ $# == 3 ]] || { echo "Usage: $0 --diff STOCK PORT" >&2; exit 2; }
    dt_rows() { tr -d '\r' < "$1" | grep -E '^dt(-node)?:' | LC_ALL=C sort; }
    for report in "$2" "$3"; do
        if ! grep -q '^dt:.*io-channels=' "$report"; then
            echo "Missing modem ADC data in $report" >&2
            exit 2
        fi
    done
    diff -u --label "$2" --label "$3" <(dt_rows "$2") <(dt_rows "$3")
    exit
fi
if [[ ${1:-} == --rf-diff ]]; then
    [[ $# == 3 ]] || { echo "Usage: $0 --rf-diff FIRST SECOND" >&2; exit 2; }
    rf_rows() {
        tr -d '\r' < "$1" | awk '
            /fire-md1: HS1 (board ADC|memory|smem) / {
                sub(/^.*fire-md1: /, ""); print
            }
            $3 ~ /^rpc-(rx|tx)$/ && $7 ~ /^400[23679e]$/ {
                $1 = $2 = ""; sub(/^  /, ""); print
            }
            /^dt:.*(GPIO[_-]FDD|md_drdi_rf_set_idx|md[_-]auxadc.*io-channels)/ { print }
        '
    }
    for report in "$2" "$3"; do
        if ! grep -Eq 'fire-md1: HS1 board ADC|rpc-(rx|tx).* 400[23679e] ' "$report"; then
            echo "Missing RF boot trace in $report" >&2
            exit 2
        fi
    done
    diff -u --label "$2" --label "$3" <(rf_rows "$2") <(rf_rows "$3")
    exit
fi
adb wait-for-device
shell=(sh)
if [[ ${FIRE_ROOT:-0} == 1 || ${1:-} == --root ]]; then
    shell=(su -c sh)
fi
adb shell -T "${shell[@]}" <<'ANDROID'
echo "kernel=$(uname -r) slot=$(getprop ro.boot.slot_suffix) uptime=$(cut -d' ' -f1 /proc/uptime)"
if [ -r /proc/config.gz ]; then
    zcat /proc/config.gz | grep -E '^(# )?CONFIG_FIRE_(MTK_CCCI|SCP_CM4|MD_POWER)(=| )'
fi
pattern='fire-auxadc:|CCISM|fire-md1:|SPM MD1 clock|MD1 clock request|MT6768 MD1 SPM|md source (request|requeset|release|ack|settle) fail|spmfw init|DRAM type=|dram step|dvfsrc.*(init:|start:|unrecognized|bootloader)|MD1 boot|md-vmodem|MD1 using MT6768|md_ch =|md_state change|HS1|HS2|send runtime data|CCIF_CLK_RELEASE|early exception detected|TX:ERR rbf write|md_boot_status|seq number out-of-order|drop on channel 0|HS1 runtime ready|HS1 CCIF packet'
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
    {
        find . -type d 2>/dev/null
        # port_rpc.c looks up the compatible, not the DT node name.
        find . -name compatible -exec grep -al 'mediatek,md_attr_node' {} + 2>/dev/null |
            sed 's,/compatible$,,' | sed 's/^/attr:/'
    } | while IFS= read -r node; do
        case "$node" in
            attr:*) node=${node#attr:}; props=attributes ;;
            ./reserved-memory/*) props="compatible status reg size alignment alloc-ranges no-map reusable" ;;
            */MD1-SIM*-HOT-PLUG-EINT*|*/MD1_SIM*_HOT_PLUG_EINT*|*/md1_sim*_hot_plug_eint*)
                props="interrupts debounce sockettype dedicated src-pin src_pin status" ;;
            */md_attr_node*|*/md-attr-node*) props=attributes ;;
            */md-auxadc|*/md_auxadc) props="status io-channels" ;;
            */gpio) props="GPIO_SIM1_HOT_PLUG GPIO_SIM2_HOT_PLUG GPIO_FDD_BAND_SUPPORT_DETECT_1ST_PIN GPIO_FDD_BAND_SUPPORT_DETECT_2ND_PIN GPIO_FDD_BAND_SUPPORT_DETECT_3RD_PIN GPIO_FDD_BAND_SUPPORT_DETECT_4TH_PIN" ;;
            */mddriver*) props="status interrupts md-vmodem md-vmodem-supply dvfsrc-vcore-supply mediatek,md-generation mediatek,md_generation mediatek,power-flow-config mediatek,ap-plat-info mediatek,ap_plat_info mediatek,mdhif-type mediatek,mdhif_type mediatek,boot-status-value mediatek,offset-epon-md1 mediatek,cldma-capability mediatek,srclken-o1" ;;
            */auxadc@*) props="mediatek,cali-en-bit mediatek,cali-ge-bit mediatek,cali-oe-bit mediatek,cali-efuse-reg-offset" ;;
            */*ccci*|*/*ccif*|*/*cldma*|*/*dvfsrc*|*/*vmodem*|*/*md1*|*/*mdauxadc*|*/scp@*|*/spm@*|*/sleep@*|*/dramc@*)
                props="status reg interrupts md-vmodem-supply dvfsrc-vcore-supply io-channels regulator-min-microvolt regulator-max-microvolt mediatek,sram-size mediatek,sram_size memory-region scp_mem_key scp_mem_tbl dram_type freq_step" ;;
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
                [ -f "$f" ] && [ -r "$f" ] || continue
                echo "dt:${f#./}=$(od -An -v -tx1 "$f" | tr -d '[:space:]')"
            done
        fi
    done
) | LC_ALL=C sort -u
for f in /sys/module/*/parameters/spmfw_idx /sys/bus/platform/devices/*/dram_level; do
    if [ -r "$f" ]; then echo "$f=$(cat "$f")"; fi
done
echo "vendor=$(getprop ro.vendor.build.fingerprint)"
echo "board_id=$(getprop ro.boot.board_id) vendor_device=$(getprop ro.product.vendor.device)"
# Android init properties use the service name, which varies by vendor.
for name in ccci_rpcd ccci_mdinit mtkfusionrild ril-daemon; do
    for prefix in vendor. ""; do
        svc=$prefix$name
        state=$(getprop "init.svc.$svc")
        [ -z "$state" ] || echo "init.svc.$svc=$state"
    done
done
if command -v service >/dev/null 2>&1; then
    for type in modem sim data; do
        case "$type" in
            modem) iface=IRadioModem ;;
            sim) iface=IRadioSim ;;
            data) iface=IRadioData ;;
        esac
        for slot in 1 2; do
            service check "android.hardware.radio.$type.$iface/slot$slot"
        done
    done
fi
echo "rpcd=$(getprop init.svc.vendor.ccci_rpcd "$(getprop init.svc.ccci_rpcd)")"
echo "md1_status=$(getprop vendor.mtk.md1.status)"
if [ -r /proc/interrupts ]; then
    grep -iE 'CCIF_AP_DATA|CLDMA|MD_WDT' /proc/interrupts || true
fi
for iface in /sys/class/net/ccmni*; do
    if [ -r "$iface/operstate" ]; then
        echo "${iface##*/} state=$(cat "$iface/operstate") rx=$(cat "$iface/statistics/rx_packets") tx=$(cat "$iface/statistics/tx_packets")"
    fi
done
echo "mdinit=$(getprop init.svc.vendor.ccci_mdinit "$(getprop init.svc.ccci_mdinit)")"
if [ -r /vendor/bin/ccci_mdinit ]; then sha256sum /vendor/bin/ccci_mdinit; fi
echo "baseband=$(getprop gsm.version.baseband)"
echo "network=$(getprop gsm.network.type)"
echo "sim_state=$(getprop gsm.sim.state)"
echo "boot_completed=$(getprop sys.boot_completed)"
ANDROID
