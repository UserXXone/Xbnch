// SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
/*
 * xbnch - eBPF based Linux diagnosis tool.
 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "common.h"

void xb_err(const char *fmt, ...)
{
	va_list ap;

	fputs("xbnch: ", stderr);
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
}

static void usage(FILE *f)
{
	fprintf(f,
		"Usage: xbnch COMMAND [OPTIONS]\n"
		"       xbnch --version | --help\n"
		"\n"
		"Commands:\n"
		"  syscalls   per-syscall counts and latency\n"
		"  why        why is the system slow: who waits, who uses\n");
}

int main(int argc, char **argv)
{
	if (argc < 2) {
		usage(stderr);
		return XB_EXIT_USAGE;
	}

	if (!strcmp(argv[1], "--version")) {
		printf("xbnch %s\n", XBNCH_VERSION);
		return XB_EXIT_OK;
	}

	if (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h")) {
		usage(stdout);
		return XB_EXIT_OK;
	}

	if (!strcmp(argv[1], "syscalls"))
		return cmd_syscalls(argc - 1, argv + 1);
	if (!strcmp(argv[1], "why"))
		return cmd_why(argc - 1, argv + 1);

	xb_err("unknown command '%s'", argv[1]);
	return XB_EXIT_USAGE;
}
