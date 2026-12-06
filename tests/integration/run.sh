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

# check_range NAME VALUE MIN MAX (integers)
check_range() {
	if [ -n "$2" ] && [ "$2" -ge "$3" ] && [ "$2" -le "$4" ]; then
		pass "$1 ($2)"
	else
		fail "$1" "got '$2', want $3..$4"
	fi
}

# col SYSCALL COLUMN: value from the table in $tmp/out
col() { awk -v s="$1" -v c="$2" '$1 == s { print $c }' "$tmp/out"; }

# --- main workload, all columns -------------------------------------------
"$XBNCH" syscalls --debug-maps -o "$tmp/out" -- "$WORKLOAD" 2> "$tmp/err"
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

# wait_for FILE PATTERN SECONDS: wait until PATTERN shows up in FILE
wait_for() {
	local i
	for i in $(seq $(($3 * 10))); do
		grep -q "$2" "$1" 2>/dev/null && return 0
		sleep 0.1
	done
	return 1
}

# --- -p PID ----------------------------------------------------------------
"$WORKLOAD" --loop & wpid=$!
"$XBNCH" syscalls -p $wpid -d 2 > "$tmp/out" 2> "$tmp/err"
check_eq "-p exit status" "$?" "0"
n=$(col getppid 2)
if [ "${n:-0}" -gt 0 ]; then pass "-p counts getppid ($n)"; else fail "-p counts getppid" "got '$n'"; fi
kill $wpid; wait $wpid 2>/dev/null

"$XBNCH" syscalls -p 4194303 -d 1 > "$tmp/out" 2> "$tmp/err"
check_eq "-p missing pid exit status" "$?" "1"
check_eq "-p missing pid message" "$(head -1 "$tmp/err")" "xbnch: no such process: 4194303"

# a thread ID exists in /proc too, but would trace nothing
"$ROOT/build/tests/why_workload" --cpu 2 --time 3 & wpid=$!
sleep 0.3
tid=$(ls /proc/$wpid/task | grep -vx "$wpid" | head -1)
"$XBNCH" syscalls -p "$tid" -d 1 > "$tmp/out" 2> "$tmp/err"
check_eq "-p TID exit status" "$?" "1"
check_eq "-p TID message" "$(head -1 "$tmp/err")" \
	"xbnch: $tid is a thread of process $wpid; use -p $wpid"
wait $wpid

# --- 32-bit calls are not named after the 64-bit table ----------------------
"$WORKLOAD" --int80 > /dev/null 2>&1
if [ $? -eq 3 ]; then
	echo "SKIP  32-bit syscalls: kernel without IA32 emulation"
else
	"$XBNCH" syscalls --json -- "$WORKLOAD" --int80 > "$tmp/out" 2> "$tmp/err"
	check_eq "32-bit getppid: compat:64, nr 64, 1000 calls" \
		"$(jq -c '[.syscalls[] | select(.compat) | [.name, .nr, .count]]' "$tmp/out")" \
		'[["compat:64",64,1000]]'
	check_eq "32-bit getppid: not counted as semget" \
		"$(jq '[.syscalls[] | select(.name == "semget")] | length' "$tmp/out")" "0"
fi

# --- usage errors ----------------------------------------------------------
"$XBNCH" syscalls -p 1 -a > /dev/null 2> "$tmp/err"
check_eq "-p with -a exit status" "$?" "1"
"$XBNCH" syscalls -f -- true > /dev/null 2> "$tmp/err"
check_eq "-f without -p exit status" "$?" "1"
"$XBNCH" syscalls > /dev/null 2> "$tmp/err"
check_eq "no target exit status" "$?" "1"
"$XBNCH" syscalls -d nan -a > /dev/null 2> "$tmp/err"
check_eq "-d nan exit status" "$?" "1"
"$XBNCH" syscalls -i inf -a > /dev/null 2> "$tmp/err"
check_eq "-i inf exit status" "$?" "1"
"$XBNCH" syscalls -a -d 1 > /dev/full 2> "$tmp/err"
check_eq "write error exit status" "$?" "2"

# --- -a and -i/-d -----------------------------------------------------------
"$XBNCH" syscalls -a -d 1 > "$tmp/out" 2> "$tmp/err"
check_eq "-a exit status" "$?" "0"
if [ "$(wc -l < "$tmp/out")" -gt 1 ]; then pass "-a prints rows"; else fail "-a prints rows" "no rows"; fi

"$XBNCH" syscalls -a -i 1 -d 3 > "$tmp/out" 2> "$tmp/err"
check_eq "-i 1 -d 3 prints 3 tables" "$(grep -c '^SYSCALL' "$tmp/out")" "3"

# --- target exits during the trace -----------------------------------------
sleep 2 & spid=$!
start=$(date +%s)
"$XBNCH" syscalls -p $spid -d 20 > "$tmp/out" 2> "$tmp/err"
check_eq "target exit: exit status" "$?" "0"
elapsed=$(($(date +%s) - start))
if [ "$elapsed" -lt 5 ]; then pass "target exit stops the trace (${elapsed} s)"; else fail "target exit stops the trace" "took ${elapsed} s"; fi
grep -q '^SYSCALL' "$tmp/out" && pass "target exit still prints results" || fail "target exit still prints results" "no table"

# --- Ctrl+C -----------------------------------------------------------------
set -m
"$XBNCH" syscalls -- sleep 31 > "$tmp/out" 2> "$tmp/err" &
xpid=$!
set +m
cpid=""
for i in $(seq 50); do
	cpid=$(pgrep -P "$xpid" -x sleep | head -1)
	[ -n "$cpid" ] && break
	sleep 0.1
done
if [ -z "$cpid" ]; then
	fail "Ctrl+C setup" "traced command did not start"
	kill "$xpid" 2> /dev/null
else
	kill -INT -- -"$xpid"
fi
wait "$xpid"
check_eq "Ctrl+C exit status" "$?" "130"
grep -q '^SYSCALL' "$tmp/err" && pass "Ctrl+C prints results" || fail "Ctrl+C prints results" "no table"
if [ -n "$cpid" ] && kill -0 "$cpid" 2> /dev/null; then
	fail "Ctrl+C leaves no command behind" "pid $cpid still running"
	kill -KILL "$cpid"
else
	pass "Ctrl+C leaves no command behind"
fi

# --- -p PID -f follows children ---------------------------------------------
mkfifo "$tmp/fifo"
bash -c 'read -r _ < "$1"; "$2"; true' bash "$tmp/fifo" "$WORKLOAD" & spid=$!
"$XBNCH" syscalls -p $spid -f > "$tmp/out" 2> "$tmp/err" &
xpid=$!
wait_for "$tmp/err" "Tracing" 10 || fail "-f tracing started" "no start message"
echo go > "$tmp/fifo"
wait $xpid
check_eq "-p -f exit status" "$?" "0"
check_eq "-p -f follows children (getppid)" "$(col getppid 2)" "10000"

# --- -t per-thread, --hist, --top ---------------------------------------------
"$XBNCH" syscalls -t -o "$tmp/out" -- "$WORKLOAD" 2> "$tmp/err"
check_eq "-t exit status" "$?" "0"
check_eq "-t header has TID column" "$(grep -c '^TID ' "$tmp/out")" "1"
check_eq "-t getppid total" \
	"$(awk '$2 == "getppid" { s += $3 } END { print s + 0 }' "$tmp/out")" "10000"

"$XBNCH" syscalls --hist nanosleep -o "$tmp/out" -- "$WORKLOAD" 2> "$tmp/err"
check_eq "--hist exit status" "$?" "0"
check_eq "--hist prints one histogram" "$(grep -c 'distribution' "$tmp/out")" "1"
check_eq "--hist 10 ms slot count" \
	"$(awk '/8388608 -> 16777215/ { print $5 }' "$tmp/out")" "5"

"$XBNCH" syscalls --hist nope -- true > /dev/null 2> "$tmp/err"
check_eq "--hist unknown exit status" "$?" "1"
check_eq "--hist unknown message" "$(head -1 "$tmp/err")" "xbnch: unknown syscall 'nope'"

"$XBNCH" syscalls --top 3 -o "$tmp/out" -- "$WORKLOAD" 2> "$tmp/err"
check_eq "--top 3 prints 3 rows" "$(($(wc -l < "$tmp/out") - 1))" "3"

# --- -a does not count xbnch itself --------------------------------------------
# Per thread, so that the answer does not depend on what else runs (a Go
# service sleeps 80 times a second): none of the rows may be xbnch's own.
"$XBNCH" syscalls -a -t -d 1 > "$tmp/out" 2> "$tmp/err" &
xpid=$!
wait $xpid
check_eq "-a excludes xbnch itself" \
	"$(awk -v p="$xpid" '$1 == p { n++ } END { print n + 0 }' "$tmp/out")" "0"
check_eq "-a -t sees other threads" \
	"$(awk -v p="$xpid" 'NR > 1 && $1 != p { n++ } END { print (n > 0) }' "$tmp/out")" "1"

# --- the command runs as the invoking user, not as root -------------------------
SUDO_UID=65534 SUDO_GID=65534 "$XBNCH" syscalls -- id -u > "$tmp/out" 2> "$tmp/err"
check_eq "SUDO_UID: command runs as that user" "$(head -1 "$tmp/out")" "65534"

"$XBNCH" syscalls -u nobody -- id -u > "$tmp/out" 2> "$tmp/err"
check_eq "-u nobody: command runs as nobody" "$(head -1 "$tmp/out")" "65534"

"$XBNCH" syscalls -u nosuchuser -- true > /dev/null 2> "$tmp/err"
check_eq "-u unknown user exit status" "$?" "1"
check_eq "-u unknown user message" "$(head -1 "$tmp/err")" "xbnch: no such user: nosuchuser"

"$XBNCH" syscalls -u nobody -a -d 1 > /dev/null 2> "$tmp/err"
check_eq "-u without a command exit status" "$?" "1"

# the privilege drop must not show up in the results
"$XBNCH" syscalls -u nobody -o "$tmp/out" -- true 2> "$tmp/err"
check_eq "-u: setuid/initgroups not counted" \
	"$(awk '$1 == "setuid" || $1 == "setgid" || $1 == "setgroups" { n++ } END { print n + 0 }' "$tmp/out")" "0"

# --- where the results go ----------------------------------------------------------
"$XBNCH" syscalls -- echo hello > "$tmp/out" 2> "$tmp/err"
check_eq "command mode: stdout is only the command's" "$(cat "$tmp/out")" "hello"
check_eq "command mode: table on stderr" "$(grep -c '^SYSCALL' "$tmp/err")" "1"

"$XBNCH" syscalls -o "$tmp/res" -- ls -l /proc/self/fd > "$tmp/out" 2> "$tmp/err"
check_eq "-o: exit status" "$?" "0"
check_eq "-o: table in FILE" "$(grep -c '^SYSCALL' "$tmp/res")" "1"
check_eq "-o: no table on stderr" "$(grep -c '^SYSCALL' "$tmp/err")" "0"
check_eq "-o: FILE not inherited by the command" \
	"$(grep -c -- "-> $tmp/res" "$tmp/out")" "0"

"$XBNCH" syscalls -a -d 1 -o "$tmp/res" > "$tmp/out" 2> "$tmp/err"
check_eq "-o with -a: stdout empty" "$(wc -c < "$tmp/out")" "0"
check_eq "-o with -a: table in FILE" "$(grep -c '^SYSCALL' "$tmp/res")" "1"

"$XBNCH" syscalls -o /nonexistent/dir/res -- true > /dev/null 2> "$tmp/err"
check_eq "-o unwritable exit status" "$?" "1"
check_eq "-o unwritable message" "$(head -1 "$tmp/err")" \
	"xbnch: cannot open '/nonexistent/dir/res': No such file or directory"

# --- --json ------------------------------------------------------------------
"$XBNCH" syscalls -a -d 1 --json > "$tmp/out" 2> "$tmp/err"
check_eq "--json -a: exit status" "$?" "0"
check_eq "--json -a: valid, schema 1, mode all" \
	"$(jq -r '[.schema, .command, .mode] | join(" ")' "$tmp/out")" "1 syscalls all"
check_eq "--json -a: has calls and a window" \
	"$(jq '(.syscalls | length > 0) and (.duration_ns > 0)' "$tmp/out")" "true"
check_eq "--json: no text on stderr" "$(grep -c '^SYSCALL' "$tmp/err")" "0"

"$XBNCH" syscalls --json -o "$tmp/res" -- "$WORKLOAD" > /dev/null 2> "$tmp/err"
check_eq "--json -o: getppid count" \
	"$(jq '.syscalls[] | select(.name == "getppid") | .count' "$tmp/res")" "10000"
check_eq "--json -o: close errors" \
	"$(jq '.syscalls[] | select(.name == "close") | .errors' "$tmp/res")" "3"
check_eq "--json: no tid without -t" \
	"$(jq '[.syscalls[] | has("tid")] | any' "$tmp/res")" "false"
check_eq "--json: no histogram without --hist" \
	"$(jq '[.syscalls[] | has("hist_ns")] | any' "$tmp/res")" "false"

"$XBNCH" syscalls --json -- echo hello > "$tmp/out" 2> "$tmp/err"
check_eq "--json command: stdout starts with the command's output" \
	"$(head -1 "$tmp/out")" "hello"
check_eq "--json command: JSON follows on stdout" \
	"$(tail -n +2 "$tmp/out" | jq -r '.command')" "syscalls"
check_eq "--json command: nothing on stderr but messages" \
	"$(grep -c '^{\|^SYSCALL' "$tmp/err")" "0"

"$XBNCH" syscalls -t --json -o "$tmp/res" -- "$WORKLOAD" > /dev/null 2> "$tmp/err"
check_eq "--json -t: every entry has a tid" \
	"$(jq '[.syscalls[] | has("tid")] | all' "$tmp/res")" "true"

"$XBNCH" syscalls --hist getppid --json -o "$tmp/res" -- "$WORKLOAD" > /dev/null 2> "$tmp/err"
check_eq "--json --hist: only getppid has a histogram" \
	"$(jq -c '[.syscalls[] | select(has("hist_ns")) | .name]' "$tmp/res")" '["getppid"]'
check_eq "--json --hist: slot counts add up" \
	"$(jq '.syscalls[] | select(.name == "getppid") | [.hist_ns[][2]] | add' "$tmp/res")" "10000"

"$XBNCH" syscalls -a -i 1 -d 3 --json > "$tmp/out" 2> "$tmp/err"
check_range "--json -i: documents, one per line" "$(jq -s length "$tmp/out")" 3 4
check_eq "--json -i: lines" "$(wc -l < "$tmp/out")" "$(jq -s length "$tmp/out")"

"$XBNCH" syscalls -a -i 1 --json -o "$tmp/res" > /dev/null 2> "$tmp/err" &
xpid=$!
sleep 2.5
kill -INT $xpid
wait $xpid
check_eq "--json -i Ctrl+C: exit status" "$?" "130"
check_range "--json -i Ctrl+C: complete documents" "$(jq -s length "$tmp/res")" 2 4
check_eq "--json -i Ctrl+C: ends with a newline" "$(tail -c1 "$tmp/res" | wc -l)" "1"

if [ "$fails" -ne 0 ]; then
	echo "$fails integration test(s) FAILED"
	exit 1
fi
echo "integration tests: OK"
