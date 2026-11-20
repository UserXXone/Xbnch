/* SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause */
/* Syscall statistics table: merge, sort and print. */
#ifndef XBNCH_LIB_SCTABLE_H
#define XBNCH_LIB_SCTABLE_H

#include <stdio.h>
#include <stddef.h>
#include <linux/types.h>

#include "bpf/syscalls.h"

struct xb_sc_row {
	__u32 tid;	/* only meaningful in per-thread mode */
	__u32 nr;
	struct xb_sc_stat st;
};

/* dst += src: sums counters and histogram slots, keeps the larger max_ns. */
void xb_sc_merge(struct xb_sc_stat *dst, const struct xb_sc_stat *src);

/* Sort by total_ns desc, then count desc, then nr asc, then tid asc. */
void xb_sc_sort(struct xb_sc_row *rows, size_t n);

/*
 * Print a table of already sorted rows. Rows with count == 0 are skipped.
 * @top limits the number of printed rows (0 = all). With @per_thread a TID
 * column is added in front.
 */
void xb_sc_print(FILE *f, const struct xb_sc_row *rows, size_t n, int top,
		 int per_thread);

#endif /* XBNCH_LIB_SCTABLE_H */
