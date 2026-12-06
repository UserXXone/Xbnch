// SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
/*
 * Count syscalls and measure their latency, aggregated in the kernel.
 * No per-event data is sent to user space.
 */
#include "vmlinux.h"
#include <bpf/bpf_helpers.h>
#include <bpf/bpf_core_read.h>
#include <bpf/bpf_tracing.h>

#include "bpf/syscalls.h"
#include "lib/hist.h"

char LICENSE[] SEC("license") = "Dual BSD/GPL";

const volatile __u32 targ_tgid;		/* trace this process only */
const volatile bool trace_all;		/* trace every process... */
const volatile __u32 self_tgid;		/* ...except this one (xbnch itself) */
const volatile bool follow;		/* trace the processes in "tracked" */
const volatile bool per_thread;		/* aggregate per (tid, syscall) */

struct start_val {
	__u64 ts;
	__u32 nr;
};

/*
 * Entry time of the syscall in progress, stored on the task itself: much
 * cheaper than a hash map (no insert/delete per syscall) and freed together
 * with the task. ts == 0 means no syscall is being timed.
 */
struct {
	__uint(type, BPF_MAP_TYPE_TASK_STORAGE);
	__uint(map_flags, BPF_F_NO_PREALLOC);
	__type(key, int);
	__type(value, struct start_val);
} start SEC(".maps");

struct {
	__uint(type, BPF_MAP_TYPE_PERCPU_ARRAY);
	__uint(max_entries, XB_MAX_SYSCALLS);
	__type(key, __u32);		/* syscall number */
	__type(value, struct xb_sc_stat);
} stats SEC(".maps");

/*
 * Calls of 32-bit tasks: rare, so one shared copy updated atomically
 * instead of another per-CPU table.
 */
struct {
	__uint(type, BPF_MAP_TYPE_ARRAY);
	__uint(max_entries, XB_MAX_SYSCALLS);
	__type(key, __u32);		/* ia32 syscall number */
	__type(value, struct xb_sc_stat);
} cstats SEC(".maps");

struct {
	__uint(type, BPF_MAP_TYPE_HASH);
	__uint(max_entries, 16384);
	__type(key, __u32);		/* tgid */
	__type(value, __u8);
} tracked SEC(".maps");

struct {
	__uint(type, BPF_MAP_TYPE_PERCPU_HASH);
	__uint(max_entries, XB_MAX_THREAD_ENTRIES); /* user space shrinks it if unused */
	__type(key, struct xb_tid_nr);
	__type(value, struct xb_sc_stat);
} tstats SEC(".maps");

static __always_inline bool is_traced(__u32 tgid)
{
	if (trace_all)
		return tgid != self_tgid;
	if (follow)
		return bpf_map_lookup_elem(&tracked, &tgid) != NULL;
	return tgid == targ_tgid;
}

static __always_inline void account(struct xb_sc_stat *st, __u64 delta,
				    bool err)
{
	__u32 slot = xb_hist_slot(delta) & (XB_HIST_SLOTS - 1);

	st->count++;
	if (err)
		st->errors++;
	st->total_ns += delta;
	if (delta > st->max_ns)
		st->max_ns = delta;
	st->hist[slot]++;
}

/* Same, for a value shared by all CPUs; max_ns may miss a racing maximum. */
static __always_inline void account_shared(struct xb_sc_stat *st, __u64 delta,
					   bool err)
{
	__u32 slot = xb_hist_slot(delta) & (XB_HIST_SLOTS - 1);

	__sync_fetch_and_add(&st->count, 1);
	if (err)
		__sync_fetch_and_add(&st->errors, 1);
	__sync_fetch_and_add(&st->total_ns, delta);
	if (delta > st->max_ns)
		st->max_ns = delta;
	__sync_fetch_and_add(&st->hist[slot], 1);
}

/* x86 thread_info.status: in a 32-bit syscall (int 0x80, sysenter, syscall32) */
#define XB_TS_COMPAT	0x0002

static __always_inline bool in_compat_syscall(struct task_struct *t)
{
	if (!bpf_core_field_exists(t->thread_info.status))
		return false;
	return BPF_CORE_READ(t, thread_info.status) & XB_TS_COMPAT;
}

SEC("tp_btf/sys_enter")
int BPF_PROG(sys_enter, struct pt_regs *regs, long id)
{
	struct task_struct *task;
	struct start_val *sv = NULL;

	if (id < 0 || id >= XB_MAX_SYSCALLS)
		return 0;
	task = bpf_get_current_task_btf();

	/*
	 * In follow mode is_traced() is a hash lookup. A task that already
	 * has storage was found to be traced before (a traced process stays
	 * traced), so look at the storage first.
	 */
	if (follow)
		sv = bpf_task_storage_get(&start, task, NULL, 0);
	if (!sv) {
		if (!is_traced(bpf_get_current_pid_tgid() >> 32))
			return 0;
		sv = bpf_task_storage_get(&start, task, NULL,
					  BPF_LOCAL_STORAGE_GET_F_CREATE);
		if (!sv)
			return 0;
	}
	sv->ts = bpf_ktime_get_ns();
	sv->nr = in_compat_syscall(task) ? XB_COMPAT_BASE + id : id;
	return 0;
}

SEC("tp_btf/sys_exit")
int BPF_PROG(sys_exit, struct pt_regs *regs, long ret)
{
	struct xb_sc_stat *st;
	struct start_val *sv;
	struct xb_tid_nr key;
	__u64 delta;
	__u32 nr;

	/* Cheap early exit for the other processes when tracing one pid. */
	if (!trace_all && !follow &&
	    bpf_get_current_pid_tgid() >> 32 != targ_tgid)
		return 0;

	sv = bpf_task_storage_get(&start, bpf_get_current_task_btf(), NULL, 0);
	if (!sv || !sv->ts)
		return 0;
	delta = bpf_ktime_get_ns() - sv->ts;
	nr = sv->nr;
	sv->ts = 0;

	if (nr >= XB_COMPAT_BASE + XB_MAX_SYSCALLS)
		return 0;

	if (per_thread) {
		struct xb_sc_stat zero = {};

		key.tid = (__u32)bpf_get_current_pid_tgid();
		key.nr = nr;
		st = bpf_map_lookup_elem(&tstats, &key);
		if (!st) {
			bpf_map_update_elem(&tstats, &key, &zero, BPF_NOEXIST);
			st = bpf_map_lookup_elem(&tstats, &key);
		}
	} else if (nr < XB_COMPAT_BASE) {
		st = bpf_map_lookup_elem(&stats, &nr);
	} else {
		nr -= XB_COMPAT_BASE;
		st = bpf_map_lookup_elem(&cstats, &nr);
		if (st)
			account_shared(st, delta, ret < 0 && ret >= -4095);
		return 0;
	}
	if (!st)
		return 0;

	account(st, delta, ret < 0 && ret >= -4095);
	return 0;
}

SEC("tp_btf/sched_process_fork")
int BPF_PROG(handle_fork, struct task_struct *parent, struct task_struct *child)
{
	__u32 ptgid, ctgid;
	__u8 one = 1;

	if (!follow)
		return 0;
	ptgid = BPF_CORE_READ(parent, tgid);
	if (!bpf_map_lookup_elem(&tracked, &ptgid))
		return 0;
	ctgid = BPF_CORE_READ(child, tgid);
	bpf_map_update_elem(&tracked, &ctgid, &one, BPF_ANY);
	return 0;
}

SEC("tp_btf/sched_process_exit")
int BPF_PROG(handle_exit, struct task_struct *p)
{
	__u32 tgid = BPF_CORE_READ(p, tgid);

	/* Forget the process once its last thread is gone. */
	if (follow && !BPF_CORE_READ(p, signal, live.counter))
		bpf_map_delete_elem(&tracked, &tgid);
	return 0;
}
