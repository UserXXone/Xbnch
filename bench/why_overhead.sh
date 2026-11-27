#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
#
# Measure what "xbnch why" costs while it samples.
#
#   (a) make -j$(nproc) of libbpf: wall time without and with xbnch why
#       running in the background (typical workload).
#   (b) why_workload --switch: two threads ping-pong over pipes, the worst
#       case for the sched_switch/sched_wakeup programs.
#   (c) during the runs with xbnch: xbnch's own CPU time plus the run time
#       of its BPF programs, as a share of one CPU.
#
# BPF run time needs kernel.bpf_stats_enabled=1, which is switched on for
# the runs with xbnch only (it adds a little cost there, so the slowdown is
# measured conservatively) and restored afterwards.
#
# Usage: sudo make bench-why
#   RUNS=5 SWITCHES=200000 bench/why_overhead.sh
#
# Gate (design doc, G3): (a) slows down < 5 %; (c) < 2 % of one CPU during
# (a). (b) is published without a gate.

set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
XBNCH=$ROOT/xbnch
TIMEIT=$ROOT/build/bench/timeit
WL=$ROOT/build/tests/why_workload
RUNS=${RUNS:-5}
SWITCHES=${SWITCHES:-200000}
WORK=/dev/shm/xbnch-bench-why
PROGS='^(snapshot|handle_exit|handle_switch|handle_wakeup|direct_begin|direct_end|memcg_begin|memcg_end)$'

if [ "$(id -u)" != 0 ]; then
	echo "why_overhead.sh: run as root" >&2
	exit 2
fi
for t in make jq bpftool "$XBNCH" "$TIMEIT" "$WL"; do
	command -v "$t" > /dev/null || { echo "why_overhead.sh: missing $t" >&2; exit 2; }
done

stats_before=$(sysctl -n kernel.bpf_stats_enabled)
rm -rf -- "${WORK:?}"
mkdir -p "$WORK"
cleanup() {
	sysctl -q -w kernel.bpf_stats_enabled="$stats_before"
	rm -rf -- "${WORK:?}"
}
trap cleanup EXIT

clk_tck=$(getconf CLK_TCK)

# CPU seconds (user + system) of a process
proc_cpu() {
	awk -v hz="$clk_tck" '{ sub(/.*\) /, ""); print ($12 + $13) / hz }' "/proc/$1/stat"
}

# total run time (s) of the xbnch why BPF programs
bpf_time() {
	bpftool prog show --json |
		jq --arg re "$PROGS" '([.[] | select(.name | test($re)) | .run_time_ns // 0] | add // 0) / 1e9'
}

# run MODE CMD...: time CMD into $WORK/t; with MODE "why", xbnch why runs in
# the background during CMD and its cost goes to $WORK/cost (% of one CPU).
run() {
	local mode=$1 xpid c0 c1 b0 b1
	shift

	rm -f "$WORK/t"
	if [ "$mode" = base ]; then
		"$TIMEIT" "$WORK/t" "$@" > /dev/null 2>&1 || true
	else
		sysctl -q -w kernel.bpf_stats_enabled=1
		"$XBNCH" why -d 3600 > /dev/null 2> "$WORK/err" &
		xpid=$!
		until grep -q Sampling "$WORK/err"; do sleep 0.1; done
		sleep 0.5	# the start snapshot runs right after the message
		c0=$(proc_cpu $xpid)
		b0=$(bpf_time)
		"$TIMEIT" "$WORK/t" "$@" > /dev/null 2>&1 || true
		c1=$(proc_cpu $xpid)
		b1=$(bpf_time)
		kill -INT $xpid
		wait $xpid || true
		sysctl -q -w kernel.bpf_stats_enabled=0
		awk -v c="$c1" -v C="$c0" -v b="$b1" -v B="$b0" -v t="$(cat "$WORK/t")" \
			'BEGIN { printf "%.3f %.3f\n", (c - C) / t * 100, (b - B) / t * 100 }' \
			>> "$WORK/cost.$name"
	fi
	if [ ! -s "$WORK/t" ]; then
		echo "why_overhead.sh: '$*' did not run in mode $mode" >&2
		exit 2
	fi
}

prep_make() { rm -rf -- "${WORK:?}/libbpf"; }
noprep() { :; }

declare -A med

median() { sort -g | awk '{ a[NR] = $1 } END { print a[int((NR + 1) / 2)] }'; }

# measure NAME PREP CMD...
measure() {
	local m r
	name=$1
	local prep=$2
	shift 2

	echo "measuring $name ..." >&2
	for r in 1 2; do		# warm caches
		$prep
		run base "$@"
	done
	: > "$WORK/times.base"
	: > "$WORK/times.why"
	: > "$WORK/cost.$name"
	for r in $(seq "$RUNS"); do
		for m in base why; do
			$prep
			run "$m" "$@"
			cat "$WORK/t" >> "$WORK/times.$m"
		done
	done
	med[$name.base]=$(median < "$WORK/times.base")
	med[$name.why]=$(median < "$WORK/times.why")
	med[$name.user]=$(awk '{ print $1 }' "$WORK/cost.$name" | median)
	med[$name.bpf]=$(awk '{ print $2 }' "$WORK/cost.$name" | median)
}

measure make prep_make make -s -C "$ROOT/libbpf/src" BUILD_STATIC_ONLY=1 \
	OBJDIR="$WORK/libbpf" -j"$(nproc)"
measure switch noprep "$WL" --switch "$SWITCHES"

pct() { awk -v a="$1" -v b="$2" 'BEGIN { printf "%.1f", (a / b - 1) * 100 }'; }

mitig=default
grep -qw 'mitigations=off' /proc/cmdline && mitig=off

echo
echo "xbnch why overhead benchmark, $(date -u +%Y-%m-%d)"
echo "kernel:   $(uname -r), $(systemd-detect-virt 2> /dev/null || echo unknown) VM"
echo "cpu:      $(lscpu | sed -n 's/^Model name: *//p'), $(nproc) CPUs, mitigations $mitig"
echo "method:   median of $RUNS runs, base and with xbnch why interleaved, times in seconds"
echo "cost:     xbnch process CPU and BPF run time while sampling, % of one CPU"
echo "gate:     make slowdown < 5 %, xbnch + BPF < 2 % of one CPU during make"
echo
printf '%-10s %10s %10s %10s %10s %10s  %s\n' \
	WORKLOAD BASE WHY SLOWDOWN XBNCH-CPU BPF-CPU GATE
failed=0
for w in make switch; do
	b=${med[$w.base]} x=${med[$w.why]} u=${med[$w.user]} p=${med[$w.bpf]}
	sp=$(pct "$x" "$b")
	gate=info
	if [ $w = make ]; then
		if awk -v s="$sp" -v u="$u" -v p="$p" 'BEGIN { exit !(s < 5 && u + p < 2) }'; then
			gate=PASS
		else
			gate=FAIL
			failed=1
		fi
	fi
	printf '%-10s %10.3f %10.3f %9s%% %9.2f%% %9.2f%%  %s\n' \
		"$w" "$b" "$x" "$sp" "$u" "$p" "$gate"
done
exit $failed
