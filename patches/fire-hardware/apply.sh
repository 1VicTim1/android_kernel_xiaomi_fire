#!/usr/bin/env bash
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../../../.." && pwd)
cd "$root"
repos=(frameworks/base frameworks/base vendor/xiaomi/fire frameworks/native hardware/xiaomi vendor/xiaomi/fire hardware/xiaomi system/core)
files=(display-state.patch systemui-sleep-power.patch mtkpower.patch ../frameworks_native/0001-libgui-feed-frames-to-mtk-fpsgo.patch fingerprint.patch vendor.patch fingerprint-registration.patch health-usb.patch)
rc=vendor/xiaomi/fire/proprietary/vendor/etc/init/nfc-service-nxp.rc
for needle in 'service vendor.nfc_hal_service /vendor/bin/hw/android.hardware.nqnfc-service.nxp' 'ro.boot.board_id=S98029AA1' 'ro.boot.board_id=S98029BA1' 'start vendor.nfc_hal_service'; do
    grep -Fq "$needle" "$rc" || { echo "Unexpected NFC init configuration: $rc" >&2; exit 1; }
done
pending=()
for i in "${!files[@]}"; do
    patch="$here/${files[i]}"
    repo="${repos[i]}"
    upgrade="${patch%.patch}-upgrade.patch"
    if git -C "$repo" apply --reverse --check "$patch" 2>/dev/null; then
        echo "$repo already patched"
    elif [[ -f "$upgrade" ]] && git -C "$repo" apply --check "$upgrade" 2>/dev/null; then
        files[i]="${upgrade##*/}"
        pending+=("$i")
    elif git -C "$repo" apply --check "$patch"; then
        pending+=("$i")
    else
        echo "Incompatible sources in $repo" >&2
        exit 1
    fi
done
# d8afd7e omits the backend. Fetch only during explicit patch preparation,
# never in Soong or at boot. Verify the original before editing DT_NEEDED.
backend=vendor/xiaomi/fire/proprietary/vendor/lib64/libpowerhal.so
digest=13e764c380e860b05296e2a34f4bb7c8280af5cd10a62559c42d894e3d90bdff
source_url=https://gitlab.com/gadgetn1k/redmi-fire-dump/-/raw/289bed2a2301f0fe413ff13080c7a5520aea628f/vendor/lib64/libpowerhal.so
command -v patchelf >/dev/null || { echo "Install patchelf to prepare Fire MTKPower" >&2; exit 1; }
tmp=$(mktemp "$backend.XXXXXXXX")
trap 'rm -f "$tmp"' EXIT
if [[ -n "${FIRE_POWERHAL_SOURCE:-}" ]]; then
    cp "$FIRE_POWERHAL_SOURCE" "$tmp"
elif [[ -f "$backend.orig" ]]; then
    cp "$backend.orig" "$tmp"
else
    curl -fsSL --retry 3 "$source_url" -o "$tmp"
fi
echo "$digest  $tmp" | sha256sum -c -
if [[ ! -e "$backend.orig" ]]; then
    cp "$tmp" "$backend.orig"
fi
patchelf --replace-needed libtinyxml2.so libtinyxml2-hos2.so "$tmp"
patchelf --print-needed "$tmp" | grep -Fx libtinyxml2-hos2.so
if [[ -e "$backend" ]]; then
    cmp -s "$backend" "$tmp" || { echo "Unexpected existing $backend" >&2; exit 1; }
else
    chmod 0644 "$tmp"
    mv "$tmp" "$backend"
fi

for i in "${pending[@]}"; do
    git -C "${repos[i]}" apply "$here/${files[i]}"
    echo "Patched ${repos[i]}"
done
