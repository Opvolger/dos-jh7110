#!/bin/bash
# Usage: board-tools/mkdisk.sh out.img [size-in-KB] [FAT bits: 12, 16 or 32]
# Makes a FAT disk image with the files of disk/ (RAM disk, drive A:).
set -euo pipefail
OUT=$1 KB=${2:-1440} FAT=${3:-12}
TMP=$(mktemp "$OUT.XXXXXX")
truncate -s "${KB}K" "$TMP"
mkfs.fat -F "$FAT" -n RISCVDOS "$TMP" >/dev/null
mcopy -i "$TMP" "$(dirname "$0")"/../disk/* ::
chmod 644 "$TMP"
mv "$TMP" "$OUT"
