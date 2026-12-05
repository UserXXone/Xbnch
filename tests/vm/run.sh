#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
#
# Smoke tests run inside the vmtest VM. Any failure exits non-zero.
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
X=$ROOT/xbnch
WL=$ROOT/build/tests/why_workload

echo "kernel: $(uname -r)"
mountpoint -q /sys/kernel/debug || mount -t debugfs none /sys/kernel/debug || true
mountpoint -q /sys/fs/bpf || mount -t bpf none /sys/fs/bpf || true

"$X" --version

echo "== syscalls -a -d 1"
out=$("$X" syscalls -a -d 1)
echo "$out" | head -5
echo "$out" | grep -q '^SYSCALL'

echo "== syscalls -- /bin/true"
out=$("$X" syscalls -- /bin/true 2>&1)
echo "$out" | grep -q execve

echo "== why -d 2 with a CPU hog"
"$WL" --cpu 1 --time 4 &
wl=$!
out=$("$X" why -d 2)
wait $wl
echo "$out" | head -8
echo "$out" | grep -q '^VERDICT: '

echo "== why: RSS growth of a process that starts and ends in the window"
( sleep 1.5; "$WL" --mem 64 --time 0.3 ) &
out=$("$X" why --raw -d 4)
wait
mib=$(echo "$out" | awk '$2 == "why_workload" { m = $10 } END { printf "%d", m / 1048576 }')
echo "exit RSS growth: $mib MiB"
[ "$mib" -ge 60 ] && [ "$mib" -le 100 ]

echo "vm smoke tests passed"
