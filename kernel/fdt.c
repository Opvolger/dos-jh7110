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

int fdt_scan(const void *fdt, struct bootinfo *bi)
{
	const uint8_t *f = fdt, *p, *end;
	const char *strs;
	int depth = 0;
	uint32_t acells = 2, scells = 1;	/* the defaults of the specification */
	enum { OTHER, MEMORY, CHOSEN } node = OTHER;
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
			if (depth <= 3)			/* in /soc or, on the Duo S, not */
				ethernet = eq(name, ETHERNET_NODE) ? depth : 0;
			p += (n + 4) & ~3ul;
		} else if (tok == 2) {		/* end node */
			depth--;
		} else if (tok == 3) {		/* property */
			uint32_t len = be32(p);
			const char *name = strs + be32(p + 4);
			p += 8;
			if (depth == 1 && eq(name, "model"))
				bi->model = (const char *)p;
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
