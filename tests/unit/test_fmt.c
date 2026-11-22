// SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
#include <limits.h>

#include "test.h"
#include "lib/fmt.h"

static char buf[32];

TEST(bytes)
{
	ASSERT_EQ_STR(xb_fmt_bytes(0, buf, sizeof(buf)), "0 B");
	ASSERT_EQ_STR(xb_fmt_bytes(1023, buf, sizeof(buf)), "1023 B");
	ASSERT_EQ_STR(xb_fmt_bytes(1024, buf, sizeof(buf)), "1.0 KiB");
	ASSERT_EQ_STR(xb_fmt_bytes(1536, buf, sizeof(buf)), "1.5 KiB");
	ASSERT_EQ_STR(xb_fmt_bytes(5ULL << 30, buf, sizeof(buf)), "5.0 GiB");
	ASSERT_EQ_STR(xb_fmt_bytes(~0ULL, buf, sizeof(buf)), "16.0 EiB");
}

TEST(growth)
{
	ASSERT_EQ_STR(xb_fmt_growth(0, buf, sizeof(buf)), "0 B");
	ASSERT_EQ_STR(xb_fmt_growth(12 << 20, buf, sizeof(buf)), "+12.0 MiB");
	ASSERT_EQ_STR(xb_fmt_growth(-(3 << 20), buf, sizeof(buf)), "-3.0 MiB");
	ASSERT_EQ_STR(xb_fmt_growth(500, buf, sizeof(buf)), "+500 B");
	ASSERT_EQ_STR(xb_fmt_growth(LLONG_MIN, buf, sizeof(buf)), "-8.0 EiB");
}

int main(void)
{
	RUN_TESTS();
}
