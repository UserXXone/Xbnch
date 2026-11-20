// SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
#include <stdio.h>
#include <string.h>

#include "test.h"
#include "lib/sctable.h"

TEST(merge_sums_and_keeps_max)
{
	struct xb_sc_stat a = { .count = 2, .errors = 1, .total_ns = 10,
				.max_ns = 7 };
	struct xb_sc_stat b = { .count = 1, .errors = 0, .total_ns = 5,
				.max_ns = 9 };

	a.hist[3] = 2;
	b.hist[4] = 1;
	xb_sc_merge(&a, &b);

	ASSERT_EQ_INT(a.count, 3);
	ASSERT_EQ_INT(a.errors, 1);
	ASSERT_EQ_INT(a.total_ns, 15);
	ASSERT_EQ_INT(a.max_ns, 9);
	ASSERT_EQ_INT(a.hist[3], 2);
	ASSERT_EQ_INT(a.hist[4], 1);
}

TEST(sort_by_total_then_count_then_nr)
{
	struct xb_sc_row rows[3] = {
		{ .nr = 1, .st = { .count = 1, .total_ns = 5 } },
		{ .nr = 2, .st = { .count = 1, .total_ns = 50 } },
		{ .nr = 3, .st = { .count = 2, .total_ns = 50 } },
	};

	xb_sc_sort(rows, 3);

	ASSERT_EQ_INT(rows[0].nr, 3);
	ASSERT_EQ_INT(rows[1].nr, 2);
	ASSERT_EQ_INT(rows[2].nr, 1);
}

static void print_to(char *buf, size_t len, const struct xb_sc_row *rows,
		     size_t n, int top, int per_thread)
{
	FILE *f = fmemopen(buf, len, "w");

	buf[0] = '\0';
	xb_sc_print(f, rows, n, top, per_thread);
	fclose(f);
}

TEST(print_plain)
{
	struct xb_sc_row rows[] = {
		{ .nr = 110, .st = { .count = 10000, .total_ns = 1500000,
				     .max_ns = 9000 } },
	};
	char buf[1024];

	print_to(buf, sizeof(buf), rows, 1, 0, 0);
	ASSERT_EQ_STR(buf,
"SYSCALL                  COUNT    ERRORS     TOTAL(ms)     AVG(us)     MAX(us)\n"
"getppid                  10000         0         1.500       0.150       9.000\n");
}

TEST(print_per_thread_has_tid_column)
{
	struct xb_sc_row rows[] = {
		{ .tid = 4211, .nr = 110,
		  .st = { .count = 10000, .total_ns = 1500000, .max_ns = 9000 } },
	};
	char buf[1024];

	print_to(buf, sizeof(buf), rows, 1, 0, 1);
	ASSERT_EQ_STR(buf,
"TID     SYSCALL                  COUNT    ERRORS     TOTAL(ms)     AVG(us)     MAX(us)\n"
"4211    getppid                  10000         0         1.500       0.150       9.000\n");
}

TEST(print_skips_empty_and_honours_top)
{
	struct xb_sc_row rows[] = {
		{ .nr = 110, .st = { .count = 2, .total_ns = 2000 } },
		{ .nr = 39 },
		{ .nr = 0, .st = { .count = 1, .total_ns = 1000 } },
	};
	char buf[2048];

	print_to(buf, sizeof(buf), rows, 3, 1, 0);
	ASSERT_EQ_INT(strstr(buf, "getppid") != NULL, 1);
	ASSERT_EQ_INT(strstr(buf, "getpid") != NULL, 0);
	ASSERT_EQ_INT(strstr(buf, "read") != NULL, 0);
}

int main(void)
{
	RUN_TESTS();
}
