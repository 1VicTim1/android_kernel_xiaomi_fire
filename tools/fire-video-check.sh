#!/usr/bin/env bash
# Run from the host during playback. Does not require root or clear logs.
set -eu
adb shell sh <<'ANDROID'
uname -r
date
for f in /sys/class/video4linux/video*/name /sys/class/devfreq/*/governor /sys/class/devfreq/*/cur_freq /sys/class/devfreq/*/min_freq /sys/devices/system/cpu/cpufreq/policy*/scaling_*freq /sys/devices/system/cpu/cpufreq/policy*/scaling_governor /proc/sys/kernel/sched_pelt_multiplier /sys/kernel/ged/hal/custom_boost_gpu_freq /dev/cpuctl/top-app/cpu.uclamp.min; do
    if [ -r "$f" ]; then echo "$f $(cat "$f")"; fi
done
ls -ld /dev/video* /dev/*vcu* /sys/kernel/fpsgo
for prop in vendor.powerhal.init init.svc.android-hardware-media-c2-hal; do
    echo "$prop=$(getprop "$prop")"
done
ps -A -o NAME | grep -Ei 'power-service|mtkpower|media.c2|codec2|vcu'
logcat -d -b main -b system -b crash -t 3500 -v threadtime -s CCodec MediaCodec Codec2Client CCodecBufferChannel ACodec | grep -Ei 'decoder|c2\.|OMX\.|timeout|error|died|failed' | grep -iv 'http' | tail -100
dumpsys -t 4 media.codec | grep -Ei 'decoder|c2\.|OMX\.|dropped|skipped|denied' | head -80
dumpsys -t 4 android.hardware.power.IPower/default | grep -Ei 'hint|launch|interaction|game|sustained|boost|uclamp|denied'
date
ANDROID
