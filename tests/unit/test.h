/* SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause */
/* Minimal unit test harness. */
#ifndef XBNCH_TEST_H
#define XBNCH_TEST_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_TESTS 64

typedef void (*test_fn)(void);

static struct {
	const char *name;
	test_fn fn;
} test_list[MAX_TESTS];
static int test_count;

static void test_register(const char *name, test_fn fn)
{
	if (test_count == MAX_TESTS) {
		fprintf(stderr, "too many tests\n");
		exit(1);
	}
	test_list[test_count].name = name;
	test_list[test_count].fn = fn;
	test_count++;
}

/* TEST(name) { ... } defines and auto-registers a test. */
#define TEST(name)							\
	static void name(void);						\
	__attribute__((constructor)) static void reg_##name(void)	\
	{ test_register(#name, name); }					\
	static void name(void)

#define ASSERT_EQ_INT(a, b) do {					\
	long long _a = (long long)(a), _b = (long long)(b);		\
	if (_a != _b) {							\
		fprintf(stderr, "%s:%d: ASSERT_EQ_INT(%s, %s): %lld != %lld\n", \
			__FILE__, __LINE__, #a, #b, _a, _b);		\
		exit(1);						\
	}								\
} while (0)

#define ASSERT_EQ_STR(a, b) do {					\
	const char *_a = (a), *_b = (b);				\
	if (strcmp(_a, _b)) {						\
		fprintf(stderr, "%s:%d: ASSERT_EQ_STR(%s, %s)\n--- got:\n%s\n--- want:\n%s\n", \
			__FILE__, __LINE__, #a, #b, _a, _b);		\
		exit(1);						\
	}								\
} while (0)

#define RUN_TESTS() do {						\
	for (int _i = 0; _i < test_count; _i++) {			\
		test_list[_i].fn();					\
		printf("  ok  %s\n", test_list[_i].name);		\
	}								\
	return 0;							\
} while (0)

#endif /* XBNCH_TEST_H */
