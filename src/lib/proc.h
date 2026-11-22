/* SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause */
/* Small /proc/<pid> readers. */
#ifndef XBNCH_LIB_PROC_H
#define XBNCH_LIB_PROC_H

#include <stddef.h>
#include <sys/types.h>
#include <linux/types.h>

/* Resident set size in bytes from the text of /proc/<pid>/statm. 0 or -1. */
int xb_statm_parse_rss(const char *text, long page_size, __u64 *bytes);

/* Same, reading /proc/<pid>/statm. -1 if the process is gone. */
int xb_proc_rss(pid_t pid, __u64 *bytes);

/* Process name from /proc/<pid>/comm, without the newline. -1 if gone. */
int xb_proc_comm(pid_t pid, char *buf, size_t len);

#endif /* XBNCH_LIB_PROC_H */
