// SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
#include <stdio.h>

#include "fmt.h"

static const char *const units[] = { "KiB", "MiB", "GiB", "TiB", "PiB", "EiB" };

static void fmt_unsigned(__u64 v, char *buf, size_t len)
{
	double d;
	int i = -1;

	if (v < 1024) {
		snprintf(buf, len, "%llu B", (unsigned long long)v);
		return;
	}
	d = v;
	while (d >= 1024 && i < 5) {
		d /= 1024;
		i++;
	}
	snprintf(buf, len, "%.1f %s", d, units[i]);
}

const char *xb_fmt_bytes(__u64 v, char *buf, size_t len)
{
	fmt_unsigned(v, buf, len);
	return buf;
}

const char *xb_fmt_growth(__s64 v, char *buf, size_t len)
{
	char num[32];

	if (v == 0) {
		snprintf(buf, len, "0 B");
		return buf;
	}
	/* -v would overflow for the most negative value, so negate unsigned */
	fmt_unsigned(v < 0 ? -(__u64)v : (__u64)v, num, sizeof(num));
	snprintf(buf, len, "%c%s", v < 0 ? '-' : '+', num);
	return buf;
}
