/* SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause */
/* "Why is the system slow?": the rules that turn numbers into a verdict. */
#ifndef XBNCH_LIB_VERDICT_H
#define XBNCH_LIB_VERDICT_H

#include <stdbool.h>
#include <stddef.h>
#include <linux/types.h>

#include "bpf/why.h"
#include "lib/psi.h"

/*
 * A resource is a bottleneck only if two independent measurements agree:
 * PSI says it was stalled for a noticeable part of the window, and the
 * BPF per-process waits add up to enough waiting tasks on average.
 * Among those the highest PSI wins, except that I/O caused by swapping
 * (the top I/O waiter is also stalled in reclaim) counts as memory.
 */
#define XB_PSI_SOME_MIN_PCT	10.0	/* stalled >= 10 % of the window */
#define XB_WAIT_LOAD_MIN	0.5	/* CPU, IO: >= 0.5 tasks waiting */
/*
 * Reclaim is only part of a memory stall (waiting for swap-in is not
 * reclaim); measured: 0.23 waiting tasks at 16 % memory PSI.
 */
#define XB_WAIT_LOAD_MIN_MEM	0.1
/*
 * RSS growth below this is not named as a cause of memory pressure: a
 * process stuck at its cgroup limit cannot grow, and blaming whoever grew
 * by a few MiB instead would be wrong.
 */
#define XB_RSS_GROWTH_MIN	(64LL << 20)
/* Without PSI the BPF numbers alone must be stronger (spec 12.7). */
#define XB_WAIT_LOAD_MIN_NOPSI	1.0

struct xb_why_row {
	__u32 pid;
	char pcomm[16];		/* parent's comm, may be empty */
	struct xb_why_proc st;
	__s64 rss_growth;	/* bytes, end - start */
};

struct xb_why_input {
	double window_s;
	int ncpus;
	bool psi_ok;
	double psi_some_pct[XB_RES_NR];	/* share of the window, percent */
	const struct xb_why_row *rows;
	size_t nrows;
};

struct xb_verdict {
	int res;		/* enum xb_res, or -1: no bottleneck */
	long culprit;		/* index into rows, -1 if nobody is named */
	char text[512];		/* one line, no trailing newline */
};

void xb_verdict(const struct xb_why_input *in, struct xb_verdict *out);

#endif /* XBNCH_LIB_VERDICT_H */
