<!-- SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause -->
# Working upstream

Notes for sending xbnch-related work to the Linux kernel (BPF) and
libbpf-tools. Plan: `docs/superpowers/plans/2026-12-02-xbnch-upstream-roadmap.md`.

## Environment (roadmap A1, 2026-12-02)

`bpf-next` is cloned on the VDS outside this repo:

```sh
git clone --depth 1 https://git.kernel.org/pub/scm/linux/kernel/git/bpf/bpf-next.git
```

(2.1 GB checkout, 75 s.) Building the BPF selftests there
(`make -C tools/testing/selftests/bpf -j2 -k VMLINUX_BTF=/sys/kernel/btf/vmlinux`)
does **not** work on the VDS, and it would not be enough if it did:

- `lld` is missing (`clang: error: invalid linker name in argument
  '-fuse-ld=lld'` for `liburandom_read.so`); `rst2man` is missing for the docs
  target. Both are packages (`lld`, `python3-docutils`) and easy to fix.
- Memory is the real limit: a single `cc1` reached 1.85 GB with `-j2` on a
  3 GB machine, 100 MB were left, so the build was stopped before the
  memory reaper killed something else. The kernel build hit the same limit
  in the vmtest spike.
- `Documentation/bpf/bpf_devel_QA.rst` says to run the selftests of the
  same tree as the running kernel ("Do not expect that the BPF selftest
  from the latest mainline tree will pass all the time"). The VDS runs
  6.8, so bpf-next selftests on it would fail for reasons unrelated to a
  patch.

**Decision:** patches are written and style-checked on the VDS
(`scripts/checkpatch.pl`, `scripts/get_maintainer.pl` work from the clone),
and built and tested elsewhere:

1. **Our own GitHub Actions:** build the bpf-next kernel and the selftests
   (same pattern as `tests/vm/build-kernel.sh`, on a standard runner with
   far more memory than the VDS, cached),
   run the relevant `test_progs -t NAME` in vmtest. Used before anything
   is posted.
2. **BPF CI** (`github.com/kernel-patches/bpf`, see bpf_devel_QA.rst "How
   do I run BPF CI on my changes"): a PR from the owner's fork against
   `bpf-next_base`. This is public, so the owner opens it.
