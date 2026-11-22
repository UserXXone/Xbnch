// SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
#include <unistd.h>

#include "test.h"
#include "lib/proc.h"

TEST(statm)
{
	__u64 v = 0;

	ASSERT_EQ_INT(xb_statm_parse_rss("2000 300 100 1 0 50 0\n", 4096, &v), 0);
	ASSERT_EQ_INT(v, 1228800);
}

TEST(statm_garbage)
{
	__u64 v = 0;

	ASSERT_EQ_INT(xb_statm_parse_rss("", 4096, &v), -1);
	ASSERT_EQ_INT(xb_statm_parse_rss("abc def", 4096, &v), -1);
	ASSERT_EQ_INT(xb_statm_parse_rss("2000", 4096, &v), -1);
	ASSERT_EQ_INT(xb_statm_parse_rss("2000 300", 0, &v), -1);
}

TEST(own_process)
{
	__u64 v = 0;
	char comm[32];

	ASSERT_EQ_INT(xb_proc_rss(getpid(), &v), 0);
	ASSERT_EQ_INT(v > 0, 1);
	ASSERT_EQ_INT(xb_proc_comm(getpid(), comm, sizeof(comm)), 0);
	ASSERT_EQ_STR(comm, "test_proc");
	ASSERT_EQ_INT(xb_proc_rss(4194303, &v), -1);
}

int main(void)
{
	RUN_TESTS();
}
