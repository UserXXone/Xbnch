// SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
/*
 * getppid_loop [N]: call getppid() N times (default 2000000).
 * Worst case for a syscall tracer: the syscall itself does almost nothing.
 */
#define _GNU_SOURCE
#include <stdlib.h>
#include <sys/syscall.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	long i, n = argc > 1 ? atol(argv[1]) : 2000000;

	for (i = 0; i < n; i++)
		syscall(SYS_getppid);
	return 0;
}
