/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Between the drivers of this board */
#pragma once
#include "kernel.h"

#define REG32(a) (*(volatile uint32_t *)(uint64_t)(a))
#define REG16(a) (*(volatile uint16_t *)(uint64_t)(a))
#define REG8(a) (*(volatile uint8_t *)(uint64_t)(a))
#define mb() asm volatile("fence iorw, iorw" ::: "memory")
#define LINE 64				/* bytes in a line of the cache; DMA buffers start and end on one */

/* board.c: DMA does not see the cache */
void cache_clean(const void *p, uint64_t len);		/* before a device reads this memory */
void cache_flush(const void *p, uint64_t len);		/* before and after a device writes to it */

/* Nothing in USB and the display can be interrupted; returns what irq_restore needs */
static inline uint64_t irq_off(void)
{
	uint64_t on = csr_read(sstatus) & SSTATUS_SIE;

	csr_clear(sstatus, SSTATUS_SIE);
	return on;
}
static inline void irq_restore(uint64_t on) { csr_set(sstatus, on); }

/* dwc2.c */
#define USB_IRQ 30
int usb_interrupt(void);
/* The bulk endpoint of the display; one transfer at a time. The buffer is aligned to LINE */
void usb_bulk_start(const void *buf, uint32_t len);
int usb_bulk_wait(void);		/* until it is ready; returns 0 if ok */
/* The sound card wants a packet each millisecond, also when interrupts are off for a longer time: then the
   loops of the drivers call usb_sound_poll, which is short. usb_sound_start: there is something to play */
void usb_sound_poll(void);
void usb_sound_start(void);

/* sound.c, called by dwc2.c with interrupts off */
void sound_attach(int on);
int sound_packet(int16_t *out, int frames);	/* returns 0 if the sound can stop */

/* dlink.c, called by dwc2.c with interrupts off */
void dlink_attach(uint32_t max_pixels);	/* a display is ready to use, or again after an error */
void dlink_detach(void);
