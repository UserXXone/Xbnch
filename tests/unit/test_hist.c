// SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
#include <stdio.h>
#include <string.h>

#include "test.h"
#include "lib/hist.h"

TEST(slot_boundaries)
{
	ASSERT_EQ_INT(xb_hist_slot(0), 0);
	ASSERT_EQ_INT(xb_hist_slot(1), 1);
	ASSERT_EQ_INT(xb_hist_slot(2), 2);
	ASSERT_EQ_INT(xb_hist_slot(3), 2);
	ASSERT_EQ_INT(xb_hist_slot(4), 3);
	ASSERT_EQ_INT(xb_hist_slot(1023), 10);
	ASSERT_EQ_INT(xb_hist_slot(1024), 11);
	ASSERT_EQ_INT(xb_hist_slot(~0ULL), 31);
}

TEST(print_skips_empty_edges)
{
	const __u64 slots[] = { 0, 0, 3, 1 };
	char buf[1024] = "";
	FILE *f = fmemopen(buf, sizeof(buf), "w");

	xb_hist_print(f, slots, 4, "ns");
	fclose(f);

	ASSERT_EQ_STR(buf,
	"    ns               : count    distribution\n"
	"     2 -> 3          : 3        |****************************************|\n"
	"     4 -> 7          : 1        |*************                           |\n");
}

TEST(last_slot_is_open_ended)
{
	__u64 slots[XB_HIST_SLOTS] = { 0 };
	char buf[1024] = "";
	FILE *f = fmemopen(buf, sizeof(buf), "w");

	slots[XB_HIST_SLOTS - 1] = 2;
	xb_hist_print(f, slots, XB_HIST_SLOTS, "ns");
	fclose(f);

	ASSERT_EQ_STR(buf,
	"    ns               : count    distribution\n"
	"1073741824 -> inf        : 2        |****************************************|\n");
}

int main(void)
{
	RUN_TESTS();
}
