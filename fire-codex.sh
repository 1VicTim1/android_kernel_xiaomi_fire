#!/usr/bin/env bash
# Codex setup: bash fire-codex.sh setup (Debian 13, apt, root or sudo).
# Then run from MoonL1ght-Team/android_kernel_xiaomi_fire branch 6.12.
# bash fire-codex.sh audio | image | modules | config | merge
# Alternate input: BASE_CONFIG=/path/to/known-good.config; EXTRA_FRAGMENT=/path/to/local.fragment
# Supply LLVM_BIN=/path/to/clang-r536225/bin and Rust via PATH for Android prebuilts.
# No flashing, boot image packing or changes to the tracked kernel configuration.
set -euo pipefail
export LC_ALL=C ARCH=arm64 LLVM=1 LLVM_IAS=1
mode=${1:-config}
if [[ $mode == setup ]]; then
    admin=()
    if (( EUID != 0 )); then admin=(sudo); fi
    "${admin[@]}" apt-get update
    ver=19
    if ! apt-cache show clang-19 >/dev/null 2>&1; then ver=18; fi
    "${admin[@]}" env DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
      build-essential git ca-certificates python3 perl bc bison flex pkg-config \
      libssl-dev libelf-dev libdw-dev zlib1g-dev libncurses-dev openssl kmod cpio rsync \
      lz4 zstd xz-utils gzip dwarves device-tree-compiler \
      "clang-$ver" "llvm-$ver" "lld-$ver" "libclang-$ver-dev" rustc rust-src rustfmt bindgen
    echo "Installed host tools. Run bash fire-codex.sh audio in the 6.12 tree."
    exit 0
fi
case "$mode" in merge|config|audio|image|modules) ;; *) echo "Use setup, merge, config, audio, image or modules" >&2; exit 2;; esac
cd "${KERNEL_SRC:-$PWD}"
test -f fire_6_12.fragment && grep -Eq '^PATCHLEVEL = 12$' Makefile || {
    echo 'Expected fire kernel 6.12 checkout. Set KERNEL_SRC.' >&2; exit 2; }
out=$(realpath -m "${OUT:-$PWD/out/codex-fire}")
[[ "$out" != "$PWD" && "$out" != / ]] || exit 2
mkdir -p "$out"
exec > >(tee "$out/$mode.log") 2>&1
unset KCONFIG_CONFIG KBUILD_OUTPUT
base=${BASE_CONFIG:-arch/arm64/configs/gki_defconfig}
[[ -s $base && $(realpath "$base") != "$out/.config" ]] || exit 2
frags=("$base" fire_6_12.fragment)
if [[ -n ${EXTRA_FRAGMENT:-} ]]; then frags+=("$EXTRA_FRAGMENT"); fi
audio_opts=(SOUND SND SND_SOC FIRE_MTK_SOUND SND_SOC_MEDIATEK SND_SOC_MTK_BTCVSD
    SND_SOC_MT6768 SND_SOC_MT6768_MT6358 SND_SOC_MT6358 SND_SOC_SIA8152S
    SND_SOC_AW87XXX SND_SOC_MTK_SRAM COMMON_CLK_MT6768_AUDIOSYS MFD_MT6397
    REGULATOR_MT6358 REGMAP_I2C INPUT)
git rev-parse HEAD 2>/dev/null || echo 'Source archive'
grep -E '^(BRANCH|CLANG_VERSION|RUSTC_VERSION)=' build.config.constants
bash scripts/kconfig/merge_config.sh -m -O "$out" "${frags[@]}"
cp "$out/.config" "$out/requested.config"
if [[ $mode == merge ]]; then exit 0; fi
if [[ -z ${LLVM_BIN:-} ]]; then
    for v in 19 18; do
        if [[ -x /usr/lib/llvm-$v/bin/clang ]]; then LLVM_BIN=/usr/lib/llvm-$v/bin; break; fi
    done
fi
if [[ -n ${LLVM_BIN:-} ]]; then
    export PATH="$LLVM_BIN:$PATH"
    export LIBCLANG_PATH="${LIBCLANG_PATH:-$(realpath "$LLVM_BIN/../lib")}"
fi
# Prefer the packaged compiler when rust-src is installed for it.
if [[ -z ${RUST_BIN:-} && -f /usr/lib/rustlib/src/rust/library/core/src/lib.rs ]]; then RUST_BIN=/usr/bin; fi
if [[ -n ${RUST_BIN:-} ]]; then export RUSTC="$RUST_BIN/rustc" HOSTRUSTC="$RUST_BIN/rustc" RUSTDOC="$RUST_BIN/rustdoc"; fi
clang --version
ld.lld --version
"${RUSTC:-rustc}" --version
bindgen --version
jobs=${JOBS:-$(nproc)}
[[ $jobs =~ ^[1-9][0-9]*$ ]] || exit 2
kmake() { make O="$out" ARCH=arm64 LLVM=1 LLVM_IAS=1 -j"$jobs" "$@"; }
kmake rustavailable
kmake olddefconfig
python3 scripts/diffconfig "$out/requested.config" "$out/.config" > "$out/config.diff"
for opt in ARM64 ARCH_MEDIATEK RUST "${audio_opts[@]}"; do
    grep -Fx "CONFIG_$opt=y" "$out/.config" || { echo "Missing CONFIG_$opt=y after olddefconfig"; exit 1; }
done
case "$mode" in
    config) echo "Effective config in $out/.config" ;;
    audio)
        dir=drivers/mtk-vendor/sound/soc
        kmake "$dir/mediatek/mt6768/" "$dir/mediatek/common/" \
            "$dir/codecs/aw87xxx/" "$dir/codecs/sipa/" sound/soc/mediatek/common/ \
            drivers/mtk-vendor/fire_accdet.o drivers/mfd/mt6397-core.o sound/soc/codecs/mt6358.o
        for obj in "$dir"/mediatek/mt6768/{mt6768-afe-pcm,mt6768-mt6358,mt6768-dai-adda} \
            "$dir"/mediatek/common/{mtk-afe-fe-dai,mtk-afe-mmap} "$dir"/codecs/aw87xxx/aw87xxx \
            "$dir"/codecs/sipa/{sipa,sipa_aux_dev_if} drivers/mtk-vendor/fire_accdet \
            sound/soc/codecs/mt6358 sound/soc/mediatek/common/mtk-btcvsd; do
            test -s "$out/$obj.o" || { echo "Missing $obj.o"; exit 1; }
        done ;;
    image) kmake Image.lz4; lz4 -t "$out/arch/arm64/boot/Image.lz4"; sha256sum "$out/arch/arm64/boot/Image.lz4" ;;
    modules) kmake Image modules ;;
esac
