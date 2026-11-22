// SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
#include "test.h"
#include "lib/psi.h"

TEST(some_and_full)
{
	__u64 v = 0;

	ASSERT_EQ_INT(xb_psi_parse_some_total(
		"some avg10=1.00 avg60=0.50 avg300=0.10 total=242680923\n"
		"full avg10=0.00 avg60=0.00 avg300=0.00 total=0\n", &v), 0);
	ASSERT_EQ_INT(v, 242680923);
}

TEST(cpu_file_without_full)
{
	__u64 v = 0;

	ASSERT_EQ_INT(xb_psi_parse_some_total(
		"some avg10=0.00 avg60=0.00 avg300=0.00 total=77\n", &v), 0);
	ASSERT_EQ_INT(v, 77);
}

TEST(full_line_first_is_not_some)
{
	__u64 v = 0;

	ASSERT_EQ_INT(xb_psi_parse_some_total(
		"full avg10=0.00 avg60=0.00 avg300=0.00 total=5\n"
		"some avg10=0.00 avg60=0.00 avg300=0.00 total=9\n", &v), 0);
	ASSERT_EQ_INT(v, 9);
}

TEST(missing_or_bad)
{
	__u64 v = 0;

	ASSERT_EQ_INT(xb_psi_parse_some_total(
		"full avg10=0.00 avg60=0.00 avg300=0.00 total=5\n", &v), -1);
	ASSERT_EQ_INT(xb_psi_parse_some_total("", &v), -1);
	ASSERT_EQ_INT(xb_psi_parse_some_total("some avg10=0.00\n", &v), -1);
	ASSERT_EQ_INT(xb_psi_parse_some_total("some total=\n", &v), -1);
}

int main(void)
{
	RUN_TESTS();
}
