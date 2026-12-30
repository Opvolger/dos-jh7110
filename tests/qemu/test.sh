#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Usage: tests/qemu/test.sh   Runs the tests of board-tools/run.py on the models: the "virt" machine of QEMU,
# the Milk-V Duo S and (only a serial port and RAM) the Milk-V Jupiter. Needs tests/qemu/build.sh (or
# QEMU=<path>) and the kernels of these boards, see "make testqemu". The results are in build/qemu/*.log.
cd "$(dirname "$0")/../.."
export QEMU=${QEMU:-$PWD/build/qemu/src/qemu-11.1.4/build/qemu-system-riscv64}
[ -x "$QEMU" ] || { echo "no $QEMU: run tests/qemu/build.sh first"; exit 1; }
mkdir -p build/qemu
one() {	# board, option
	local log=build/qemu/$1$2.log
	if BOARD=$1 timeout 120 python3 -I board-tools/run.py $2 build/$1/kernel.img build/disk.img > $log 2>&1
	then echo "$1 $2: ok"; else echo "$1 $2: FAILED, see $log"; tail -3 $log; return 1; fi
}
pids=()
for t in "virt --test" "k1 --test" "sg2000 --test" "sg2000 --test-disk" "sg2000 --test-usb" "sg2000 --test-vesa" "sg2000 --test-net"; do
	one $t & pids+=($!)
done
fail=0
for p in ${pids[@]}; do wait $p || fail=1; done
one sg2000 --test-video || fail=1		# measures the speed: alone
exit $fail
