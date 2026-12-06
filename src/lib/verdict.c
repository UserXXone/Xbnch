// SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
/*
 * Verdict rules for "xbnch why". Spec section 8.3 and 12.12; plan Task 3.
 * Every sentence quotes the numbers it is based on (spec anti-goal: no
 * blame without evidence).
 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "verdict.h"
#include "fmt.h"

#define NS_PER_SEC	1e9

static const char *const psi_name[XB_RES_NR] = {
	[XB_RES_CPU] = "cpu",
	[XB_RES_IO] = "io",
	[XB_RES_MEM] = "memory",
};

/* Appends to the verdict text; output is truncated, never overflows. */
struct sbuf {
	char *p;
	size_t len, used;
};

static void put(struct sbuf *b, const char *fmt, ...)
{
	va_list ap;
	int n;

	if (b->used >= b->len)
		return;
	va_start(ap, fmt);
	n = vsnprintf(b->p + b->used, b->len - b->used, fmt, ap);
	va_end(ap);
	if (n > 0)
		b->used += n;
}

static const char *plural(unsigned int n)
{
	return n == 1 ? "" : "es";
}

static __u64 wait_ns(const struct xb_why_row *r, int res)
{
	switch (res) {
	case XB_RES_CPU:
		return r->st.runq_ns;
	case XB_RES_IO:
		return r->st.iowait_ns;	/* what PSI io counts, too */
	default:
		return r->st.reclaim_ns;
	}
}

static double min_load(const struct xb_why_input *in, int res)
{
	if (!in->psi_ok)
		return XB_WAIT_LOAD_MIN_NOPSI;
	return res == XB_RES_MEM ? XB_WAIT_LOAD_MIN_MEM : XB_WAIT_LOAD_MIN;
}

typedef __s64 (*score_fn)(const struct xb_why_row *r);

static __s64 score_cpu(const struct xb_why_row *r)
{
	return r->st.cpu_ns;
}

static __s64 score_disk(const struct xb_why_row *r)
{
	return r->st.read_bytes + r->st.write_bytes;
}

static __s64 score_growth(const struct xb_why_row *r)
{
	return r->rss_growth;
}

static __s64 score_iowait(const struct xb_why_row *r)
{
	return r->st.iowait_ns;
}

static __s64 score_reclaim(const struct xb_why_row *r)
{
	return r->st.reclaim_ns;
}

/* Row with the highest positive score, ties to the lower pid; -1 if none. */
static long top(const struct xb_why_input *in, score_fn score)
{
	long best = -1;
	size_t i;

	for (i = 0; i < in->nrows; i++) {
		const struct xb_why_row *r = &in->rows[i];
		__s64 s = score(r);

		if (s <= 0)
			continue;
		if (best < 0 || s > score(&in->rows[best]) ||
		    (s == score(&in->rows[best]) &&
		     r->pid < in->rows[best].pid))
			best = i;
	}
	return best;
}

/* 'make' (pid 4211, parent 'bash' pid 900) */
static void put_proc(struct sbuf *b, const struct xb_why_row *r)
{
	char name[sizeof(r->st.comm) + 1];

	put(b, "'%s' (pid %u",
	    xb_fmt_name(r->st.comm, sizeof(r->st.comm), name, sizeof(name)),
	    r->pid);
	if (r->st.ppid && r->pcomm[0])
		put(b, ", parent '%s' pid %u",
		    xb_fmt_name(r->pcomm, sizeof(r->pcomm), name, sizeof(name)),
		    r->st.ppid);
	put(b, ")");
}

static void put_psi(struct sbuf *b, const struct xb_why_input *in, int res)
{
	if (in->psi_ok)
		put(b, " (PSI %s %.0f%%)", psi_name[res], in->psi_some_pct[res]);
}

static void no_bottleneck(const struct xb_why_input *in, double window_ns,
			  struct sbuf *b)
{
	long busy = top(in, score_cpu);

	put(b, "No significant bottleneck found");
	if (in->psi_ok)
		put(b, " (PSI cpu %.0f%% io %.0f%% memory %.0f%%)",
		    in->psi_some_pct[XB_RES_CPU], in->psi_some_pct[XB_RES_IO],
		    in->psi_some_pct[XB_RES_MEM]);
	if (busy >= 0) {
		put(b, "; busiest: ");
		put_proc(b, &in->rows[busy]);
		put(b, " used %.1f CPUs",
		    in->rows[busy].st.cpu_ns / window_ns);
	}
	put(b, ".");
}

void xb_verdict(const struct xb_why_input *in, struct xb_verdict *out)
{
	struct sbuf b = { .p = out->text, .len = sizeof(out->text) };
	double window_ns = in->window_s * NS_PER_SEC;
	double load[XB_RES_NR], total[XB_RES_NR];
	unsigned int nwait[XB_RES_NR] = { 0 };
	char sz[2][32];
	const struct xb_why_row *c;
	bool pass[XB_RES_NR] = { false };
	int res, best = -1;
	long grower;
	size_t i;

	out->res = -1;
	out->culprit = -1;
	out->text[0] = '\0';

	for (res = 0; res < XB_RES_NR; res++) {
		total[res] = 0;
		for (i = 0; i < in->nrows; i++) {
			__u64 w = wait_ns(&in->rows[i], res);

			total[res] += w;
			nwait[res] += w > 0;
		}
		load[res] = window_ns > 0 ? total[res] / window_ns : 0;
	}

	/* bottleneck: PSI and BPF agree; pick the strongest, ties in order */
	for (res = 0; window_ns > 0 && res < XB_RES_NR; res++) {
		pass[res] = load[res] >= min_load(in, res) &&
			    (!in->psi_ok ||
			     in->psi_some_pct[res] >= XB_PSI_SOME_MIN_PCT);
		if (!pass[res])
			continue;
		if (best < 0 ||
		    (in->psi_ok ? in->psi_some_pct[res] > in->psi_some_pct[best]
				: load[res] > load[best]))
			best = res;
	}

	if (best < 0) {
		no_bottleneck(in, window_ns, &b);
		return;
	}
	/*
	 * Swapping shows up as I/O too (swap-in reads, uninterruptible
	 * sleep) and can stall I/O more than reclaim does. If the process
	 * waiting most for I/O is also stuck in reclaim, memory is the cause.
	 */
	if (best == XB_RES_IO && pass[XB_RES_MEM]) {
		long w = top(in, score_iowait);

		if (w >= 0 && in->rows[w].st.reclaim_ns)
			best = XB_RES_MEM;
	}
	out->res = best;

	switch (best) {
	case XB_RES_CPU:
		out->culprit = top(in, score_cpu);
		put(&b, "CPU contention: ");
		if (out->culprit >= 0) {
			c = &in->rows[out->culprit];
			put_proc(&b, c);
			put(&b, " used %.1f of %d CPUs; ",
			    c->st.cpu_ns / window_ns, in->ncpus);
		}
		put(&b, "%u process%s waited %.1f s for a CPU", nwait[best],
		    plural(nwait[best]), total[best] / NS_PER_SEC);
		put_psi(&b, in, best);
		break;
	case XB_RES_IO:
		put(&b, "I/O wait: %u process%s waited %.1f s for I/O",
		    nwait[best], plural(nwait[best]), total[best] / NS_PER_SEC);
		put_psi(&b, in, best);
		out->culprit = top(in, score_disk);
		if (out->culprit >= 0) {
			c = &in->rows[out->culprit];
			put(&b, "; top disk user ");
			put_proc(&b, c);
			put(&b, " read %s, wrote %s",
			    xb_fmt_bytes(c->st.read_bytes, sz[0], sizeof(sz[0])),
			    xb_fmt_bytes(c->st.write_bytes, sz[1], sizeof(sz[1])));
		} else {
			out->culprit = top(in, score_iowait);
			c = &in->rows[out->culprit];
			put(&b, "; most affected: ");
			put_proc(&b, c);
			put(&b, " waited %.1f s", c->st.iowait_ns / NS_PER_SEC);
		}
		break;
	default:
		put(&b, "Memory pressure: %u process%s stalled %.1f s in reclaim",
		    nwait[best], plural(nwait[best]), total[best] / NS_PER_SEC);
		put_psi(&b, in, best);
		out->culprit = top(in, score_reclaim);
		c = &in->rows[out->culprit];
		put(&b, "; most affected: ");
		put_proc(&b, c);
		put(&b, " stalled %.1f s", c->st.reclaim_ns / NS_PER_SEC);
		grower = top(in, score_growth);
		if (grower >= 0 &&
		    in->rows[grower].rss_growth >= XB_RSS_GROWTH_MIN) {
			out->culprit = grower;
			c = &in->rows[grower];
			put(&b, "; largest RSS growth ");
			put_proc(&b, c);
			put(&b, " %s", xb_fmt_growth(c->rss_growth, sz[0],
						     sizeof(sz[0])));
		}
		break;
	}
	put(&b, ".");
}
