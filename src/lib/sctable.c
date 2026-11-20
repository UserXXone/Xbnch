// SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
#include <stdlib.h>

#include "lib/sctable.h"
#include "lib/syscall_names.h"

void xb_sc_merge(struct xb_sc_stat *dst, const struct xb_sc_stat *src)
{
	int i;

	dst->count += src->count;
	dst->errors += src->errors;
	dst->total_ns += src->total_ns;
	if (src->max_ns > dst->max_ns)
		dst->max_ns = src->max_ns;
	for (i = 0; i < XB_HIST_SLOTS; i++)
		dst->hist[i] += src->hist[i];
}

static int cmp_u64_desc(__u64 a, __u64 b)
{
	if (a != b)
		return a < b ? 1 : -1;
	return 0;
}

static int cmp_rows(const void *pa, const void *pb)
{
	const struct xb_sc_row *a = pa, *b = pb;
	int c;

	c = cmp_u64_desc(a->st.total_ns, b->st.total_ns);
	if (c)
		return c;
	c = cmp_u64_desc(a->st.count, b->st.count);
	if (c)
		return c;
	if (a->nr != b->nr)
		return a->nr < b->nr ? -1 : 1;
	if (a->tid != b->tid)
		return a->tid < b->tid ? -1 : 1;
	return 0;
}

void xb_sc_sort(struct xb_sc_row *rows, size_t n)
{
	qsort(rows, n, sizeof(*rows), cmp_rows);
}

void xb_sc_print(FILE *f, const struct xb_sc_row *rows, size_t n, int top,
		 int per_thread)
{
	size_t i;
	int printed = 0;
	char buf[24];

	if (per_thread)
		fprintf(f, "%-8s", "TID");
	fprintf(f, "%-20s%10s%10s%14s%12s%12s\n", "SYSCALL", "COUNT", "ERRORS",
		"TOTAL(ms)", "AVG(us)", "MAX(us)");

	for (i = 0; i < n; i++) {
		const struct xb_sc_stat *st = &rows[i].st;

		if (!st->count)
			continue;
		if (top && printed >= top)
			break;

		if (per_thread)
			fprintf(f, "%-8u", rows[i].tid);
		fprintf(f, "%-20s%10llu%10llu%14.3f%12.3f%12.3f\n",
			xb_syscall_name(rows[i].nr, buf, sizeof(buf)),
			(unsigned long long)st->count,
			(unsigned long long)st->errors,
			st->total_ns / 1e6,
			st->total_ns / (double)st->count / 1e3,
			st->max_ns / 1e3);
		printed++;
	}
}
