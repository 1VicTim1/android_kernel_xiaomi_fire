#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0
# Run on a host with adb and a rooted Fire. Unplug USB after startup.
# This is a pre-freeze trace, not a recorder for the noirq phase of sleep.
set -eu
adb shell -T 'su -c "sh -s"' <<'ANDROID'
set -eu
[ "$(id -u)" = 0 ] || { echo "Root required" >&2; exit 1; }
[ -r /dev/kmsg ] || { echo "Cannot read /dev/kmsg" >&2; exit 1; }
umask 077
dir=$(mktemp -d /data/local/tmp/fire-sleep.XXXXXX)
cd "$dir"
{
    uname -r
    cat /proc/uptime /sys/power/mem_sleep
    for p in /sys/module/pstore_blk/parameters/best_effort /sys/module/pstore_blk/parameters/blkdev /sys/power/suspend_stats/*; do
        if [ -r "$p" ]; then echo "$p=$(cat "$p")"; fi
    done
} >events
# No periodic polling or wake locks. Limit both runtime and output.
# cat reads whole /dev/kmsg records, unlike a shell doing single-byte reads.
nohup timeout 1800 sh -c '
    count=0
    if sync -d events 2>/dev/null; then
        flush_trace() { sync -d events; }
    elif sync events 2>/dev/null; then
        flush_trace() { sync events; }
    else
        flush_trace() { sync; }
    fi
    cat /dev/kmsg | while IFS= read -r msg; do
        case "$msg" in
            *"PM: suspend entry"*|*"PM: suspend exit"*|*fire-pm:*|*fire-panel:*|*fire-touch*|*dpm_run_callback*|*MTCMOS*|*gpufreq*ABORT*|*mtk_dsi*timeout*|*watchdog*lockup*) ;;
            *) continue ;;
        esac
        printf "%s\n" "$msg" >>events || exit 1
        count=$((count + 1))
        case "$msg" in
            *"PM: suspend entry"*|*"PM: suspend exit"*|*fire-pm:*|*failed*|*timeout*)
                flush_trace || exit 1 ;;
        esac
        [ "$count" -lt 4096 ] || exit 0
    done
' </dev/null >errors 2>&1 &
worker=$!
sleep 1
if ! kill -0 "$worker" 2>/dev/null; then
    cat errors >&2
    echo "Recorder exited early" >&2
    exit 1
fi
echo "Recording for up to 30 minutes. Unplug USB now. After reboot run:"
echo "adb shell \"su -c 'cat $dir/events $dir/errors'\""
ANDROID
