/* SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause */
/* Pressure stall information (the pressure files under /proc). */
#ifndef XBNCH_LIB_PSI_H
#define XBNCH_LIB_PSI_H

#include <linux/types.h>

enum xb_res {
	XB_RES_CPU,
	XB_RES_IO,
	XB_RES_MEM,
	XB_RES_NR,
};

/* Parse the "some ... total=N" line (microseconds). 0, or -1 if missing. */
int xb_psi_parse_some_total(const char *text, __u64 *total_us);

/* Read the "some" totals of cpu, io and memory. -1 if any is unavailable. */
int xb_psi_read(__u64 total_us[XB_RES_NR]);

#endif /* XBNCH_LIB_PSI_H */
