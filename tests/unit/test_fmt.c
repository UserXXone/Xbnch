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
	/* just below a unit: rounds to the next unit, never "1024.0" */
	ASSERT_EQ_STR(xb_fmt_bytes(1048575, buf, sizeof(buf)), "1.0 MiB");
	ASSERT_EQ_STR(xb_fmt_bytes(1048525, buf, sizeof(buf)), "1.0 MiB");
	ASSERT_EQ_STR(xb_fmt_bytes(1048473, buf, sizeof(buf)), "1023.9 KiB");
}

TEST(name)
{
	/* 16 bytes, not terminated */
	const char full[16] = "abcdefghijklmnop";

	ASSERT_EQ_STR(xb_fmt_name("make", 16, buf, sizeof(buf)), "make");
	ASSERT_EQ_STR(xb_fmt_name(full, 16, buf, sizeof(buf)), "abcdefghijklmnop");
	ASSERT_EQ_STR(xb_fmt_name("a\033[2Jb\n", 16, buf, sizeof(buf)), "a?[2Jb?");
	ASSERT_EQ_STR(xb_fmt_name("x\177y", 16, buf, sizeof(buf)), "x?y");
	/* UTF-8 is kept */
	ASSERT_EQ_STR(xb_fmt_name("\xc3\xa7" "ay", 16, buf, sizeof(buf)), "\xc3\xa7" "ay");
	ASSERT_EQ_STR(xb_fmt_name("abcdef", 16, buf, 4), "abc");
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
