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

int fdt_scan(const void *fdt, const char **model, uint64_t *base, uint64_t *size)
{
	const uint8_t *f = fdt, *p, *end;
	const char *strs;
	int depth = 0, in_mem = 0;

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
				in_mem = starts(name, "memory@");
			p += (n + 4) & ~3ul;
		} else if (tok == 2) {		/* end node */
			if (depth-- == 2)
				in_mem = 0;
		} else if (tok == 3) {		/* property */
			uint32_t len = be32(p);
			const char *name = strs + be32(p + 4);
			p += 8;
			if (depth == 1 && eq(name, "model"))
				*model = (const char *)p;
			/* #address-cells = #size-cells = 2 on the JH7110 */
			if (depth == 2 && in_mem && eq(name, "reg") && len >= 16) {
				*base = be64(p);
				*size = be64(p + 8);
			}
			p += (len + 3) & ~3u;
		} else if (tok == 9) {
			break;
		} else if (tok != 4) {
			return -1;
		}
	}
	return 0;
}
