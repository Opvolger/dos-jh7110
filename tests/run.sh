#!/bin/bash
# Host tests, without the board: kernel/keyboard.c, and kernel/xhci/usb.c and hid.c with a model of the
# controller, hubs, keyboard and mouse (tests/usb.c), with and without faults. About 1 minute.
set -e
cd "$(dirname "$0")/.."
O=build/tests; mkdir -p $O
sed '/^#include/d; s/asm volatile("wfi")/(void)0/' kernel/keyboard.c > $O/kb.inc
gcc -std=gnu11 -w -I$O tests/keyboard.c -o $O/keyboard
$O/keyboard
F="-std=gnu11 -g -O1 -Wall -Wextra -fsanitize=undefined -fsanitize-trap=undefined"
for f in xhci/usb jh7110/usb_power hid; do
	gcc $F -fno-builtin -DUSB_HOST_TEST -Ikernel -Ikernel/jh7110 -Ifreedos/kernel/kernel/riscv -c kernel/$f.c -o $O/${f##*/}.o
done
gcc $F -Wno-missing-field-initializers tests/usb.c $O/usb.o $O/usb_power.o $O/hid.o -o $O/usb
gcc $F -Ikernel -Ikernel/jh7110 -Ifreedos/kernel/kernel/riscv tests/mouse.c kernel/hid.c -o $O/mouse
$O/mouse
# seven at a time: context size, wrapper v0, interrupts [fault]
{ for csz in 32 64; do for v0 in 0 1; do for irq in 0 1; do echo $csz $v0 $irq; done; done; done
  for fault in 1 2 3 4 5 6 7 8 9 10 11; do echo 64 0 0 $fault; done; } |
xargs -P 7 -L 1 sh -c 'l=$(build/tests/usb "$@" 2>&1); r=$?; echo "$l"; exit $r' x
echo "ALL OK"
