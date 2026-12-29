#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0
# Use a separate Android kernel manifest checkout, leaving common untouched.
set -euo pipefail
here=$(dirname "$(realpath "$0")")
root=$(realpath "${1:?usage: kleaf.sh ANDROID_KERNEL_ROOT [query|build] [bazel options...]}")
shift
cmd=${1:-build}
if (($#)); then shift; fi
case "$cmd" in query|build) ;; *) echo "Expected query or build" >&2; exit 2 ;; esac
cd "$root"
test -x tools/bazel && test -f common/BUILD.bazel || {
    echo "Expected tools/bazel and common/BUILD.bazel in $root" >&2
    exit 2
}
if [[ -L fire_modules ]]; then
    echo "Refusing to overwrite a symlink at $root/fire_modules" >&2
    exit 2
fi
"$here/stage.sh" "$root/fire_modules"
exec tools/bazel "$cmd" "$@" //fire_modules:fire_modules
