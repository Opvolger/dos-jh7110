// SPDX-License-Identifier: GPL-2.0-or-later
#include "kernel.h"
#include "riscv.h"
#include "usb.h"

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

/* "ethaddr=02:00:..." in the boot arguments, for a U-Boot that does not put the address in the device tree */
static const uint8_t *mac_arg(const char *args)
{
	static uint8_t mac[6];
	const char *p = arg(args, "ethaddr");

	if (!p)
		return NULL;
	for (int i = 0; i < 12; i++) {
		int c = *p++ | 0x20;		/* lower case; digits stay the same */

		if (!(c >= '0' && c <= '9') && !(c >= 'a' && c <= 'f'))
			return NULL;
		mac[i / 2] = mac[i / 2] << 4 | (c <= '9' ? c - '0' : c - 'a' + 10);
		if (i % 2 && i < 11 && *p++ != ':')
			return NULL;
	}
	return mac;
}

#ifdef REUSE_BOOT_MEMORY
/* U-Boot keeps itself and much more above the RAM disk. It is not needed any more: move the disk up, over
   all of that. The device tree can be there too, so first keep what we still want from it */
static void move_ramdisk(struct bootinfo *bi)
{
	static char model[64], args[512];
	static uint8_t mac[6];
	uint64_t n = bi->initrd_end - bi->initrd, to = (MEM_LIMIT - n) & ~0xffful;
	uint8_t *d = (uint8_t *)to, *s = (uint8_t *)bi->initrd;

	for (size_t i = 0; i < sizeof(model) - 1 && bi->model[i]; i++)
		model[i] = bi->model[i];
	for (size_t i = 0; i < sizeof(args) - 1 && bi->args[i]; i++)
		args[i] = bi->args[i];
	bi->model = model, bi->args = args;
	if (bi->mac)
		bi->mac = memcpy(mac, bi->mac, 6);
	if (d < s)			/* they can overlap */
		for (uint64_t i = 0; i < n; i++)
			d[i] = s[i];
	else
		while (n--)
			d[n] = s[n];
	bi->initrd_end = to + bi->initrd_end - bi->initrd;
	bi->initrd = to;
}
#endif

static int testing;		/* "dostest=1" */

/* INT 19h */
void restart(void)
{
	if (testing)
		ramdisk_dump_changes();
	storage_stop();
	usb_stop();
	net_stop();
	reboot();
}

void kmain(uint64_t hart, const void *fdt)
{
	struct bootinfo bi = { .model = "unknown board", .args = "" };
	uint64_t top = MEM_LIMIT;
	const char *p;
	long ver, rc;

	board_init();
	sysinfo.hart = hart;
	kprintf("\n\nDOS for RISC-V (" BOARD_NAME "), built " __DATE__ " " __TIME__ "\n");
	if (fdt_scan(fdt, &bi))
		kprintf("warning: no valid device tree at %lx\n", (uint64_t)fdt);
#ifdef REUSE_BOOT_MEMORY
	else if (bi.initrd > (uint64_t)_end && bi.initrd_end > bi.initrd) {
		move_ramdisk(&bi);
		fdt = NULL;
	}
#endif
	video_init();
	sysinfo_init(hart, &bi);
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
	net_init(bi.mac ? bi.mac : mac_arg(bi.args));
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
