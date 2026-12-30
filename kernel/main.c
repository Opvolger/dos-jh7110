// SPDX-License-Identifier: GPL-2.0-or-later
#include "kernel.h"
#include "riscv.h"
#include "usb.h"

#define PSP_MEM_LIMIT 0xc0000000ul	/* U-Boot's data is above this */

extern char _end[];

/* value of "name=" in the boot arguments, or NULL */
static const char *arg(const char *args, const char *name)
{
	for (const char *p = args; p && *p; p++) {
		const char *q = p, *n = name;
		if (p != args && p[-1] != ' ')
			continue;
		while (*n && *q == *n)
			q++, n++;
		if (!*n && *q == '=')
			return q + 1;
	}
	return NULL;
}

static int number(const char **p, int digits)
{
	int v = 0;

	while (digits-- && **p >= '0' && **p <= '9')
		v = v * 10 + *(*p)++ - '0';
	return v;
}

static int testing;		/* "dostest=1" */

/* INT 19h */
void restart(void)
{
	if (testing)
		ramdisk_dump_changes();
	nvme_shutdown();
	usb_stop();
	net_stop();
	reboot();
}

void kmain(uint64_t hart, const void *fdt)
{
	struct bootinfo bi = { .model = "unknown board", .args = "" };
	uint64_t top = PSP_MEM_LIMIT;
	const char *p;
	long ver, rc;

	kprintf("\n\nDOS for RISC-V (JH7110), built " __DATE__ " " __TIME__ "\n");
	if (fdt_scan(fdt, &bi))
		kprintf("warning: no valid device tree at %lx\n", (uint64_t)fdt);
	video_init();
	ver = sbi_base(0);
	kprintf("%s, hart %lu, SBI %ld.%ld\n", bi.model, hart, ver >> 24, ver & 0xffffff);

	/* DOS gets the memory between the kernel and what U-Boot left for us */
	if ((uint64_t)fdt > (uint64_t)_end && (uint64_t)fdt < top)
		top = (uint64_t)fdt;
	if (bi.initrd > (uint64_t)_end && bi.initrd < top)
		top = bi.initrd;
	top &= ~0xffful;
	kprintf("Memory: %lu MB, for DOS: %lu MB\n", bi.mem_size >> 20,
		(top - (uint64_t)_end) >> 20);
	kprintf("RAM disk A: %lu KB\n", (bi.initrd_end - bi.initrd) >> 10);

	timer_init();
	plic_init(hart);
	uart_init();
	mouse_reset();
	sound_init();
	usb_init();
	irq_enable(USB_IRQ);
	net_init(bi.mac);
	dos_init(_end, (void *)top, disk_init(bi.initrd, bi.initrd_end));

	/* no RTC yet: dostime=YYYYMMDDhhmmss from the boot arguments */
	p = arg(bi.args, "dostime");
	if (p) {
		int y = number(&p, 4), mo = number(&p, 2), d = number(&p, 2);
		int h = number(&p, 2), mi = number(&p, 2), s = number(&p, 2);
		dos_set_clock(y, mo, d, h, mi, s);
	}

	testing = arg(bi.args, "dostest") != NULL;
	/* the shell; with /P it never ends */
	rc = dos_run("A:\\COMMAND.COM", " /P", "PATH=A:\\\0COMSPEC=A:\\COMMAND.COM\0PROMPT=$P$G\0");
	if (rc < 0)
		kprintf("Bad or missing A:\\COMMAND.COM (error %ld)\n", -rc);
	kprintf("Press a key to reboot\n");
	con_getc();
	restart();
}
