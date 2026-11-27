#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
#
# Integration tests for "xbnch why": need root and a BTF-enabled kernel.
# Run through "make test-integration".

set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
XBNCH=${XBNCH:-$ROOT/xbnch}
W=${WHY_WORKLOAD:-$ROOT/build/tests/why_workload}

if [ "$(id -u)" != 0 ]; then
	echo "SKIP: integration tests need root"
	exit 0
fi

fails=0
tmp=$(mktemp -d)
trap 'rm -rf "$tmp" /var/tmp/xb-io.$$' EXIT

pass() { echo "  ok  $1"; }
fail() { echo "FAIL  $1: $2"; fails=$((fails + 1)); }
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

# raw PID COLUMN: value from the --raw output in $tmp/out (1 = PID)
raw() { awk -v p="$1" -v c="$2" '$1 == p { print $c }' "$tmp/out"; }
CPU=3 RUNQ=4 DSTATE=5 RECLAIM=6 RD=7 WR=8
MS=1000000

# wait_for FILE PATTERN SECONDS
wait_for() {
	local i
	for i in $(seq $(($3 * 10))); do
		grep -q "$2" "$1" 2>/dev/null && return 0
		sleep 0.1
	done
	return 1
}

# sample SECONDS: start "xbnch why --raw" in the background, wait until
# the window is open; afterwards "wait $xpid" and read $tmp/out.
sample() {
	"$XBNCH" why --raw -d "$1" > "$tmp/out" 2> "$tmp/err" &
	xpid=$!
	wait_for "$tmp/err" "Sampling" 10 || fail "sampling started" "no start message"
	sleep 0.3	# the start snapshot runs right after the message
}

# --- CPU time of a busy process --------------------------------------------
"$W" --cpu 2 --time 4 & wpid=$!
sleep 0.5
"$XBNCH" why --raw -d 3 > "$tmp/out" 2> "$tmp/err"
check_eq "exit status" "$?" "0"
wait $wpid
v=$(raw $wpid $CPU)
check_range "2 busy threads for 3 s: CPU ms" "$((${v:-0} / MS))" 4800 6300

# --- a process older than the window is not charged its lifetime -----------
"$W" --cpu 1 --time 6 & wpid=$!
sleep 5
"$XBNCH" why --raw -d 3 > "$tmp/out" 2> "$tmp/err"
wait $wpid
v=$(raw $wpid $CPU)
check_range "exits 1 s into the window: CPU ms" "$((${v:-0} / MS))" 500 1300

# --- short threads born and dead inside the window: nothing counted twice --
sample 6
"$W" --threads 2000 & wpid=$!
wait $wpid
wait $xpid
v=$(raw $wpid $CPU)
check_range "2000 x 1 ms threads: CPU ms" "$((${v:-0} / MS))" 1500 4000

# --- disk bytes ----------------------------------------------------------------
sample 4
"$W" --io /var/tmp/xb-io.$$ --time 3 & wpid=$!
wait $wpid
wait $xpid
v=$(raw $wpid $WR)
check_range "O_DIRECT writer: MiB written" "$((${v:-0} >> 20))" 1 1000000
v=$(raw $wpid $RD)
check_range "O_DIRECT writer: MiB read" "$((${v:-0} >> 20))" 1 1000000
check_eq "xbnch itself is not reported" "$(raw $xpid 1)" ""

# --- uninterruptible sleep -----------------------------------------------------
sample 4
"$W" --io /var/tmp/xb-io.$$ --time 3 & wpid=$!
wait $wpid
wait $xpid
v=$(raw $wpid $DSTATE)
check_range "O_DIRECT writer: uninterruptible ms" "$((${v:-0} / MS))" 1000 4000

# idle kernel threads (TASK_IDLE) must not count as waiting
"$XBNCH" why --raw -d 2 > "$tmp/out" 2> "$tmp/err"
v=$(awk 'NR > 1 { s += $5 } END { printf "%d", s / 1000000 }' "$tmp/out")
check_range "idle system: total uninterruptible ms in 2 s" "$v" 0 1000

# --- reclaim stalls, in a cgroup limited to 64 MiB --------------------------------
if command -v systemd-run > /dev/null && [ -n "$(swapon --noheadings 2>/dev/null)" ]; then
	sample 5
	systemd-run --scope --quiet -p MemoryMax=64M "$W" --mem 256 --time 4 &
	wpid=$!
	wait $wpid
	wait $xpid
	v=$(raw $wpid $RECLAIM)
	check_range "256 MiB in a 64 MiB cgroup: reclaim ms" "$((${v:-0} / MS))" 50 5000
	check_eq "name refreshed after exec" "$(raw $wpid 2)" "why_workload"
else
	echo "SKIP  reclaim test: needs systemd-run and swap"
fi

# --- no per-thread entries left behind by threads that exit ----------------------
"$XBNCH" why --raw --debug-maps -d 4 > /dev/null 2> "$tmp/err" &
xpid=$!
wait_for "$tmp/err" "Sampling" 10
"$W" --threads 2000
wait $xpid
check_eq "blocked map empty afterwards" \
	"$(sed -n 's/^blocked entries: //p' "$tmp/err")" "0"
check_eq "reclaim map empty afterwards" \
	"$(sed -n 's/^reclaim entries: //p' "$tmp/err")" "0"

# --- errors ------------------------------------------------------------------
"$XBNCH" why -d 0 > /dev/null 2> "$tmp/err"
check_eq "-d 0 exit status" "$?" "1"
"$XBNCH" why --top x > /dev/null 2> "$tmp/err"
check_eq "--top x exit status" "$?" "1"
"$XBNCH" why extra > /dev/null 2> "$tmp/err"
check_eq "extra argument exit status" "$?" "1"
cp "$XBNCH" "$tmp/xbnch" && chmod 755 "$tmp" "$tmp/xbnch"
setpriv --reuid=nobody --clear-groups "$tmp/xbnch" why -d 1 > /dev/null 2> "$tmp/err"
check_eq "unprivileged exit status" "$?" "2"

if [ "$fails" -ne 0 ]; then
	echo "$fails why integration test(s) FAILED"
	exit 1
fi
echo "why integration tests: OK"
