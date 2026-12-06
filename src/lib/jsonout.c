// SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "lib/jsonout.h"
#include "lib/syscall_names.h"
#include "lib/whyreport.h"

#define JSON_STR_MAX	4096

/*
 * Length of the valid UTF-8 sequence at @s (0 if invalid): the kernel gives
 * us comm strings that may hold any byte, and JSON must be valid UTF-8.
 */
static int utf8_len(const unsigned char *s)
{
	unsigned char c = s[0];

	if (c < 0x80)
		return 1;
	if (c >= 0xc2 && c <= 0xdf)
		return (s[1] & 0xc0) == 0x80 ? 2 : 0;
	if (c >= 0xe0 && c <= 0xef) {
		if ((s[1] & 0xc0) != 0x80 || (s[2] & 0xc0) != 0x80)
			return 0;
		if (c == 0xe0 && s[1] < 0xa0)
			return 0;
		if (c == 0xed && s[1] > 0x9f)
			return 0;
		return 3;
	}
	if (c >= 0xf0 && c <= 0xf4) {
		if ((s[1] & 0xc0) != 0x80 || (s[2] & 0xc0) != 0x80 ||
		    (s[3] & 0xc0) != 0x80)
			return 0;
		if (c == 0xf0 && s[1] < 0x90)
			return 0;
		if (c == 0xf4 && s[1] > 0x8f)
			return 0;
		return 4;
	}
	return 0;
}

/*
 * json_writer only escapes \t \n \r \f \b \\ and ": other control
 * characters and invalid UTF-8 would give an invalid document. So the
 * whole quoted string is built here and handed over as raw text.
 */
static void put_str(json_writer_t *w, const char *str)
{
	static const char hex[] = "0123456789abcdef";
	const unsigned char *s = (const unsigned char *)str;
	char buf[JSON_STR_MAX];
	size_t o = 0;

	buf[o++] = '"';
	while (*s && o + 8 < sizeof(buf)) {
		int len = utf8_len(s);

		if (!len) {
			buf[o++] = '?';
			s++;
		} else if (*s == '"' || *s == '\\') {
			buf[o++] = '\\';
			buf[o++] = *s++;
		} else if (*s < 0x20 || *s == 0x7f) {
			buf[o++] = '\\';
			buf[o++] = 'u';
			buf[o++] = '0';
			buf[o++] = '0';
			buf[o++] = hex[*s >> 4];
			buf[o++] = hex[*s & 0xf];
			s++;
		} else {
			memcpy(buf + o, s, len);
			o += len;
			s += len;
		}
	}
	buf[o++] = '"';
	buf[o] = '\0';
	jsonw_printf(w, "%s", buf);
}

static void field_str(json_writer_t *w, const char *name, const char *val)
{
	jsonw_name(w, name);
	put_str(w, val);
}

/* comm fields are 16 bytes and not necessarily terminated */
static void field_comm(json_writer_t *w, const char *name, const char *comm)
{
	char buf[17];

	memcpy(buf, comm, 16);
	buf[16] = '\0';
	field_str(w, name, buf);
}

void xb_json_begin(json_writer_t *w, const char *command, const char *version,
		   __u64 duration_ns)
{
	jsonw_start_object(w);
	jsonw_uint_field(w, "schema", XB_JSON_SCHEMA);
	field_str(w, "tool", "xbnch");
	field_str(w, "version", version);
	field_str(w, "command", command);
	jsonw_uint_field(w, "duration_ns", duration_ns);
}

static void write_hist(json_writer_t *w, const struct xb_sc_stat *st)
{
	int i;

	jsonw_name(w, "hist_ns");
	jsonw_start_array(w);
	for (i = 0; i < XB_HIST_SLOTS; i++) {
		/*
		 * same bounds as the text histogram: [2^(i-1), 2^i - 1] ns,
		 * the last slot open-ended (high is null)
		 */
		__u64 lo = i ? 1ULL << (i - 1) : 0;
		__u64 hi = i ? (1ULL << i) - 1 : 0;

		if (!st->hist[i])
			continue;
		jsonw_start_array(w);
		jsonw_uint(w, lo);
		if (i == XB_HIST_SLOTS - 1)
			jsonw_null(w);
		else
			jsonw_uint(w, hi);
		jsonw_uint(w, st->hist[i]);
		jsonw_end_array(w);
	}
	jsonw_end_array(w);
}

void xb_json_syscalls(json_writer_t *w, const struct xb_sc_row *rows, size_t n,
		      int top, int per_thread, int hist_nr)
{
	size_t i;
	int printed = 0;
	char buf[24];

	jsonw_name(w, "syscalls");
	jsonw_start_array(w);
	for (i = 0; i < n; i++) {
		const struct xb_sc_stat *st = &rows[i].st;

		if (!st->count)
			continue;
		if (top && printed >= top)
			break;

		jsonw_start_object(w);
		if (per_thread)
			jsonw_uint_field(w, "tid", rows[i].tid);
		field_str(w, "name", xb_syscall_name(rows[i].nr, buf, sizeof(buf)));
		if (rows[i].nr >= XB_COMPAT_BASE) {
			jsonw_uint_field(w, "nr", rows[i].nr - XB_COMPAT_BASE);
			jsonw_bool_field(w, "compat", 1);
		} else {
			jsonw_uint_field(w, "nr", rows[i].nr);
		}
		jsonw_uint_field(w, "count", st->count);
		jsonw_uint_field(w, "errors", st->errors);
		jsonw_uint_field(w, "total_ns", st->total_ns);
		jsonw_uint_field(w, "avg_ns", st->total_ns / st->count);
		jsonw_uint_field(w, "max_ns", st->max_ns);
		if (hist_nr >= 0 && rows[i].nr == (__u32)hist_nr)
			write_hist(w, st);
		jsonw_end_object(w);
		printed++;
	}
	jsonw_end_array(w);
}

static const char *res_name(int res)
{
	switch (res) {
	case XB_RES_CPU:
		return "cpu";
	case XB_RES_IO:
		return "io";
	case XB_RES_MEM:
		return "memory";
	default:
		return "none";
	}
}

static void write_row(json_writer_t *w, const struct xb_why_row *r)
{
	jsonw_start_object(w);
	jsonw_uint_field(w, "pid", r->pid);
	field_comm(w, "comm", r->st.comm);
	jsonw_uint_field(w, "ppid", r->st.ppid);
	field_comm(w, "pcomm", r->pcomm);
	jsonw_uint_field(w, "cpu_ns", r->st.cpu_ns);
	jsonw_uint_field(w, "runq_ns", r->st.runq_ns);
	jsonw_uint_field(w, "dstate_ns", r->st.dstate_ns);
	jsonw_uint_field(w, "iowait_ns", r->st.iowait_ns);
	jsonw_uint_field(w, "reclaim_ns", r->st.reclaim_ns);
	jsonw_uint_field(w, "read_bytes", r->st.read_bytes);
	jsonw_uint_field(w, "write_bytes", r->st.write_bytes);
	jsonw_int_field(w, "rss_growth_bytes", r->rss_growth);
	jsonw_end_object(w);
}

static int in_list(const struct xb_why_row *list, size_t n, __u32 pid)
{
	size_t i;

	for (i = 0; i < n; i++)
		if (list[i].pid == pid)
			return 1;
	return 0;
}

/*
 * The rows to report: the top of the WAITING table and the top of the
 * CONSUMING table, so a heavy consumer is not lost behind the waiters.
 * Returns the number of rows put into @out (room for @n).
 */
static size_t select_rows(const struct xb_why_row *rows, size_t n, int top,
			  int res, struct xb_why_row *tmp,
			  struct xb_why_row *out)
{
	size_t i, k = 0, limit = top ? (size_t)top : n;

	memcpy(tmp, rows, n * sizeof(*rows));
	xb_why_sort_consuming(tmp, n, res);
	for (i = 0; i < n && k < limit; i++)
		if (xb_why_row_consumes(&tmp[i]))
			out[k++] = tmp[i];

	xb_why_sort_waiting(tmp, n);
	for (i = 0, limit = k + limit; i < n && k < limit; i++)
		if (xb_why_row_waits(&tmp[i]) && !in_list(out, k, tmp[i].pid))
			out[k++] = tmp[i];

	xb_why_sort_waiting(out, k);
	return k;
}

int xb_json_why(json_writer_t *w, const struct xb_verdict *v,
		const struct xb_why_row *rows, size_t n, int top,
		const double psi_pct[XB_RES_NR], int psi_ok, __u64 dropped)
{
	struct xb_why_row *tmp = NULL, *out = NULL;
	size_t i, k = 0;

	/* before any output: no valid-looking document without its rows */
	if (n) {
		tmp = malloc(n * sizeof(*tmp));
		out = malloc(n * sizeof(*out));
		if (!tmp || !out) {
			free(tmp);
			free(out);
			return -ENOMEM;
		}
	}

	jsonw_name(w, "verdict");
	jsonw_start_object(w);
	field_str(w, "resource", res_name(v->res));
	field_str(w, "text", v->text);
	jsonw_name(w, "culprit");
	if (v->culprit >= 0 && (size_t)v->culprit < n) {
		const struct xb_why_row *c = &rows[v->culprit];

		jsonw_start_object(w);
		jsonw_uint_field(w, "pid", c->pid);
		field_comm(w, "comm", c->st.comm);
		jsonw_uint_field(w, "ppid", c->st.ppid);
		field_comm(w, "pcomm", c->pcomm);
		jsonw_end_object(w);
	} else {
		jsonw_null(w);
	}
	jsonw_end_object(w);

	jsonw_name(w, "psi");
	jsonw_start_object(w);
	jsonw_bool_field(w, "available", psi_ok);
	if (psi_ok && psi_pct) {
		jsonw_name(w, "some_pct");
		jsonw_start_object(w);
		jsonw_float_field_fmt(w, "cpu", "%.1f", psi_pct[XB_RES_CPU]);
		jsonw_float_field_fmt(w, "io", "%.1f", psi_pct[XB_RES_IO]);
		jsonw_float_field_fmt(w, "memory", "%.1f", psi_pct[XB_RES_MEM]);
		jsonw_end_object(w);
	}
	jsonw_end_object(w);

	jsonw_name(w, "processes");
	jsonw_start_array(w);
	if (n) {
		k = select_rows(rows, n, top, v->res, tmp, out);
		for (i = 0; i < k; i++)
			write_row(w, &out[i]);
	}
	free(tmp);
	free(out);
	jsonw_end_array(w);

	jsonw_uint_field(w, "dropped", dropped);
	return 0;
}
