#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0
# Run in a configured LLVM + Rust kernel development environment.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd -P)
out=$(realpath -m "${FIRE_OUT:-$root/../out-fire-6.12}")
jobs=${JOBS:-$(nproc)}
case "${1:-image}" in
    check) targets=(drivers/spi/spi-mt65xx.o drivers/mtk-vendor/drivers/input/touchscreen/focaltech_FT8720/) ;;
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
unset KCONFIG_CONFIG
bash scripts/kconfig/merge_config.sh -m -O "$out" arch/arm64/configs/gki_defconfig fire_6_12.fragment
make O="$out" -j"$jobs" olddefconfig
for option in SPI_MT65XX FIRE_TOUCHSCREEN_FT8720 RUST; do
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
