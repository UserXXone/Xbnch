/* SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause */
/* Human-readable sizes. */
#ifndef XBNCH_LIB_FMT_H
#define XBNCH_LIB_FMT_H

#include <stddef.h>
#include <linux/types.h>

/* "0 B", "1023 B", "1.0 KiB", "5.0 GiB". Returns buf. */
const char *xb_fmt_bytes(__u64 v, char *buf, size_t len);

/* Signed, with a sign: "+12.0 MiB", "-3.0 MiB", "0 B". Returns buf. */
const char *xb_fmt_growth(__s64 v, char *buf, size_t len);

/*
 * A process name (at most @max bytes, not necessarily terminated) safe
 * for a terminal: control characters, which anyone can put in their own
 * comm, become '?'. Returns buf.
 */
const char *xb_fmt_name(const char *name, size_t max, char *buf, size_t len);

#endif /* XBNCH_LIB_FMT_H */
