#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
#
# Integration tests: need root and a BTF-enabled kernel.
# Run through "make test-integration".

set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
XBNCH=${XBNCH:-$ROOT/xbnch}
WORKLOAD=${WORKLOAD:-$ROOT/build/tests/sc_workload}

if [ "$(id -u)" != 0 ]; then
	echo "SKIP: integration tests need root"
	exit 0
fi

fails=0
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

pass() { echo "  ok  $1"; }
fail() { echo "FAIL  $1: $2"; fails=$((fails + 1)); }

# check_eq NAME GOT WANT
check_eq() {
	if [ "$2" = "$3" ]; then pass "$1"; else fail "$1" "got '$2', want '$3'"; fi
}

# col SYSCALL COLUMN: value from the table in $tmp/out
col() { awk -v s="$1" -v c="$2" '$1 == s { print $c }' "$tmp/out"; }

# --- main workload, all columns -------------------------------------------
"$XBNCH" syscalls --debug-maps -- "$WORKLOAD" > "$tmp/out" 2> "$tmp/err"
check_eq "workload exit status" "$?" "0"

check_eq "getppid count" "$(col getppid 2)" "10000"
check_eq "close errors" "$(col close 3)" "3"
check_eq "nanosleep count" "$(col nanosleep 2)" "5"

avg=$(col nanosleep 5 | cut -d. -f1)
if [ -n "$avg" ] && [ "$avg" -ge 10000 ] && [ "$avg" -le 20000 ]; then
	pass "nanosleep avg ~10 ms (${avg} us)"
else
	fail "nanosleep avg" "got '${avg}' us, want 10000..20000"
fi

check_eq "start map is empty afterwards" \
	"$(sed -n 's/^start entries: //p' "$tmp/err")" "0"
check_eq "tracked map is empty afterwards" \
	"$(sed -n 's/^tracked entries: //p' "$tmp/err")" "0"

# --- command that cannot be started ---------------------------------------
"$XBNCH" syscalls -- /nonexistent > "$tmp/out" 2> "$tmp/err"
check_eq "missing command exit status" "$?" "127"
check_eq "missing command message" "$(head -1 "$tmp/err")" \
	"xbnch: cannot run '/nonexistent': No such file or directory"

# --- no privilege ----------------------------------------------------------
cp "$XBNCH" "$tmp/xbnch" && chmod 755 "$tmp" "$tmp/xbnch"
setpriv --reuid=nobody --clear-groups "$tmp/xbnch" syscalls -- true \
	> "$tmp/out" 2> "$tmp/err"
check_eq "unprivileged exit status" "$?" "2"
if grep -q "requires root" "$tmp/err"; then
	pass "unprivileged message"
else
	fail "unprivileged message" "stderr: $(cat "$tmp/err")"
fi

if [ "$fails" -ne 0 ]; then
	echo "$fails integration test(s) FAILED"
	exit 1
fi
echo "integration tests: OK"
