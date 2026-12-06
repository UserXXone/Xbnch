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
 *
 * Two waits have no counter and are traced: uninterruptible sleep
 * (sched_switch out in TASK_UNINTERRUPTIBLE until sched_wakeup; a task
 * already asleep when the window opens is found by the iterator) and
 * reclaim stalls (mm_vmscan_{direct,memcg}_reclaim_begin/end). A sleep
 * with task_struct::in_iowait set (io_schedule(), what PSI counts as
 * I/O) is I/O wait; other uninterruptible sleeps (locks, vfork) are not.
 *
 * RSS growth comes from /proc at both ends of the window in user space.
 * A process that starts and ends inside the window is not there at
 * either end: its RSS is read at fork or exec and its peak RSS just
 * before its memory is freed at exit (taskstats_exit(), which runs
 * before exit_mm() on every kernel).
 */
#include "vmlinux.h"
#include <bpf/bpf_helpers.h>
#include <bpf/bpf_tracing.h>
#include <bpf/bpf_core_read.h>

#include "bpf/why.h"

char LICENSE[] SEC("license") = "Dual BSD/GPL";

#define PHASE_START	1
#define PHASE_END	2

/*
 * task_struct::__state bits, stable since 5.14. TASK_IDLE is
 * UNINTERRUPTIBLE | NOLOAD: idle kernel threads waiting for work, which
 * must not count as waiting.
 */
#define XB_TASK_UNINTERRUPTIBLE	0x0002
#define XB_TASK_NOLOAD		0x0400

#define XB_MAX_WAITERS		65536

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

struct block {
	__u64 ts;	/* went to sleep uninterruptibly */
	__u32 io;	/* in_iowait was set */
	__u32 pad;
};

/* tid -> the uninterruptible sleep it is in */
struct {
	__uint(type, BPF_MAP_TYPE_HASH);
	__uint(max_entries, XB_MAX_WAITERS);
	__type(key, __u32);
	__type(value, struct block);
} blocked SEC(".maps");

/* tgid -> RSS in pages at fork or exec inside the window */
struct {
	__uint(type, BPF_MAP_TYPE_LRU_HASH);
	__uint(max_entries, XB_MAX_WAITERS);
	__type(key, __u32);
	__type(value, __u64);
} born SEC(".maps");

/*
 * mm_struct::rss_stat: atomic_long_t count[] in a struct until 6.1, an
 * array of percpu_counter since 6.2. Index 0 file, 1 anon, 3 shmem pages
 * (2 is swap entries), stable since 4.5.
 */
struct mm_rss_stat___xb {
	atomic_long_t count[4];
};

struct mm_struct___old {
	struct mm_rss_stat___xb rss_stat;
} __attribute__((preserve_access_index));

struct percpu_counter___xb {
	s64 count;
} __attribute__((preserve_access_index));

struct mm_struct___new {
	struct percpu_counter___xb rss_stat[4];
} __attribute__((preserve_access_index));

/* Resident pages of @mm; the 6.2+ value lags by the per-CPU batches. */
static __u64 mm_rss(struct mm_struct *mm)
{
	struct mm_struct___old *o = (void *)mm;
	struct mm_struct___new *n = (void *)mm;
	__s64 r;

	if (bpf_core_field_exists(o->rss_stat))
		r = BPF_CORE_READ(o, rss_stat.count[0].counter) +
		    BPF_CORE_READ(o, rss_stat.count[1].counter) +
		    BPF_CORE_READ(o, rss_stat.count[3].counter);
	else
		r = BPF_CORE_READ(n, rss_stat[0].count) +
		    BPF_CORE_READ(n, rss_stat[1].count) +
		    BPF_CORE_READ(n, rss_stat[3].count);
	return r > 0 ? r : 0;
}

/* tid -> time it entered reclaim */
struct {
	__uint(type, BPF_MAP_TYPE_HASH);
	__uint(max_entries, XB_MAX_WAITERS);
	__type(key, __u32);
	__type(value, __u64);
} reclaim SEC(".maps");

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
			__sync_fetch_and_add(&tot->dropped, 1);
	}
	return p;
}

static struct xb_why_totals *get_totals(void)
{
	__u32 key = 0;

	return bpf_map_lookup_elem(&totals, &key);
}

/* The part of a wait that started at @ts and ends at @now inside the window. */
static __u64 in_window(__u64 ts, __u64 now)
{
	return delta(now, ts > window_start_ns ? ts : window_start_ns);
}

/*
 * Close a wait of @t that started at the time stored in @map (if any).
 * Returns the waited ns inside the window. Only the caller that deletes
 * the entry gets it: a wakeup and the end-of-window iterator may race.
 */
static __u64 end_wait(void *map, struct task_struct *t, __u64 now)
{
	__u32 tid = BPF_CORE_READ(t, pid);
	__u64 *ts, ns;

	ts = bpf_map_lookup_elem(map, &tid);
	if (!ts)
		return 0;
	ns = in_window(*ts, now);
	if (bpf_map_delete_elem(map, &tid))
		return 0;
	return ns;
}

/* Close the uninterruptible sleep of @t, if any, and charge it. */
static void end_block(struct task_struct *t, __u64 now)
{
	struct xb_why_totals *tot;
	struct xb_why_proc *p;
	__u32 tid = BPF_CORE_READ(t, pid);
	struct block *b;
	__u64 ns;
	bool io;

	b = bpf_map_lookup_elem(&blocked, &tid);
	if (!b)
		return;
	ns = in_window(b->ts, now);
	io = b->io;
	if (bpf_map_delete_elem(&blocked, &tid) || !ns)
		return;
	/*
	 * Per-CPU, but a wakeup from an interrupt can nest inside another
	 * program updating the same value on this CPU.
	 */
	tot = get_totals();
	if (tot) {
		__sync_fetch_and_add(&tot->dstate_ns, ns);
		if (io)
			__sync_fetch_and_add(&tot->iowait_ns, ns);
	}
	p = proc_of(t, BPF_CORE_READ(t, tgid));
	if (!p)
		return;
	__sync_fetch_and_add(&p->dstate_ns, ns);
	if (io)
		__sync_fetch_and_add(&p->iowait_ns, ns);
}

static void add_reclaim(struct task_struct *t, __u64 ns)
{
	struct xb_why_totals *tot = get_totals();
	struct xb_why_proc *p;

	if (!ns)
		return;
	if (tot)
		__sync_fetch_and_add(&tot->reclaim_ns, ns);
	p = proc_of(t, BPF_CORE_READ(t, tgid));
	if (p)
		__sync_fetch_and_add(&p->reclaim_ns, ns);
}

/* @t sleeps uninterruptibly and is not an idle kernel thread (TASK_IDLE). */
static bool in_dstate(struct task_struct *t)
{
	unsigned int state = BPF_CORE_READ(t, __state);

	return (state & XB_TASK_UNINTERRUPTIBLE) && !(state & XB_TASK_NOLOAD);
}

/* Whether @t's sleep is I/O: set by io_schedule() around its schedule(). */
static __u32 iowait_of(struct task_struct *t)
{
	if (bpf_core_field_exists(t->in_iowait))
		return BPF_CORE_READ_BITFIELD_PROBED(t, in_iowait);
	return 1;	/* unknown: count as I/O, as before */
}

static bool ignored(struct task_struct *t)
{
	return !BPF_CORE_READ(t, pid) || BPF_CORE_READ(t, tgid) == self_tgid;
}

/* Add what @t used since its baseline (or since it started) to its process. */
static void account(struct task_struct *t)
{
	__u32 tgid = BPF_CORE_READ(t, tgid);
	struct xb_why_proc *p;
	struct snap *s, now = {};

	if (ignored(t))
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
	/* the entry may predate an exec or a reparenting: refresh */
	BPF_CORE_READ_STR_INTO(&p->comm, t, group_leader, comm);
	p->ppid = BPF_CORE_READ(t, real_parent, tgid);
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
		__u64 now = bpf_ktime_get_ns();

		account(t);
		/* still waiting at the end: count the part inside the window */
		if (!ignored(t)) {
			end_block(t, now);
			add_reclaim(t, end_wait(&reclaim, t, now));
		}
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
	/*
	 * Already asleep when the window opened: sched_switch will not fire
	 * for it, so start its wait here. on_rq is 0 only for a task that
	 * really went to sleep (a preempted one with the D bit set stays
	 * queued). NOEXIST keeps a wait that started inside the window.
	 */
	if (!ignored(t) && in_dstate(t) && !BPF_CORE_READ(t, on_rq)) {
		struct block b = { .ts = window_start_ns, .io = iowait_of(t) };
		__u32 tid = BPF_CORE_READ(t, pid);

		bpf_map_update_elem(&blocked, &tid, &b, BPF_NOEXIST);
	}
	return 0;
}

/* A new process with its own memory: remember its RSS (copied pages). */
SEC("tp_btf/sched_process_fork")
int BPF_PROG(handle_fork, struct task_struct *parent, struct task_struct *child)
{
	struct mm_struct *mm;
	__u32 tgid;
	__u64 rss;

	if (!window_open || ignored(child))
		return 0;
	tgid = BPF_CORE_READ(child, tgid);
	if (BPF_CORE_READ(child, pid) != tgid)
		return 0;	/* a thread */
	mm = BPF_CORE_READ(child, mm);
	/* kernel thread, or vfork/CLONE_VM: the memory is the parent's */
	if (!mm || mm == BPF_CORE_READ(parent, mm))
		return 0;
	rss = mm_rss(mm);
	bpf_map_update_elem(&born, &tgid, &rss, BPF_ANY);
	return 0;
}

/* exec: a new mm, its peak starts again */
SEC("tp_btf/sched_process_exec")
int BPF_PROG(handle_exec, struct task_struct *p)
{
	struct mm_struct *mm;
	__u32 tgid;
	__u64 rss;

	if (!window_open || ignored(p))
		return 0;
	mm = BPF_CORE_READ(p, mm);
	if (!mm)
		return 0;
	tgid = BPF_CORE_READ(p, tgid);
	rss = mm_rss(mm);
	bpf_map_update_elem(&born, &tgid, &rss, BPF_ANY);
	return 0;
}

/*
 * The last thread of a process exits; its mm is still there. Not loaded
 * when the kernel has no taskstats (CONFIG_TASKSTATS=n).
 */
SEC("fentry/taskstats_exit")
int BPF_PROG(handle_group_exit, struct task_struct *t, int group_dead)
{
	__u32 tgid = BPF_CORE_READ(t, tgid);
	struct xb_why_proc *p;
	struct mm_struct *mm;
	__u64 *base, peak, hiwater;

	if (!group_dead)
		return 0;
	base = bpf_map_lookup_elem(&born, &tgid);
	if (!base)
		return 0;
	mm = BPF_CORE_READ(t, mm);
	if (window_open && mm && !ignored(t)) {
		peak = mm_rss(mm);
		hiwater = BPF_CORE_READ(mm, hiwater_rss);
		if (hiwater > peak)
			peak = hiwater;
		p = proc_of(t, tgid);
		if (p && peak > *base)
			p->exit_rss_growth = peak - *base;
	}
	bpf_map_delete_elem(&born, &tgid);
	return 0;
}

SEC("tp_btf/sched_process_exit")
int BPF_PROG(handle_exit, struct task_struct *p)
{
	__u32 tid = BPF_CORE_READ(p, pid);

	if (window_open)
		account(p);
	bpf_map_delete_elem(&blocked, &tid);
	bpf_map_delete_elem(&reclaim, &tid);
	return 0;
}

/* The prev_state argument only exists since 5.18; read __state instead. */
SEC("tp_btf/sched_switch")
int BPF_PROG(handle_switch, bool preempt, struct task_struct *prev,
	     struct task_struct *next)
{
	struct block b = {};
	__u32 tid;

	/*
	 * A task preempted after set_current_state() still has the D bit in
	 * __state but stays runnable; it is not asleep.
	 */
	if (!window_open || preempt)
		return 0;
	if (!in_dstate(prev) || ignored(prev))
		return 0;
	tid = BPF_CORE_READ(prev, pid);
	b.ts = bpf_ktime_get_ns();
	b.io = iowait_of(prev);
	bpf_map_update_elem(&blocked, &tid, &b, BPF_ANY);
	return 0;
}

SEC("tp_btf/sched_wakeup")
int BPF_PROG(handle_wakeup, struct task_struct *p)
{
	if (window_open)
		end_block(p, bpf_ktime_get_ns());
	return 0;
}

static int reclaim_begin(void)
{
	struct task_struct *t = bpf_get_current_task_btf();
	__u32 tid;
	__u64 now;

	if (!window_open || ignored(t))
		return 0;
	tid = BPF_CORE_READ(t, pid);
	now = bpf_ktime_get_ns();
	bpf_map_update_elem(&reclaim, &tid, &now, BPF_ANY);
	return 0;
}

static int reclaim_end(void)
{
	struct task_struct *t = bpf_get_current_task_btf();

	if (window_open)
		add_reclaim(t, end_wait(&reclaim, t, bpf_ktime_get_ns()));
	return 0;
}

SEC("tp_btf/mm_vmscan_direct_reclaim_begin")
int BPF_PROG(direct_begin)
{
	return reclaim_begin();
}

SEC("tp_btf/mm_vmscan_direct_reclaim_end")
int BPF_PROG(direct_end)
{
	return reclaim_end();
}

/* reclaim caused by a cgroup's memory.max: no direct reclaim event fires */
SEC("tp_btf/mm_vmscan_memcg_reclaim_begin")
int BPF_PROG(memcg_begin)
{
	return reclaim_begin();
}

SEC("tp_btf/mm_vmscan_memcg_reclaim_end")
int BPF_PROG(memcg_end)
{
	return reclaim_end();
}
