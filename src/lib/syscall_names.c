// SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
#include <stdio.h>
#include <string.h>

#include "bpf/syscalls.h"
#include "lib/syscall_names.h"

const char *xb_syscall_name(unsigned int nr, char *buf, size_t len)
{
	/* only native names are known; a 32-bit call keeps its number */
	if (nr >= XB_COMPAT_BASE && nr < XB_COMPAT_BASE + XB_MAX_SYSCALLS) {
		snprintf(buf, len, "compat:%u", nr - XB_COMPAT_BASE);
		return buf;
	}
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
