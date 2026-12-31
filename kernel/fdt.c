// SPDX-License-Identifier: GPL-2.0-or-later
/* Just enough device tree parsing to find the board name and the RAM */
#include "kernel.h"

static uint32_t be32(const void *p)
{
	const uint8_t *b = p;
	return (uint32_t)b[0] << 24 | b[1] << 16 | b[2] << 8 | b[3];
}

static uint64_t be64(const uint8_t *p)
{
	return (uint64_t)be32(p) << 32 | be32(p + 4);
}

static int eq(const char *a, const char *b)
{
	while (*a && *a == *b)
		a++, b++;
	return *a == *b;
}

static int starts(const char *s, const char *prefix)
{
	while (*prefix)
		if (*s++ != *prefix++)
			return 0;
	return 1;
}

static uint64_t cell(const uint8_t *p, uint32_t len)
{
	return len == 8 ? be64(p) : be32(p);
}

/* A core in /cpus. Without an MMU it is one for the firmware only, such as the S7 of the JH7110 */
struct cpu { const char *compatible, *isa; uint32_t hart; int mmu, off; };

static void cpu_property(struct cpu *c, const char *name, const uint8_t *p)
{
	if (eq(name, "compatible"))
		c->compatible = (const char *)p;
	else if (eq(name, "riscv,isa"))
		c->isa = (const char *)p;
	else if (eq(name, "reg"))
		c->hart = be32(p);		/* #address-cells is 1 here */
	else if (eq(name, "mmu-type"))
		c->mmu = !eq((const char *)p, "riscv,none");
	else if (eq(name, "status"))
		c->off = !eq((const char *)p, "okay") && !eq((const char *)p, "ok");
}

static void cpu_end(const struct cpu *c)
{
	if (!c->mmu || c->off)
		return;
	sysinfo.cores++;
	if (c->hart == sysinfo.hart) {
		sysinfo_copy(sysinfo.cpu, c->compatible, sizeof(sysinfo.cpu));
		sysinfo_copy(sysinfo.isa, c->isa, sizeof(sysinfo.isa));
	}
}

int fdt_scan(const void *fdt, struct bootinfo *bi)
{
	const uint8_t *f = fdt, *p, *end;
	const char *strs;
	int depth = 0;
	uint32_t acells = 2, scells = 1;	/* the defaults of the specification */
	enum { OTHER, MEMORY, CHOSEN } node = OTHER;
	int cpus = 0, in_cpu = 0;
	struct cpu cpu;
	int ethernet = 0;			/* the depth of the node of the network controller */

	if (!f || be32(f) != 0xd00dfeed)
		return -1;
	p = f + be32(f + 8);
	end = p + be32(f + 36);
	strs = (const char *)f + be32(f + 12);
	while (p < end) {
		uint32_t tok = be32(p);
		p += 4;
		if (tok == 1) {			/* begin node */
			const char *name = (const char *)p;
			size_t n = 0;
			while (name[n])
				n++;
			if (++depth == 2)
				node = starts(name, "memory@") ? MEMORY :
				       eq(name, "chosen") ? CHOSEN : OTHER;
			if (depth == 2)
				cpus = eq(name, "cpus");
			if (depth == 3 && cpus && starts(name, "cpu@")) {
				in_cpu = 1;
				cpu = (struct cpu){ .compatible = "", .isa = "" };
			}
			if (depth <= 3)			/* in /soc or, on the Duo S, not */
				ethernet = eq(name, ETHERNET_NODE) ? depth : 0;
			p += (n + 4) & ~3ul;
		} else if (tok == 2) {		/* end node */
			if (depth == 3 && in_cpu) {
				cpu_end(&cpu);
				in_cpu = 0;
			}
			depth--;
		} else if (tok == 3) {		/* property */
			uint32_t len = be32(p);
			const char *name = strs + be32(p + 4);
			p += 8;
			if (depth == 1 && eq(name, "model"))
				bi->model = (const char *)p;
			if (depth == 1 && eq(name, "compatible")) {
				uint32_t n = 0;		/* the first string is the board, then comes the SoC */

				while (n < len && p[n])
					n++;
				if (n + 1 < len)
					sysinfo_copy(sysinfo.compatible, (const char *)p + n + 1, sizeof(sysinfo.compatible));
			}
			if (depth == 3 && in_cpu)
				cpu_property(&cpu, name, p);
			if (depth == 1 && eq(name, "#address-cells"))
				acells = be32(p);
			if (depth == 1 && eq(name, "#size-cells"))
				scells = be32(p);
			if (depth == 2 && node == MEMORY && eq(name, "reg") && len >= 4 * (acells + scells)) {
				bi->mem_base = cell(p, 4 * acells);
				bi->mem_size += cell(p + 4 * acells, 4 * scells);	/* there can be more of them */
			}
			if (depth == 2 && node == CHOSEN) {
				if (eq(name, "bootargs"))
					bi->args = (const char *)p;
				if (eq(name, "linux,initrd-start"))
					bi->initrd = cell(p, len);
				if (eq(name, "linux,initrd-end"))
					bi->initrd_end = cell(p, len);
			}
			if (ethernet && depth == ethernet && len == 6 &&
			    (eq(name, "local-mac-address") || (eq(name, "mac-address") && !bi->mac)))
				bi->mac = p;
			p += (len + 3) & ~3u;
		} else if (tok == 9) {
			break;
		} else if (tok != 4) {
			return -1;
		}
	}
	return 0;
}
