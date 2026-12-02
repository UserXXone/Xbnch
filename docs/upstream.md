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

## How a BPF patch goes upstream (roadmap A3)

Read from the bpf-next tree (2026-12-02): `Documentation/process/`
`submitting-patches.rst`, `coding-assistants.rst`, `generated-content.rst`,
`maintainer-netdev.rst` and `Documentation/bpf/bpf_devel_QA.rst`. The
documents win over these notes; reread them before the first patch.

### Tree and subject

- `bpf` tree: fixes only. Subject `[PATCH bpf]`. A `Fixes:` tag is
  mandatory.
- `bpf-next` tree: features, cleanups, tests, docs. Subject
  `[PATCH bpf-next]`. Most of our patches go here.
- `git format-patch --subject-prefix='PATCH bpf-next' --base=auto`; a
  series of more than one patch needs a cover letter (it becomes the merge
  commit text). Rebase on the target tree before sending.
- New version: `PATCH bpf-next v2`, always the whole series again, as a new
  thread (not a reply), with a changelog below `---` that links the
  previous version. Wait at least 24 hours between versions, do not wait
  weeks.
- bpf-next is closed during the merge window (two weeks after a release,
  until `-rc1`): do not send features then.
- More than 15 patches in one series: split it.

### Where to send

- `bpf@vger.kernel.org`; recipients from `scripts/get_maintainer.pl`.
  Patches that touch other subsystems Cc their lists too.
- Bugs too go to the list (never bugzilla), with the BPF maintainers and
  the authors of the buggy commit in Cc.
- Plain text mail only, no attachments, no HTML; `git send-email` or `b4`.
- Review status is in patchwork:
  `https://patchwork.kernel.org/project/netdevbpf/list/?delegate=121173`.
  First feedback usually takes 2-3 business days.

### What maintainers expect

- **Testing is a hard requirement.** Verifier changes need selftests;
  selftests are preferred over `samples/bpf`. Test on top of the target
  tree. For us: our Actions + vmtest, then BPF CI (see above).
- `scripts/checkpatch.pl --strict` clean, no new build warnings.
- A commit message that explains **why**, not only what. No empty
  messages.
- Answer review comments on the list, interleaved and trimmed, and address
  all of them in the next version.

### AI-assisted patches

- `coding-assistants.rst`: an AI agent **must not** add `Signed-off-by`.
  Only the human submitter certifies the DCO, after reviewing the code and
  taking full responsibility. The assistant never sends anything itself.
- For bugs found with AI help it lists the steps: read the whole process
  documentation first, verify with a reproducer, write and test the fix,
  `Fixes:` tag, `get_maintainer.pl`, and say explicitly what could not be
  built or tested. Vulnerabilities follow `security-bugs.rst` instead.
- `generated-content.rst`: be transparent in the changelog or cover letter
  about which tool was used, for which part, and how it was tested. The
  maintainers may review such patches more strictly or reject them; the
  submitter must understand and be able to defend every line.
- The tree has no defined `Assisted-by:` tag, and `checkpatch.pl` reports
  it ("Non-standard signature", or "Unrecognized email address" when it
  takes the line for an address). So kernel patches carry **no**
  `Assisted-by:` trailer; the commit message says in plain words that
  Claude Code was used, for which part, and how the author tested it, as
  `generated-content.rst` asks (owner's decision, 2026-12-02). Commits in
  this repo keep `Assisted-by: Claude Code`.

### Our workflow per patch

1. Claude: write the patch on a topic branch of the bpf-next clone, with
   tests; `checkpatch.pl --strict`; build and test in Actions/vmtest;
   draft the commit message, the tool-use note and the `get_maintainer.pl`
   recipient list; report what was and was not tested.
2. Owner: read and understand the patch, `git commit --amend -s`, open a
   BPF CI PR from their fork, then send with `b4 send` or `git send-email`.
3. Review: Claude drafts v2 from the comments; the owner decides, answers on
   the list and sends.

## First patch candidates (roadmap B1, 2026-12-02)

Checked against bpf-next `c846c9845` and the netdevbpf patchwork (search
API; lore.kernel.org refuses automated requests). Ranked by value for the
first patch: real, small, testable on the VDS, nobody working on it.

| # | Candidate | Tree | Effort | Risk |
|---|-----------|------|--------|------|
| 1 | libbpf: `elf_resolve_syms_offsets()` fails on binaries without `.symtab` | bpf (fix) | small | low |
| 2 | bpftool docs: `perf list` does not show link-based programs | bpf-next | small | low |
| 3 | bpftool docs: cgroup attach type names | bpf-next | small | low |
| 4 | libbpf: `bpf_core_type_matches()` and integer names / `char` signedness | bpf-next (RFC first) | medium-large | medium |

1. **`elf_resolve_syms_offsets()` returns `-ENOENT` although every symbol
   was found.** [libbpf#953](https://github.com/libbpf/libbpf/issues/953),
   no comments, no patch in patchwork. In `tools/lib/bpf/elf.c` the loop
   over `{ SHT_DYNSYM, SHT_SYMTAB }` does `continue` on `-ENOENT` but keeps
   `err`. A stripped binary has no `.symtab`: all symbols are found in
   `.dynsym`, `cnt == cnt_done`, yet `err` is still `-ENOENT`, so the
   offsets are freed and the call fails. It is used by
   `bpf_program__attach_uprobe_multi()` with a symbol list, so uprobe_multi
   on a stripped binary fails while the single uprobe API works (what the
   reporter saw). `elf_resolve_pattern_offsets()` does not have the problem.
   Fix: reset `err` after a missing section (or decide the result from
   `cnt_done` only). Test: a `uprobe_multi` selftest against a stripped
   copy of the test binary; the VDS kernel (6.8) has uprobe_multi, so a
   reproducer can run here before anything else.
   `Fixes: 7ace84c68929 ("libbpf: Add elf_resolve_syms_offsets function")`.
   Next step per `coding-assistants.rst`: reproduce first, then fix.
2. **bpftool-perf docs**
   ([bpftool#61](https://github.com/libbpf/bpftool/issues/61)): document
   that `bpftool perf list` shows only programs held by an open FD, not
   those attached through BPF links. Needs a quick check of the current
   behaviour on 6.8 first.
3. **bpftool-cgroup docs**
   ([bpftool#95](https://github.com/libbpf/bpftool/issues/95)): the man page
   still lists the legacy attach type names; libbpf names are preferred
   since torvalds/linux@1ba5ad36e00f. Check what the bpf-next page lists
   before writing.
4. **`bpf_core_type_matches()`**
   ([libbpf#995](https://github.com/libbpf/libbpf/issues/995),
   [libbpf#996](https://github.com/libbpf/libbpf/issues/996)): integer names
   are compared although GCC and clang spell them differently, and `char`
   signedness differs between the BPF target and 6.2+ kernel BTF. Real and
   close to what xbnch does (CO-RE checks across kernels), but it changes
   matching semantics: ask on the list (RFC) before writing code. Not a
   first patch.

Already taken, not candidates: `btf__align_of()` NULL dereference
([libbpf#983](https://github.com/libbpf/libbpf/issues/983), patch v2 in
changes-requested since 2026-09-19) and the debugfs/tracefs order
([libbpf#966](https://github.com/libbpf/libbpf/issues/966), patch in
changes-requested since 2026-10-18). `bpftool btf dump file` docs
([bpftool#60](https://github.com/libbpf/bpftool/issues/60)) are already
fixed in bpf-next.

**Recommendation:** start with 1 (a real bug fix with a selftest earns
more trust than a doc patch), keep 2 or 3 as a warm-up if the owner wants a
first mail with less at stake.
