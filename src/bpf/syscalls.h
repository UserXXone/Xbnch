/* SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause */
/* Types shared between the syscalls BPF program and user space. */
#ifndef XBNCH_BPF_SYSCALLS_H
#define XBNCH_BPF_SYSCALLS_H

#ifndef __VMLINUX_H__
#include <linux/types.h>
#endif

#define XB_HIST_SLOTS	32
#define XB_MAX_SYSCALLS	512
#define XB_MAX_THREAD_ENTRIES	16384	/* per-thread table size */

/* Per-syscall statistics, one instance per syscall number (and per CPU). */
struct xb_sc_stat {
	__u64 count;
	__u64 errors;
	__u64 total_ns;
	__u64 max_ns;
	__u64 hist[XB_HIST_SLOTS];
};

/* Key for the per-thread table. */
struct xb_tid_nr {
	__u32 tid;
	__u32 nr;
};

#endif /* XBNCH_BPF_SYSCALLS_H */
