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
CPU=3 RUNQ=4 DSTATE=5 RECLAIM=6 RD=7 WR=8 IOWAIT=9 EXITRSS=10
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
# 2 threads get 2 CPUs only if there are 2
busy=$(($(nproc) < 2 ? 1 : 2))
"$W" --cpu 2 --time 4 & wpid=$!
sleep 0.5
"$XBNCH" why --raw -d 3 > "$tmp/out" 2> "$tmp/err"
check_eq "exit status" "$?" "0"
wait $wpid
v=$(raw $wpid $CPU)
check_range "2 busy threads for 3 s on $busy CPU(s): CPU ms" "$((${v:-0} / MS))" \
	$((busy * 2400)) $((busy * 3150))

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
# The I/O load needs O_DIRECT in /var/tmp (not on tmpfs before 6.6, nor on
# some overlay roots).
if dd if=/dev/zero of=/var/tmp/xb-io.$$ bs=4k count=1 oflag=direct status=none 2> /dev/null; then
	odirect=1
else
	odirect=0
	echo "SKIP  I/O tests: /var/tmp has no O_DIRECT"
fi

if [ $odirect = 1 ]; then
	sample 4
	"$W" --io /var/tmp/xb-io.$$ --time 3 & wpid=$!
	wait $wpid
	wait $xpid
	v=$(raw $wpid $WR)
	check_range "O_DIRECT writer: MiB written" "$((${v:-0} >> 20))" 1 1000000
	v=$(raw $wpid $RD)
	check_range "O_DIRECT writer: MiB read" "$((${v:-0} >> 20))" 1 1000000
	check_eq "xbnch itself is not reported" "$(raw $xpid 1)" ""

	# --- uninterruptible sleep -----------------------------------------
	sample 4
	"$W" --io /var/tmp/xb-io.$$ --time 3 & wpid=$!
	wait $wpid
	wait $xpid
	v=$(raw $wpid $DSTATE)
	check_range "O_DIRECT writer: uninterruptible ms" "$((${v:-0} / MS))" 1000 4000
	io=$(raw $wpid $IOWAIT)
	check_range "O_DIRECT writer: I/O wait is most of it, in %" \
		"$((${io:-0} * 100 / (${v:-0} + 1)))" 50 100
fi

# a parent waiting for its vfork child: uninterruptible, but not I/O
sample 4
"$W" --vfork 4 --time 2 & wpid=$!
wait $wpid
wait $xpid
v=$(raw $wpid $DSTATE)
check_range "vfork parent: uninterruptible ms" "$((${v:-0} / MS))" 1500 2500
v=$(raw $wpid $IOWAIT)
check_range "vfork parent: I/O wait ms" "$((${v:-0} / MS))" 0 50

# already asleep when the window opens: the whole window is charged
"$W" --vfork 1 --time 6 & wpid=$!
sleep 1.5
"$XBNCH" why --raw -d 3 > "$tmp/out" 2> "$tmp/err"
wait $wpid
v=$(raw $wpid $DSTATE)
check_range "asleep before the window: uninterruptible ms" "$((${v:-0} / MS))" 2500 3600

# --- RSS growth of processes that start and end inside the window ----------
sample 3
"$W" --mem 200 --time 0.5 & wpid=$!
wait $wpid
wait $xpid
v=$(raw $wpid $EXITRSS)
check_range "200 MiB for 0.5 s, exited: RSS growth MiB" "$((${v:-0} >> 20))" 190 260

# children of a 300 MiB parent are not charged the parent's memory
sample 3
"$W" --spawn 300 & wpid=$!
wait $wpid
wait $xpid
# only the workload's children: newer PIDs of other programs do not count
v=$(awk -v p="$wpid" 'NR > 1 && $1 > p && ($2 == "why_workload" || $2 == "true") &&
	$10 > m { m = $10 } END { printf "%d", m / 1048576 }' "$tmp/out")
check_range "fork/exec/posix_spawn children of a 300 MiB parent: max MiB" "$v" 0 16

# a process name with an escape sequence is not sent to the terminal
sample 3
(printf 'x\033[2Jy' > /proc/self/comm; end=$((SECONDS + 2)); while [ $SECONDS -lt $end ]; do :; done) &
wpid=$!
wait $wpid
wait $xpid
check_eq "--raw: control characters in a name shown as '?'" "$(raw $wpid 2)" "x?[2Jy"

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

# --- verdicts ------------------------------------------------------------------
ncpu=$(nproc)

"$W" --cpu $((ncpu * 2)) --time 6 & wpid=$!
sleep 1
"$XBNCH" why -d 3 > "$tmp/out" 2> "$tmp/err"
check_eq "report exit status" "$?" "0"
wait $wpid
case "$(head -1 "$tmp/out")" in
"VERDICT: CPU contention: 'why_workload' (pid $wpid"*) pass "CPU verdict names the busy process" ;;
*) fail "CPU verdict" "$(head -1 "$tmp/out")" ;;
esac
check_eq "CPU: first CONSUMING row" \
	"$(awk '/^CONSUMING/ { getline; print $2; exit }' "$tmp/out")" "$wpid"

"$W" --cpu $((ncpu * 2)) --time 6 & wpid=$!
sleep 1
"$XBNCH" why --no-psi -d 3 > "$tmp/out" 2> "$tmp/err"
wait $wpid
check_eq "--no-psi: note printed" "$(sed -n 2p "$tmp/out")" \
	"PSI unavailable: verdict based on BPF data only"
case "$(head -1 "$tmp/out")" in
"VERDICT: CPU contention: 'why_workload' (pid $wpid"*) pass "--no-psi: CPU verdict from BPF data alone" ;;
*) fail "--no-psi: CPU verdict" "$(head -1 "$tmp/out")" ;;
esac

if [ $odirect = 1 ]; then
	"$W" --io /var/tmp/xb-io.$$ --time 6 & wpid=$!
	sleep 1
	"$XBNCH" why -d 3 > "$tmp/out" 2> "$tmp/err"
	wait $wpid
	case "$(head -1 "$tmp/out")" in
	"VERDICT: I/O wait:"*"top disk user 'why_workload' (pid $wpid"*) pass "I/O verdict names the writer" ;;
	*) fail "I/O verdict" "$(head -1 "$tmp/out")" ;;
	esac
fi

if command -v systemd-run > /dev/null && [ -n "$(swapon --noheadings 2>/dev/null)" ]; then
	# Swap-in also causes disk reads and uninterruptible sleep: must
	# still be a memory verdict, naming the stalled process. One process
	# alone keeps memory PSI at 10-24 % on the test VM, close to the
	# 10 % threshold, so up to 3 attempts.
	got=""
	for attempt in 1 2 3; do
		systemd-run --scope --quiet -p MemoryMax=64M "$W" --mem 256 --time 6 &
		wpid=$!
		sleep 1
		"$XBNCH" why -d 3 > "$tmp/out" 2> "$tmp/err"
		wait $wpid
		got=$(head -1 "$tmp/out")
		case "$got" in
		"VERDICT: Memory pressure:"*"most affected: 'why_workload' (pid $wpid"*) break ;;
		esac
	done
	case "$got" in
	"VERDICT: Memory pressure:"*"most affected: 'why_workload' (pid $wpid"*) pass "memory verdict names the stalled process (attempt $attempt)" ;;
	*) fail "memory verdict" "$got" ;;
	esac
else
	echo "SKIP  memory verdict: needs systemd-run and swap"
fi

"$XBNCH" why -d 2 > "$tmp/out" 2> "$tmp/err"
case "$(head -1 "$tmp/out")" in
"VERDICT: No significant bottleneck found"*) pass "idle system: no bottleneck" ;;
*) fail "idle verdict" "$(head -1 "$tmp/out")" ;;
esac

# --- Ctrl+C ends the window early, -o FILE ------------------------------------
"$XBNCH" why -d 30 -o "$tmp/res" > "$tmp/out" 2> "$tmp/err" &
xpid=$!
wait_for "$tmp/err" "Sampling" 10
sleep 1
kill -INT $xpid
wait $xpid
check_eq "Ctrl+C exit status" "$?" "130"
v=$(sed -n 's/^Sampled \([0-9]*\)\..*/\1/p' "$tmp/err")
check_range "Ctrl+C: window length in s" "${v:-99}" 1 3
check_eq "-o: report in FILE" "$(grep -c '^VERDICT: ' "$tmp/res")" "1"
check_eq "-o: stdout empty" "$(wc -c < "$tmp/out")" "0"

# --- --json ------------------------------------------------------------------
"$W" --cpu $((ncpu * 2)) --time 6 & wpid=$!
sleep 1
"$XBNCH" why -d 3 --json > "$tmp/out" 2> "$tmp/err"
check_eq "--json: exit status" "$?" "0"
wait $wpid
check_eq "--json: schema, command, verdict resource" \
	"$(jq -r '[.schema, .command, .verdict.resource] | join(" ")' "$tmp/out")" "1 why cpu"
check_eq "--json: culprit is the busy process" \
	"$(jq '.verdict.culprit.pid' "$tmp/out")" "$wpid"
check_eq "--json: verdict text as in the text report" \
	"$(jq -r '.verdict.text | startswith("CPU contention: ")' "$tmp/out")" "true"
check_eq "--json: PSI present" "$(jq '.psi.available and (.psi.some_pct.cpu > 10)' "$tmp/out")" "true"
check_eq "--json: the busy process is listed" \
	"$(jq --argjson p "$wpid" '[.processes[].pid] | index($p) != null' "$tmp/out")" "true"
check_eq "--json: window length" \
	"$(jq '.duration_ns > 2900000000 and .duration_ns < 4500000000' "$tmp/out")" "true"
check_eq "--json: no text on stdout" "$(grep -c '^VERDICT' "$tmp/out")" "0"

"$XBNCH" why --no-psi -d 2 --json > "$tmp/out" 2> "$tmp/err"
check_eq "--json --no-psi: psi unavailable, no percentages" \
	"$(jq -c '.psi' "$tmp/out")" '{"available":false}'

"$XBNCH" why -d 2 --top 2 --json -o "$tmp/res" > "$tmp/out" 2> "$tmp/err"
check_eq "--json -o: stdout empty" "$(wc -c < "$tmp/out")" "0"
check_eq "--json --top 2: at most 4 processes" \
	"$(jq '.processes | length <= 4' "$tmp/res")" "true"

"$XBNCH" why -d 2 --top 0 --json > "$tmp/out" 2> "$tmp/err"
check_eq "--top 0: exit status" "$?" "0"
check_eq "--top 0: more than 2 x 5 processes" \
	"$(jq '.processes | length > 10' "$tmp/out")" "true"

# --- errors ------------------------------------------------------------------
"$XBNCH" why -d 0 > /dev/null 2> "$tmp/err"
check_eq "-d 0 exit status" "$?" "1"
"$XBNCH" why --top x > /dev/null 2> "$tmp/err"
check_eq "--top x exit status" "$?" "1"
"$XBNCH" why extra > /dev/null 2> "$tmp/err"
check_eq "extra argument exit status" "$?" "1"
"$XBNCH" why -d 1 > /dev/full 2> "$tmp/err"
check_eq "write error exit status" "$?" "2"
check_eq "write error message" "$(tail -1 "$tmp/err")" \
	"xbnch: cannot write the report: No space left on device"
cp "$XBNCH" "$tmp/xbnch" && chmod 755 "$tmp" "$tmp/xbnch"
setpriv --reuid=nobody --clear-groups "$tmp/xbnch" why -d 1 > /dev/null 2> "$tmp/err"
check_eq "unprivileged exit status" "$?" "2"

if [ "$fails" -ne 0 ]; then
	echo "$fails why integration test(s) FAILED"
	exit 1
fi
echo "why integration tests: OK"
