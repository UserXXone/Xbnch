<!-- SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause -->
# What xbnch works around in the kernel (roadmap E1)

Each entry: what xbnch needs, what the kernel offers, how xbnch copes, and
whether it is a gap worth a kernel patch. Checked against bpf-next
`c846c9845` on 2026-12-02. Plan:
`docs/superpowers/plans/2026-12-02-xbnch-upstream-roadmap.md`.

## 1. Per-task time in uninterruptible sleep and in reclaim

- **Need:** how long each process waited on I/O (D state) and on direct
  reclaim during the window.
- **Kernel:** per-task counters exist in delay accounting
  (`include/linux/delayacct.h`: `blkio_delay`, `freepages_delay`,
  `swapin_delay`, `thrashing_delay`, `compact_delay`, ...), but they are
  only collected when `kernel.task_delayacct=1` (off by default;
  `Documentation/admin-guide/sysctl/kernel.rst` says enabling it "incurs a
  small amount of overhead in the scheduler"). `blkio_delay` counts only
  synchronous block I/O, not every D-state sleep.
- **xbnch:** traces `sched_switch`/`sched_wakeup` for D state and
  `mm_vmscan_{direct,memcg}_reclaim_begin/end` for reclaim
  (`src/bpf/why.bpf.c`), which costs 2.5 % of one CPU at 80k context
  switches per second (README, Overhead).
- **Gap?** Not missing, but off by default. Worth measuring: xbnch could use
  delayacct when it is on (no tracing needed) and keep tracing otherwise.
  A kernel patch would only make sense with numbers that show delayacct's
  cost is lower than tracing and could be on by default; that is a big
  claim, not a first RFC.

## 2. D state is not always I/O

- **Need:** separate waiting for I/O from other uninterruptible sleeps (NFS,
  locks); README "Known limits" lists this.
- **Kernel:** `task_struct::in_iowait` (`include/linux/sched.h`) marks
  sleeps in `io_schedule()`, which is exactly what PSI counts as I/O.
- **xbnch:** reads `in_iowait` at `sched_switch` and shows IO-WAIT and
  D-OTHER separately (done after 0.1.0).
- **Gap?** No. This is an xbnch improvement: read `in_iowait` at
  `sched_switch` and split IO-WAIT from other D-state time. Belongs in the
  xbnch backlog, not upstream.

## 3. PSI per process

- **Need:** "which process is stalled", PSI answers "how much of the
  system (or a cgroup) is stalled".
- **Kernel:** PSI exists system wide (`/proc/pressure/*`) and per cgroup v2
  (`cpu.pressure`, `io.pressure`, `memory.pressure`), not per task, by
  design (`include/linux/psi_types.h` counts tasks per state per CPU).
- **xbnch:** uses system PSI for the verdict and its own per-process
  counters (run queue wait, D state, reclaim) for attribution.
- **Gap?** No. Per-task stall time is what delay accounting (entry 1)
  already is. Per-cgroup PSI could be added to xbnch for containers.

## 4. RSS growth of processes that exit

- **Need:** memory growth of short-lived processes.
- **Kernel:** `/proc/PID/status` (`VmRSS`, `VmHWM`) while alive; taskstats
  reports `hiwater_rss` at exit through netlink.
- **xbnch:** reads `/proc` at the start and the end; since after 0.1.0 it
  also reads the RSS at fork/exec and the peak (`hiwater_rss`) at
  `taskstats_exit()` for processes that start and end inside the window.
  `signal_struct::maxrss` was not usable: exec and fork carry the
  parent's peak into it.
- **Gap?** No. xbnch can read `mm->hiwater_rss` at `sched_process_exit` with
  CO-RE, or listen to taskstats. xbnch backlog.

## 5. Old kernels

- `sched_switch` has a `prev_state` argument only since 5.18; xbnch reads
  `task_struct::__state` instead (`src/bpf/why.bpf.c`). Historical, fixed
  upstream already, nothing to send.

## Result

No entry is a kernel gap strong enough for an RFC today (E2 is not
triggered). Two come out as xbnch work instead (both done after 0.1.0): use `in_iowait` (2) and
`hiwater_rss` at exit (4). Entry 1 is the only kernel-side topic, and only
after xbnch measures delayacct against its own tracing.
