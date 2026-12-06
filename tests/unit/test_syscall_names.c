// SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
#include <string.h>

#include "test.h"
#include "bpf/syscalls.h"
#include "lib/syscall_names.h"

TEST(known_names)
{
	char buf[32];

	ASSERT_EQ_STR(xb_syscall_name(0, buf, sizeof(buf)), "read");
	ASSERT_EQ_STR(xb_syscall_name(39, buf, sizeof(buf)), "getpid");
	ASSERT_EQ_STR(xb_syscall_name(110, buf, sizeof(buf)), "getppid");
	ASSERT_EQ_STR(xb_syscall_name(231, buf, sizeof(buf)), "exit_group");
}

TEST(unknown_number_falls_back)
{
	char buf[32];

	ASSERT_EQ_STR(xb_syscall_name(9999, buf, sizeof(buf)), "syscall_9999");
	/* 32-bit calls keep their i386 number */
	ASSERT_EQ_STR(xb_syscall_name(XB_COMPAT_BASE + 64, buf, sizeof(buf)), "compat:64");
}

TEST(name_to_number)
{
	ASSERT_EQ_INT(xb_syscall_nr("getppid"), 110);
	ASSERT_EQ_INT(xb_syscall_nr("read"), 0);
	ASSERT_EQ_INT(xb_syscall_nr("nope"), -1);
}

int main(void)
{
	RUN_TESTS();
}
