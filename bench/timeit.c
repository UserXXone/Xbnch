// SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
/*
 * timeit OUTFILE COMMAND [ARGS...]
 *
 * Run COMMAND and write its wall-clock run time in seconds to OUTFILE.
 * Used by bench/overhead.sh so that only the traced command is timed, not
 * the tracer's own start-up.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include <sys/wait.h>

static double now(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

int main(int argc, char **argv)
{
	double t0, t1;
	int status;
	pid_t pid;
	FILE *f;

	if (argc < 3) {
		fprintf(stderr, "usage: timeit OUTFILE COMMAND [ARGS...]\n");
		return 2;
	}

	t0 = now();
	pid = fork();
	if (pid < 0) {
		perror("fork");
		return 2;
	}
	if (!pid) {
		execvp(argv[2], &argv[2]);
		perror("exec");
		_exit(127);
	}
	if (waitpid(pid, &status, 0) < 0) {
		perror("waitpid");
		return 2;
	}
	t1 = now();

	f = fopen(argv[1], "w");
	if (!f) {
		perror("fopen");
		return 2;
	}
	fprintf(f, "%.6f\n", t1 - t0);
	fclose(f);
	return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
}
