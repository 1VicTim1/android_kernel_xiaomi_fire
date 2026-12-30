#!/usr/bin/env bash
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../../../.." && pwd)
cd "$root"
repos=(frameworks/native hardware/xiaomi vendor/xiaomi/fire hardware/xiaomi)
files=(../frameworks_native/0001-libgui-feed-frames-to-mtk-fpsgo.patch fingerprint.patch vendor.patch fingerprint-registration.patch)
rc=vendor/xiaomi/fire/proprietary/vendor/etc/init/nfc-service-nxp.rc
for needle in 'service vendor.nfc_hal_service /vendor/bin/hw/android.hardware.nqnfc-service.nxp' 'ro.boot.board_id=S98029AA1' 'ro.boot.board_id=S98029BA1' 'start vendor.nfc_hal_service'; do
    grep -Fq "$needle" "$rc" || { echo "Unexpected NFC init configuration: $rc" >&2; exit 1; }
done
pending=()
for i in "${!files[@]}"; do
    patch="$here/${files[i]}"
    repo="${repos[i]}"
    if git -C "$repo" apply --reverse --check "$patch" 2>/dev/null; then
        echo "$repo already patched"
    elif git -C "$repo" apply --check "$patch"; then
        pending+=("$i")
    else
        echo "Incompatible sources in $repo" >&2
        exit 1
    fi
done
for i in "${pending[@]}"; do
    git -C "${repos[i]}" apply "$here/${files[i]}"
    echo "Patched ${repos[i]}"
done
