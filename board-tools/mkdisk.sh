#!/bin/bash
# Usage: board-tools/mkdisk.sh out.img [size-in-KB] [FAT bits: 12, 16 or 32]
# Makes a FAT disk image with the files of disk/ and the programs (RAM disk, drive A:).
set -euo pipefail
OUT=$(realpath "$1") KB=${2:-1440} FAT=${3:-12}
TMP=$(mktemp "$OUT.XXXXXX")
truncate -s "${KB}K" "$TMP"
mkfs.fat -F "$FAT" -n RISCVDOS "$TMP" >/dev/null
cd "$(dirname "$0")/.."
mcopy -i "$TMP" disk/* build/programs/*.COM build/programs/*.EXE ::
chmod 644 "$TMP"
mv "$TMP" "$OUT"
