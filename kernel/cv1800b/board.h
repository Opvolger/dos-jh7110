/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Sophgo CV1800B: the first Milk-V Duo, on its IO board with USB and network. A small SG2000: the same
   devices at the same addresses, but 64 MB of memory, inside the chip. See docs/milkv-duo.md */
#pragma once
#include "../sg2000/board.h"
#undef BOARD_NAME
#define BOARD_NAME "CV1800B"
#undef MEM_LIMIT
#define MEM_LIMIT 0x83f40000ul		/* above it: the system of the second core, 768 KB */
#define REUSE_BOOT_MEMORY		/* the RAM disk goes up to MEM_LIMIT, over U-Boot: else half of the memory is lost */
#undef USB_A_SWITCH			/* the IO board has a hub, that is always on */
#define MAX_W 1024			/* largest picture; each needs 9 bytes per pixel */
#define MAX_H 768
