#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0
# Run on an authorized ADB host with a rooted Fire handset.
set -eu

usage() {
    echo "Usage: $0 show | set MASK | save MASK | reset" >&2
    echo "MASK 0..31: 1 VMODEM, 2 XO_CEL, 4 infra clocks, 8 SPM, 16 RTC" >&2
    exit 2
}

action=${1:-show}
mask=${2:-0}
case "$action" in
    show|reset) [[ $# -le 1 ]] || usage ;;
    set|save) [[ $# == 2 && $mask =~ ^([0-9]|[12][0-9]|3[01])$ ]] || usage ;;
    *) usage ;;
esac

adb shell -T "su -c 'sh -s $action $mask'" <<'ANDROID'
set -eu
action=$1
mask=$2
params=/sys/module/ccci_md_all/parameters
param=$params/fire_md_profile
saved=/data/adb/fire-md-profile
hook_dir=/data/adb/post-fs-data.d
hook=$hook_dir/20-fire-md-profile.sh

[ -e "$param" ] || { echo "This boot image has no MD1 profile control" >&2; exit 1; }

case "$action" in
    show)
        printf 'next_profile='
        cat "$param"
        if [ -f "$saved" ]; then
            printf 'saved_profile='
            cat "$saved"
        fi
        printf 'md1_status=%s\n' "$(getprop vendor.mtk.md1.status)"
        dmesg | grep -E 'fire-md1: (start profile=|profile=.*outcome=|saved profile wait)' | tail -8 || true
        ;;
    set)
        printf '%s\n' "$mask" > "$param"
        echo "Next MD1 start: profile $mask"
        ;;
    save)
        # Magisk runs executable scripts here early in post-fs-data.
        command -v magisk >/dev/null 2>&1 || {
            echo "Persisting a profile needs Magisk on this build. Use set for this boot." >&2
            exit 1
        }
        umask 077
        mkdir -p "$hook_dir"
        tmp_hook=$(mktemp "$hook_dir/.fire-md-profile.XXXXXX")
        tmp_profile=$(mktemp /data/adb/.fire-md-profile.XXXXXX)
        cat > "$tmp_hook" <<'BOOT'
#!/system/bin/sh
param=/sys/module/ccci_md_all/parameters/fire_md_profile
[ -w "$param" ] || exit 0
IFS= read -r profile < /data/adb/fire-md-profile || exit 0
case "$profile" in
    [0-9]|[12][0-9]|3[01]) printf '%s\n' "$profile" > "$param" ;;
esac
BOOT
        printf '%s\n' "$mask" > "$tmp_profile"
        chmod 0700 "$tmp_hook"
        mv -f "$tmp_hook" "$hook"
        mv -f "$tmp_profile" "$saved"
        printf '%s\n' "$mask" > "$param"
        echo "Saved profile $mask for Magisk and for the next MD1 start"
        ;;
    reset)
        printf '1\n' > /sys/kernel/md/fire_md_reset
        echo "Sent MD1 reset request to the vendor modem service"
        ;;
esac
ANDROID
