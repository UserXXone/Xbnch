// SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
/* xbnch why: sample the whole system and say what it is waiting for. */
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <getopt.h>
#include <limits.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <bpf/bpf.h>
#include <bpf/btf.h>
#include <bpf/libbpf.h>

#include "common.h"
#include "bpf/why.h"
#include "lib/fmt.h"
#include "lib/jsonout.h"
#include "lib/proc.h"
#include "lib/psi.h"
#include "lib/verdict.h"
#include "lib/whyreport.h"
#include "why.skel.h"

#define OPT_TOP		1000
#define OPT_RAW		1001
#define OPT_DEBUG_MAPS	1002
#define OPT_NO_PSI	1003
#define OPT_JSON	1004
#define DEFAULT_SECONDS	10.0
#define DEFAULT_TOP	5
#define POLL_MS		50

#define PHASE_START	1
#define PHASE_END	2

struct opts {
	double duration;
	int top;
	bool raw;		/* hidden: plain numbers, for tests */
	bool debug_maps;	/* hidden: print map sizes, for tests */
	bool no_psi;		/* hidden: act as if PSI were missing */
	bool json;		/* --json */
	const char *out_path;
	FILE *out;
};

static void usage(FILE *f)
{
	fprintf(f,
		"Usage: xbnch why [-d SECONDS] [--top N] [--json] [-o FILE]\n"
		"\n"
		"Sample the whole system and report which processes waited for\n"
		"a CPU, for I/O or for memory, and which ones used the most.\n"
		"\n"
		"Options:\n"
		"  -d SECONDS   sampling window (default: 10)\n"
		"  --top N      rows per table (default: 5, 0: all)\n"
		"  --json       write the report as JSON (docs/json.md)\n"
		"  -o FILE      write the report to FILE\n"
		"  -h, --help   show this help\n"
		"\n"
		"Ctrl+C ends the window early and reports what was sampled.\n");
}

static int parse_args(int argc, char **argv, struct opts *o)
{
	static const struct option longopts[] = {
		{ "help", no_argument, NULL, 'h' },
		{ "top", required_argument, NULL, OPT_TOP },
		{ "raw", no_argument, NULL, OPT_RAW },
		{ "debug-maps", no_argument, NULL, OPT_DEBUG_MAPS },
		{ "no-psi", no_argument, NULL, OPT_NO_PSI },
		{ "json", no_argument, NULL, OPT_JSON },
		{ NULL, 0, NULL, 0 },
	};
	char *end;
	long top;
	int c, rc;

	optind = 1;
	while ((c = getopt_long(argc, argv, "+hd:o:", longopts, NULL)) != -1) {
		switch (c) {
		case 'h':
			usage(stdout);
			exit(XB_EXIT_OK);
		case 'd':
			rc = xb_parse_seconds(optarg, &o->duration);
			if (rc)
				return rc;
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
		case OPT_RAW:
			o->raw = true;
			break;
		case OPT_DEBUG_MAPS:
			o->debug_maps = true;
			break;
		case OPT_NO_PSI:
			o->no_psi = true;
			break;
		case OPT_JSON:
			o->json = true;
			break;
		default:
			usage(stderr);
			return XB_EXIT_USAGE;
		}
	}
	if (optind < argc) {
		xb_err("unexpected argument '%s'", argv[optind]);
		return XB_EXIT_USAGE;
	}
	return XB_EXIT_OK;
}

static __u64 mono_ns(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000000000ULL + ts.tv_nsec;
}

/* Run the task iterator once over all tasks. */
static int run_iter(struct why_bpf *skel)
{
	char buf[64];
	ssize_t n;
	int fd;

	fd = bpf_iter_create(bpf_link__fd(skel->links.snapshot));
	if (fd < 0)
		return -errno;
	while ((n = read(fd, buf, sizeof(buf))) > 0)
		;
	close(fd);
	return n < 0 ? -errno : 0;
}

static int count_keys(int fd)
{
	__u32 key, next;
	void *prev = NULL;
	int n = 0;

	while (!bpf_map_get_next_key(fd, prev, &next)) {
		key = next;
		prev = &key;
		n++;
	}
	return n;
}

/* Whether the running kernel's BTF has function @name (fentry target). */
static bool kernel_has_func(const char *name)
{
	struct btf *btf = btf__load_vmlinux_btf();
	bool found;

	if (!btf)
		return false;
	found = btf__find_by_name_kind(btf, name, BTF_KIND_FUNC) > 0;
	btf__free(btf);
	return found;
}

/*
 * Attach @prog, which may fail on some kernels (fentry needs ftrace),
 * without libbpf's warnings. Returns whether it is attached.
 */
static bool attach_optional(struct bpf_program *prog, struct bpf_link **link)
{
	libbpf_set_print(NULL);
	*link = bpf_program__attach(prog);
	libbpf_set_print(xb_libbpf_print);
	return *link != NULL;
}

static __u64 page_size(void)
{
	long sz = sysconf(_SC_PAGESIZE);

	return sz > 0 ? sz : 4096;
}

static int print_raw(struct why_bpf *skel, FILE *f)
{
	int fd = bpf_map__fd(skel->maps.procs);
	struct xb_why_proc p;
	char name[sizeof(p.comm) + 1];
	__u32 key, next;
	void *prev = NULL;
	size_t i;

	fprintf(f, "PID COMM CPU_NS RUNQ_NS DSTATE_NS RECLAIM_NS READ_BYTES WRITE_BYTES IOWAIT_NS EXIT_RSS_GROWTH\n");
	while (!bpf_map_get_next_key(fd, prev, &next)) {
		key = next;
		prev = &key;
		if (bpf_map_lookup_elem(fd, &key, &p))
			continue;
		/* one word, for awk */
		xb_fmt_name(p.comm, sizeof(p.comm), name, sizeof(name));
		for (i = 0; name[i]; i++)
			if (name[i] == ' ')
				name[i] = '?';
		fprintf(f, "%u %s %llu %llu %llu %llu %llu %llu %llu %llu\n", key,
			name,
			(unsigned long long)p.cpu_ns,
			(unsigned long long)p.runq_ns,
			(unsigned long long)p.dstate_ns,
			(unsigned long long)p.reclaim_ns,
			(unsigned long long)p.read_bytes,
			(unsigned long long)p.write_bytes,
			(unsigned long long)p.iowait_ns,
			(unsigned long long)p.exit_rss_growth * page_size());
	}
	return 0;
}

/* Resident size of every process, sorted by pid. */
struct rss_entry {
	pid_t pid;
	__u64 rss;
};

struct rss_snap {
	struct rss_entry *v;
	size_t n, cap;
};

static int cmp_rss(const void *a, const void *b)
{
	const struct rss_entry *x = a, *y = b;

	return (x->pid > y->pid) - (x->pid < y->pid);
}

static int rss_scan(struct rss_snap *s)
{
	struct dirent *de;
	struct rss_entry e;
	DIR *d;

	s->n = 0;
	d = opendir("/proc");
	if (!d)
		return -errno;
	while ((de = readdir(d))) {
		if (!isdigit((unsigned char)de->d_name[0]))
			continue;
		e.pid = atoi(de->d_name);
		if (xb_proc_rss(e.pid, &e.rss))
			continue;	/* exited meanwhile */
		if (s->n == s->cap) {
			size_t cap = s->cap ? 2 * s->cap : 1024;
			void *v = realloc(s->v, cap * sizeof(*s->v));

			if (!v) {
				closedir(d);
				return -ENOMEM;
			}
			s->v = v;
			s->cap = cap;
		}
		s->v[s->n++] = e;
	}
	closedir(d);
	qsort(s->v, s->n, sizeof(*s->v), cmp_rss);
	return 0;
}

static bool rss_find(const struct rss_snap *s, pid_t pid, __u64 *rss)
{
	struct rss_entry key = { .pid = pid }, *e;

	e = s->n ? bsearch(&key, s->v, s->n, sizeof(*s->v), cmp_rss) : NULL;
	if (e)
		*rss = e->rss;
	return e;
}

static int cmp_row_pid(const void *a, const void *b)
{
	const struct xb_why_row *x = a, *y = b;

	return (x->pid > y->pid) - (x->pid < y->pid);
}

/*
 * One row per process seen by BPF, with its RSS growth and its parent's
 * name. RSS growth: /proc at both ends for processes alive at the end;
 * peak growth measured in BPF for processes that started and ended inside
 * the window; unknown (0) for processes that ended but started before.
 */
static int collect(struct why_bpf *skel, const struct rss_snap *r0,
		   const struct rss_snap *r1, struct xb_why_row **out,
		   size_t *nout)
{
	int fd = bpf_map__fd(skel->maps.procs);
	struct xb_why_row *rows = NULL, *r, *parent, key_row;
	size_t n = 0, cap = 0, i;
	__u64 start, end;
	__u32 key, next;
	void *prev = NULL;

	while (!bpf_map_get_next_key(fd, prev, &next)) {
		key = next;
		prev = &key;
		if (n == cap) {
			size_t ncap = cap ? 2 * cap : 1024;
			void *v = realloc(rows, ncap * sizeof(*rows));

			if (!v) {
				free(rows);
				return -ENOMEM;
			}
			rows = v;
			cap = ncap;
		}
		r = &rows[n];
		memset(r, 0, sizeof(*r));
		if (bpf_map_lookup_elem(fd, &key, &r->st))
			continue;
		r->pid = key;
		if (rss_find(r1, key, &end)) {
			if (!rss_find(r0, key, &start))
				start = 0;
			r->rss_growth = (__s64)(end - start);
		} else if (r->st.exit_rss_growth) {
			r->rss_growth = (__s64)(r->st.exit_rss_growth *
						page_size());
		}
		n++;
	}

	qsort(rows, n, sizeof(*rows), cmp_row_pid);
	for (i = 0; i < n; i++) {
		r = &rows[i];
		if (!r->st.ppid)
			continue;
		key_row.pid = r->st.ppid;
		key_row.st.ppid = 0;
		parent = bsearch(&key_row, rows, n, sizeof(*rows), cmp_row_pid);
		if (parent)
			memcpy(r->pcomm, parent->st.comm, sizeof(r->pcomm));
		else
			xb_proc_comm(r->st.ppid, r->pcomm, sizeof(r->pcomm));
	}
	*out = rows;
	*nout = n;
	return 0;
}

static __u64 dropped_updates(struct why_bpf *skel)
{
	int ncpus = libbpf_num_possible_cpus();
	struct xb_why_totals *t;
	__u64 sum = 0;
	__u32 key = 0;
	int i;

	if (ncpus <= 0)
		return 0;
	t = calloc(ncpus, sizeof(*t));
	if (!t)
		return 0;
	if (!bpf_map_lookup_elem(bpf_map__fd(skel->maps.totals), &key, t))
		for (i = 0; i < ncpus; i++)
			sum += t[i].dropped;
	free(t);
	return sum;
}

static int report(struct why_bpf *skel, const struct opts *o, double elapsed,
		  bool psi_ok, const __u64 *psi0, const __u64 *psi1,
		  const struct rss_snap *r0, const struct rss_snap *r1)
{
	struct xb_why_input in = {
		.window_s = elapsed,
		.ncpus = sysconf(_SC_NPROCESSORS_ONLN),
		.psi_ok = psi_ok,
	};
	struct xb_why_row *rows;
	struct xb_verdict v;
	size_t n;
	__u64 lost;
	int i, err;

	err = collect(skel, r0, r1, &rows, &n);
	if (err)
		return err;
	for (i = 0; psi_ok && i < XB_RES_NR; i++) {
		double pct = (psi1[i] - psi0[i]) / (elapsed * 1e6) * 100;

		in.psi_some_pct[i] = pct > 100 ? 100 : pct;
	}
	in.rows = rows;
	in.nrows = n;
	lost = dropped_updates(skel);
	if (lost)
		xb_err("warning: process table full, %llu updates lost",
		       (unsigned long long)lost);

	xb_verdict(&in, &v);
	if (o->json) {
		json_writer_t *w = jsonw_new(o->out);

		if (!w) {
			free(rows);
			return -ENOMEM;
		}
		xb_json_begin(w, "why", XBNCH_VERSION, (__u64)(elapsed * 1e9));
		err = xb_json_why(w, &v, rows, n, o->top, in.psi_some_pct,
				  psi_ok, lost);
		jsonw_end_object(w);
		jsonw_destroy(&w);
	} else {
		xb_why_print(o->out, &v, rows, n, o->top, psi_ok);
	}
	free(rows);
	return err;
}

int cmd_why(int argc, char **argv)
{
	struct opts o = { .duration = DEFAULT_SECONDS, .top = DEFAULT_TOP };
	struct why_bpf *skel = NULL;
	struct rss_snap rss0 = { 0 }, rss1 = { 0 };
	__u64 psi0[XB_RES_NR], psi1[XB_RES_NR];
	bool psi_ok, exit_rss;
	double t0, elapsed;
	int rc, err;

	rc = parse_args(argc, argv, &o);
	if (rc)
		return rc;
	rc = xb_check_env();
	if (rc)
		return rc;

	o.out = stdout;
	if (o.out_path) {
		o.out = fopen(o.out_path, "we");
		if (!o.out) {
			xb_err("cannot open '%s': %s", o.out_path, strerror(errno));
			return XB_EXIT_USAGE;
		}
	}

	libbpf_set_print(xb_libbpf_print);
	xb_install_stop_handlers();

	skel = why_bpf__open();
	if (!skel) {
		xb_err("cannot open BPF object: %s", strerror(errno));
		rc = XB_EXIT_ENV;
		goto out;
	}
	skel->rodata->self_tgid = getpid();
	exit_rss = kernel_has_func("taskstats_exit");
	bpf_program__set_autoload(skel->progs.handle_group_exit, exit_rss);
	bpf_program__set_autoattach(skel->progs.handle_group_exit, false);
	err = why_bpf__load(skel);
	if (!err)
		err = why_bpf__attach(skel);
	if (err) {
		xb_err("cannot load BPF programs: %s", strerror(-err));
		rc = XB_EXIT_ENV;
		goto out;
	}
	if (exit_rss)
		exit_rss = attach_optional(skel->progs.handle_group_exit,
					   &skel->links.handle_group_exit);

	fprintf(stderr, "Sampling the system for %.1f s ...\n", o.duration);

	err = rss_scan(&rss0);
	if (err)
		goto proc_err;

	/*
	 * Open the window first: threads exiting during the snapshot count.
	 * PSI is read right at both ends, so its delta covers "elapsed".
	 */
	skel->bss->window_start_ns = mono_ns();
	skel->bss->window_open = true;
	skel->bss->phase = PHASE_START;
	psi_ok = !o.no_psi && !xb_psi_read(psi0);
	t0 = xb_now_sec();
	err = run_iter(skel);
	if (err)
		goto iter_err;

	while (!xb_stop_sig && xb_now_sec() - t0 < o.duration)
		xb_sleep_ms(POLL_MS);

	skel->bss->phase = PHASE_END;
	err = run_iter(skel);
	psi_ok = psi_ok && !xb_psi_read(psi1);
	elapsed = xb_now_sec() - t0;
	skel->bss->window_open = false;
	if (err)
		goto iter_err;
	err = rss_scan(&rss1);
	if (err)
		goto proc_err;

	fprintf(stderr, "Sampled %.2f s.\n", elapsed);
	if (!skel->bss->have_runq)
		xb_err("note: this kernel has no CONFIG_SCHED_INFO, CPU wait is not measured");
	if (!skel->bss->have_io)
		xb_err("note: this kernel has no CONFIG_TASK_IO_ACCOUNTING, disk bytes are not measured");
	if (!exit_rss)
		xb_err("note: cannot trace taskstats_exit() (needs CONFIG_TASKSTATS and CONFIG_FUNCTION_TRACER), RSS growth of processes that end inside the window is not measured");
	if (o.raw) {
		print_raw(skel, o.out);
	} else {
		err = report(skel, &o, elapsed, psi_ok, psi0, psi1, &rss0, &rss1);
		if (err) {
			xb_err("cannot build the report: %s", strerror(-err));
			rc = XB_EXIT_ENV;
			goto out;
		}
	}
	if (o.debug_maps) {
		fprintf(stderr, "blocked entries: %d\n",
			count_keys(bpf_map__fd(skel->maps.blocked)));
		fprintf(stderr, "reclaim entries: %d\n",
			count_keys(bpf_map__fd(skel->maps.reclaim)));
	}
	/* a full disk or a closed pipe must not look like success */
	if (fflush(o.out) || ferror(o.out)) {
		xb_err("cannot write the report: %s", strerror(errno ? errno : EIO));
		rc = XB_EXIT_ENV;
		goto out;
	}
	rc = xb_stop_sig ? 128 + xb_stop_sig : XB_EXIT_OK;
	goto out;

iter_err:
	xb_err("cannot run the task iterator: %s", strerror(-err));
	rc = XB_EXIT_ENV;
	goto out;
proc_err:
	xb_err("cannot read /proc: %s", strerror(-err));
	rc = XB_EXIT_ENV;
out:
	free(rss0.v);
	free(rss1.v);
	why_bpf__destroy(skel);
	if (o.out_path && fclose(o.out) && !rc) {
		xb_err("cannot write '%s': %s", o.out_path, strerror(errno));
		rc = XB_EXIT_ENV;
	}
	return rc;
}
