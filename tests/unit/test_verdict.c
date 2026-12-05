// SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
#include "test.h"
#include "lib/verdict.h"

#define S	1000000000ULL	/* ns per second */
#define MiB	(1ULL << 20)

static struct xb_why_row rows[8];
static size_t nrows;
static struct xb_why_input in;
static struct xb_verdict v;

/* 3 CPUs, 10 s window, PSI available and zero, no rows. */
static void reset(void)
{
	memset(rows, 0, sizeof(rows));
	nrows = 0;
	memset(&in, 0, sizeof(in));
	memset(&v, 0, sizeof(v));
	in.window_s = 10;
	in.ncpus = 3;
	in.psi_ok = true;
	in.rows = rows;
}

static struct xb_why_row *add(__u32 pid, const char *comm, __u32 ppid,
			      const char *pcomm)
{
	struct xb_why_row *r = &rows[nrows++];

	r->pid = pid;
	r->st.ppid = ppid;
	snprintf(r->st.comm, sizeof(r->st.comm), "%s", comm);
	snprintf(r->pcomm, sizeof(r->pcomm), "%s", pcomm);
	in.nrows = nrows;
	return r;
}

/* @ns of uninterruptible sleep, all of it in io_schedule() */
static void io_wait(struct xb_why_row *r, __u64 ns)
{
	r->st.dstate_ns = ns;
	r->st.iowait_ns = ns;
}

static void run(void)
{
	xb_verdict(&in, &v);
}

TEST(cpu_contention_exact_sentence)
{
	reset();
	add(4211, "make", 900, "bash")->st.cpu_ns = 29 * S;
	add(812, "postgres", 1, "systemd")->st.runq_ns = 20 * S;
	add(977, "nginx", 1, "")->st.runq_ns = 11200 * (S / 1000);
	in.psi_some_pct[XB_RES_CPU] = 62;
	run();
	ASSERT_EQ_INT(v.res, XB_RES_CPU);
	ASSERT_EQ_INT(v.culprit, 0);
	ASSERT_EQ_STR(v.text,
		"CPU contention: 'make' (pid 4211, parent 'bash' pid 900) "
		"used 2.9 of 3 CPUs; 2 processes waited 31.2 s for a CPU "
		"(PSI cpu 62%).");
}

TEST(parent_left_out_when_unknown)
{
	reset();
	add(5, "spin", 0, "")->st.cpu_ns = 20 * S;
	rows[0].st.runq_ns = 6 * S;
	in.psi_some_pct[XB_RES_CPU] = 40;
	run();
	ASSERT_EQ_STR(v.text,
		"CPU contention: 'spin' (pid 5) used 2.0 of 3 CPUs; "
		"1 process waited 6.0 s for a CPU (PSI cpu 40%).");
}

TEST(io_wait_names_top_disk_user)
{
	reset();
	struct xb_why_row *dd = add(812, "dd", 700, "bash");

	io_wait(dd, 7 * S);
	dd->st.write_bytes = 1288490189;	/* 1.2 GiB */
	io_wait(add(9, "jbd2/sda1-8", 2, "kthreadd"), 12 * (S / 10));
	add(10, "cat", 700, "bash")->st.read_bytes = 4 * MiB;
	in.psi_some_pct[XB_RES_IO] = 45;
	run();
	ASSERT_EQ_INT(v.res, XB_RES_IO);
	ASSERT_EQ_INT(v.culprit, 0);
	ASSERT_EQ_STR(v.text,
		"I/O wait: 2 processes waited 8.2 s for I/O "
		"(PSI io 45%); top disk user 'dd' (pid 812, parent 'bash' "
		"pid 700) read 0 B, wrote 1.2 GiB.");
}

TEST(io_wait_without_disk_bytes_names_top_waiter)
{
	reset();
	io_wait(add(1, "nfs-client", 0, ""), 3 * S);
	io_wait(add(2, "app", 0, ""), 5 * S);
	in.psi_some_pct[XB_RES_IO] = 30;
	run();
	ASSERT_EQ_INT(v.res, XB_RES_IO);
	ASSERT_EQ_INT(v.culprit, 1);
	ASSERT_EQ_STR(v.text,
		"I/O wait: 2 processes waited 8.0 s for I/O "
		"(PSI io 30%); most affected: 'app' (pid 2) waited 5.0 s.");
}

TEST(memory_names_largest_growth)
{
	reset();
	struct xb_why_row *s = add(99, "stress", 98, "sh");

	s->st.reclaim_ns = 9 * (S / 10);
	s->rss_growth = 1288490189;
	add(50, "java", 1, "systemd")->st.reclaim_ns = 12 * (S / 10);
	add(51, "shrinker", 1, "systemd")->rss_growth = -(__s64)(500 * MiB);
	in.psi_some_pct[XB_RES_MEM] = 23;
	run();
	ASSERT_EQ_INT(v.res, XB_RES_MEM);
	ASSERT_EQ_INT(v.culprit, 0);
	ASSERT_EQ_STR(v.text,
		"Memory pressure: 2 processes stalled 2.1 s in reclaim "
		"(PSI memory 23%); most affected: 'java' (pid 50, parent "
		"'systemd' pid 1) stalled 1.2 s; largest RSS growth 'stress' "
		"(pid 99, parent 'sh' pid 98) +1.2 GiB.");
}

TEST(memory_without_growth_names_top_staller)
{
	reset();
	add(50, "java", 0, "")->st.reclaim_ns = 15 * (S / 10);
	add(51, "web", 0, "")->rss_growth = -(__s64)MiB;
	in.psi_some_pct[XB_RES_MEM] = 16;
	run();
	ASSERT_EQ_INT(v.res, XB_RES_MEM);
	ASSERT_EQ_INT(v.culprit, 0);
	ASSERT_EQ_STR(v.text,
		"Memory pressure: 1 process stalled 1.5 s in reclaim "
		"(PSI memory 16%); most affected: 'java' (pid 50) stalled 1.5 s.");
}

TEST(memory_small_growth_is_not_blamed)
{
	/* the stalled process is capped by its cgroup and cannot grow */
	reset();
	add(7, "memtouch", 0, "")->st.reclaim_ns = 15 * (S / 10);
	rows[0].rss_growth = 512 * 1024;
	add(8, "claude", 0, "")->rss_growth = 1536 * 1024;
	in.psi_some_pct[XB_RES_MEM] = 22;
	run();
	ASSERT_EQ_INT(v.res, XB_RES_MEM);
	ASSERT_EQ_INT(v.culprit, 0);
	ASSERT_EQ_STR(v.text,
		"Memory pressure: 1 process stalled 1.5 s in reclaim "
		"(PSI memory 22%); most affected: 'memtouch' (pid 7) "
		"stalled 1.5 s.");
}

TEST(memory_has_lower_wait_threshold)
{
	/* the spike: 0.23 waiting tasks at 16 % PSI must be a verdict */
	reset();
	add(7, "memtouch", 0, "")->st.reclaim_ns = 23 * (S / 10);
	in.psi_some_pct[XB_RES_MEM] = 16;
	run();
	ASSERT_EQ_INT(v.res, XB_RES_MEM);

	/* the same load on CPU is not enough */
	reset();
	add(7, "spin", 0, "")->st.runq_ns = 23 * (S / 10);
	in.psi_some_pct[XB_RES_CPU] = 16;
	run();
	ASSERT_EQ_INT(v.res, -1);
}

TEST(uninterruptible_sleep_without_io_is_not_io)
{
	/* lock or vfork waits: D state, not in io_schedule(), PSI io idle */
	reset();
	add(1, "app", 0, "")->st.dstate_ns = 8 * S;
	in.psi_some_pct[XB_RES_IO] = 0;
	run();
	ASSERT_EQ_INT(v.res, -1);

	/* same without PSI: BPF alone must not call it I/O either */
	in.psi_ok = false;
	run();
	ASSERT_EQ_INT(v.res, -1);

	/* only the io_schedule() part counts toward I/O wait */
	reset();
	add(1, "app", 0, "")->st.dstate_ns = 8 * S;
	rows[0].st.iowait_ns = 6 * S;
	in.psi_some_pct[XB_RES_IO] = 30;
	run();
	ASSERT_EQ_INT(v.res, XB_RES_IO);
	ASSERT_EQ_STR(v.text,
		"I/O wait: 1 process waited 6.0 s for I/O (PSI io 30%); "
		"most affected: 'app' (pid 1) waited 6.0 s.");
}

TEST(swapping_is_memory_not_io)
{
	/* swap-in: more I/O stall than memory stall, same process */
	reset();
	struct xb_why_row *m = add(7, "memtouch", 0, "");

	io_wait(m, 20 * S);
	m->st.reclaim_ns = 8 * S;
	m->st.read_bytes = 500ULL << 20;
	in.psi_some_pct[XB_RES_IO] = 45;
	in.psi_some_pct[XB_RES_MEM] = 19;
	run();
	ASSERT_EQ_INT(v.res, XB_RES_MEM);
	ASSERT_EQ_INT(v.culprit, 0);

	/* a separate disk writer next to a little reclaim stays I/O */
	reset();
	io_wait(add(7, "dd", 0, ""), 20 * S);
	rows[0].st.write_bytes = 1ULL << 30;
	add(8, "java", 0, "")->st.reclaim_ns = 2 * S;
	in.psi_some_pct[XB_RES_IO] = 45;
	in.psi_some_pct[XB_RES_MEM] = 12;
	run();
	ASSERT_EQ_INT(v.res, XB_RES_IO);
}

TEST(idle_system)
{
	reset();
	add(123, "node", 1, "systemd")->st.cpu_ns = 3 * S;
	add(124, "sshd", 1, "systemd")->st.cpu_ns = S / 10;
	rows[0].st.runq_ns = S / 100;
	in.psi_some_pct[XB_RES_CPU] = 1.2;
	run();
	ASSERT_EQ_INT(v.res, -1);
	ASSERT_EQ_INT(v.culprit, -1);
	ASSERT_EQ_STR(v.text,
		"No significant bottleneck found (PSI cpu 1% io 0% memory 0%); "
		"busiest: 'node' (pid 123, parent 'systemd' pid 1) used 0.3 CPUs.");
}

TEST(no_rows)
{
	reset();
	run();
	ASSERT_EQ_INT(v.res, -1);
	ASSERT_EQ_STR(v.text,
		"No significant bottleneck found (PSI cpu 0% io 0% memory 0%).");
}

TEST(psi_and_bpf_must_agree)
{
	/* PSI high, but BPF saw almost no waiting */
	reset();
	add(1, "a", 0, "")->st.runq_ns = S;
	in.psi_some_pct[XB_RES_CPU] = 50;
	run();
	ASSERT_EQ_INT(v.res, -1);

	/* lots of waiting, but PSI below the threshold */
	reset();
	add(1, "a", 0, "")->st.runq_ns = 20 * S;
	in.psi_some_pct[XB_RES_CPU] = 9.9;
	run();
	ASSERT_EQ_INT(v.res, -1);
}

TEST(without_psi_is_stricter)
{
	reset();
	in.psi_ok = false;
	add(1, "spin", 0, "")->st.cpu_ns = 10 * S;
	rows[0].st.runq_ns = 8 * S;		/* load 0.8 */
	run();
	ASSERT_EQ_INT(v.res, -1);
	ASSERT_EQ_STR(v.text,
		"No significant bottleneck found; busiest: 'spin' (pid 1) "
		"used 1.0 CPUs.");

	rows[0].st.runq_ns = 12 * S;		/* load 1.2 */
	run();
	ASSERT_EQ_INT(v.res, XB_RES_CPU);
	ASSERT_EQ_STR(v.text,
		"CPU contention: 'spin' (pid 1) used 1.0 of 3 CPUs; "
		"1 process waited 12.0 s for a CPU.");

	/* without PSI, memory needs the same strong load */
	reset();
	in.psi_ok = false;
	add(1, "m", 0, "")->st.reclaim_ns = 5 * S;
	run();
	ASSERT_EQ_INT(v.res, -1);
}

TEST(highest_psi_wins_ties_go_cpu_io_mem)
{
	reset();
	/* different processes: no swap-in link between I/O and memory */
	add(1, "a", 0, "")->st.runq_ns = 10 * S;
	io_wait(add(2, "b", 0, ""), 10 * S);
	add(3, "c", 0, "")->st.reclaim_ns = 10 * S;
	in.psi_some_pct[XB_RES_CPU] = 20;
	in.psi_some_pct[XB_RES_IO] = 30;
	in.psi_some_pct[XB_RES_MEM] = 25;
	run();
	ASSERT_EQ_INT(v.res, XB_RES_IO);

	in.psi_some_pct[XB_RES_IO] = 20;
	in.psi_some_pct[XB_RES_MEM] = 20;
	run();
	ASSERT_EQ_INT(v.res, XB_RES_CPU);

	in.psi_some_pct[XB_RES_CPU] = 10;
	run();
	ASSERT_EQ_INT(v.res, XB_RES_IO);
}

TEST(culprit_ties_go_to_lower_pid)
{
	reset();
	add(30, "b", 0, "")->st.cpu_ns = 5 * S;
	add(20, "a", 0, "")->st.cpu_ns = 5 * S;
	rows[0].st.runq_ns = 10 * S;
	in.psi_some_pct[XB_RES_CPU] = 20;
	run();
	ASSERT_EQ_INT(v.culprit, 1);
}

TEST(zero_window_is_no_verdict)
{
	reset();
	in.window_s = 0;
	add(1, "a", 0, "")->st.runq_ns = 10 * S;
	in.psi_some_pct[XB_RES_CPU] = 90;
	run();
	ASSERT_EQ_INT(v.res, -1);
}

int main(void)
{
	RUN_TESTS();
}
