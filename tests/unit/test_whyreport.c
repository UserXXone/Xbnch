// SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
#include "test.h"
#include "lib/whyreport.h"

#define S	1000000000ULL

static struct xb_why_row rows[4];

static void set(int i, __u32 pid, const char *comm)
{
	memset(&rows[i], 0, sizeof(rows[i]));
	rows[i].pid = pid;
	snprintf(rows[i].st.comm, sizeof(rows[i].st.comm), "%s", comm);
}

static const char *render(const struct xb_verdict *v, size_t n, int top,
			  bool psi_ok)
{
	static char out[2048];
	FILE *f = fmemopen(out, sizeof(out), "w");

	xb_why_print(f, v, rows, n, top, psi_ok);
	fclose(f);
	return out;
}

TEST(exact_layout_top_2)
{
	struct xb_verdict v = { .res = XB_RES_CPU, .culprit = 0 };

	snprintf(v.text, sizeof(v.text), "CPU contention: example.");
	set(0, 4302, "cc1");
	rows[0].st.cpu_ns = 9800 * (S / 1000);
	rows[0].st.read_bytes = 1258291;
	rows[0].st.write_bytes = 422000;
	rows[0].rss_growth = 12 << 20;
	set(1, 812, "postgres");
	rows[1].st.runq_ns = 6100 * (S / 1000);
	rows[1].st.dstate_ns = 30 * (S / 1000);
	rows[1].st.iowait_ns = 20 * (S / 1000);
	set(2, 977, "nginx");
	rows[2].st.runq_ns = 3410 * (S / 1000);
	rows[2].st.cpu_ns = S;
	set(3, 5, "idle");

	ASSERT_EQ_STR(render(&v, 4, 2, true),
		"VERDICT: CPU contention: example.\n"
		"\n"
		"WAITING              PID   CPU-WAIT    IO-WAIT    D-OTHER    RECLAIM\n"
		"postgres             812     6.10 s     0.02 s     0.01 s     0.00 s\n"
		"nginx                977     3.41 s     0.00 s     0.00 s     0.00 s\n"
		"\n"
		"CONSUMING            PID   CPU-TIME    DISK-RD    DISK-WR  RSS-GROWTH\n"
		"cc1                 4302     9.80 s    1.2 MiB  412.1 KiB   +12.0 MiB\n"
		"nginx                977     1.00 s        0 B        0 B         0 B\n");
}

TEST(zero_rows_skipped_and_top_zero_means_all)
{
	struct xb_verdict v = { .res = -1, .culprit = -1 };

	snprintf(v.text, sizeof(v.text), "No significant bottleneck found.");
	set(0, 1, "a");
	set(1, 2, "b");
	rows[1].st.cpu_ns = S;
	set(2, 3, "c");
	rows[2].st.cpu_ns = 2 * S;
	ASSERT_EQ_STR(render(&v, 3, 0, true),
		"VERDICT: No significant bottleneck found.\n"
		"\n"
		"WAITING              PID   CPU-WAIT    IO-WAIT    D-OTHER    RECLAIM\n"
		"\n"
		"CONSUMING            PID   CPU-TIME    DISK-RD    DISK-WR  RSS-GROWTH\n"
		"c                      3     2.00 s        0 B        0 B         0 B\n"
		"b                      2     1.00 s        0 B        0 B         0 B\n");
}

TEST(io_verdict_sorts_consuming_by_disk_bytes)
{
	struct xb_verdict v = { .res = XB_RES_IO, .culprit = 1 };

	snprintf(v.text, sizeof(v.text), "I/O wait: example.");
	set(0, 10, "cpuhog");
	rows[0].st.cpu_ns = 50 * S;
	set(1, 11, "dd");
	rows[1].st.write_bytes = 5ULL << 30;
	ASSERT_EQ_STR(render(&v, 2, 0, true),
		"VERDICT: I/O wait: example.\n"
		"\n"
		"WAITING              PID   CPU-WAIT    IO-WAIT    D-OTHER    RECLAIM\n"
		"\n"
		"CONSUMING            PID   CPU-TIME    DISK-RD    DISK-WR  RSS-GROWTH\n"
		"dd                    11     0.00 s        0 B    5.0 GiB         0 B\n"
		"cpuhog                10    50.00 s        0 B        0 B         0 B\n");
}

TEST(no_psi_note_follows_verdict)
{
	struct xb_verdict v = { .res = -1, .culprit = -1 };

	snprintf(v.text, sizeof(v.text), "No significant bottleneck found.");
	ASSERT_EQ_STR(render(&v, 0, 5, false),
		"VERDICT: No significant bottleneck found.\n"
		"PSI unavailable: verdict based on BPF data only\n"
		"\n"
		"WAITING              PID   CPU-WAIT    IO-WAIT    D-OTHER    RECLAIM\n"
		"\n"
		"CONSUMING            PID   CPU-TIME    DISK-RD    DISK-WR  RSS-GROWTH\n");
}

int main(void)
{
	RUN_TESTS();
}
