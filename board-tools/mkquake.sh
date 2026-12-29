#!/bin/bash
# Usage: board-tools/mkquake.sh out.img QUAKE.EXE directory-of-quake [game...]
# Disk image for "make installquake": \QUAKE with QUAKE.EXE and the PAK files of the games (default: id1).
# game "none": only the program, much faster when the PAK files are on the board already
set -euo pipefail
OUT=$1 EXE=$2 DIR=$3; shift 3
KB=8192 LIST=()
for g in "${@:-id1}"; do
	while IFS= read -r f; do
		LIST+=("${g^^}|$f"); KB=$((KB + $(stat -Lc %s "$f") / 1024 + 1024))
	done < <(find "$DIR" -mindepth 2 -maxdepth 2 -ipath "$DIR/$g/pak[0-9].pak" | sort)
done
[ "${1:-}" = none ] || [ ${#LIST[@]} -gt 0 ] || { echo "No PAK files. Use: make installquake QUAKE=/directory/with/id1" >&2; exit 1; }
[ $KB -ge 40960 ] || KB=40960
"$(dirname "$0")/mkdisk.sh" "$OUT" $KB 32
mmd -i "$OUT" ::QUAKE
mcopy -i "$OUT" "$EXE" ::QUAKE/QUAKE.EXE
for l in ${LIST[@]+"${LIST[@]}"}; do
	g=${l%%|*} f=${l#*|}
	mdir -i "$OUT" "::QUAKE/$g" >/dev/null 2>&1 || mmd -i "$OUT" "::QUAKE/$g"
	n=$(basename "$f"); mcopy -i "$OUT" "$f" "::QUAKE/$g/${n^^}"
done
