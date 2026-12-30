#!/usr/bin/env bash
# Run from the host, start a game after the first samples and return home before the end.
set -eu
adb shell sh <<'ANDROID'
uname -r
echo "Power HAL init=$(getprop vendor.powerhal.init)"
echo "MTKPower=$(getprop init.svc.vendor.fire-mtkpower) GAME=$(getprop vendor.fire.fpsgo)"
lshal 2>/dev/null | grep -E "IMtkPerf|IMtkPower" || true
ls -lZ /proc/perfmgr/perf_ioctl /sys/kernel/fpsgo/composer/control_hwui
power_snapshot() {
    dumpsys -t 3 android.hardware.power.IPower/default 2>&1 |
        grep -iE 'game|launch|interaction|hintmanager|denied|failed|not found|timeout' ||
        echo 'No matching Power HAL dump lines'
    dumpsys -t 3 thermalservice | grep 'Thermal Status'
}
sample() {
    if [ -r "$1" ]; then
        head -n 1 "$1" 2>&1
    elif [ -e "$1" ]; then
        echo denied
    else
        echo unavailable
    fi
}
power_snapshot
cpu=/sys/devices/system/cpu/cpufreq
fps=/sys/kernel/fpsgo
i=0
while [ "$i" -lt 30 ]; do
    printf '%s little_kHz=%s big_kHz=%s top_min=%s gpu_opp=%s dram_Hz=%s fpsgo=%s hwui=%s boost=%s\n' \
        "$(date +%T)" "$(sample "$cpu/policy0/scaling_min_freq")" \
        "$(sample "$cpu/policy6/scaling_min_freq")" \
        "$(sample /dev/cpuctl/top-app/cpu.uclamp.min)" \
        "$(sample /sys/kernel/ged/hal/custom_boost_gpu_freq)" \
        "$(sample /sys/class/devfreq/mtk-dvfsrc-devfreq/min_freq)" \
        "$(sample "$fps/common/fpsgo_enable")" "$(sample "$fps/composer/control_hwui")" \
        "$(sample "$fps/composer/is_fpsgo_boosting")"
    echo "game=$(getprop vendor.fire.fpsgo) fpsgo_control=$(sample "$fps/composer/fpsgo_control")"
    i=$((i + 1))
    sleep 1
done
power_snapshot
exit 0
ANDROID
