// SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
/*
 * xbnch syscalls: per-syscall counts and latency of a command.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <limits.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/wait.h>
#include <bpf/bpf.h>
#include <bpf/libbpf.h>

#include "common.h"
#include "bpf/syscalls.h"
#include "lib/sctable.h"
#include "syscalls.skel.h"

#define OPT_DEBUG_MAPS	1000

struct opts {
	bool debug_maps;
	char **cmd;		/* command to run, NULL-terminated */
};

static void usage(FILE *f)
{
	fprintf(f,
		"Usage: xbnch syscalls [OPTIONS] -- COMMAND [ARGS...]\n"
		"\n"
		"Run COMMAND and report, per syscall, the number of calls, errors\n"
		"and latency. The table goes to stdout, progress to stderr.\n"
		"\n"
		"Options:\n"
		"  -h, --help   show this help\n");
}

static int parse_args(int argc, char **argv, struct opts *o)
{
	static const struct option longopts[] = {
		{ "help", no_argument, NULL, 'h' },
		{ "debug-maps", no_argument, NULL, OPT_DEBUG_MAPS },
		{ NULL, 0, NULL, 0 },
	};
	int c;

	optind = 1;
	while ((c = getopt_long(argc, argv, "+h", longopts, NULL)) != -1) {
		switch (c) {
		case 'h':
			usage(stdout);
			exit(XB_EXIT_OK);
		case OPT_DEBUG_MAPS:
			o->debug_maps = true;
			break;
		default:
			usage(stderr);
			return XB_EXIT_USAGE;
		}
	}

	if (optind >= argc) {
		xb_err("no command given; use: xbnch syscalls -- COMMAND");
		return XB_EXIT_USAGE;
	}
	o->cmd = &argv[optind];
	return XB_EXIT_OK;
}

static int libbpf_print(enum libbpf_print_level level, const char *fmt,
			va_list args)
{
	if (level != LIBBPF_WARN)
		return 0;
	return vfprintf(stderr, fmt, args);
}

/*
 * Find the executable for @cmd like execvp() does, but before the fork so
 * the PATH search does not show up as failed execve() calls in the results.
 * Returns 0 and fills @path, or -1 with errno set.
 */
static int resolve_cmd(const char *cmd, char *path, size_t len)
{
	const char *p = getenv("PATH");
	char *copy, *dir, *save = NULL;
	int found = 0;

	if (strchr(cmd, '/')) {
		if (access(cmd, X_OK))
			return -1;
		snprintf(path, len, "%s", cmd);
		return 0;
	}

	copy = strdup(p && *p ? p : "/usr/local/bin:/usr/bin:/bin");
	if (!copy)
		return -1;
	for (dir = strtok_r(copy, ":", &save); dir && !found;
	     dir = strtok_r(NULL, ":", &save)) {
		snprintf(path, len, "%s/%s", *dir ? dir : ".", cmd);
		found = !access(path, X_OK);
	}
	free(copy);
	if (!found)
		errno = ENOENT;
	return found ? 0 : -1;
}

/*
 * Fork the command. The child waits for a byte on *go_fd before exec so the
 * BPF programs are attached first. If exec fails, errno is sent on *err_fd.
 */
static pid_t spawn(const char *path, char **cmd, int *go_fd, int *err_fd)
{
	int go[2], err[2];
	pid_t pid;

	if (pipe(go) || pipe2(err, O_CLOEXEC)) {
		xb_err("pipe: %s", strerror(errno));
		return -1;
	}

	pid = fork();
	if (pid < 0) {
		xb_err("fork: %s", strerror(errno));
		return -1;
	}

	if (!pid) {
		char c;
		int e;

		close(go[1]);
		close(err[0]);
		if (read(go[0], &c, 1) != 1)
			_exit(127);
		close(go[0]);
		execv(path, cmd);
		e = errno;
		if (write(err[1], &e, sizeof(e)) < 0)
			_exit(127);
		_exit(127);
	}

	close(go[0]);
	close(err[1]);
	*go_fd = go[1];
	*err_fd = err[0];
	return pid;
}

static int count_keys(int fd)
{
	__u32 cur, next;
	int n = 0;
	int rc = bpf_map_get_next_key(fd, NULL, &next);

	while (!rc) {
		n++;
		cur = next;
		rc = bpf_map_get_next_key(fd, &cur, &next);
	}
	return n;
}

/* Sum the per-CPU values of every syscall into rows[]. */
static int collect(struct syscalls_bpf *skel, struct xb_sc_row *rows,
		   size_t *nrows)
{
	int ncpu = libbpf_num_possible_cpus();
	int fd = bpf_map__fd(skel->maps.stats);
	struct xb_sc_stat *vals;
	__u32 nr;
	int cpu;

	if (ncpu <= 0)
		return -1;
	vals = calloc(ncpu, sizeof(*vals));
	if (!vals)
		return -1;

	*nrows = 0;
	for (nr = 0; nr < XB_MAX_SYSCALLS; nr++) {
		struct xb_sc_row row = { .nr = nr };

		if (bpf_map_lookup_elem(fd, &nr, vals))
			continue;
		for (cpu = 0; cpu < ncpu; cpu++)
			xb_sc_merge(&row.st, &vals[cpu]);
		if (row.st.count)
			rows[(*nrows)++] = row;
	}
	free(vals);
	return 0;
}

static double now_sec(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

int cmd_syscalls(int argc, char **argv)
{
	struct xb_sc_row rows[XB_MAX_SYSCALLS];
	struct opts o = { 0 };
	struct syscalls_bpf *skel;
	char path[PATH_MAX];
	int go_fd = -1, err_fd = -1;
	int status = 0, e = 0, rc, err;
	size_t nrows = 0;
	double t0, t1;
	pid_t pid;
	__u8 one = 1;
	__u32 tgid;
	ssize_t n;

	rc = parse_args(argc, argv, &o);
	if (rc)
		return rc;
	rc = xb_check_env();
	if (rc)
		return rc;

	if (resolve_cmd(o.cmd[0], path, sizeof(path))) {
		xb_err("cannot run '%s': %s", o.cmd[0], strerror(errno));
		return 127;
	}

	libbpf_set_print(libbpf_print);

	skel = syscalls_bpf__open();
	if (!skel) {
		xb_err("cannot open BPF object: %s", strerror(errno));
		return XB_EXIT_ENV;
	}
	skel->rodata->follow = true;
	bpf_map__set_max_entries(skel->maps.tstats, 1);

	err = syscalls_bpf__load(skel);
	if (err) {
		xb_err("cannot load BPF programs: %s", strerror(-err));
		rc = XB_EXIT_ENV;
		goto out;
	}

	pid = spawn(path, o.cmd, &go_fd, &err_fd);
	if (pid < 0) {
		rc = XB_EXIT_ENV;
		goto out;
	}

	tgid = pid;
	err = bpf_map_update_elem(bpf_map__fd(skel->maps.tracked), &tgid, &one,
				  BPF_ANY);
	if (!err)
		err = syscalls_bpf__attach(skel);
	if (err) {
		xb_err("cannot attach BPF programs: %s", strerror(-err));
		kill(pid, SIGKILL);
		waitpid(pid, NULL, 0);
		rc = XB_EXIT_ENV;
		goto out;
	}

	t0 = now_sec();
	if (write(go_fd, "x", 1) != 1)
		xb_err("cannot start command: %s", strerror(errno));
	close(go_fd);

	n = read(err_fd, &e, sizeof(e));
	close(err_fd);
	if (n == (ssize_t)sizeof(e)) {
		waitpid(pid, NULL, 0);
		xb_err("cannot run '%s': %s", o.cmd[0], strerror(e));
		rc = 127;
		goto out;
	}

	waitpid(pid, &status, 0);
	t1 = now_sec();

	if (collect(skel, rows, &nrows)) {
		xb_err("cannot read results: %s", strerror(errno));
		rc = XB_EXIT_ENV;
		goto out;
	}
	xb_sc_sort(rows, nrows);

	fprintf(stderr, "Traced '%s' (pid %d) for %.1f s.\n", o.cmd[0], pid,
		t1 - t0);
	if (WIFEXITED(status) && WEXITSTATUS(status))
		fprintf(stderr, "Command exited with status %d\n",
			WEXITSTATUS(status));
	else if (WIFSIGNALED(status))
		fprintf(stderr, "Command killed by signal %d\n",
			WTERMSIG(status));
	xb_sc_print(stdout, rows, nrows, 0, 0);

	if (o.debug_maps) {
		fprintf(stderr, "start entries: %d\n",
			count_keys(bpf_map__fd(skel->maps.start)));
		fprintf(stderr, "tracked entries: %d\n",
			count_keys(bpf_map__fd(skel->maps.tracked)));
	}
	rc = XB_EXIT_OK;
out:
	syscalls_bpf__destroy(skel);
	return rc;
}
