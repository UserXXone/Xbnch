// SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
#define _GNU_SOURCE
#include <stdlib.h>

#include "whyreport.h"
#include "fmt.h"

#define NS_PER_SEC	1e9

static __u64 wait_total(const struct xb_why_row *r)
{
	return r->st.runq_ns + r->st.dstate_ns + r->st.reclaim_ns;
}

/* Uninterruptible sleep that was not I/O wait (locks, vfork, ...). */
static __u64 other_dstate(const struct xb_why_row *r)
{
	return r->st.dstate_ns > r->st.iowait_ns ?
	       r->st.dstate_ns - r->st.iowait_ns : 0;
}

static __u64 disk_total(const struct xb_why_row *r)
{
	return r->st.read_bytes + r->st.write_bytes;
}

static bool consumes(const struct xb_why_row *r)
{
	return r->st.cpu_ns || disk_total(r) || r->rss_growth > 0;
}

/* Sort key of the CONSUMING table: the verdict's resource, else CPU. */
static __s64 consume_key(const struct xb_why_row *r, int res)
{
	switch (res) {
	case XB_RES_IO:
		return disk_total(r);
	case XB_RES_MEM:
		return r->rss_growth;
	default:
		return r->st.cpu_ns;
	}
}

#define CMP(a, b)	(((a) > (b)) - ((a) < (b)))

static int cmp_waiting(const void *pa, const void *pb)
{
	const struct xb_why_row *a = pa, *b = pb;
	int c = CMP(wait_total(b), wait_total(a));

	return c ? c : CMP(a->pid, b->pid);
}

static int cmp_consuming(const void *pa, const void *pb, void *arg)
{
	const struct xb_why_row *a = pa, *b = pb;
	int res = *(int *)arg;
	int c = CMP(consume_key(b, res), consume_key(a, res));

	return c ? c : CMP(a->pid, b->pid);
}

bool xb_why_row_waits(const struct xb_why_row *r)
{
	return wait_total(r) != 0;
}

bool xb_why_row_consumes(const struct xb_why_row *r)
{
	return consumes(r);
}

void xb_why_sort_waiting(struct xb_why_row *rows, size_t n)
{
	qsort(rows, n, sizeof(*rows), cmp_waiting);
}

void xb_why_sort_consuming(struct xb_why_row *rows, size_t n, int res)
{
	qsort_r(rows, n, sizeof(*rows), cmp_consuming, &res);
}

static double secs(__u64 ns)
{
	return ns / NS_PER_SEC;
}

#define XB_COMM_LEN sizeof(((struct xb_why_proc *)0)->comm)

static const char *name_of(const struct xb_why_row *r, char *buf)
{
	return xb_fmt_name(r->st.comm, XB_COMM_LEN, buf, XB_COMM_LEN + 1);
}

void xb_why_print(FILE *f, const struct xb_verdict *v, struct xb_why_row *rows,
		  size_t n, int top, bool psi_ok)
{
	char b1[32], b2[32], b3[32], b4[32], name[XB_COMM_LEN + 1];
	size_t i, shown;

	fprintf(f, "VERDICT: %s\n", v->text);
	if (!psi_ok)
		fprintf(f, "PSI unavailable: verdict based on BPF data only\n");

	xb_why_sort_waiting(rows, n);
	fprintf(f, "\n%-18s%6s%11s%11s%11s%11s\n", "WAITING", "PID",
		"CPU-WAIT", "IO-WAIT", "D-OTHER", "RECLAIM");
	for (i = 0, shown = 0; i < n && (!top || shown < (size_t)top); i++) {
		const struct xb_why_row *r = &rows[i];

		if (!wait_total(r))
			continue;
		snprintf(b1, sizeof(b1), "%.2f s", secs(r->st.runq_ns));
		snprintf(b2, sizeof(b2), "%.2f s", secs(r->st.iowait_ns));
		snprintf(b3, sizeof(b3), "%.2f s", secs(other_dstate(r)));
		snprintf(b4, sizeof(b4), "%.2f s", secs(r->st.reclaim_ns));
		fprintf(f, "%-18.15s%6u%11s%11s%11s%11s\n",
			name_of(r, name), r->pid,
			b1, b2, b3, b4);
		shown++;
	}

	xb_why_sort_consuming(rows, n, v->res);
	fprintf(f, "\n%-18s%6s%11s%11s%11s%12s\n", "CONSUMING", "PID",
		"CPU-TIME", "DISK-RD", "DISK-WR", "RSS-GROWTH");
	for (i = 0, shown = 0; i < n && (!top || shown < (size_t)top); i++) {
		const struct xb_why_row *r = &rows[i];

		if (!consumes(r))
			continue;
		snprintf(b1, sizeof(b1), "%.2f s", secs(r->st.cpu_ns));
		fprintf(f, "%-18.15s%6u%11s%11s%11s%12s\n",
			name_of(r, name), r->pid,
			b1,
			xb_fmt_bytes(r->st.read_bytes, b2, sizeof(b2)),
			xb_fmt_bytes(r->st.write_bytes, b3, sizeof(b3)),
			xb_fmt_growth(r->rss_growth, b4, sizeof(b4)));
		shown++;
	}
}
