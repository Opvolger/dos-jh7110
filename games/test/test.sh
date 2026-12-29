#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Usage: games/test/test.sh [demo...]   Plays demos with DOOM.EXE under qemu-riscv64-static and with a
# build for this computer, and compares every frame. The WAD files are only read where Steam put them.
set -uo pipefail
cd "$(dirname "$0")/../../build/games"
STEAM=${STEAM:-$HOME/.local/share/Steam/steamapps/common}
fail=0
one() {	# directory, WAD, demo
	local dir=$1 wad=$2 demo=$3 o=$PWD/out/$1-$3
	[ -r "$wad" ] || { echo "$dir: no WAD file, skipped"; return; }
	rm -rf "$o"; mkdir -p "$o/dos" "$o/host" "$dir"
	ln -sfn "$wad" "$dir/$(basename "$wad")"
	(cd "$dir" && timeout 100 qemu-riscv64-static ../dosrun -z -o "$o/dos" -f 100-9999/${STEP:-200} \
		../DOOM.EXE -timedemo "$demo") > "$o/dos.log" 2>&1
	(cd "$dir" && timeout 100 ../host "$o/host" 1 0 1 999999999 -iwad "$(basename "$wad")" -mb 32 -nogui \
		-nosound -timedemo "$demo") > "$o/host.log" 2>&1
	echo "$dir $demo: $(grep -h -m1 '^timed' "$o/dos.log")"
	python3 ../../games/test/frames.py compare "$o/dos" "$o/host" || fail=1
}
for demo in ${@:-demo1 demo2 demo3 demo4}; do
	one doom1 "$STEAM/Ultimate Doom/base/DOOM.WAD" $demo
	[ $demo = demo4 ] || one doom2 "$STEAM/Doom 2/base/DOOM2.WAD" $demo
done
exit $fail
