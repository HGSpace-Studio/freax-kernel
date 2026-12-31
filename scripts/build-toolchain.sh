#!/bin/bash
# Build the x86_64-elf cross toolchain (binutils + gcc) into $PREFIX.
# Usage: scripts/build-toolchain.sh [prefix]
set -euo pipefail

PREFIX="${1:-$HOME/.local/x86_64-elf}"
SRC="${SRC:-$HOME/.cache/freax-tc}"
JOBS="${JOBS:-$(nproc)}"
BINUTILS_VER=2.43.1
GCC_VER=14.3.0
MIRROR=https://mirrors.tuna.tsinghua.edu.cn/gnu

mkdir -p "$SRC"
cd "$SRC"

fetch() {
    [ -f "$1" ] || curl -L -O "$2/$1"
}

fetch "binutils-$BINUTILS_VER.tar.xz" "$MIRROR/binutils"
fetch "gcc-$GCC_VER.tar.xz" "$MIRROR/gcc/gcc-$GCC_VER"

[ -d "binutils-$BINUTILS_VER" ] || tar xf "binutils-$BINUTILS_VER.tar.xz"
[ -d "gcc-$GCC_VER" ] || tar xf "gcc-$GCC_VER.tar.xz"

export PATH="$PREFIX/bin:$PATH"

mkdir -p build-binutils
cd build-binutils
[ -f Makefile ] || "../binutils-$BINUTILS_VER/configure" --target=x86_64-elf \
    --prefix="$PREFIX" --with-sysroot --disable-nls --disable-werror --disable-gdb \
    --disable-sim --disable-libdecnumber --disable-readline
make -j"$JOBS"
make install
cd ..

mkdir -p build-gcc
cd build-gcc
[ -f Makefile ] || "../gcc-$GCC_VER/configure" --target=x86_64-elf --prefix="$PREFIX" \
    --disable-nls --enable-languages=c --without-headers --disable-shared \
    --disable-threads --disable-libssp --disable-libquadmath --disable-libatomic \
    --disable-libgomp --disable-libstdcxx --disable-werror --disable-bootstrap
make -j"$JOBS" all-gcc
make -j"$JOBS" all-target-libgcc
make install-gcc
make install-target-libgcc

echo "toolchain installed in $PREFIX/bin"
"$PREFIX/bin/x86_64-elf-gcc" -v

# Host compiler note: GCC 14.3 sources do not build with a GCC 16 host
# (libstdc++ ctype macros and libcody char8_t literals); install a
# compatible host compiler or use `make CROSS=` with the system gcc.