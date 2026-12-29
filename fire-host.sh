#!/usr/bin/env bash
# Debian 13 amd64, unprivileged cloud account. Run once, then source this file.
fire_host_root=${FIRE_HOST_ROOT:-/workspace/tools}
if [[ ${BASH_SOURCE[0]} == "$0" ]]; then
    set -euo pipefail
    [[ $(dpkg --print-architecture) == amd64 && $fire_host_root == /* ]]
    cache=$(mktemp -d)
    cd "$cache"
    mkdir -p lists/partial archives/partial "$fire_host_root"
    echo 'deb https://deb.debian.org/debian trixie main' > sources.list
    apt=(apt-get -o Dir::Etc::sourcelist="$PWD/sources.list" -o Dir::Etc::sourceparts=-
         -o Dir::State::lists="$PWD/lists" -o Dir::Cache::archives="$PWD/archives"
         -o Debug::NoLocking=1)
    "${apt[@]}" update
    "${apt[@]}" --download-only --no-install-recommends -y install \
        build-essential bc bison flex pkg-config libssl-dev libelf-dev libdw-dev \
        zlib1g-dev libncurses-dev openssl kmod cpio rsync lz4 zstd dwarves \
        device-tree-compiler clang-19 llvm-19 lld-19 libclang-19-dev \
        rustc rust-src rustfmt bindgen
    for package in archives/*.deb; do
        [[ -f $package ]] && dpkg-deb -x "$package" "$fire_host_root"
    done
    lib=$fire_host_root/usr/lib/x86_64-linux-gnu
    for soname in libelf.so.1 libdw.so.1 libclang-19.so.19; do
        if [[ ! -e $lib/$soname && -e /usr/lib/x86_64-linux-gnu/$soname ]]; then
            ln -s "/usr/lib/x86_64-linux-gnu/$soname" "$lib/$soname"
        fi
    done
    echo "Packages cached in $cache"
    exit 0
fi
fire_usr=$fire_host_root/usr
export LLVM_BIN=$fire_usr/lib/llvm-19/bin
export LIBCLANG_PATH=$fire_usr/lib/llvm-19/lib
if [[ ! -e $LIBCLANG_PATH/libclang.so ]]; then
    export LIBCLANG_PATH=/usr/lib/x86_64-linux-gnu
fi
export PATH="$LLVM_BIN:$fire_usr/bin:$PATH"
export LD_LIBRARY_PATH="$fire_usr/lib/x86_64-linux-gnu:$LIBCLANG_PATH${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export BISON_PKGDATADIR=$fire_usr/share/bison M4=$fire_usr/bin/m4
export RUST_LIB_SRC="$fire_usr/src/rustc-$(rustc --version | cut -d' ' -f2)/library"
export HOSTCFLAGS="-I$fire_usr/include" HOSTLDFLAGS="-L$fire_usr/lib/x86_64-linux-gnu"
export JOBS=${JOBS:-4}
