// SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
#include <stdio.h>
#include <string.h>

#include "lib/hist.h"

#define BAR_WIDTH 40

void xb_hist_print(FILE *f, const __u64 *slots, int nslots, const char *unit)
{
	int first = -1, last = -1;
	__u64 max = 0;
	char bar[BAR_WIDTH + 1];
	int i;

	for (i = 0; i < nslots; i++) {
		if (!slots[i])
			continue;
		if (first < 0)
			first = i;
		last = i;
		if (slots[i] > max)
			max = slots[i];
	}
	if (first < 0)
		return;

	fprintf(f, "%6s%15s: count    distribution\n", unit, "");

	for (i = first; i <= last; i++) {
		unsigned long long lo = i ? 1ULL << (i - 1) : 0;
		unsigned long long hi = i ? (1ULL << i) - 1 : 0;
		int stars = (int)(slots[i] * BAR_WIDTH / max);
		char hibuf[24];

		memset(bar, '*', stars);
		memset(bar + stars, ' ', BAR_WIDTH - stars);
		bar[BAR_WIDTH] = '\0';

		/* the last slot also holds everything larger */
		if (i == XB_HIST_SLOTS - 1)
			snprintf(hibuf, sizeof(hibuf), "inf");
		else
			snprintf(hibuf, sizeof(hibuf), "%llu", hi);
		fprintf(f, "%6llu -> %-10s : %-8llu |%s|\n", lo, hibuf,
			(unsigned long long)slots[i], bar);
	}
}
