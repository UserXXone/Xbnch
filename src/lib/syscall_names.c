// SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
#include <stdio.h>
#include <string.h>

#include "lib/syscall_names.h"

const char *xb_syscall_name(unsigned int nr, char *buf, size_t len)
{
	if (nr < xb_syscall_table_len && xb_syscall_table[nr])
		return xb_syscall_table[nr];

	snprintf(buf, len, "syscall_%u", nr);
	return buf;
}

int xb_syscall_nr(const char *name)
{
	unsigned int i;

	for (i = 0; i < xb_syscall_table_len; i++) {
		if (xb_syscall_table[i] && !strcmp(xb_syscall_table[i], name))
			return i;
	}
	return -1;
}
