<!-- SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause -->
# xbnch and libbpf-tools: overlap study (roadmap D1)

Checked 2026-12-02 against `iovisor/bcc` master (`libbpf-tools/`). Plan:
`docs/superpowers/plans/2026-12-02-xbnch-upstream-roadmap.md`.

## `xbnch syscalls` vs `libbpf-tools/syscount`

`syscount` options: `-p PID`, `-i`, `-d`, `-T TOP`, `-c CGROUP`,
`-x` (failed calls only), `-e ERRNO`, `-L` (latency), `-m`, `-P` (per
process instead of per syscall), `-l`. Output columns: `SYSCALL` (or
`PID COMM`), `COUNT`, and with `-L` the total `TIME`. The BPF side uses
`raw_syscalls/sys_enter`/`sys_exit` with a single `filter_pid`.

| | syscount | xbnch syscalls |
|---|---|---|
| whole system, one PID, cgroup | yes | system, PID (`-f` children) |
| run a command and trace it with its children | no | yes (`-- CMD`) |
| calls and errors in one table | no (`-x` filters to failures) | yes |
| latency | total only (`-L`) | total, average, max |
| latency histogram per syscall | no | `--hist NAME` |
| per thread | no (`-P` is per process) | `-t` |
| JSON | no (PR #5281 "metric output", open since 2025) | `--json` |
| cgroup filter, errno filter | yes | no |

**Decision:** do not propose `xbnch syscalls` as a new tool; it would be a
second `syscount`. Its extras can go to `syscount` as small, separate PRs,
the size bcc merges regularly (e.g. #4991, #4637, #4398 in the Python
tool, #3995):

1. errors column next to the count (without `-x`), keeping `-x`/`-e` as
   filters;
2. average and maximum latency with `-L`;
3. per-thread aggregation;
4. a latency histogram for one syscall.

Command mode (`-- CMD` with children) is the part with the most value and
the most code (fork tracking); propose it only after 1-2 have landed.
JSON should wait for #5281 to be decided.

## `xbnch why` vs libbpf-tools

Related tools, each answering one part of the question:

- `runqlat`, `runqlen`, `runqslower`, `cpudist`: CPU run queue wait and
  on-CPU time, histograms, system wide or per PID.
- `offcputime`, `wakeuptime`: where tasks block, by stack.
- `biolatency`, `biotop`, `biosnoop`, `biostacks`: block I/O.
- `drsnoop`: direct reclaim events per process; `memleak`, `oomkill`.

None reads PSI (no issue or tool in bcc mentions PSI or "pressure stall"),
and none combines CPU, I/O and memory to name a bottleneck and the process
behind it. That is the new part of `xbnch why`.

**Decision:** `xbnch why` is the libbpf-tools candidate. Before any code
(roadmap D2), the owner opens a discussion issue in `iovisor/bcc` with:
the question it answers, an example output, the data sources (PSI plus the
BPF programs), the overhead numbers from the README, and the kernel range.
The issue should ask whether a tool that reads `/proc/pressure` and gives
a verdict fits libbpf-tools, which so far are single-purpose tools.
A port would follow libbpf-tools style: argp options, its vmlinux.h, no
JSON, no `libxbnch` dependency.

## Order

1. After the first kernel patch (B2) is out: `syscount` PR 1 (errors
   column), then 2.
2. The `why` discussion issue in parallel; port only if the answer is
   positive.
