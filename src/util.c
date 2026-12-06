// SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
/* Helpers shared by the subcommands. */
#include <math.h>
#include <signal.h>
#include <stdlib.h>
#include <time.h>
#include <bpf/libbpf.h>

#include "common.h"

volatile sig_atomic_t xb_stop_sig;

static void on_signal(int sig)
{
	xb_stop_sig = sig;
}

void xb_install_stop_handlers(void)
{
	/* no SA_RESTART: a blocking call returns so the caller can stop */
	struct sigaction sa = { .sa_handler = on_signal };

	sigemptyset(&sa.sa_mask);
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);
}

int xb_parse_seconds(const char *s, double *out)
{
	char *end;
	double v = strtod(s, &end);

	/* strtod also takes "nan" and "inf", which never end a window */
	if (*s == '\0' || *end != '\0' || !isfinite(v) || v <= 0) {
		xb_err("invalid number of seconds: '%s'", s);
		return XB_EXIT_USAGE;
	}
	*out = v;
	return XB_EXIT_OK;
}

double xb_now_sec(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

void xb_sleep_ms(int ms)
{
	struct timespec ts = { 0, ms * 1000L * 1000L };

	nanosleep(&ts, NULL);
}

int xb_libbpf_print(enum libbpf_print_level level, const char *fmt,
		    va_list args)
{
	if (level != LIBBPF_WARN)
		return 0;
	return vfprintf(stderr, fmt, args);
}
