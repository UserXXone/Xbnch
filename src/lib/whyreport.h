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

/* The row predicates and orderings the tables use, for other formats. */
bool xb_why_row_waits(const struct xb_why_row *r);
bool xb_why_row_consumes(const struct xb_why_row *r);

/* Most total waiting first (the WAITING table order). */
void xb_why_sort_waiting(struct xb_why_row *rows, size_t n);

/* Biggest consumer of resource @res (enum xb_res, -1: CPU) first. */
void xb_why_sort_consuming(struct xb_why_row *rows, size_t n, int res);

#endif /* XBNCH_LIB_WHYREPORT_H */
