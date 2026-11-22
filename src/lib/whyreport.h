/* SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause */
/* The tables printed by "xbnch why". */
#ifndef XBNCH_LIB_WHYREPORT_H
#define XBNCH_LIB_WHYREPORT_H

#include <stdio.h>
#include <stdbool.h>

#include "lib/verdict.h"

/*
 * Print the verdict, the WAITING table (victims) and the CONSUMING table
 * (likely causes). At most @top rows per table, 0 means all; rows without
 * any value are skipped. @rows is sorted in place.
 */
void xb_why_print(FILE *f, const struct xb_verdict *v, struct xb_why_row *rows,
		  size_t n, int top, bool psi_ok);

#endif /* XBNCH_LIB_WHYREPORT_H */
