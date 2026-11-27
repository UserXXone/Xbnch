// SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
/*
 * "xbnch why": per-process CPU time, run queue wait and disk bytes over a
 * sampling window.
 *
 * The kernel already keeps these per thread (se.sum_exec_runtime,
 * sched_info.run_delay, ioac), so nothing runs on the scheduler hot path
 * for them: a task iterator reads them at the start (phase 1, baseline)
 * and at the end (phase 2, delta) of the window, and threads that exit
 * in between are accounted at sched_process_exit.
 */
#include "vmlinux.h"
#include <bpf/bpf_helpers.h>
#include <bpf/bpf_tracing.h>
#include <bpf/bpf_core_read.h>

#include "bpf/why.h"

char LICENSE[] SEC("license") = "Dual BSD/GPL";

#define PHASE_START	1
#define PHASE_END	2

const volatile __u32 self_tgid;	/* xbnch itself, never reported */

/* Written by user space between iterator runs. */
__u32 phase;
bool window_open;
__u64 window_start_ns;		/* CLOCK_MONOTONIC, same clock as start_time */

/* Set when the kernel has the counter (CONFIG_SCHED_INFO, TASK_IO_ACCOUNTING). */
bool have_runq;
bool have_io;

struct snap {
	__u64 cpu;
	__u64 runq;
	__u64 rb;
	__u64 wb;
	__u32 has_base;	/* baseline taken at the start of the window */
	__u32 pad;
	__u64 done;	/* accounted; 64 bit for the default BPF xchg */
};

struct {
	__uint(type, BPF_MAP_TYPE_TASK_STORAGE);
	__uint(map_flags, BPF_F_NO_PREALLOC);
	__type(key, int);
	__type(value, struct snap);
} snaps SEC(".maps");

struct {
	__uint(type, BPF_MAP_TYPE_HASH);
	__uint(max_entries, XB_WHY_MAX_PROCS);
	__type(key, __u32);
	__type(value, struct xb_why_proc);
} procs SEC(".maps");

struct {
	__uint(type, BPF_MAP_TYPE_PERCPU_ARRAY);
	__uint(max_entries, 1);
	__type(key, __u32);
	__type(value, struct xb_why_totals);
} totals SEC(".maps");

static void read_counters(struct task_struct *t, struct snap *v)
{
	v->cpu = BPF_CORE_READ(t, se.sum_exec_runtime);
	if (bpf_core_field_exists(t->sched_info.run_delay))
		v->runq = BPF_CORE_READ(t, sched_info.run_delay);
	if (bpf_core_field_exists(t->ioac.read_bytes)) {
		v->rb = BPF_CORE_READ(t, ioac.read_bytes);
		v->wb = BPF_CORE_READ(t, ioac.write_bytes);
	}
}

static __u64 delta(__u64 now, __u64 base)
{
	return now > base ? now - base : 0;
}

/* The process entry of @t, created on first use; NULL if the table is full. */
static struct xb_why_proc *proc_of(struct task_struct *t, __u32 tgid)
{
	struct xb_why_proc *p, zero = {};
	struct xb_why_totals *tot;
	__u32 key = 0;

	p = bpf_map_lookup_elem(&procs, &tgid);
	if (p)
		return p;
	zero.ppid = BPF_CORE_READ(t, real_parent, tgid);
	BPF_CORE_READ_STR_INTO(&zero.comm, t, group_leader, comm);
	bpf_map_update_elem(&procs, &tgid, &zero, BPF_NOEXIST);
	p = bpf_map_lookup_elem(&procs, &tgid);
	if (!p) {
		tot = bpf_map_lookup_elem(&totals, &key);
		if (tot)
			tot->dropped++;
	}
	return p;
}

/* Add what @t used since its baseline (or since it started) to its process. */
static void account(struct task_struct *t)
{
	__u32 tgid = BPF_CORE_READ(t, tgid);
	struct xb_why_proc *p;
	struct snap *s, now = {};

	if (!BPF_CORE_READ(t, pid) || tgid == self_tgid)
		return;
	s = bpf_task_storage_get(&snaps, t, NULL,
				 BPF_LOCAL_STORAGE_GET_F_CREATE);
	if (!s || __sync_lock_test_and_set(&s->done, 1))
		return;
	/*
	 * No baseline: only a thread born inside the window may be counted
	 * from zero. Anything older would be charged its whole lifetime.
	 */
	if (!s->has_base && BPF_CORE_READ(t, start_time) < window_start_ns)
		return;

	read_counters(t, &now);
	p = proc_of(t, tgid);
	if (!p)
		return;
	__sync_fetch_and_add(&p->cpu_ns, delta(now.cpu, s->cpu));
	__sync_fetch_and_add(&p->runq_ns, delta(now.runq, s->runq));
	__sync_fetch_and_add(&p->read_bytes, delta(now.rb, s->rb));
	__sync_fetch_and_add(&p->write_bytes, delta(now.wb, s->wb));
}

SEC("iter/task")
int snapshot(struct bpf_iter__task *ctx)
{
	struct task_struct *t = ctx->task;
	struct snap *s;

	if (!t)
		return 0;
	if (phase == PHASE_END) {
		account(t);
		return 0;
	}
	if (phase != PHASE_START)
		return 0;

	have_runq = bpf_core_field_exists(t->sched_info.run_delay);
	have_io = bpf_core_field_exists(t->ioac.read_bytes);
	s = bpf_task_storage_get(&snaps, t, NULL,
				 BPF_LOCAL_STORAGE_GET_F_CREATE);
	if (!s || s->done)
		return 0;	/* exited and accounted during this run */
	read_counters(t, s);
	s->has_base = 1;
	return 0;
}

SEC("tp_btf/sched_process_exit")
int BPF_PROG(handle_exit, struct task_struct *p)
{
	if (window_open)
		account(p);
	return 0;
}
