#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0
# Build against a prepared Android common output without changing its config.
set -euo pipefail
here=$(dirname "$(realpath "$0")")
out=$(realpath "${1:?usage: build.sh GKI_OUT EMPTY_STAGE [--objects]}")
dest=$(realpath -m "${2:?empty staging directory required}")
mode=${3:-modules}
[[ $# -le 3 && ( $mode == modules || $mode == --objects ) ]] || exit 2
if [[ -d $dest && -n $(ls -A "$dest") ]]; then
    echo "Use a fresh staging directory to exclude stale modules" >&2
    exit 2
fi
common=$(realpath "$out/source")
test -s "$out/include/config/auto.conf"
test -s "$common/BUILD.bazel"
if [[ $mode == modules && ! -s $out/Module.symvers ]]; then
    echo "Missing $out/Module.symvers. Build the matching GKI first." >&2
    exit 1
fi
"$here/stage.sh" "$dest"
export ARCH=arm64 LLVM=1
unset KBUILD_MODPOST_WARN KBUILD_MODPOST_NOFINAL KBUILD_EXTRA_SYMBOLS
build=(make -C "$out" M="$dest" -j"${JOBS:-$(nproc)}")
"${build[@]}" modules_check
"$here/check-kmi.py" "$common" "$dest" --objects
if [[ $mode == modules ]]; then
    "${build[@]}" modules
    while IFS= read -r obj; do
        test -s "${obj%.o}.ko" || { echo "Missing module for $obj" >&2; exit 1; }
    done < "$dest/modules.order"
    "$here/check-kmi.py" "$common" "$dest"
fi
