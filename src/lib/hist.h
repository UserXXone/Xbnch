/* SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause */
/* log2 histogram helpers, usable from BPF and user space. */
#ifndef XBNCH_LIB_HIST_H
#define XBNCH_LIB_HIST_H

#ifndef __VMLINUX_H__
#include <linux/types.h>
#endif
#include "bpf/syscalls.h"

/*
 * Slot 0 holds the value 0; slot k (k >= 1) holds [2^(k-1), 2^k - 1].
 * Values too large for the table are clamped into the last slot.
 */
static inline __u32 xb_hist_slot(__u64 v)
{
	__u32 slot;

	if (!v)
		return 0;
	slot = 64 - __builtin_clzll(v);
	return slot < XB_HIST_SLOTS ? slot : XB_HIST_SLOTS - 1;
}

#ifndef __bpf__
#include <stdio.h>

/* Print slots as a bar chart, skipping empty slots at both ends. */
void xb_hist_print(FILE *f, const __u64 *slots, int nslots, const char *unit);
#endif

#endif /* XBNCH_LIB_HIST_H */
