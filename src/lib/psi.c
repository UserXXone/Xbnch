// SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "psi.h"

int xb_psi_parse_some_total(const char *text, __u64 *total_us)
{
	const char *line = text, *p;
	char *end;

	while (line && *line) {
		if (!strncmp(line, "some ", 5)) {
			const char *eol = strchr(line, '\n');

			p = strstr(line, " total=");
			if (!p || (eol && p > eol))
				return -1;
			errno = 0;
			*total_us = strtoull(p + 7, &end, 10);
			return (errno || end == p + 7) ? -1 : 0;
		}
		line = strchr(line, '\n');
		if (line)
			line++;
	}
	return -1;
}

static int read_one(const char *path, __u64 *total_us)
{
	char buf[512];
	size_t n;
	FILE *f = fopen(path, "r");

	if (!f)
		return -1;
	n = fread(buf, 1, sizeof(buf) - 1, f);
	fclose(f);
	buf[n] = '\0';
	return xb_psi_parse_some_total(buf, total_us);
}

int xb_psi_read(__u64 total_us[XB_RES_NR])
{
	static const char *const paths[XB_RES_NR] = {
		[XB_RES_CPU] = "/proc/pressure/cpu",
		[XB_RES_IO] = "/proc/pressure/io",
		[XB_RES_MEM] = "/proc/pressure/memory",
	};
	int i;

	for (i = 0; i < XB_RES_NR; i++)
		if (read_one(paths[i], &total_us[i]))
			return -1;
	return 0;
}
