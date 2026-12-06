// SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
#include <stdlib.h>

#include "test.h"
#include "lib/jsonout.h"

#define BEGIN_SC	"{\"schema\":1,\"tool\":\"xbnch\",\"version\":\"0.1.0\"," \
			"\"command\":\"syscalls\",\"duration_ns\":2000000000,"

static char *out;
static size_t out_len;
static FILE *outf;
static json_writer_t *w;

static void cap_start(void)
{
	free(out);
	out = NULL;
	outf = open_memstream(&out, &out_len);
	w = jsonw_new(outf);
}

static const char *cap_end(void)
{
	jsonw_destroy(&w);	/* ends the document with a newline */
	fclose(outf);
	if (out_len && out[out_len - 1] == '\n')
		out[out_len - 1] = '\0';
	return out;
}

static void sc_row(struct xb_sc_row *r, __u32 nr, __u64 count)
{
	memset(r, 0, sizeof(*r));
	r->nr = nr;
	r->st.count = count;
}

/* The output must be valid JSON, as far as python's parser can tell. */
static void check_valid(const char *json)
{
	FILE *p;
	char cmd[8192];
	int rc;

	if (system("python3 -c pass > /dev/null 2>&1")) {
		printf("  (python3 missing, validity not checked)\n");
		return;
	}
	snprintf(cmd, sizeof(cmd), "python3 -I -m json.tool > /dev/null 2>&1");
	p = popen(cmd, "w");
	ASSERT_EQ_INT(p != NULL, 1);
	fputs(json, p);
	rc = pclose(p);
	ASSERT_EQ_INT(rc, 0);
}

TEST(syscalls_plain)
{
	struct xb_sc_row r[2];

	sc_row(&r[0], 0, 10);
	r[0].st.errors = 1;
	r[0].st.total_ns = 1000;
	r[0].st.max_ns = 300;
	sc_row(&r[1], 1, 0);	/* no calls: skipped */

	cap_start();
	xb_json_begin(w, "syscalls", "0.1.0", 2000000000ULL);
	xb_json_syscalls(w, r, 2, 0, 0, -1);
	jsonw_uint_field(w, "dropped", 0);
	jsonw_end_object(w);
	ASSERT_EQ_STR(cap_end(),
		BEGIN_SC "\"syscalls\":[{\"name\":\"read\",\"nr\":0,\"count\":10,"
		"\"errors\":1,\"total_ns\":1000,\"avg_ns\":100,\"max_ns\":300}],"
		"\"dropped\":0}");
}

TEST(syscalls_per_thread_has_tid)
{
	struct xb_sc_row r;

	sc_row(&r, 1, 2);
	r.tid = 77;
	r.st.total_ns = 10;
	r.st.max_ns = 6;

	cap_start();
	xb_json_syscalls(w, &r, 1, 0, 1, -1);
	ASSERT_EQ_STR(cap_end(),
		"\"syscalls\":[{\"tid\":77,\"name\":\"write\",\"nr\":1,\"count\":2,"
		"\"errors\":0,\"total_ns\":10,\"avg_ns\":5,\"max_ns\":6}]");
}

TEST(syscalls_hist_only_for_the_chosen_syscall)
{
	struct xb_sc_row r[2];

	sc_row(&r[0], 0, 5);
	r[0].st.hist[3] = 4;	/* 4..7 ns */
	r[0].st.hist[5] = 1;	/* 16..31 ns */
	r[0].st.hist[XB_HIST_SLOTS - 1] = 2;	/* 2^30 ns and longer */
	sc_row(&r[1], 1, 1);
	r[1].st.hist[2] = 1;

	cap_start();
	xb_json_syscalls(w, r, 2, 0, 0, 0);
	ASSERT_EQ_STR(cap_end(),
		"\"syscalls\":[{\"name\":\"read\",\"nr\":0,\"count\":5,\"errors\":0,"
		"\"total_ns\":0,\"avg_ns\":0,\"max_ns\":0,"
		"\"hist_ns\":[[4,7,4],[16,31,1],[1073741824,null,2]]},"
		"{\"name\":\"write\",\"nr\":1,\"count\":1,\"errors\":0,"
		"\"total_ns\":0,\"avg_ns\":0,\"max_ns\":0}]");
}

TEST(syscalls_top_limits_the_rows)
{
	struct xb_sc_row r[3];

	sc_row(&r[0], 0, 3);
	sc_row(&r[1], 1, 2);
	sc_row(&r[2], 2, 1);

	cap_start();
	xb_json_syscalls(w, r, 3, 2, 0, -1);
	cap_end();
	ASSERT_EQ_INT(strstr(out, "\"nr\":1") != NULL, 1);
	ASSERT_EQ_INT(strstr(out, "\"nr\":2") == NULL, 1);
}

static void why_row(struct xb_why_row *r, __u32 pid, const char *comm,
		    __u32 ppid, const char *pcomm)
{
	memset(r, 0, sizeof(*r));
	r->pid = pid;
	r->st.ppid = ppid;
	snprintf(r->st.comm, sizeof(r->st.comm), "%s", comm);
	snprintf(r->pcomm, sizeof(r->pcomm), "%s", pcomm);
}

TEST(why_cpu_verdict)
{
	struct xb_why_row r;
	struct xb_verdict v = { .res = XB_RES_CPU, .culprit = 0 };
	double psi[XB_RES_NR] = { 62.0, 0.0, 0.5 };

	snprintf(v.text, sizeof(v.text), "CPU contention: example.");
	why_row(&r, 4302, "cc1", 4211, "make");
	r.st.cpu_ns = 9800000000ULL;
	r.st.read_bytes = 1258291;
	r.st.write_bytes = 422000;
	r.rss_growth = 12 << 20;

	cap_start();
	jsonw_start_object(w);
	xb_json_why(w, &v, &r, 1, 5, psi, 1, 0);
	jsonw_end_object(w);
	ASSERT_EQ_STR(cap_end(),
		"{\"verdict\":{\"resource\":\"cpu\",\"text\":\"CPU contention: "
		"example.\",\"culprit\":{\"pid\":4302,\"comm\":\"cc1\",\"ppid\":4211,"
		"\"pcomm\":\"make\"}},\"psi\":{\"available\":true,\"some_pct\":"
		"{\"cpu\":62.0,\"io\":0.0,\"memory\":0.5}},\"processes\":[{\"pid\":4302,"
		"\"comm\":\"cc1\",\"ppid\":4211,\"pcomm\":\"make\",\"cpu_ns\":9800000000,"
		"\"runq_ns\":0,\"dstate_ns\":0,\"iowait_ns\":0,\"reclaim_ns\":0,\"read_bytes\":1258291,"
		"\"write_bytes\":422000,\"rss_growth_bytes\":12582912}],\"dropped\":0}");
}

TEST(why_without_psi_has_no_percentages)
{
	struct xb_why_row r;
	struct xb_verdict v = { .res = -1, .culprit = -1 };

	snprintf(v.text, sizeof(v.text), "No significant bottleneck found.");
	why_row(&r, 1, "init", 0, "");
	r.st.cpu_ns = 5;
	r.rss_growth = -3;

	cap_start();
	jsonw_start_object(w);
	xb_json_why(w, &v, &r, 1, 5, NULL, 0, 7);
	jsonw_end_object(w);
	ASSERT_EQ_STR(cap_end(),
		"{\"verdict\":{\"resource\":\"none\",\"text\":\"No significant "
		"bottleneck found.\",\"culprit\":null},\"psi\":{\"available\":false},"
		"\"processes\":[{\"pid\":1,\"comm\":\"init\",\"ppid\":0,\"pcomm\":\"\","
		"\"cpu_ns\":5,\"runq_ns\":0,\"dstate_ns\":0,\"iowait_ns\":0,\"reclaim_ns\":0,"
		"\"read_bytes\":0,\"write_bytes\":0,\"rss_growth_bytes\":-3}],"
		"\"dropped\":7}");
}

TEST(why_top_keeps_the_top_waiter_and_the_top_consumer)
{
	struct xb_why_row r[3];
	struct xb_verdict v = { .res = XB_RES_CPU, .culprit = -1 };

	why_row(&r[0], 10, "victim", 1, "init");
	r[0].st.runq_ns = 5000000000ULL;
	why_row(&r[1], 20, "hog", 1, "init");
	r[1].st.cpu_ns = 9000000000ULL;
	why_row(&r[2], 30, "small", 1, "init");
	r[2].st.runq_ns = 1000;
	r[2].st.cpu_ns = 1000;

	cap_start();
	jsonw_start_object(w);
	xb_json_why(w, &v, r, 3, 1, NULL, 0, 0);
	jsonw_end_object(w);
	cap_end();
	ASSERT_EQ_INT(strstr(out, "\"pid\":10,") != NULL, 1);
	ASSERT_EQ_INT(strstr(out, "\"pid\":20,") != NULL, 1);
	ASSERT_EQ_INT(strstr(out, "\"pid\":30,") == NULL, 1);
	/* WAITING order: the waiter first */
	ASSERT_EQ_INT(strstr(out, "\"pid\":10,") < strstr(out, "\"pid\":20,"), 1);
}

TEST(why_rows_without_activity_are_left_out)
{
	struct xb_why_row r[2];
	struct xb_verdict v = { .res = -1, .culprit = -1 };

	why_row(&r[0], 1, "idle", 0, "");
	why_row(&r[1], 2, "busy", 0, "");
	r[1].st.cpu_ns = 1;

	cap_start();
	jsonw_start_object(w);
	xb_json_why(w, &v, r, 2, 0, NULL, 0, 0);
	jsonw_end_object(w);
	cap_end();
	ASSERT_EQ_INT(strstr(out, "\"pid\":1,") == NULL, 1);
	ASSERT_EQ_INT(strstr(out, "\"pid\":2,") != NULL, 1);
}

TEST(strings_from_the_kernel_are_escaped_and_valid)
{
	struct xb_why_row r;
	struct xb_verdict v = { .res = -1, .culprit = 0 };

	why_row(&r, 9, "", 1, "");
	/* quote, backslash, newline, a control byte, invalid UTF-8, ş */
	memcpy(r.st.comm, "a\"b\\c\n\x01\xff\xc5\x9f", 10);
	r.st.cpu_ns = 1;
	snprintf(v.text, sizeof(v.text), "tab\there \"quoted\" \x7f");

	cap_start();
	jsonw_start_object(w);
	xb_json_why(w, &v, &r, 1, 0, NULL, 0, 0);
	jsonw_end_object(w);
	cap_end();
	ASSERT_EQ_INT(strstr(out, "\"comm\":\"a\\\"b\\\\c\\u000a\\u0001?\xc5\x9f\"")
		      != NULL, 1);
	ASSERT_EQ_INT(strstr(out, "\"text\":\"tab\\u0009here \\\"quoted\\\" "
			    "\\u007f\"") != NULL, 1);
	check_valid(out);
}

TEST(comm_without_terminator_is_cut_at_16_bytes)
{
	struct xb_why_row r;
	struct xb_verdict v = { .res = -1, .culprit = -1 };

	why_row(&r, 9, "", 1, "");
	memcpy(r.st.comm, "0123456789abcdef", 16);	/* no NUL */
	r.st.cpu_ns = 1;

	cap_start();
	jsonw_start_object(w);
	xb_json_why(w, &v, &r, 1, 0, NULL, 0, 0);
	jsonw_end_object(w);
	cap_end();
	ASSERT_EQ_INT(strstr(out, "\"comm\":\"0123456789abcdef\",") != NULL, 1);
}

int main(void)
{
	RUN_TESTS();
}
