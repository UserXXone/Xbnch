#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
#
# Measure how much "xbnch syscalls" slows down the traced command, next to
# "strace -c -f". Only the traced command is timed (bench/timeit), not the
# tracer's start-up. Modes run interleaved, the median of RUNS runs is used.
#
# Usage: sudo make bench
#   RUNS=5 CPU=1 WORKLOADS="getppid tar gzip make" bench/overhead.sh
#
# Gate (design doc, G3): every workload must be slowed down at most a tenth
# as much as by strace; gzip and make (typical workloads) must also stay
# below 5 %. getppid and tar are syscall-dense worst cases: published, but
# without the 5 % limit.

set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
XBNCH=$ROOT/xbnch
TIMEIT=$ROOT/build/bench/timeit
LOOP=$ROOT/build/bench/getppid_loop
RUNS=${RUNS:-5}
CPU=${CPU:-1}
WORKLOADS=${WORKLOADS:-getppid tar gzip make}
WORK=/dev/shm/xbnch-bench

if [ "$(id -u)" != 0 ]; then
	echo "overhead.sh: run as root" >&2
	exit 2
fi
for t in strace taskset gzip tar make "$XBNCH" "$TIMEIT" "$LOOP"; do
	command -v "$t" > /dev/null || { echo "overhead.sh: missing $t" >&2; exit 2; }
done

# Everything runs as root in every mode, also under sudo.
unset SUDO_UID SUDO_GID SUDO_USER

rm -rf -- "${WORK:?}"
mkdir -p "$WORK"
trap 'rm -rf -- "${WORK:?}"' EXIT

# run MODE CMD...: run CMD pinned to $CPU under MODE; its time ends up in $WORK/t.
# stdout goes to a pipe (not /dev/null, which GNU tar special-cases).
run() {
	local mode=$1
	shift
	local pre=(taskset -c "$CPU" "$TIMEIT" "$WORK/t")

	rm -f "$WORK/t"
	case $mode in
	base)	"${pre[@]}" "$@" ;;
	xbnch)	"$XBNCH" syscalls -- "${pre[@]}" "$@" ;;
	strace)	strace -c -f -o /dev/null "${pre[@]}" "$@" ;;
	esac 2> /dev/null | cat > /dev/null || true
	if [ ! -s "$WORK/t" ]; then
		echo "overhead.sh: '$*' did not run in mode $mode" >&2
		exit 2
	fi
}

noprep() { :; }
prep_make() { rm -rf -- "${WORK:?}/libbpf"; }

declare -A med

# measure NAME PREP CMD...
measure() {
	local name=$1 prep=$2
	local m r
	shift 2

	echo "measuring $name ..." >&2
	for r in 1 2; do		# warm caches
		$prep
		run base "$@"
	done
	for m in base xbnch strace; do
		: > "$WORK/times.$m"
	done
	for r in $(seq "$RUNS"); do
		for m in base xbnch strace; do
			$prep
			run "$m" "$@"
			cat "$WORK/t" >> "$WORK/times.$m"
		done
	done
	for m in base xbnch strace; do
		med[$name.$m]=$(sort -g "$WORK/times.$m" |
			awk '{ a[NR] = $1 } END { print a[int((NR + 1) / 2)] }')
	done
}

for w in $WORKLOADS; do
	case $w in
	getppid) measure getppid noprep "$LOOP" 1000000 ;;
	tar)	 measure tar noprep tar -cf - /usr/include /usr/lib/python3 /usr/share ;;
	gzip)	 find /usr/lib/x86_64-linux-gnu -maxdepth 1 -type f -name '*.so*' -print0 |
			 xargs -0 cat 2> /dev/null | head -c 64M > "$WORK/input.bin" || true
		 measure gzip noprep gzip -c "$WORK/input.bin" ;;
	make)	 measure make prep_make make -s -C "$ROOT/libbpf/src" BUILD_STATIC_ONLY=1 \
			 OBJDIR="$WORK/libbpf" -j1 ;;
	*)	 echo "overhead.sh: unknown workload $w" >&2; exit 2 ;;
	esac
done

pct() { awk -v a="$1" -v b="$2" 'BEGIN { printf "%.1f", (a / b - 1) * 100 }'; }

mitig=default
grep -qw 'mitigations=off' /proc/cmdline && mitig=off

echo
echo "xbnch overhead benchmark, $(date -u +%Y-%m-%d)"
echo "kernel:   $(uname -r), $(systemd-detect-virt 2> /dev/null || echo unknown) VM"
echo "cpu:      $(lscpu | sed -n 's/^Model name: *//p'), $(nproc) CPUs, mitigations $mitig"
echo "method:   command pinned to CPU $CPU, median of $RUNS runs, times in seconds"
echo "gate:     >= 10x less slowdown than strace everywhere; < 5 % for gzip and make"
echo
printf '%-10s %10s %10s %10s %10s %10s %8s  %s\n' \
	WORKLOAD BASE XBNCH STRACE XBNCH% STRACE% RATIO GATE
failed=0
for w in $WORKLOADS; do
	b=${med[$w.base]} x=${med[$w.xbnch]} s=${med[$w.strace]}
	xp=$(pct "$x" "$b")
	sp=$(pct "$s" "$b")
	ratio=$(awk -v x="$xp" -v s="$sp" 'BEGIN { if (x <= 0) print "inf"; else printf "%.0fx", s / x }')
	limit=5
	case $w in getppid | tar) limit=1000000 ;; esac
	if awk -v x="$xp" -v s="$sp" -v l="$limit" 'BEGIN { exit !(x < l && (x <= 0 || s >= 10 * x)) }'; then
		gate=PASS
	else
		gate=FAIL
		failed=1
	fi
	printf '%-10s %10.3f %10.3f %10.3f %9s%% %9s%% %8s  %s\n' \
		"$w" "$b" "$x" "$s" "$xp" "$sp" "$ratio" "$gate"
done
exit $failed
