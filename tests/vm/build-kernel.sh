#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause
#
# Build a small x86_64 kernel for vmtest: BTF, BPF, PSI, schedstats, IO
# accounting and the virtio/9p drivers vmtest needs, all built in.
#
# Usage: tests/vm/build-kernel.sh VERSION OUTFILE
set -euo pipefail

v=$1
out=$2
work=${WORK:-$(mktemp -d)}
major=${v%%.*}

# Checksums from kernel.org's sha256sums.asc, its PGP signature checked
# once (Kernel.org checksum autosigner, B8868C80BA62A1FFFAF5FDA9632D3A06589DA6B1).
# Kept here so the CDN alone cannot hand us another file. A new version in
# ci.yml needs its line here.
case $v in
5.15.227) want=e866c524090e8d268eb49431f747ed561ef7fa27030073f40c4bf2e6bc9bd5fe ;;
6.1.193) want=e47276bbbc8aa191c5421ff2f6e0da87e25073042bc242e4afb1e53ab4ddcd80 ;;
*) echo "no known sha256 for linux-$v.tar.xz: add it to $0" >&2; exit 1 ;;
esac

cd "$work"
curl -sSfL -o "linux-$v.tar.xz" \
	"https://cdn.kernel.org/pub/linux/kernel/v$major.x/linux-$v.tar.xz"
echo "$want  linux-$v.tar.xz" | sha256sum -c -
tar xf "linux-$v.tar.xz"
cd "linux-$v"

make -s defconfig
c=scripts/config
$c -e DEBUG_INFO -d DEBUG_INFO_REDUCED -d DEBUG_INFO_SPLIT \
   -e DEBUG_INFO_DWARF_TOOLCHAIN_DEFAULT -e DEBUG_INFO_BTF \
   -e BPF -e BPF_SYSCALL -e BPF_JIT -e BPF_EVENTS -e FTRACE -e KPROBES \
   -e PSI -e SCHED_INFO -e SCHEDSTATS -e TASKSTATS -e TASK_XACCT \
   -e TASK_IO_ACCOUNTING -e CGROUPS -e MEMCG -e BLK_CGROUP \
   -e VIRTIO -e VIRTIO_PCI -e VIRTIO_CONSOLE -e VIRTIO_BLK \
   -e NET_9P -e NET_9P_VIRTIO -e 9P_FS -e 9P_FS_POSIX_ACL \
   -e DEVTMPFS -e DEVTMPFS_MOUNT -e TMPFS -e OVERLAY_FS
# fentry (exit RSS of short processes) needs the function tracer: on for
# 6.x, off for 5.15 so the fallback without it is tested too.
case $v in 5.*) ;; *) $c -e FUNCTION_TRACER ;; esac
make -s olddefconfig
case $v in 5.*) ;; *) grep -q '^CONFIG_FUNCTION_TRACER=y' .config ;; esac
for o in DEBUG_INFO_BTF PSI SCHED_INFO TASK_IO_ACCOUNTING 9P_FS NET_9P_VIRTIO; do
	grep -q "^CONFIG_$o=y" .config || { echo "missing CONFIG_$o" >&2; exit 1; }
done
start=$(date +%s)
make -s -j"$(nproc)" bzImage
echo "built $v in $(( $(date +%s) - start )) s"
cp arch/x86/boot/bzImage "$out"
