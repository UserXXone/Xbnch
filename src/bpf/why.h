/* SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause */
/* Types shared between the why BPF program and user space. */
#ifndef XBNCH_BPF_WHY_H
#define XBNCH_BPF_WHY_H

#ifndef __VMLINUX_H__
#include <linux/types.h>
#endif

#define XB_WHY_MAX_PROCS	32768	/* process table size */

/* Per-process (tgid) results of one sampling window; ns or bytes. */
struct xb_why_proc {
	__u64 cpu_ns;		/* CPU time */
	__u64 runq_ns;		/* runnable, waiting for a CPU */
	__u64 dstate_ns;	/* uninterruptible sleep, I/O included */
	__u64 iowait_ns;	/* the part of dstate_ns spent in io_schedule() */
	__u64 reclaim_ns;	/* direct and memcg reclaim */
	__u64 read_bytes;
	__u64 write_bytes;
	/*
	 * Started (fork or exec) and ended inside the window: peak RSS
	 * minus RSS at the start, in pages. 0 otherwise.
	 */
	__u64 exit_rss_growth;
	__u32 ppid;
	char comm[16];		/* group leader's comm */
};

/* System-wide totals, per CPU, including processes not in the table. */
struct xb_why_totals {
	__u64 dstate_ns;
	__u64 iowait_ns;
	__u64 reclaim_ns;
	__u64 dropped;		/* updates lost because the table was full */
};

#endif /* XBNCH_BPF_WHY_H */
