/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Sophgo SG2000: Milk-V Duo S, with the C906 core of 1 GHz */
#pragma once
#define BOARD_NAME "SG2000"
#define TIMER_HZ 25000000		/* the time CSR */
#define SOUND_RATE 44100			/* of USB sound cards */
#define TIMER_PARTS 8			/* 146 clock interrupts per second: USB keyboards and mice are polled */
#define MEM_LIMIT 0x9e000000ul		/* above it: U-Boot, and the system of the second core in the last 2 MB */
#define UART_BASE 0x04140000ul
#define UART_IRQ 44
#define UART_REG uint32_t		/* registers of 32 bits, 4 bytes apart */
#define UART_IER 1
#define PLIC_BASE 0x70000000ul
#define PLIC_CONTEXT(hart) (2 * (hart) + 1)
#define PLIC_WORDS 4
/* video.c calls this for each line: the sound card wants a packet each millisecond */
#define LONG_LOOP() do { void usb_sound_poll(void); usb_sound_poll(); } while (0)
#define SD_BASE 0x04310000
#define SD_KHZ 375000			/* set by the first stage */
#define SD_POLL() usb_sound_poll()	/* the sound goes on while we wait */
void usb_sound_poll(void);
#define USB_A_SWITCH			/* USB comes out at one of two plugs */
#define ETHERNET_NODE "ethernet@4070000"	/* in the device tree */
