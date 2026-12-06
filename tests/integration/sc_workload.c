// SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
/*
 * Deterministic syscall workload used by the integration tests:
 *   10000 x getppid, 3 x close(-1) (fails), 5 x nanosleep(10 ms),
 *   then 2000 short-lived threads (each exits without returning from exit).
 * With --loop it instead calls getppid() in batches forever (1 ms apart).
 * With --int80 it makes 1000 32-bit getppid calls (int $0x80, i386
 * number 64) and exits 3 if the kernel has no 32-bit syscalls.
 */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define THREAD_BATCHES	20
#define THREAD_BATCH	100

static void *thread_fn(void *arg)
{
	(void)arg;
	pthread_exit(NULL);
}

/* i386 getppid through the 32-bit entry, from a 64-bit process */
static long getppid_int80(void)
{
	long ret = 64;

	__asm__ volatile ("int $0x80" : "+a"(ret) : : "memory");
	return ret;
}

int main(int argc, char **argv)
{
	struct timespec ts = { .tv_sec = 0, .tv_nsec = 10 * 1000 * 1000 };
	pthread_t th[THREAD_BATCH];
	int i, b;

	if (argc > 1 && !strcmp(argv[1], "--int80")) {
		if (getppid_int80() != getppid())
			return 3;	/* no IA32_EMULATION, or ia32_emulation=0 */
		for (i = 1; i < 1000; i++)
			getppid_int80();
		return 0;
	}

	if (argc > 1 && !strcmp(argv[1], "--loop")) {
		for (;;) {
			for (i = 0; i < 1000; i++)
				syscall(SYS_getppid);
			usleep(1000);
		}
	}

	for (i = 0; i < 10000; i++)
		syscall(SYS_getppid);

	for (i = 0; i < 3; i++)
		close(-1);

	for (i = 0; i < 5; i++)
		syscall(SYS_nanosleep, &ts, NULL);

	for (b = 0; b < THREAD_BATCHES; b++) {
		for (i = 0; i < THREAD_BATCH; i++)
			if (pthread_create(&th[i], NULL, thread_fn, NULL))
				exit(1);
		for (i = 0; i < THREAD_BATCH; i++)
			pthread_join(th[i], NULL);
	}
	return 0;
}
