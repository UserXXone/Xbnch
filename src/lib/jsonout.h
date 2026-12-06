/* SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause */
/* JSON output of "xbnch syscalls" and "xbnch why", schema version 1. */
#ifndef XBNCH_LIB_JSONOUT_H
#define XBNCH_LIB_JSONOUT_H

#include <stddef.h>
#include <linux/types.h>

#include "lib/json_writer.h"
#include "lib/psi.h"
#include "lib/sctable.h"
#include "lib/verdict.h"

#define XB_JSON_SCHEMA	1

/*
 * Open the top-level object and write schema, tool, version, command and
 * duration_ns. The caller adds its own members and closes the object with
 * jsonw_end_object().
 */
void xb_json_begin(json_writer_t *w, const char *command, const char *version,
		   __u64 duration_ns);

/*
 * Write the "syscalls" member from already sorted rows. Rows without calls
 * are skipped, @top limits the rows (0 = all). @per_thread adds "tid".
 * The histogram ("hist_ns") is written for the syscall number @hist_nr
 * only (-1: none).
 */
void xb_json_syscalls(json_writer_t *w, const struct xb_sc_row *rows, size_t n,
		      int top, int per_thread, int hist_nr);

/*
 * Write the "verdict", "psi", "processes" and "dropped" members. @rows must
 * be the array the verdict was computed from (v->culprit indexes it); it is
 * not modified. "processes" holds the top @top rows of the WAITING table and
 * of the CONSUMING table (0 = all), in WAITING order. @psi_pct may be NULL
 * when !@psi_ok. Returns 0, or -ENOMEM before writing anything.
 */
int xb_json_why(json_writer_t *w, const struct xb_verdict *v,
		 const struct xb_why_row *rows, size_t n, int top,
		 const double psi_pct[XB_RES_NR], int psi_ok, __u64 dropped);

#endif /* XBNCH_LIB_JSONOUT_H */
