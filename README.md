<!-- SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause -->
# xbnch

xbnch is a small, open source Linux diagnosis tool built on eBPF. It answers
two questions with a single binary and low overhead:

- `xbnch syscalls`: which system calls does a program make, how often, and
  how long do they take? (like `strace -c`, without slowing the target down
  as much). Works, see [`xbnch syscalls`](#xbnch-syscalls) and [Overhead](#overhead).
- `xbnch why`: why is this system slow? Samples the whole system for a few
  seconds and names the bottleneck (CPU, I/O or memory) and the process
  most likely behind it, with the numbers. Works, see [`xbnch why`](#xbnch-why).

Status: 0.2.0. Changes are listed in
[CHANGELOG.md](CHANGELOG.md).

## Build

```sh
git clone --recurse-submodules https://github.com/UserXXone/Xbnch.git
cd Xbnch
make
./xbnch --version
```

Run the unit tests with `make test` (no root needed) and the integration
tests with `sudo make test-integration`.

## Install

From source:

```sh
make
sudo make install            # /usr/local/sbin/xbnch and man xbnch(8)
sudo make install PREFIX=/usr DESTDIR=/tmp/stage   # for packaging
sudo make uninstall
```

As a Debian package (Ubuntu 22.04+, Debian 12+), from the
[releases page](https://github.com/UserXXone/Xbnch/releases) (the `.deb`
and its `.sha256` file):

```sh
sha256sum -c xbnch_0.2.0_amd64.deb.sha256
sudo apt install ./xbnch_0.2.0_amd64.deb
```

or built yourself:

```sh
make deb                     # build/xbnch_VERSION_ARCH.deb
sudo apt install ./build/xbnch_*.deb
```

`man xbnch` lists every option; the JSON output is described in
[docs/json.md](docs/json.md).

### Requirements

- Linux 5.15 or newer with `CONFIG_DEBUG_INFO_BTF=y`
  (`/sys/kernel/btf/vmlinux` must exist), x86_64
- `clang`, `make`, `bpftool`, `libelf-dev`, `zlib1g-dev`
- Root privileges to run the BPF programs

On Ubuntu 24.04 / Debian 12:

```sh
sudo apt install clang llvm make libelf-dev zlib1g-dev bpftool
```

(on Ubuntu the package providing `bpftool` is `linux-tools-generic`.)

### Supported kernels

| Kernel | Where it is tested |
|--------|--------------------|
| 5.15.227 | CI, in a VM ([vmtest](https://github.com/danobi/vmtest)) |
| 6.1.193 | CI, in a VM (vmtest) |
| 6.8 | development machine, full integration tests |

In CI every push and pull request builds xbnch, boots each kernel in QEMU,
loads all BPF programs and runs `syscalls` and `why` (`tests/vm/run.sh`).
A second run with a deliberately broken BPF program must fail, so the job
cannot pass by skipping the tests. Other kernels from 5.15 on should work
but are not tested.

## `xbnch syscalls`

Run a command and see what it spends its system call time on. With a
command, the table goes to stderr so it does not mix with the command's own
output (`-o FILE` writes it to a file instead):

```
$ sudo xbnch syscalls --top 8 -- tar -C / -cf /dev/null usr/include
Traced tar for 0.03 s.
SYSCALL                  COUNT    ERRORS     TOTAL(ms)     AVG(us)     MAX(us)
newfstatat                4804         0         8.688       1.808     123.797
getdents64                 474         0         2.888       6.094     281.267
openat                     273        24         0.541       1.982      11.080
close                      256         0         0.397       1.551      16.277
execve                       1         0         0.343     343.032     343.032
fstat                      724         0         0.313       0.433      16.844
mmap                        22         0         0.119       5.402      13.752
fcntl                      477         0         0.093       0.195       0.860
```

The command runs as the user who called `sudo` (or `-u USER`), not as root,
and its children are traced too.

Attach to a running process for two seconds:

```
$ sudo xbnch syscalls -p $(pidof dd) -d 2
Tracing the process ... Hit Ctrl-C to end.
Traced the process for 2.01 s.
SYSCALL                  COUNT    ERRORS     TOTAL(ms)     AVG(us)     MAX(us)
read                    808942         0       359.939       0.445      62.359
write                   808942         0       204.751       0.253      35.376
```

Show the latency distribution of one system call:

```
$ sudo xbnch syscalls --top 3 --hist openat -- find /usr/share/doc -name '*.gz' > /dev/null
Traced find for 0.03 s.
SYSCALL                  COUNT    ERRORS     TOTAL(ms)     AVG(us)     MAX(us)
getdents64                1758         0         4.215       2.397     312.204
newfstatat                1758         0         2.482       1.412      14.472
openat                     901        12         1.571       1.743      14.048

    ns               : count    distribution
  1024 -> 2047       : 799      |****************************************|
  2048 -> 4095       : 90       |****                                    |
  4096 -> 8191       : 9        |                                        |
  8192 -> 16383      : 3        |                                        |
```

Other options: `-a` traces the whole system, `-f` follows the children of
`-p PID`, `-i SECONDS` prints a table every interval, `-t` breaks the results
down per thread. See `xbnch syscalls --help`.

Calls made by 32-bit processes have other numbers; they are shown as
`compat:N` with their i386 number. The exit status of a traced command is
not passed on; xbnch prints it on stderr.

### JSON

`--json` writes the same results as a JSON document (nanoseconds and bytes
as integers) for scripts. With a command the document follows the command's
own output on stdout; use `-o FILE` to keep them apart. With `-i SECONDS`
every interval is one line.

```
$ sudo xbnch syscalls --json -o res.json -- ls > /dev/null; jq '.syscalls[0]' res.json
{
  "name": "execve",
  "nr": 59,
  "count": 1,
  "errors": 0,
  "total_ns": 419849,
  "avg_ns": 419849,
  "max_ns": 419849
}
```

## `xbnch why`

Sample the system (10 s by default) and get a one-line verdict backed by
two tables: who waited (for a CPU, for I/O, in other uninterruptible
sleep, in memory reclaim) and who used the most (CPU time, disk bytes, RSS growth).

Six busy threads on a 3-CPU machine (the test load generator
`build/tests/why_workload --cpu 6`, built by `make workloads`):

```
$ sudo xbnch why -d 5 --top 3
Sampling the system for 5.0 s ...
Sampled 5.25 s.
VERDICT: CPU contention: 'why_workload' (pid 881304, parent 'bash' pid 881303) used 2.9 of 3 CPUs; 25 processes waited 20.1 s for a CPU (PSI cpu 95%).

WAITING              PID   CPU-WAIT    IO-WAIT    D-OTHER    RECLAIM
why_workload      881304    16.12 s     0.00 s     0.00 s     0.00 s
claude              9123     3.91 s     0.00 s     0.00 s     0.00 s
sshd              881313     0.02 s     0.00 s     0.00 s     0.00 s

CONSUMING            PID   CPU-TIME    DISK-RD    DISK-WR  RSS-GROWTH
why_workload      881304    15.13 s        0 B        0 B         0 B
claude              9123     0.52 s        0 B        0 B  +616.0 KiB
sshd              881313     0.06 s        0 B    4.0 KiB         0 B
```

Synchronous direct writes (`why_workload --io FILE`):

```
$ sudo xbnch why -d 5 --top 1
Sampling the system for 5.0 s ...
Sampled 5.01 s.
VERDICT: I/O wait: 3 processes waited 3.7 s for I/O (PSI io 45%); top disk user 'why_workload' (pid 881345, parent 'bash' pid 881344) read 135.3 MiB, wrote 135.3 MiB.

WAITING              PID   CPU-WAIT    IO-WAIT    D-OTHER    RECLAIM
why_workload      881345     0.03 s     3.74 s     0.00 s     0.00 s

CONSUMING            PID   CPU-TIME    DISK-RD    DISK-WR  RSS-GROWTH
why_workload      881345     1.23 s  135.3 MiB  135.3 MiB         0 B
```

A process that sleeps uninterruptibly without doing I/O (here a parent
waiting for its vfork child, `why_workload --vfork 10`) shows up under
`D-OTHER` and is not called an I/O bottleneck:

```
$ sudo xbnch why -d 5 --top 1
Sampling the system for 5.0 s ...
Sampled 5.02 s.
VERDICT: No significant bottleneck found (PSI cpu 0% io 0% memory 0%); busiest: 'claude' (pid 9123, parent 'tmux: server' pid 9122) used 0.1 CPUs.

WAITING              PID   CPU-WAIT    IO-WAIT    D-OTHER    RECLAIM
why_workload      881351     0.00 s     0.00 s     4.66 s     0.00 s

CONSUMING            PID   CPU-TIME    DISK-RD    DISK-WR  RSS-GROWTH
claude              9123     0.60 s        0 B        0 B    -4.2 MiB
```

Ctrl+C ends the window early. `--top N` sets the rows per table, `-o FILE`
writes the report to a file.

### How the verdict is made

A resource is called a bottleneck only if two independent measurements
agree: the kernel's pressure stall information (PSI, `/proc/pressure/*`,
over the window) and the waits xbnch measured per process. If no resource
passes, the verdict is `No significant bottleneck found`.

| Resource | PSI "some" | Measured waiting, average tasks |
|---|---|---|
| CPU | >= 10 % | >= 0.5 (time runnable but not running) |
| I/O | >= 10 % | >= 0.5 (time waiting for I/O, `IO-WAIT`) |
| Memory | >= 10 % | >= 0.1 (time in reclaim; only part of a memory stall) |
| any, without PSI | not used | >= 1.0 |

The resource with the highest PSI wins. Swapping also shows up as I/O, so
if the process waiting most for I/O is also stuck in reclaim, the verdict
is memory. The process named is the top CPU user (CPU), the top disk user
(I/O, else the top waiter), or the process stalled longest in reclaim
(memory), plus the largest RSS growth if it is at least 64 MiB. In JSON
`verdict.culprit` is one process: for memory, the largest RSS grower if
it grew at least 64 MiB, else the one stalled longest. The thresholds are
in `src/lib/verdict.h`.

### How it measures

- CPU time, CPU wait and disk bytes come from counters the kernel already
  keeps per thread (`sum_exec_runtime`, `sched_info.run_delay`, `ioac`),
  read by a BPF task iterator at the start and the end of the window; a
  thread that exits in between is counted when it exits. Nothing runs on
  the scheduler hot path for these.
- Uninterruptible sleep is traced from `sched_switch` to `sched_wakeup`.
  It is I/O wait (`IO-WAIT`) when the task went to sleep in
  `io_schedule()` (`task_struct::in_iowait`, the same test PSI uses for
  I/O); everything else is `D-OTHER` (mutexes, vfork, some file system
  waits). Reclaim stalls from `mm_vmscan_{direct,memcg}_reclaim_begin/end`.

### Known limits

- `IO-WAIT` is only what the kernel marks as I/O wait. A task blocked on a
  lock held by another task doing I/O (for example the journal) is
  `D-OTHER`, although it waits for I/O indirectly.
- RSS growth is the RSS at the end minus the RSS at the start. A process
  that starts (fork or exec) and ends inside the window shows its peak RSS
  growth instead, read just before its memory is freed (needs
  `CONFIG_TASKSTATS` and `CONFIG_FUNCTION_TRACER`, on in the usual
  distribution kernels; xbnch prints a note otherwise). A process
  that was already running and ends inside the window shows none.
- CPU wait needs `CONFIG_SCHED_INFO` and disk bytes
  `CONFIG_TASK_IO_ACCOUNTING`; both are on in the usual distribution
  kernels, xbnch prints a note otherwise.
- The process table holds 32768 processes; beyond that a warning is
  printed.

## Overhead

How much `xbnch syscalls -- CMD` slows CMD down, next to `strace -c -f`
(`sudo make bench`, see `bench/overhead.sh`; only the traced command is
timed, median of 5 runs, command pinned to one CPU):

```
kernel:   6.8.0-41-generic, vmware VM
cpu:      Intel(R) Xeon(R) Platinum 8168 CPU @ 2.70GHz, 3 CPUs, mitigations default

WORKLOAD         BASE      XBNCH     STRACE     XBNCH%    STRACE%    RATIO
getppid         0.795      1.051     40.271      32.1%    4963.7%     155x
tar             1.001      1.093     17.971       9.1%    1694.9%     186x
gzip            3.531      3.523      3.826      -0.2%       8.3%      inf
make           14.431     14.870     18.790       3.0%      30.2%      10x
```

- `getppid`: 1M calls of the cheapest syscall, the worst case for any
  syscall tracer (roughly 250 ns added per traced syscall on this VM).
- `tar`: archiving ~35k small cached files to a pipe, very syscall-dense.
- `gzip`, `make` (building libbpf with `-j1`): typical workloads.

Every syscall of the traced process is timed, so the cost grows with the
syscall rate: typical programs stay within a few percent, syscall-dense ones
pay more, but always far less than with strace. On this shared VM the
numbers vary by a few percentage points between runs (`make` measured
-0.1 % in an earlier run).

### `xbnch why`

What `xbnch why` costs while it samples (`sudo make bench-why`, see
`bench/why_overhead.sh`; median of 5 runs, with and without xbnch why
running in the background):

```
kernel:   6.8.0-41-generic, vmware VM
cpu:      Intel(R) Xeon(R) Platinum 8168 CPU @ 2.70GHz, 3 CPUs, mitigations default

WORKLOAD         BASE        WHY   SLOWDOWN  XBNCH-CPU    BPF-CPU
make           12.132     11.681      -3.7%      0.00%      0.06%
switch          5.007      5.283       5.5%      0.00%      2.46%
```

- `make`: building libbpf with `-j3`, a typical workload. The slowdown is
  within the noise of this VM (negative here). XBNCH-CPU is the xbnch
  process itself (below the 10 ms resolution of `/proc/<pid>/stat`),
  BPF-CPU the run time of its BPF programs, both as a share of one CPU.
- `switch`: two threads passing a byte back and forth over pipes, 200k
  round trips, about 80k context switches per second: the worst case for
  the `sched_switch` and `sched_wakeup` programs.

CPU time, CPU wait and disk bytes cost nothing while sampling: they are
read from kernel counters at the start and the end of the window.

## Upstream

Building xbnch turned up a libbpf bug: `bpf_program__attach_uprobe_multi()`
with a symbol list failed with `-ENOENT` on binaries without `.symtab`
(most distribution shared libraries). The fix was accepted into bpf-next on
2026-12-09 as commit `fd019e31d`:
[libbpf: Fix elf_resolve_syms_offsets() for binaries without .symtab](https://patchwork.kernel.org/project/netdevbpf/patch/15058002/)
([libbpf#953](https://github.com/libbpf/libbpf/issues/953)).

## Design

See [docs/superpowers/specs/2026-11-21-xbnch-design.md](docs/superpowers/specs/2026-11-21-xbnch-design.md)
(in Turkish) and the implementation plans under `docs/superpowers/plans/`.

## License

`GPL-2.0 OR BSD-2-Clause`, the same dual license as bpftool. See
[COPYING](COPYING) and `LICENSES/`; libbpf and the vendored `json_writer`
keep their own licenses.
