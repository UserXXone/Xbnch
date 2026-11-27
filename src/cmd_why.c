// SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
/* xbnch why: sample the whole system and say what it is waiting for. */
#include <errno.h>
#include <getopt.h>
#include <limits.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <bpf/bpf.h>
#include <bpf/libbpf.h>

#include "common.h"
#include "bpf/why.h"
#include "why.skel.h"

#define OPT_TOP		1000
#define OPT_RAW		1001
#define OPT_DEBUG_MAPS	1002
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
	const char *out_path;
	FILE *out;
};

static void usage(FILE *f)
{
	fprintf(f,
		"Usage: xbnch why [-d SECONDS] [--top N] [-o FILE]\n"
		"\n"
		"Sample the whole system and report which processes waited for\n"
		"a CPU, for I/O or for memory, and which ones used the most.\n"
		"\n"
		"Options:\n"
		"  -d SECONDS   sampling window (default: 10)\n"
		"  --top N      rows per table (default: 5)\n"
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
			if (*optarg == '\0' || *end != '\0' || top <= 0 ||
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

static int print_raw(struct why_bpf *skel, FILE *f)
{
	int fd = bpf_map__fd(skel->maps.procs);
	struct xb_why_proc p;
	__u32 key, next;
	void *prev = NULL;

	fprintf(f, "PID COMM CPU_NS RUNQ_NS DSTATE_NS RECLAIM_NS READ_BYTES WRITE_BYTES\n");
	while (!bpf_map_get_next_key(fd, prev, &next)) {
		key = next;
		prev = &key;
		if (bpf_map_lookup_elem(fd, &key, &p))
			continue;
		fprintf(f, "%u %.*s %llu %llu %llu %llu %llu %llu\n", key,
			(int)sizeof(p.comm), p.comm,
			(unsigned long long)p.cpu_ns,
			(unsigned long long)p.runq_ns,
			(unsigned long long)p.dstate_ns,
			(unsigned long long)p.reclaim_ns,
			(unsigned long long)p.read_bytes,
			(unsigned long long)p.write_bytes);
	}
	return 0;
}

int cmd_why(int argc, char **argv)
{
	struct opts o = { .duration = DEFAULT_SECONDS, .top = DEFAULT_TOP };
	struct why_bpf *skel = NULL;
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
	err = why_bpf__load(skel);
	if (!err)
		err = why_bpf__attach(skel);
	if (err) {
		xb_err("cannot load BPF programs: %s", strerror(-err));
		rc = XB_EXIT_ENV;
		goto out;
	}

	fprintf(stderr, "Sampling the system for %.1f s ...\n", o.duration);

	/* open the window first: threads exiting during the snapshot count */
	skel->bss->window_start_ns = mono_ns();
	skel->bss->window_open = true;
	skel->bss->phase = PHASE_START;
	t0 = xb_now_sec();
	err = run_iter(skel);
	if (err)
		goto iter_err;

	while (!xb_stop_sig && xb_now_sec() - t0 < o.duration)
		xb_sleep_ms(POLL_MS);

	skel->bss->phase = PHASE_END;
	err = run_iter(skel);
	elapsed = xb_now_sec() - t0;
	skel->bss->window_open = false;
	if (err)
		goto iter_err;

	fprintf(stderr, "Sampled %.2f s.\n", elapsed);
	if (!skel->bss->have_runq)
		xb_err("note: this kernel has no CONFIG_SCHED_INFO, CPU wait is not measured");
	if (!skel->bss->have_io)
		xb_err("note: this kernel has no CONFIG_TASK_IO_ACCOUNTING, disk bytes are not measured");
	print_raw(skel, o.out);
	if (o.debug_maps) {
		fprintf(stderr, "blocked entries: %d\n",
			count_keys(bpf_map__fd(skel->maps.blocked)));
		fprintf(stderr, "reclaim entries: %d\n",
			count_keys(bpf_map__fd(skel->maps.reclaim)));
	}
	fflush(o.out);
	rc = xb_stop_sig ? 128 + xb_stop_sig : XB_EXIT_OK;
	goto out;

iter_err:
	xb_err("cannot run the task iterator: %s", strerror(-err));
	rc = XB_EXIT_ENV;
out:
	why_bpf__destroy(skel);
	if (o.out_path && fclose(o.out) && !rc) {
		xb_err("cannot write '%s': %s", o.out_path, strerror(errno));
		rc = XB_EXIT_ENV;
	}
	return rc;
}
