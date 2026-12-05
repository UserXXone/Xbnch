// SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
/*
 * Load generator for the "why" integration tests and benchmark.
 *   --cpu N        N threads spin for --time seconds
 *   --threads N    N short threads, each spins 1 ms of CPU and exits
 *   --io FILE      O_DIRECT|O_DSYNC 4 KiB writes and reads for --time s
 *   --mem MB       touch MB of anonymous memory for --time seconds
 *   --switch N     two threads ping-pong one byte over pipes N times
 *   --vfork N      N times: a vfork-style child sleeps --time / N seconds
 *                  while the parent waits uninterruptibly, not for I/O
 *   --spawn MB     touch MB of memory, then start small children: fork and
 *                  exit, fork and exec /bin/true, posix_spawn /bin/true
 *   --time S       duration (default 3)
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/wait.h>

static double duration = 3;

static double now(clockid_t clk)
{
	struct timespec ts;

	clock_gettime(clk, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

static void *spin(void *arg)
{
	double end = now(CLOCK_MONOTONIC) + duration;
	volatile unsigned long n = 0;

	(void)arg;
	while (now(CLOCK_MONOTONIC) < end)
		n++;
	return NULL;
}

static void *spin_1ms(void *arg)
{
	double end = now(CLOCK_THREAD_CPUTIME_ID) + 0.001;
	volatile unsigned long n = 0;

	(void)arg;
	while (now(CLOCK_THREAD_CPUTIME_ID) < end)
		n++;
	return NULL;
}

static int run_threads(void *(*fn)(void *), int n, int batch)
{
	pthread_t t[100];
	int i, j, k;

	for (i = 0; i < n; i += batch) {
		k = n - i < batch ? n - i : batch;
		for (j = 0; j < k; j++)
			if (pthread_create(&t[j], NULL, fn, NULL)) {
				perror("pthread_create");
				return 1;
			}
		for (j = 0; j < k; j++)
			pthread_join(t[j], NULL);
	}
	return 0;
}

static int run_io(const char *path)
{
	const size_t bs = 4096, span = 64 << 20;
	double end = now(CLOCK_MONOTONIC) + duration;
	off_t off = 0;
	void *buf;
	int fd;

	fd = open(path, O_CREAT | O_RDWR | O_DIRECT | O_DSYNC, 0600);
	if (fd < 0 || posix_memalign(&buf, bs, bs)) {
		perror(path);
		return 1;
	}
	memset(buf, 'x', bs);
	while (now(CLOCK_MONOTONIC) < end) {
		if (pwrite(fd, buf, bs, off) != (ssize_t)bs ||
		    pread(fd, buf, bs, off) != (ssize_t)bs) {
			perror("pwrite/pread");
			return 1;
		}
		off = (off + 16 * bs) % span;
	}
	close(fd);
	unlink(path);
	return 0;
}

static int run_mem(long mb)
{
	size_t n = (size_t)mb << 20, i;
	double end = now(CLOCK_MONOTONIC) + duration;
	char *p = malloc(n);

	if (!p) {
		perror("malloc");
		return 1;
	}
	while (now(CLOCK_MONOTONIC) < end)
		for (i = 0; i < n; i += 4096)
			p[i]++;
	free(p);
	return 0;
}

static int pipes[2][2];
static long rounds;

static void *pong(void *arg)
{
	char c;
	long i;

	(void)arg;
	for (i = 0; i < rounds; i++)
		if (read(pipes[0][0], &c, 1) != 1 || write(pipes[1][1], &c, 1) != 1)
			break;
	return NULL;
}

static int run_switch(long n)
{
	pthread_t t;
	char c = 'x';
	long i;

	rounds = n;
	if (pipe(pipes[0]) || pipe(pipes[1]) ||
	    pthread_create(&t, NULL, pong, NULL)) {
		perror("switch setup");
		return 1;
	}
	for (i = 0; i < n; i++)
		if (write(pipes[0][1], &c, 1) != 1 || read(pipes[1][0], &c, 1) != 1)
			return 1;
	pthread_join(t, NULL);
	return 0;
}

static int vfork_child(void *arg)
{
	double s = *(double *)arg;
	struct timespec ts = { (time_t)s, (long)((s - (time_t)s) * 1e9) };

	nanosleep(&ts, NULL);
	_exit(0);
}

/*
 * CLONE_VFORK: the parent sleeps in TASK_KILLABLE (uninterruptible) until
 * the child exits, without io_schedule().
 */
static int run_vfork(int n)
{
	static char stack[64 << 10] __attribute__((aligned(16)));
	double each = duration / n;
	int i;

	for (i = 0; i < n; i++) {
		pid_t pid = clone(vfork_child, stack + sizeof(stack),
				  CLONE_VM | CLONE_VFORK | SIGCHLD, &each);

		if (pid < 0 || waitpid(pid, NULL, 0) != pid) {
			perror("clone");
			return 1;
		}
	}
	return 0;
}

extern char **environ;

static int run_spawn(long mb)
{
	size_t n = (size_t)mb << 20, i;
	char *argv[] = { "true", NULL };
	char *p = malloc(n);
	pid_t pid;

	if (!p) {
		perror("malloc");
		return 1;
	}
	for (i = 0; i < n; i += 4096)
		p[i] = 1;
	pid = fork();
	if (!pid)
		_exit(0);
	waitpid(pid, NULL, 0);
	pid = fork();
	if (!pid) {
		execv("/bin/true", argv);
		_exit(127);
	}
	waitpid(pid, NULL, 0);
	if (posix_spawn(&pid, "/bin/true", NULL, NULL, argv, environ)) {
		perror("posix_spawn");
		return 1;
	}
	waitpid(pid, NULL, 0);
	free(p);
	return 0;
}

int main(int argc, char **argv)
{
	const char *mode = NULL, *arg = NULL;
	int i;

	for (i = 1; i + 1 < argc; i += 2) {
		if (!strcmp(argv[i], "--time")) {
			duration = atof(argv[i + 1]);
		} else {
			mode = argv[i];
			arg = argv[i + 1];
		}
	}
	if (!mode) {
		fprintf(stderr, "usage: why_workload --cpu N|--threads N|--io FILE|--mem MB|--switch N|--vfork N|--spawn MB [--time S]\n");
		return 2;
	}
	if (!strcmp(mode, "--cpu"))
		return run_threads(spin, atoi(arg), 100);
	if (!strcmp(mode, "--threads"))
		return run_threads(spin_1ms, atoi(arg), 100);
	if (!strcmp(mode, "--io"))
		return run_io(arg);
	if (!strcmp(mode, "--mem"))
		return run_mem(atol(arg));
	if (!strcmp(mode, "--switch"))
		return run_switch(atol(arg));
	if (!strcmp(mode, "--vfork"))
		return run_vfork(atoi(arg));
	if (!strcmp(mode, "--spawn"))
		return run_spawn(atol(arg));
	fprintf(stderr, "unknown mode %s\n", mode);
	return 2;
}
