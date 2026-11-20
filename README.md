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
getppid         0.798      1.066     34.644      33.6%    4242.3%     126x
tar             1.010      1.165     19.822      15.4%    1863.0%     121x
gzip            3.507      3.507      3.775       0.0%       7.7%      inf
make           14.031     14.019     17.256      -0.1%      23.0%      inf
```

- `getppid`: 1M calls of the cheapest syscall, the worst case for any
  syscall tracer (about 270 ns added per traced syscall on this VM).
- `tar`: archiving ~35k small cached files to a pipe, very syscall-dense.
- `gzip`, `make` (building libbpf with `-j1`): typical workloads.

## Design

See [docs/superpowers/specs/2026-11-21-xbnch-design.md](docs/superpowers/specs/2026-11-21-xbnch-design.md)
(in Turkish) and the implementation plans under `docs/superpowers/plans/`.

## License

`GPL-2.0 OR BSD-2-Clause`, the same dual license as libbpf. See `LICENSES/`.
