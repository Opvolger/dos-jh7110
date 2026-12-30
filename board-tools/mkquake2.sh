#!/bin/bash
# Usage: board-tools/mkquake2.sh out.img QUAKE2.EXE directory-of-quake2 [part...]
# Disk image for "make installquake2": \QUAKE2 with QUAKE2.EXE and one or more parts of the game:
#   pak0   baseq2/pak0.pak, 180 MB: the game itself
#   more   the other PAK files and maps.lst
#   players  baseq2/players, 11 MB: the other players. Their names are too long for DOS, so they become PAK9.PAK
#   video  baseq2/video, 160 MB: the films between the levels
# part "none": only the program, much faster when the game is on the board already
set -euo pipefail
OUT=$1 EXE=$2 DIR=$3/baseq2; shift 3
KB=8192 LIST=() PLAYERS=
for p in "${@:-pak0}"; do
	case $p in
	pak0) set -- pak0.pak ;;
	more) set -- pak[1-9].pak maps.lst ;;
	players) set --
		python3 -I "$(dirname "$0")/mkpak.py" "$OUT.pak" "$DIR" players
		PLAYERS=1 KB=$((KB + $(stat -c %s "$OUT.pak") / 1024 + 1024)) ;;
	video) set -- video/*.cin ;;
	none) set -- ;;
	*) echo "Parts are pak0, more, players, video or none, not $p" >&2; exit 1 ;;
	esac
	N=${#LIST[@]}
	IFS=; for n in "$@"; do for f in $DIR/$n; do	# not quoted: n can be a pattern
		[ -f "$f" ] || continue
		LIST+=("$f"); KB=$((KB + $(stat -Lc %s "$f") / 1024 + 1024))
	done; done
	[ "$p" = none ] || [ "$p" = players ] || [ ${#LIST[@]} -gt $N ] ||
		{ echo "No files for $p in $DIR. Use: make installquake2 QUAKE2=/directory/with/baseq2" >&2; exit 1; }
done
[ $KB -ge 40960 ] || KB=40960
"$(dirname "$0")/mkdisk.sh" "$OUT" $KB 32
mmd -i "$OUT" ::QUAKE2
mcopy -i "$OUT" "$EXE" ::QUAKE2/QUAKE2.EXE
[ ${#LIST[@]} -eq 0 ] && [ -z "$PLAYERS" ] || mmd -i "$OUT" ::QUAKE2/BASEQ2
for f in ${LIST[@]+"${LIST[@]}"}; do
	n=${f#"$DIR"/}
	case $n in */*) mdir -i "$OUT" ::QUAKE2/BASEQ2/VIDEO >/dev/null 2>&1 || mmd -i "$OUT" ::QUAKE2/BASEQ2/VIDEO ;; esac
	mcopy -i "$OUT" "$f" "::QUAKE2/BASEQ2/${n^^}"
done
if [ "$PLAYERS" ]; then
	mcopy -i "$OUT" "$OUT.pak" ::QUAKE2/BASEQ2/PAK9.PAK
	rm "$OUT.pak"
fi
