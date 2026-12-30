#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Usage: tests/qemu/build.sh [directory]   Downloads QEMU, adds models of the Milk-V Duo S and Duo (machines "duos" and "duo",
# with a stricter USB controller and a DisplayLink adapter) and the Milk-V Jupiter ("jupiter", only the start),
# and builds it: about 1 GB in build/qemu/src.
# The patch is GPL-2.0-only or GPL-2.0-or-later, like the files of QEMU that it changes.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
dir=${1:-$here/../../build/qemu/src}
v=11.1.4
sum=2ec793f6eb71425797906837e05f7539df2ba580810d5bcfcbb06f2dc9b07458
mkdir -p "$dir"; cd "$dir"
echo "$sum  qemu-$v.tar.xz" | sha256sum -c --status 2>/dev/null || curl -fLO "https://download.qemu.org/qemu-$v.tar.xz"
echo "$sum  qemu-$v.tar.xz" | sha256sum -c
rm -rf "qemu-$v"
tar xf "qemu-$v.tar.xz"
cd "qemu-$v"
patch -p1 < "$here/qemu-$v.patch"
mkdir build; cd build
../configure --target-list=riscv64-softmmu --disable-docs --disable-werror --disable-gtk --disable-sdl \
	--disable-vnc --disable-tools --disable-guest-agent --enable-slirp > configure.log
ninja qemu-system-riscv64 | tail -1
echo "$PWD/qemu-system-riscv64"
