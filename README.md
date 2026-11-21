<!-- SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause -->
# xbnch

xbnch is a small, open source Linux diagnosis tool built on eBPF. It answers
two questions with a single binary and low overhead:

- `xbnch syscalls`: which system calls does a program make, how often, and
  how long do they take? (like `strace -c`, without slowing the target down
  as much). Works, see [Usage](#usage) and [Overhead](#overhead).
- `xbnch why`: why is this system slow? *Planned.*

Status: early development, nothing is released yet.

## Build

```sh
git clone --recurse-submodules https://github.com/UserXXone/Xbnch.git
cd Xbnch
make
./xbnch --version
```

Run the unit tests with `make test` (no root needed) and the integration
tests with `sudo make test-integration`.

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

## Usage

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

## Design

See [docs/superpowers/specs/2026-11-21-xbnch-design.md](docs/superpowers/specs/2026-11-21-xbnch-design.md)
(in Turkish) and the implementation plans under `docs/superpowers/plans/`.

## License

`GPL-2.0 OR BSD-2-Clause`, the same dual license as libbpf. See `LICENSES/`.
