// SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "proc.h"

/* Read a small /proc file into buf (NUL-terminated). -1 on failure. */
static int slurp(pid_t pid, const char *name, char *buf, size_t len)
{
	char path[64];
	size_t n;
	FILE *f;

	snprintf(path, sizeof(path), "/proc/%d/%s", pid, name);
	f = fopen(path, "r");
	if (!f)
		return -1;
	n = fread(buf, 1, len - 1, f);
	fclose(f);
	buf[n] = '\0';
	return 0;
}

int xb_statm_parse_rss(const char *text, long page_size, __u64 *bytes)
{
	unsigned long long size, resident;
	char *end;

	errno = 0;
	size = strtoull(text, &end, 10);
	if (errno || end == text || *end != ' ')
		return -1;
	text = end + 1;
	resident = strtoull(text, &end, 10);
	if (errno || end == text || page_size <= 0)
		return -1;
	(void)size;
	*bytes = resident * (__u64)page_size;
	return 0;
}

int xb_proc_rss(pid_t pid, __u64 *bytes)
{
	char buf[128];

	if (slurp(pid, "statm", buf, sizeof(buf)))
		return -1;
	return xb_statm_parse_rss(buf, sysconf(_SC_PAGESIZE), bytes);
}

int xb_proc_comm(pid_t pid, char *buf, size_t len)
{
	char *nl;

	if (slurp(pid, "comm", buf, len))
		return -1;
	nl = strchr(buf, '\n');
	if (nl)
		*nl = '\0';
	return 0;
}
