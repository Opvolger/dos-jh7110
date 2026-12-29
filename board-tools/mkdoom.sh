#!/bin/bash
# Usage: board-tools/mkdoom.sh out.img DOOM.EXE file.wad...
# Disk image for "make installdoom": every WAD file gets a directory with its own name (DOOM2.WAD: \DOOM2),
# with DOOM.EXE next to it.
set -euo pipefail
OUT=$1 EXE=$2; shift 2
FILES=() KB=8192
for f in "$@"; do
	[ -f "$f" ] || { echo "not found, skipped: $f" >&2; continue; }
	n=$(basename "$f" | tr a-z A-Z)
	[[ $n =~ ^[A-Z0-9_-]{1,8}\.WAD$ ]] || { echo "$f: the name must be at most 8 characters + .WAD" >&2; exit 1; }
	FILES+=("$f"); KB=$((KB + $(stat -Lc %s "$f") / 1024 + 1024))
done
[ ${#FILES[@]} -gt 0 ] || { echo "No WAD file. Use: make installdoom WADS=\"/path/DOOM1.WAD ...\"" >&2; exit 1; }
[ $KB -ge 40960 ] || KB=40960
"$(dirname "$0")/mkdisk.sh" "$OUT" $KB 32
for f in "${FILES[@]}"; do
	n=$(basename "$f" | tr a-z A-Z); d=${n%.WAD}
	mmd -i "$OUT" "::$d"
	mcopy -i "$OUT" "$EXE" "::$d/DOOM.EXE"
	mcopy -i "$OUT" "$f" "::$d/$n"
done
