<!-- SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause -->
# Changelog

All notable changes to xbnch are listed here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and the project
uses [Semantic Versioning](https://semver.org/).

## [Unreleased]

### Security

- CI: the GitHub Actions (`checkout`, `cache`, `upload-artifact`,
  `download-artifact`) are pinned to commit SHAs instead of the movable
  `v4` tag.

## [0.2.0] - 2026-12-06

### Changed

- `xbnch why`: uninterruptible sleep is split into `IO-WAIT` (the task
  slept in `io_schedule()`, as PSI counts I/O) and the new `D-OTHER`
  column (locks, vfork, ...). The I/O verdict uses only `IO-WAIT`, so a
  process stuck on a lock is no longer called an I/O bottleneck. JSON
  keeps `dstate_ns` (all uninterruptible sleep) and adds `iowait_ns`.
- `xbnch why`: processes that start and end inside the window (a compiler
  run by `make`, a short script) now show their peak RSS growth; before,
  only processes alive at the end had one. The memory verdict can name
  them.
- `xbnch syscalls`: calls of 32-bit processes are shown as `compat:N`
  with their i386 number (JSON: `"compat": true`); they were named after
  the x86_64 table (32-bit `getppid` appeared as `semget`).
- `xbnch syscalls`: the last histogram slot is open-ended (`-> inf`, JSON
  `high` null); calls of 2.1 s and more were labelled 1.07-2.1 s.
- `--top 0` shows all rows, as `docs/json.md` said; `-d`/`-i` refuse
  `nan` and `inf`; `-p` refuses a thread ID, which traced nothing.
- Release builds run the whole CI first; checkpatch and the test kernels
  are checked against pinned checksums.

### Fixed

- `xbnch why`: a process already in uninterruptible sleep when the
  window opened (a hung NFS or disk wait) was not counted at all.
- `xbnch why`: a task preempted while about to sleep could be charged
  running time as uninterruptible sleep.
- Process names with control characters are shown with `?` in text
  output, so a name cannot rewrite the terminal.
- Write errors (full disk) and allocation failures now give exit
  status 2 instead of 0 or a wrong message.
- `xbnch syscalls -- CMD`: Ctrl+C at start-up could hang, a failed
  report left the command running, and calls made right before the end
  of an interval run could be lost.
- `1048575` bytes was printed as `1024.0 KiB`.
- A failed bpftool run no longer leaves an empty `vmlinux.h` behind;
  `make workloads` builds the test programs.
- `mkdeb.sh` stops with a message when `dpkg-shlibdeps` fails.

## [0.1.0] - 2026-12-02

First release.

### Added

- `xbnch syscalls`: per system call counts, errors and latency (total,
  average, maximum, optional log2 histogram with `--hist`) for a command
  (`-- CMD`), a process (`-p PID`) or the whole system (`-a`), optionally
  per thread (`-t`) and in intervals (`-i`). Like `strace -c`, but the
  counting happens in the kernel.
- `xbnch why`: samples the system for a few seconds and names the
  bottleneck (CPU, I/O or memory) and the process most likely behind it,
  from PSI and BPF data (run queue wait, D state, direct reclaim, CPU time,
  disk bytes, RSS growth).
- `--json` for both subcommands, schema 1 (`docs/json.md`); with `-i`, one
  JSON object per line.
- `make install` / `make uninstall` and the `xbnch(8)` man page.
- `make deb` and a `.deb` package for Ubuntu 22.04+ and Debian 12+,
  attached to the GitHub release with its SHA-256 checksum.
- CI: build with gcc and clang, unit tests, checkpatch, and smoke tests on
  Linux 5.15 and 6.1 in a VM (vmtest), including a check that a broken BPF
  program fails the job.

### Supported kernels

Linux 5.15 or newer with BTF (`CONFIG_DEBUG_INFO_BTF=y`), x86_64. Tested on
5.15.227 and 6.1.193 in CI and on 6.8 on the development machine. See
[Supported kernels](README.md#supported-kernels).

### Overhead

Measured on a 3 CPU VM with kernel 6.8 (full tables in
[Overhead](README.md#overhead)):

- `xbnch syscalls -- CMD`: +3.0 % on `make`, -0.2 % on `gzip`, +9.1 % on a
  syscall-dense `tar`, +32 % on a loop of one million `getppid` calls (the
  worst case; strace: +4964 %).
- `xbnch why` while sampling: within the noise on `make`, +5.5 % on a
  workload with 80k context switches per second (the worst case).

[Unreleased]: https://github.com/UserXXone/Xbnch/compare/v0.2.0...HEAD
[0.2.0]: https://github.com/UserXXone/Xbnch/compare/v0.1.0...v0.2.0
[0.1.0]: https://github.com/UserXXone/Xbnch/releases/tag/v0.1.0
