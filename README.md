<!-- SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause -->
# xbnch

xbnch is a small, open source Linux diagnosis tool built on eBPF. It answers
two questions with a single binary and low overhead:

- `xbnch syscalls`: which system calls does a program make, how often, and
  how long do they take? (like `strace -c`, without slowing the target down
  as much). Works. Overhead numbers are still to be measured.
- `xbnch why`: why is this system slow? *Planned.*

Status: early development, nothing is released yet.

## Build

```sh
git clone --recurse-submodules https://github.com/UserXXone/Xbnch.git
cd Xbnch
make
./xbnch --version
```

Run the unit tests with `make test` (no root needed).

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
