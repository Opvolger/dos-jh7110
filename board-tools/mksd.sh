#!/bin/bash
# Usage: board-tools/mksd.sh milkv-duos-...-sd_....img out.img [MB for C:, default 1024]
# Image of an SD card for the Milk-V Duo S: the image of Milk-V, with DOS started instead of Linux and a
# partition "DOS" added for drive C:. Linux stays on it: its start file is kept as linux.sd.
# First: make BOARD=sg2000
set -euo pipefail
IN=$1 OUT=$2 MB=${3:-1024} T=$(mktemp -d)
trap 'rm -r "$T"' EXIT
[ ! -b "$OUT" ] || { echo "$OUT is a disk; give the name of a new file" >&2; exit 1; }
cp --sparse=always "$IN" "$OUT"
BOOT=$OUT@@$(($(sfdisk -J "$OUT" | python3 -I -c 'import json, sys; print(json.load(sys.stdin)["partitiontable"]["partitions"][0]["start"])') * 512))
START=$((($(stat -c %s "$OUT") / 1048576 + 1) * 2048))
truncate -s $(((START + MB * 2048) * 512)) "$OUT"
echo "start=$START, size=$((MB * 2048)), type=c" | sfdisk --append -q "$OUT"
mkfs.fat -F 32 -n DOS --offset $START "$OUT" $((MB * 1024)) >/dev/null
mcopy -i "$BOOT" ::boot.sd "$T/linux.sd"
python3 -I "$(dirname "$0")/mkfit.py" "$T/linux.sd" build/sg2000/kernel.img build/disk.img "$T/boot.sd"
mcopy -o -i "$BOOT" "$T/linux.sd" "$T/boot.sd" ::
mmd -i "$BOOT" ::DOS
mcopy -i "$BOOT" build/sg2000/kernel.img ::DOS/KERNEL.IMG
mcopy -i "$BOOT" build/disk.img ::DOS/DISK.IMG
sfdisk -l "$OUT"
