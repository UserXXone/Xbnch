/* SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause */
#ifndef XBNCH_COMMON_H
#define XBNCH_COMMON_H

#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <bpf/libbpf.h>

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

/* Set to the signal number by SIGINT/SIGTERM once the handlers are installed. */
extern volatile sig_atomic_t xb_stop_sig;
void xb_install_stop_handlers(void);

/* Parse a positive number of seconds; prints the error, returns an exit code. */
int xb_parse_seconds(const char *s, double *out);

/* libbpf print callback: warnings only, to stderr. */
int xb_libbpf_print(enum libbpf_print_level level, const char *fmt,
		    va_list args);

double xb_now_sec(void);	/* CLOCK_MONOTONIC */
void xb_sleep_ms(int ms);

/* Subcommands. argv[0] is the subcommand name. */
int cmd_syscalls(int argc, char **argv);
int cmd_why(int argc, char **argv);

#endif /* XBNCH_COMMON_H */
