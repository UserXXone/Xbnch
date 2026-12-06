// SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
/*
 * xbnch syscalls: per-syscall counts and latency of a command, a process
 * or the whole system.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <grp.h>
#include <limits.h>
#include <pwd.h>
#include <signal.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <bpf/bpf.h>
#include <bpf/libbpf.h>

#include "common.h"
#include "bpf/syscalls.h"
#include "lib/hist.h"
#include "lib/jsonout.h"
#include "lib/sctable.h"
#include "lib/syscall_names.h"
#include "syscalls.skel.h"

#define OPT_DEBUG_MAPS	1000
#define OPT_TOP		1001
#define OPT_HIST	1002
#define OPT_JSON	1003
#define POLL_MS		10

enum mode {
	MODE_NONE,
	MODE_CMD,	/* -- COMMAND */
	MODE_PID,	/* -p PID */
	MODE_ALL,	/* -a */
};

/* User the traced command runs as. */
struct run_as {
	bool set;
	uid_t uid;
	gid_t gid;
	char name[64];		/* for initgroups(), may be empty */
};

struct opts {
	enum mode mode;
	const char *user;	/* -u USER */
	bool follow;		/* -f: also trace the children of -p PID */
	bool debug_maps;
	bool per_thread;	/* -t */
	bool json;		/* --json */
	int top;		/* --top N, 0: all rows */
	int hist_nr;		/* --hist SYSCALL, -1: none */
	pid_t pid;
	double duration;	/* 0: until the target exits or Ctrl+C */
	double interval;	/* 0: a single report at the end */
	char **cmd;		/* NULL-terminated */
	const char *out_path;	/* -o FILE */
	FILE *out;		/* where the results go */
};

static void usage(FILE *f)
{
	fprintf(f,
		"Usage: xbnch syscalls [OPTIONS] -p PID\n"
		"       xbnch syscalls [OPTIONS] -a\n"
		"       xbnch syscalls [OPTIONS] -- COMMAND [ARGS...]\n"
		"\n"
		"Report, per syscall, the number of calls, errors and latency.\n"
		"The results go to stdout, or to stderr when running a COMMAND so\n"
		"that they do not mix with its output; -o FILE overrides both.\n"
		"\n"
		"Options:\n"
		"  -p PID       trace one process (all its threads)\n"
		"  -f           with -p: also trace the children it creates\n"
		"  -a           trace the whole system\n"
		"  -d SECONDS   stop after SECONDS (with -p or -a)\n"
		"  -i SECONDS   print and reset the table every SECONDS\n"
		"  -t           break the results down per thread\n"
		"  -u USER      run the command as USER (default: the sudo caller)\n"
		"  -o FILE      write the results to FILE\n"
		"  --top N      show only the N syscalls with the most total time\n"
		"               (0: all, the default)\n"
		"  --hist NAME  also print the latency histogram of syscall NAME\n"
		"  --json       write the results as JSON (docs/json.md); with -i one\n"
		"               document per line; with a COMMAND they follow its output\n"
		"  -h, --help   show this help\n"
		"\n"
		"With a COMMAND, children are always traced. Tracing ends when the\n"
		"target exits, the duration is over, or on Ctrl+C.\n");
}

static int set_mode(struct opts *o, enum mode m)
{
	if (o->mode != MODE_NONE) {
		xb_err("-p, -a and -- COMMAND are mutually exclusive");
		return XB_EXIT_USAGE;
	}
	o->mode = m;
	return XB_EXIT_OK;
}

static int parse_args(int argc, char **argv, struct opts *o)
{
	static const struct option longopts[] = {
		{ "help", no_argument, NULL, 'h' },
		{ "top", required_argument, NULL, OPT_TOP },
		{ "hist", required_argument, NULL, OPT_HIST },
		{ "json", no_argument, NULL, OPT_JSON },
		{ "debug-maps", no_argument, NULL, OPT_DEBUG_MAPS },
		{ NULL, 0, NULL, 0 },
	};
	char *end;
	long pid, top;
	int c, rc;

	optind = 1;
	while ((c = getopt_long(argc, argv, "+hp:fad:i:tu:o:", longopts, NULL)) != -1) {
		rc = XB_EXIT_OK;
		switch (c) {
		case 'h':
			usage(stdout);
			exit(XB_EXIT_OK);
		case 'p':
			pid = strtol(optarg, &end, 10);
			if (*optarg == '\0' || *end != '\0' || pid <= 0 ||
			    pid > INT_MAX) {
				xb_err("invalid pid: '%s'", optarg);
				return XB_EXIT_USAGE;
			}
			o->pid = pid;
			rc = set_mode(o, MODE_PID);
			break;
		case 'a':
			rc = set_mode(o, MODE_ALL);
			break;
		case 'f':
			o->follow = true;
			break;
		case 'd':
			rc = xb_parse_seconds(optarg, &o->duration);
			break;
		case 'i':
			rc = xb_parse_seconds(optarg, &o->interval);
			break;
		case 't':
			o->per_thread = true;
			break;
		case 'u':
			o->user = optarg;
			break;
		case 'o':
			o->out_path = optarg;
			break;
		case OPT_TOP:
			top = strtol(optarg, &end, 10);
			if (*optarg == '\0' || *end != '\0' || top < 0 ||
			    top > INT_MAX) {
				xb_err("invalid number of rows: '%s'", optarg);
				return XB_EXIT_USAGE;
			}
			o->top = top;
			break;
		case OPT_HIST:
			o->hist_nr = xb_syscall_nr(optarg);
			if (o->hist_nr < 0) {
				xb_err("unknown syscall '%s'", optarg);
				return XB_EXIT_USAGE;
			}
			break;
		case OPT_JSON:
			o->json = true;
			break;
		case OPT_DEBUG_MAPS:
			o->debug_maps = true;
			break;
		default:
			usage(stderr);
			return XB_EXIT_USAGE;
		}
		if (rc)
			return rc;
	}

	if (optind < argc) {
		if (o->mode != MODE_NONE) {
			xb_err("unexpected argument '%s'", argv[optind]);
			return XB_EXIT_USAGE;
		}
		o->mode = MODE_CMD;
		o->cmd = &argv[optind];
	}

	if (o->mode == MODE_NONE) {
		xb_err("nothing to trace; use -p PID, -a or -- COMMAND");
		return XB_EXIT_USAGE;
	}
	if (o->follow && o->mode != MODE_PID) {
		xb_err("-f can only be used with -p");
		return XB_EXIT_USAGE;
	}
	if (o->user && o->mode != MODE_CMD) {
		xb_err("-u can only be used with a command");
		return XB_EXIT_USAGE;
	}
	if (o->duration && o->mode == MODE_CMD) {
		xb_err("-d cannot be used with a command; it ends when the command does");
		return XB_EXIT_USAGE;
	}
	return XB_EXIT_OK;
}

/* The process (thread group) of thread @tid, or -1 if it is gone. */
static pid_t tgid_of(pid_t tid)
{
	char path[64], line[128];
	pid_t tgid = -1;
	FILE *f;

	snprintf(path, sizeof(path), "/proc/%d/status", tid);
	f = fopen(path, "r");
	if (!f)
		return -1;
	while (fgets(line, sizeof(line), f))
		if (sscanf(line, "Tgid: %d", &tgid) == 1)
			break;
	fclose(f);
	return tgid;
}

/* True if @pid exists and is not a zombie. */
static bool pid_alive(pid_t pid)
{
	char path[64], buf[512];
	bool alive = false;
	FILE *f;
	char *p;

	snprintf(path, sizeof(path), "/proc/%d/stat", pid);
	f = fopen(path, "r");
	if (!f)
		return false;
	if (fgets(buf, sizeof(buf), f)) {
		p = strrchr(buf, ')');
		if (p && p[1] == ' ')
			alive = p[2] != 'Z' && p[2] != 'X';
	}
	fclose(f);
	return alive;
}

static void set_run_as(struct run_as *as, uid_t uid, gid_t gid,
			const char *name)
{
	as->set = true;
	as->uid = uid;
	as->gid = gid;
	snprintf(as->name, sizeof(as->name), "%s", name ? name : "");
}

/*
 * Decide which user the command runs as: -u USER, else the user who called
 * sudo (SUDO_UID/SUDO_GID), else root. Returns 0 or a usage error.
 */
static int resolve_user(const char *user, struct run_as *as)
{
	const char *su = getenv("SUDO_UID"), *sg = getenv("SUDO_GID");
	const char *sn = getenv("SUDO_USER");
	struct passwd *pw;
	char *e1, *e2;
	long uid, gid;

	if (user) {
		pw = getpwnam(user);
		if (!pw) {
			xb_err("no such user: %s", user);
			return XB_EXIT_USAGE;
		}
		set_run_as(as, pw->pw_uid, pw->pw_gid, pw->pw_name);
		return XB_EXIT_OK;
	}

	if (!su || !sg || !*su || !*sg)
		return XB_EXIT_OK;
	uid = strtol(su, &e1, 10);
	gid = strtol(sg, &e2, 10);
	if (*e1 || *e2 || uid <= 0 || gid < 0)
		return XB_EXIT_OK;
	if (!sn) {
		pw = getpwuid(uid);
		sn = pw ? pw->pw_name : NULL;
	}
	set_run_as(as, uid, gid, sn);
	return XB_EXIT_OK;
}

static int drop_privileges(const struct run_as *as)
{
	if (as->name[0]) {
		if (initgroups(as->name, as->gid))
			return -1;
	} else if (setgroups(0, NULL)) {
		return -1;
	}
	if (setgid(as->gid))
		return -1;
	return setuid(as->uid);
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
 * Fork the command. The child first drops privileges (so that does not show
 * up in the results), tells the parent it is ready, then waits for a byte on
 * *go_fd before exec so the BPF programs are attached first. If dropping
 * privileges or exec fails, errno is sent on the error pipe (*err_fd).
 */
static pid_t spawn(const char *path, char **cmd, const struct run_as *as,
		   int *go_fd, int *err_fd)
{
	int go[2], err[2], ready[2];
	ssize_t n;
	pid_t pid;
	char c;
	int e;

	if (pipe(go) || pipe2(err, O_CLOEXEC) || pipe2(ready, O_CLOEXEC)) {
		xb_err("pipe: %s", strerror(errno));
		return -1;
	}

	pid = fork();
	if (pid < 0) {
		xb_err("fork: %s", strerror(errno));
		return -1;
	}

	if (!pid) {
		if (as->set && drop_privileges(as)) {
			e = errno;
			if (write(err[1], &e, sizeof(e)) < 0)
				_exit(126);
			_exit(126);
		}
		if (write(ready[1], "r", 1) != 1)
			_exit(127);
		close(go[1]);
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
	close(ready[1]);

	/* the stop handlers have no SA_RESTART: Ctrl+C here is not a death */
	do
		n = read(ready[0], &c, 1);
	while (n < 0 && errno == EINTR);
	close(ready[0]);
	if (n != 1) {
		/* The child died before it was ready. */
		e = EPERM;
		if (read(err[0], &e, sizeof(e)) != (ssize_t)sizeof(e))
			e = EPERM;
		close(go[1]);	/* lets a child still waiting for "go" exit */
		close(err[0]);
		while (waitpid(pid, NULL, 0) < 0 && errno == EINTR)
			;
		xb_err("cannot switch to user %s: %s", as->name, strerror(e));
		return -1;
	}

	*go_fd = go[1];
	*err_fd = err[0];
	return pid;
}

/*
 * After Ctrl+C the terminal has normally signalled the command too. Give it
 * a moment, then ask it to stop, then force it, and reap it.
 */
static void stop_child(pid_t pid)
{
	double t = xb_now_sec(), dt;
	bool termed = false;
	pid_t r;

	for (;;) {
		r = waitpid(pid, NULL, WNOHANG);
		if (r == pid || (r < 0 && errno != EINTR))
			return;
		dt = xb_now_sec() - t;
		if (dt > 3)
			kill(pid, SIGKILL);
		else if (dt > 0.2 && !termed) {
			kill(pid, SIGTERM);
			termed = true;
		}
		xb_sleep_ms(POLL_MS);
	}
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
static int collect_stats(struct syscalls_bpf *skel, struct xb_sc_row *rows,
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

	/* 32-bit calls: one shared value each */
	fd = bpf_map__fd(skel->maps.cstats);
	for (nr = 0; nr < XB_MAX_SYSCALLS; nr++) {
		struct xb_sc_row row = { .nr = XB_COMPAT_BASE + nr };

		if (!bpf_map_lookup_elem(fd, &nr, &row.st) && row.st.count)
			rows[(*nrows)++] = row;
	}
	return 0;
}

/* Same for the per-thread table: one row per (tid, syscall). */
static int collect_threads(struct syscalls_bpf *skel, struct xb_sc_row *rows,
			   size_t *nrows)
{
	int ncpu = libbpf_num_possible_cpus();
	int fd = bpf_map__fd(skel->maps.tstats);
	struct xb_tid_nr key, next;
	struct xb_sc_stat *vals;
	int cpu, rc;

	if (ncpu <= 0)
		return -1;
	vals = calloc(ncpu, sizeof(*vals));
	if (!vals)
		return -1;

	*nrows = 0;
	rc = bpf_map_get_next_key(fd, NULL, &next);
	while (!rc && *nrows < XB_MAX_THREAD_ENTRIES) {
		struct xb_sc_row row = { .tid = next.tid, .nr = next.nr };

		key = next;
		if (!bpf_map_lookup_elem(fd, &key, vals)) {
			for (cpu = 0; cpu < ncpu; cpu++)
				xb_sc_merge(&row.st, &vals[cpu]);
			if (row.st.count)
				rows[(*nrows)++] = row;
		}
		rc = bpf_map_get_next_key(fd, &key, &next);
	}
	free(vals);
	return 0;
}

/* Zero all statistics (events between the read and the reset are lost). */
static void reset_stats(struct syscalls_bpf *skel)
{
	int ncpu = libbpf_num_possible_cpus();
	int fd = bpf_map__fd(skel->maps.stats);
	struct xb_sc_stat *zero;
	__u32 nr;

	if (ncpu <= 0)
		return;
	zero = calloc(ncpu, sizeof(*zero));
	if (!zero)
		return;
	for (nr = 0; nr < XB_MAX_SYSCALLS; nr++)
		bpf_map_update_elem(fd, &nr, zero, BPF_ANY);
	fd = bpf_map__fd(skel->maps.cstats);
	for (nr = 0; nr < XB_MAX_SYSCALLS; nr++)
		bpf_map_update_elem(fd, &nr, zero, BPF_ANY);
	free(zero);
}

/* Remove the rows we just printed from the per-thread table. */
static void reset_threads(struct syscalls_bpf *skel,
			  const struct xb_sc_row *rows, size_t nrows)
{
	int fd = bpf_map__fd(skel->maps.tstats);
	struct xb_tid_nr key;
	size_t i;

	for (i = 0; i < nrows; i++) {
		key.tid = rows[i].tid;
		key.nr = rows[i].nr;
		bpf_map_delete_elem(fd, &key);
	}
}

static void report_json(const struct opts *o, const struct xb_sc_row *rows,
			size_t nrows, double secs)
{
	static const char *const modes[] = {
		[MODE_PID] = "pid", [MODE_CMD] = "command", [MODE_ALL] = "all",
	};
	json_writer_t *w = jsonw_new(o->out);

	if (!w)
		return;
	xb_json_begin(w, "syscalls", XBNCH_VERSION, (__u64)(secs * 1e9));
	jsonw_string_field(w, "mode", modes[o->mode]);
	if (o->mode == MODE_PID)
		jsonw_uint_field(w, "pid", o->pid);
	xb_json_syscalls(w, rows, nrows, o->top, o->per_thread, o->hist_nr);
	/* 1: the per-thread table was full and some threads are missing */
	jsonw_uint_field(w, "dropped",
			 o->per_thread && nrows >= XB_MAX_THREAD_ENTRIES);
	jsonw_end_object(w);
	jsonw_destroy(&w);
}

/*
 * Print one table (and histogram), or one JSON document. Text reports are
 * separated by a blank line. @secs is the length of the window reported.
 */
static int report(struct syscalls_bpf *skel, const struct opts *o, bool reset,
		  int *nreports, double secs)
{
	/* native and 32-bit numbers */
	size_t cap = o->per_thread ? XB_MAX_THREAD_ENTRIES : 2 * XB_MAX_SYSCALLS;
	struct xb_sc_stat hist = { 0 };
	struct xb_sc_row *rows;
	size_t nrows, i;
	int rc;

	rows = calloc(cap, sizeof(*rows));
	if (!rows)
		return -1;

	rc = o->per_thread ? collect_threads(skel, rows, &nrows) :
			     collect_stats(skel, rows, &nrows);
	if (rc) {
		xb_err("cannot read results: %s", strerror(errno));
		free(rows);
		return -1;
	}
	if (o->per_thread && nrows >= XB_MAX_THREAD_ENTRIES)
		xb_err("warning: per-thread table full, some threads are not shown");

	if (reset) {
		if (o->per_thread)
			reset_threads(skel, rows, nrows);
		else
			reset_stats(skel);
	}
	xb_sc_sort(rows, nrows);

	if (o->json) {
		report_json(o, rows, nrows, secs);
		fflush(o->out);
		free(rows);
		return 0;
	}
	if ((*nreports)++)
		fputc('\n', o->out);
	xb_sc_print(o->out, rows, nrows, o->top, o->per_thread);
	for (i = 0; i < nrows; i++)
		if (rows[i].nr >= XB_COMPAT_BASE) {
			fprintf(o->out, "compat:N rows are calls of 32-bit processes, by their i386 number\n");
			break;
		}

	if (o->hist_nr >= 0) {
		for (i = 0; i < nrows; i++)
			if ((int)rows[i].nr == o->hist_nr)
				xb_sc_merge(&hist, &rows[i].st);
		fputc('\n', o->out);
		xb_hist_print(o->out, hist.hist, XB_HIST_SLOTS, "ns");
	}
	fflush(o->out);
	free(rows);
	return 0;
}

int cmd_syscalls(int argc, char **argv)
{
	struct opts o = { .hist_nr = -1 };
	struct syscalls_bpf *skel;
	char path[PATH_MAX];
	struct run_as as = { 0 };
	int go_fd = -1, err_fd = -1;
	int e = 0, rc, err, nreports = 0, status = 0;
	bool child_done = false, just_reported;
	double t0, t1, next_report, win_start;
	char *jbuf = NULL;
	size_t jlen = 0;
	pid_t pid = 0;
	__u8 one = 1;
	__u32 tgid;
	ssize_t n;

	rc = parse_args(argc, argv, &o);
	if (rc)
		return rc;
	rc = xb_check_env();
	if (rc)
		return rc;

	if (o.mode == MODE_CMD && resolve_cmd(o.cmd[0], path, sizeof(path))) {
		xb_err("cannot run '%s': %s", o.cmd[0], strerror(errno));
		return 127;
	}
	if (o.mode == MODE_CMD) {
		rc = resolve_user(o.user, &as);
		if (rc)
			return rc;
	}
	if (o.mode == MODE_PID && !pid_alive(o.pid)) {
		xb_err("no such process: %d", o.pid);
		return XB_EXIT_USAGE;
	}
	/* /proc/TID exists for any thread, but only a tgid ever matches */
	if (o.mode == MODE_PID) {
		pid_t tgid = tgid_of(o.pid);

		if (tgid > 0 && tgid != o.pid) {
			xb_err("%d is a thread of process %d; use -p %d",
			       o.pid, tgid, tgid);
			return XB_EXIT_USAGE;
		}
	}

	o.out = o.mode == MODE_CMD ? stderr : stdout;
	if (o.out_path) {
		/* close-on-exec: the traced command must not inherit it */
		o.out = fopen(o.out_path, "we");
		if (!o.out) {
			xb_err("cannot open '%s': %s", o.out_path, strerror(errno));
			return XB_EXIT_USAGE;
		}
	}

	/*
	 * JSON of a command: keep it until the command has ended, so that it
	 * never gets in between the command's own output on stdout.
	 */
	if (o.json && o.mode == MODE_CMD && !o.out_path)
		o.out = open_memstream(&jbuf, &jlen);
	if (!o.out) {
		xb_err("cannot buffer the output: %s", strerror(errno));
		return XB_EXIT_ENV;
	}

	libbpf_set_print(xb_libbpf_print);
	xb_install_stop_handlers();

	skel = syscalls_bpf__open();
	if (!skel) {
		xb_err("cannot open BPF object: %s", strerror(errno));
		rc = XB_EXIT_ENV;
		goto out;
	}
	skel->rodata->follow = o.mode == MODE_CMD || o.follow;
	skel->rodata->trace_all = o.mode == MODE_ALL;
	skel->rodata->targ_tgid = o.pid;
	skel->rodata->self_tgid = getpid();
	skel->rodata->per_thread = o.per_thread;
	if (!o.per_thread)
		bpf_map__set_max_entries(skel->maps.tstats, 1);

	err = syscalls_bpf__load(skel);
	if (err) {
		xb_err("cannot load BPF programs: %s", strerror(-err));
		rc = XB_EXIT_ENV;
		goto out;
	}

	if (o.mode == MODE_CMD) {
		pid = spawn(path, o.cmd, &as, &go_fd, &err_fd);
		if (pid < 0) {
			rc = XB_EXIT_ENV;
			goto out;
		}
		o.pid = pid;
	}

	err = 0;
	if (o.mode == MODE_CMD || o.follow) {
		tgid = o.pid;
		err = bpf_map_update_elem(bpf_map__fd(skel->maps.tracked),
					  &tgid, &one, BPF_ANY);
	}
	if (!err)
		err = syscalls_bpf__attach(skel);
	if (err) {
		xb_err("cannot attach BPF programs: %s", strerror(-err));
		if (pid) {
			kill(pid, SIGKILL);
			waitpid(pid, NULL, 0);
			child_done = true;
		}
		rc = XB_EXIT_ENV;
		goto out;
	}

	t0 = xb_now_sec();
	win_start = t0;
	next_report = t0 + o.interval;

	if (o.mode == MODE_CMD) {
		if (write(go_fd, "x", 1) != 1)
			xb_err("cannot start command: %s", strerror(errno));
		close(go_fd);

		n = read(err_fd, &e, sizeof(e));
		close(err_fd);
		if (n == (ssize_t)sizeof(e)) {
			waitpid(pid, NULL, 0);
			child_done = true;
			xb_err("cannot run '%s': %s", o.cmd[0], strerror(e));
			rc = 127;
			goto out;
		}
	} else {
		fprintf(stderr, "Tracing %s ... Hit Ctrl-C to end.\n",
			o.mode == MODE_ALL ? "all processes" : "the process");
	}

	just_reported = false;
	while (!xb_stop_sig) {
		double now;

		if (o.mode == MODE_CMD) {
			pid_t r = waitpid(pid, &status, WNOHANG);

			if (r == pid || (r < 0 && errno != EINTR)) {
				child_done = true;
				break;
			}
		} else if (!pid_alive(o.pid) && o.mode == MODE_PID) {
			break;
		}

		now = xb_now_sec();
		if (o.interval && now >= next_report) {
			if (report(skel, &o, true, &nreports, now - win_start)) {
				rc = XB_EXIT_ENV;
				goto out;
			}
			win_start = now;
			next_report += o.interval;
			just_reported = true;
		}
		if (o.duration && now - t0 >= o.duration)
			break;
		xb_sleep_ms(POLL_MS);
		/* calls made during the sleep belong to the final report */
		just_reported = false;
	}
	t1 = xb_now_sec();

	fprintf(stderr, "Traced %s for %.2f s.\n",
		o.mode == MODE_CMD ? o.cmd[0] :
		o.mode == MODE_PID ? "the process" : "all processes",
		t1 - t0);
	if (child_done && WIFEXITED(status) && WEXITSTATUS(status))
		fprintf(stderr, "Command exited with status %d\n",
			WEXITSTATUS(status));
	else if (child_done && WIFSIGNALED(status))
		fprintf(stderr, "Command killed by signal %d\n",
			WTERMSIG(status));
	if (!just_reported &&
	    report(skel, &o, false, &nreports, t1 - win_start)) {
		rc = XB_EXIT_ENV;
		goto out;
	}

	if (o.debug_maps) {
		fprintf(stderr, "tracked entries: %d\n",
			count_keys(bpf_map__fd(skel->maps.tracked)));
	}

	rc = xb_stop_sig ? 128 + xb_stop_sig : XB_EXIT_OK;
out:
	/* every path after spawn(), a failed report included */
	if (o.mode == MODE_CMD && pid > 0 && !child_done)
		stop_child(pid);
	syscalls_bpf__destroy(skel);
	if (jbuf) {
		fclose(o.out);
		fwrite(jbuf, 1, jlen, stdout);
		free(jbuf);
		o.out = stdout;
	}
	/* a full disk or a closed pipe must not look like success */
	if ((fflush(o.out) || ferror(o.out)) && !rc) {
		xb_err("cannot write the results: %s", strerror(errno ? errno : EIO));
		rc = XB_EXIT_ENV;
	}
	if (o.out_path && fclose(o.out) && !rc) {
		xb_err("cannot write '%s': %s", o.out_path, strerror(errno));
		rc = XB_EXIT_ENV;
	}
	return rc;
}
