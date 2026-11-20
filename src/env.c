// SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
#include <unistd.h>

#include "common.h"

int xb_check_env(void)
{
	if (geteuid() != 0) {
		xb_err("requires root privileges (try: sudo xbnch ...)");
		return XB_EXIT_ENV;
	}

	if (access("/sys/kernel/btf/vmlinux", R_OK)) {
		xb_err("kernel BTF not found (/sys/kernel/btf/vmlinux); a kernel built with CONFIG_DEBUG_INFO_BTF=y is required");
		return XB_EXIT_ENV;
	}

	return XB_EXIT_OK;
}
