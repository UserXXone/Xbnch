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

## Design

See [docs/superpowers/specs/2026-11-21-xbnch-design.md](docs/superpowers/specs/2026-11-21-xbnch-design.md)
(in Turkish) and the implementation plans under `docs/superpowers/plans/`.

## License

`GPL-2.0 OR BSD-2-Clause`, the same dual license as libbpf. See `LICENSES/`.
