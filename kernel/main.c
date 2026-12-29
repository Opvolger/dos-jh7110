// SPDX-License-Identifier: GPL-2.0-or-later
#include "kernel.h"
#include "selftest.h"

static uint8_t user_stack[0x4000] __attribute__((aligned(16)));

void kmain(uint64_t hart, const void *fdt)
{
	const char *model = "unknown board";
	uint64_t base = 0, size = 0;
	long ver;

	kprintf("\n\nDOS for RISC-V (JH7110), step 1, built " __DATE__ " " __TIME__ "\n");
	if (fdt_scan(fdt, &model, &base, &size))
		kprintf("warning: no valid device tree at %lx\n", (uint64_t)fdt);
	ver = sbi_base(0);
	kprintf("%s, hart %lu, SBI %ld.%ld\n", model, hart, ver >> 24, ver & 0xffffff);
	kprintf("Memory: %lu MB at %lx\n", size >> 20, base);

	timer_init();
	csr_set(sstatus, SSTATUS_SIE);
	uint64_t t = csr_read(time);
	uint32_t ticks = bios_ticks;
	while (csr_read(time) - t < 4000000)
		;
	kprintf("Timer: %u ticks in 1 second (expected 18)\n", bios_ticks - ticks);
	csr_clear(sstatus, SSTATUS_SIE);

	long rc = run_user(test_hello, user_stack + sizeof(user_stack));
	kprintf("Program ended, exit code %ld (expected 42)\n", rc);
	rc = run_user(test_crash, user_stack + sizeof(user_stack));
	kprintf("Program ended, exit code %ld (expected 255)\n", rc);

	kprintf("Press a key to reboot\n");
	con_getc();
	reboot();
}
