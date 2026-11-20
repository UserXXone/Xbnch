/* SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause */
#ifndef XBNCH_COMMON_H
#define XBNCH_COMMON_H

#include <stdarg.h>
#include <stdio.h>

#define XBNCH_VERSION "0.1.0-dev"

/* Process exit codes. */
#define XB_EXIT_OK	0
#define XB_EXIT_USAGE	1
#define XB_EXIT_ENV	2

/* Print "xbnch: <message>" to stderr. */
void xb_err(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/*
 * Check privileges and kernel BTF. Returns XB_EXIT_OK, or prints the reason
 * and returns XB_EXIT_ENV.
 */
int xb_check_env(void);

/* Subcommands. argv[0] is the subcommand name. */
int cmd_syscalls(int argc, char **argv);

#endif /* XBNCH_COMMON_H */
