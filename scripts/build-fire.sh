#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0
# Build with Android prebuilts or a standalone LLVM + Rust environment.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd -P)
out=$(realpath -m "${FIRE_OUT:-$root/../out-fire-6.12}")
jobs=${JOBS:-$(nproc)}
case "${1:-image}" in
    check) targets=(drivers/spi/spi-mt65xx.o
                    drivers/mtk-vendor/drivers/gpu/drm/panel/
                    drivers/mtk-vendor/drivers/gpu/drm/mediatek/mediatek_v2/mtk_dsi.o
                    drivers/char/hw_random/
                    drivers/mtk-vendor/fire/{fire_charger,fire_battery,fire_gauge,fire_husb311}.o
                    drivers/usb/musb/
                    drivers/mtk-vendor/drivers/misc/mediatek/eccci/
                    drivers/mtk-vendor/drivers/input/fingerprint/
                    drivers/mtk-vendor/fire/fire_vibrator.o
                    drivers/mtk-vendor/drivers/input/touchscreen/focaltech_FT8720/
                    drivers/mtk-vendor/drivers/nfc/pn557/
                    drivers/mtk-vendor/drivers/misc/mediatek/ccmni/
                    drivers/mtk-vendor/fire/fire_accdet.o
                    drivers/mtk-vendor/sound/soc/mediatek/{common,mt6768}/
                    drivers/mtk-vendor/sound/soc/codecs/{sipa,aw87xxx}/
                    sound/soc/codecs/mt6358.o) ;;
    image) targets=(Image.lz4) ;;
    *) echo "Usage: $0 [check|image]" >&2; exit 2 ;;
esac
if [[ "$out" == "$root" || -e "$out/build.ninja" || -d "$out/target/product" ]]; then
    echo "Choose a dedicated kernel FIRE_OUT outside the Android build output" >&2
    exit 2
fi
cd "$root"
mkdir -p "$out"
export ARCH=arm64 LLVM="${LLVM:-1}" LLVM_IAS=1

# crDroid normally keeps the kernel at $ANDROID_BUILD_TOP/kernel/xiaomi/fire.
# A standalone shell does not inherit Soong's tool search paths.
top=${ANDROID_BUILD_TOP:-}
if [[ -z "$top" ]]; then
    parent=$(dirname "$root")
    while [[ "$parent" != / ]]; do
        if [[ -d "$parent/prebuilts/clang/host/linux-x86" ]]; then
            top=$parent
            break
        fi
        parent=$(dirname "$parent")
    done
fi

# Prefer the branch's pinned releases, then the newest installed revision.
find_prebuilt() {
    local preferred=$1 pattern=$2 tool=$3 directory
    if [[ -x "$preferred/bin/$tool" ]]; then
        echo "$preferred"
        return
    fi
    while IFS= read -r directory; do
        if [[ -x "$directory/bin/$tool" ]]; then
            echo "$directory"
            return
        fi
    done < <(compgen -G "$pattern" | sort -Vr)
}

if [[ -n "$top" && -d "$top/prebuilts" ]]; then
    source "$root/build.config.constants"
    pre=$(cd "$top/prebuilts" && pwd -P)
    clang_host=$pre/clang/host/linux-x86
    rust_host=$pre/rust/linux-x86
    clang_dir=$(find_prebuilt "$clang_host/clang-$CLANG_VERSION" "$clang_host/clang-r[0-9]*" clang)
    rust_dir=$(find_prebuilt "$rust_host/$RUSTC_VERSION" "$rust_host/[0-9]*" rustc)
    if [[ -n "$clang_dir" && "$LLVM" == 1 ]]; then
        export PATH="$clang_dir/bin:$PATH"
        for lib in "$clang_dir/lib" "$clang_dir/lib64"; do
            if [[ -f "$lib/libclang.so" ]]; then
                export LIBCLANG_PATH="$lib"
                break
            fi
        done
    fi
    if [[ -n "$rust_dir" ]]; then
        export PATH="$rust_dir/bin:$PATH"
        export RUST_LIB_SRC="$rust_dir/lib/rustlib/src/rust/library"
    fi
    host=$pre/build-tools/linux-x86
    if ! command -v bison >/dev/null && [[ -x "$host/bin/bison" && -d "$pre/build-tools/common/bison" ]]; then
        export BISON_PKGDATADIR="$pre/build-tools/common/bison"
        export M4="$host/bin/m4"
    fi
    kt=$pre/kernel-build-tools/linux-x86
    export PATH="$pre/clang-tools/linux-x86/bin:$PATH:$host/bin:$kt/bin"
    if ! command -v bc >/dev/null && [[ -x "$host/bin/gavinhoward-bc" ]]; then
        mkdir -p "$out/fire-host/bin"
        ln -sfn "$host/bin/gavinhoward-bc" "$out/fire-host/bin/bc"
        export PATH="$out/fire-host/bin:$PATH"
    fi
    # Supply libelf and libdw to kernel host tools without overriding system OpenSSL.
    if [[ ! -f /usr/include/libelf.h || ! -f /usr/include/elfutils/libdw.h ]] &&
       [[ -f "$kt/include/libelf.h" && -f "$kt/lib64/libelf.so" && -f "$kt/lib64/libdw.so" ]]; then
        mkdir -p "$out/fire-host/lib"
        ln -sfn "$kt/lib64/libelf.so" "$out/fire-host/lib/libelf.so"
        ln -sfn "$kt/lib64/libdw.so" "$out/fire-host/lib/libdw.so"
        export HOSTCFLAGS="${HOSTCFLAGS:-} -idirafter $kt/include"
        export HOSTLDFLAGS="${HOSTLDFLAGS:-} -L$out/fire-host/lib -Wl,-rpath,$kt/lib64"
    fi
fi

prefix='' suffix=''
case "$LLVM" in
    */) prefix=$LLVM ;;
    -*) suffix=$LLVM ;;
esac
cc="${prefix}clang${suffix}"
missing=()
for tool in "$cc" "${prefix}ld.lld${suffix}" rustc bindgen flex bison m4 bc make; do
    command -v "$tool" >/dev/null || missing+=("$tool")
done
if [[ "${targets[0]}" == Image.lz4 ]] && ! command -v lz4 >/dev/null; then
    missing+=(lz4)
fi
if (( ${#missing[@]} )); then
    echo "Missing build tools: ${missing[*]}" >&2
    echo "Set ANDROID_BUILD_TOP to your ROM root or configure PATH. See BUILD_NOTES.md." >&2
    exit 1
fi
echo "Compiler: $(command -v "$cc")"
"$cc" --version
rustc --version
bindgen --version

unset KCONFIG_CONFIG
bash scripts/kconfig/merge_config.sh -m -O "$out" arch/arm64/configs/gki_defconfig fire_6_12.fragment
make O="$out" -j"$jobs" olddefconfig
for option in HW_RANDOM_FIRE_SEC FIRE_CHARGER MEDIATEK_MT6359_AUXADC SPI_MT65XX FIRE_TOUCHSCREEN_FT8720 RUST FIRE_MTK_SOUND \
              MTK_FINGERPRINT_SUPPORT GOODIX_FINGERPRINT FPC_FINGERPRINT \
              SND_SOC_MT6768_MT6358 SND_SOC_MT6358 SND_SOC_AW87XXX \
              SND_SOC_SIA8152S NXP_NFC_PN8XT FIRE_MTK_CCCI MTK_NET_CCMNI \
              FIRE_MTK_CONN CFG80211; do
    grep -Fx "CONFIG_$option=y" "$out/.config" || {
        echo "Missing CONFIG_$option=y in $out/.config" >&2
        exit 1
    }
done
make O="$out" -j"$jobs" "${targets[@]}"
if [[ "${targets[0]}" == Image.lz4 ]]; then
    image="$out/arch/arm64/boot/Image.lz4"
    test -s "$image"
    sha256sum "$image"
fi
