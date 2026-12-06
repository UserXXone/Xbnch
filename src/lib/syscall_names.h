/* SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause */
#ifndef XBNCH_LIB_SYSCALL_NAMES_H
#define XBNCH_LIB_SYSCALL_NAMES_H

#include <stddef.h>

/* Generated at build time from the kernel UAPI header (entries may be NULL). */
extern const char *const xb_syscall_table[];
extern const unsigned int xb_syscall_table_len;

/*
 * Name of syscall @nr. Unknown numbers are formatted as "syscall_<nr>",
 * 32-bit calls (XB_COMPAT_BASE + n) as "compat:<n>", into @buf (at least
 * 24 bytes recommended) and @buf is returned.
 */
const char *xb_syscall_name(unsigned int nr, char *buf, size_t len);

/* Syscall number for @name, or -1 if unknown. */
int xb_syscall_nr(const char *name);

#endif /* XBNCH_LIB_SYSCALL_NAMES_H */
