# xbnch: v0.1.0 Release Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Ship v0.1.0: `--json` for both subcommands (spec G5), `make install` with a man page, a `.deb` that installs on Ubuntu 22.04+ / Debian 12+, CI that loads and tests the BPF programs on kernels 5.15 and 6.1 (spec 12.8), and a tagged GitHub release with the `.deb` attached.

**Architecture:** No new BPF code. JSON is a user-space output layer next to the existing text printers: bpftool's `json_writer.c` (spec 12.5) is vendored into `src/lib/`, and `src/lib/jsonout.c` turns the same row arrays the text printers get into JSON. Packaging is a plain `dpkg-deb` build of a `make install DESTDIR=` tree (no `debian/` source package in v0.1). Kernel coverage comes from `vmtest` (QEMU, the kernel boots with the runner's root filesystem) in GitHub Actions.

**Tech Stack:** as before (C11, clang, libbpf v1.8.0 submodule, bpftool, GNU make, plain-C unit tests, bash integration tests) plus `dpkg-deb`, `vmtest`, `jq`/`python3 -m json.tool` in tests only.

**Spec:** `docs/superpowers/specs/2026-11-21-xbnch-design.md` sections G4, G5, 6 (distros), 10 step 5, 11 (JSON), 12.5, 12.8, 12.9.

## Global Constraints

- All constraints of the syscalls and why plans apply unchanged (SPDX headers, kernel style, `make check` clean, English text, exit codes 0/1/2/128+sig, root required, commits with `Assisted-by: Claude Code` and **no `Signed-off-by`**).
- **Stop and ask the owner before committing anything that deviates from this plan** (new dependency, changed schema, dropped kernel, changed gate). Write the deviation, the reason and the options; commit only after the answer.
- JSON goes to the same stream as the text would (`-o FILE`, else stdout; in command mode stderr is not used for JSON: without `-o` it goes to stdout and the command's own stdout is left alone, see Task 2). Human messages ("Sampling ...", "Traced ...") stay on stderr.
- JSON numbers: integers in ns and bytes, never pre-formatted strings. Percentages are numbers with up to one decimal. Every top-level object has `"schema": 1`; the schema is documented in `docs/json.md` and any incompatible change bumps it.
- The text output must stay byte-identical when `--json` is not given (existing tests prove it).
- Kernel floor stays 5.15. If a program does not load on 5.15 or 6.1, it is a bug to fix with CO-RE checks, not a reason to raise the floor (that would be a deviation: ask).
- The `.deb` must not depend on the build machine's libbpf (it is static); runtime deps are only `libc6`, `libelf1`, `zlib1g`.

## Review Focus

1. **JSON correctness:** strings from the kernel (`comm`, which can hold any byte except NUL) must be escaped; `json_writer` does this, a unit test with `"a\"b\\c\n\x01"` proves it.
2. **Stream mixing:** `xbnch syscalls --json -- CMD` must never interleave CMD's stdout with the JSON document. Test in Task 2.
3. **Interval mode:** `-i` with `--json` prints one complete JSON object per line (JSON Lines), never a half object on Ctrl+C.
4. **vmtest reality:** the job must fail when a BPF program fails to load. A green job that silently skipped the tests is worse than no job. Task 0 checks this with a deliberately broken program.
5. **Package hygiene:** files under `/usr`, man page compressed, `lintian` has no errors (warnings listed in the task report).

## File Structure

```
src/lib/json_writer.c/.h   vendored from linux tools/bpf/bpftool (GPL-2.0-only OR BSD-2-Clause)
src/lib/jsonout.c/.h       syscalls and why rows -> JSON
tests/unit/test_jsonout.c  golden-string tests
docs/json.md               JSON schema, version 1
docs/xbnch.8               man page (troff, hand written)
scripts/mkdeb.sh           make install DESTDIR + dpkg-deb
tests/vm/run.sh            what runs inside the VM
.github/workflows/ci.yml   + vmtest matrix job
.github/workflows/release.yml  tag v* -> build .deb on ubuntu-22.04, attach to release
CHANGELOG.md
COPYING                    points to LICENSES/
```

Modify: `src/cmd_syscalls.c`, `src/cmd_why.c` (`--json`), `src/common.h` (version), `Makefile` (`install`, `uninstall`, `deb`, new objects), `README.md` (install, JSON, kernels).

---

### Task 0: Spike: vmtest with 5.15 and 6.1 kernels

*Model: Opus · effort: medium (unknown territory, nothing is committed)*

**Files:** scratch only; results go into the task report and spec 12.8.

- [ ] **Step 1:** Find kernel images for 5.15 and 6.1 that have `CONFIG_DEBUG_INFO_BTF=y`, `CONFIG_BPF_SYSCALL=y`, `CONFIG_PSI=y`, `CONFIG_SCHEDSTATS`/`CONFIG_SCHED_INFO`, `CONFIG_TASK_IO_ACCOUNTING`, virtio drivers. Options, in order: (a) prebuilt images published by libbpf/bpf CI, (b) Ubuntu's `linux-image-unsigned-5.15.*` / Debian's 6.1 `vmlinuz` with their stock config, (c) build from kernel.org with a small config and cache it in Actions. Record which works and its download size / build time.
- [ ] **Step 2:** Run `vmtest -k <image> 'uname -r; ./xbnch syscalls -d 1'` locally on the VDS (nested KVM if available, else TCG and record the slowdown). Must print the table.
- [ ] **Step 3:** Prove the failure path: a build where one BPF program reads a nonexistent field must make the vmtest command exit non-zero.
- [ ] **Step 4:** (done 2026-12-02, see Task 5) Report: chosen image source, per-kernel run time, whether KVM is available on GitHub's `ubuntu-24.04` runners, and any program that fails to load on 5.15 or 6.1. **If any program fails to load, stop and report before Task 5** (it needs a code fix the plan does not cover yet).

### Task 1: Vendor json_writer and the JSON layer

*Model: Sonnet · effort: medium*

**Files:**
- Create: `src/lib/json_writer.c/.h` (from `https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/plain/tools/bpf/bpftool/json_writer.{c,h}`, unmodified except include paths; keep its SPDX line and copyright; note the source commit in the file header comment), `src/lib/jsonout.c/.h`, `tests/unit/test_jsonout.c`, `docs/json.md`

**Interfaces:**
```c
/* jsonout.h */
#include "lib/json_writer.h"
void xb_json_syscalls(json_writer_t *w, const struct xb_sc_row *rows, size_t n,
		      int top, int per_thread, int with_hist);
void xb_json_why(json_writer_t *w, const struct xb_verdict *v,
		 const struct xb_why_row *rows, size_t n, int top,
		 const double psi_pct[XB_RES_NR], int psi_ok, __u64 dropped);
```
Schema version 1 (exact keys; documented in `docs/json.md`):
```json
{"schema":1,"tool":"xbnch","version":"0.1.0","command":"syscalls",
 "mode":"all|pid|command","pid":123,"duration_ns":2000000000,
 "syscalls":[{"tid":0,"name":"read","nr":0,"count":10,"errors":0,
   "total_ns":1,"avg_ns":1,"max_ns":1,"hist_ns":[[1,2,5]]}],
 "dropped":0}
```
`tid` only with `-t`; `hist_ns` (list of `[low, high, count]`, non-empty slots) only for the syscall given by `--hist`; `pid` only in pid mode.
```json
{"schema":1,"tool":"xbnch","version":"0.1.0","command":"why",
 "duration_ns":10000000000,
 "verdict":{"resource":"cpu|io|memory|none","text":"...",
            "culprit":{"pid":1,"comm":"make","ppid":2,"pcomm":"bash"}},
 "psi":{"available":true,"some_pct":{"cpu":62.0,"io":0.0,"memory":0.0}},
 "processes":[{"pid":1,"comm":"make","ppid":2,"pcomm":"bash","cpu_ns":1,
   "runq_ns":1,"dstate_ns":1,"reclaim_ns":1,"read_bytes":1,
   "write_bytes":1,"rss_growth_bytes":-1}],
 "dropped":0}
```
`culprit` is `null` when there is none; `psi.some_pct` is absent when `available` is false. `processes` is sorted like the WAITING table and limited by `--top`.

- [ ] **Step 1: Failing tests** in `test_jsonout.c`: fixed rows → exact expected string (pretty printing off) for syscalls, syscalls `-t`, syscalls with `--hist`, why with a CPU verdict, why with PSI unavailable, and a `comm` of `"a\"b\\c\n\x01"` escaped correctly. Output also passes `python3 -m json.tool` (run from the test via `popen` only if python3 exists; else skipped with a message).
- [ ] **Step 2:** `make test` → FAIL. **Step 3:** Implement. **Step 4:** `make test` → PASS, `make check` clean (checkpatch may need the vendored files excluded: add them to the Makefile's checkpatch exclude list, same as libbpf).
- [ ] Commit: `lib: add JSON output for syscalls and why`.

### Task 2: `--json` in the CLI

*Model: Sonnet · effort: medium*

**Files:** Modify `src/cmd_syscalls.c`, `src/cmd_why.c`, `tests/integration/run.sh`, `tests/integration/why.sh`

- [ ] **Step 1:** `--json` long option in both commands, listed in `-h`. With `--json` the text printers are not called; `xb_json_*` writes to `o.out` with a `json_writer` on that `FILE *`.
- [ ] **Step 2:** Command mode (`syscalls --json -- CMD`): JSON goes to `-o FILE` if given, else to stdout **after** CMD has exited (CMD's own output was already written and the JSON is the last line). Document: use `-o` to separate them.
- [ ] **Step 3:** `-i SECONDS --json`: one JSON object per interval, one per line (`jsonw_pretty(w, false)`), each with its own `duration_ns`; Ctrl+C prints the final partial interval as a complete line, then exits 130.
- [ ] **Step 4: Integration tests** (root): for `syscalls -d 1 --json`, `syscalls --json -- sc_workload ...`, `syscalls -t --json`, `syscalls --hist read --json`, `syscalls -i 1 -d 3 --json` (3 lines, each valid), `why -d 2 --json`, `why --no-psi -d 2 --json`, `why -d 2 --json -o FILE`: parse with `jq -e` and check key fields (`schema == 1`, `command`, counts > 0 for the workload's syscall, `verdict.resource == "cpu"` under `why_workload --cpu 3`). Without `--json`, the existing text tests still pass unchanged.
- [ ] Commit: `syscalls, why: add --json`.

### Task 3: `make install` and the man page

*Model: Sonnet · effort: low*

**Files:** Create `docs/xbnch.8`; modify `Makefile`, `README.md`

- [ ] **Step 1:** `make install` with `PREFIX ?= /usr/local`, `DESTDIR`, installs `$(DESTDIR)$(PREFIX)/sbin/xbnch` (mode 0755) and `$(DESTDIR)$(PREFIX)/share/man/man8/xbnch.8`. `make uninstall` removes both.
- [ ] **Step 2:** `docs/xbnch.8`: NAME, SYNOPSIS (both subcommands), DESCRIPTION, OPTIONS, EXIT STATUS (0/1/2/128+sig), FILES (`/proc/pressure/*`), REQUIREMENTS (kernel ≥ 5.15 with BTF, root), EXAMPLES, SEE ALSO (`strace(1)`, `bpftool(8)`). Checked with `man -l docs/xbnch.8` and `groff -man -Tutf8 -ww` (no warnings).
- [ ] **Step 3:** README "Install" section: from source (`make && sudo make install`) and from the `.deb`.
- [ ] Commit: `build: add install target and man page`.

### Task 4: `.deb` package

*Model: Sonnet · effort: medium*

**Files:** Create `scripts/mkdeb.sh`; modify `Makefile` (`deb` target), `README.md`

- [ ] **Step 1:** `scripts/mkdeb.sh VERSION`: `make install DESTDIR=$stage PREFIX=/usr`, `gzip -9n` the man page, write `DEBIAN/control` (Package `xbnch`, Section `admin`, Priority `optional`, Architecture from `dpkg --print-architecture`, Depends from `dpkg-shlibdeps` if available, else `libc6, libelf1, zlib1g`, Maintainer `Name <email>` taken from `git config user.name` / `user.email` at build time (owner approved showing the email in the package on 2026-12-01; never hard-code it in the repo), Homepage the GitHub URL, Description), `usr/share/doc/xbnch/copyright` in DEP-5 format, `changelog.Debian.gz`; `dpkg-deb --root-owner-group --build` → `build/xbnch_VERSION_ARCH.deb`.
- [ ] **Step 2:** `make deb` calls it with the version from `src/common.h`.
- [ ] **Step 3: Test:** `lintian build/*.deb` (no errors; list warnings in the report); install in a clean `ubuntu:22.04` and `debian:12` container (`docker run` if available, else `systemd-nspawn`/`debootstrap`; if neither is available, say so and do it in the release CI job only): `apt-get install ./xbnch_*.deb` succeeds, `xbnch --version` prints the version, `man xbnch` works. Running BPF inside the container is not required.
- [ ] Commit: `build: add .deb packaging`.

### Task 5: vmtest CI on 5.15 and 6.1

*Model: Opus · effort: high (CI that can lie is the risk)*

**Spike result (Task 0, done 2026-12-02, owner approved the changes below):** distro kernels do not work (9p is a module), so the kernels are built from kernel.org sources in Actions with a small config, cached by the hash of the build script. First build 20 min (5.15) and 24 min (6.1), afterwards the cache hit takes seconds. vmtest v0.18.0 is the release binary, not a separate GitHub Action. GitHub runners have KVM (udev rule). A VM run takes 10-15 s. A deliberately broken BPF program (`tests/vm/broken.patch`) makes the VM run fail, so the job cannot be green by skipping. The same spike found that the main `ci` was red because of the libbpf header path (fixed in `6613a1e`).

**Files:** Create `tests/vm/run.sh`, `tests/vm/build-kernel.sh`, `tests/vm/broken.patch` (from branch `spike/vmtest`, which is never merged); modify `.github/workflows/ci.yml`, `README.md`, spec 12.8

- [ ] **Step 1:** Bring `tests/vm/*` over from `spike/vmtest` (`git checkout spike/vmtest -- tests/vm`).
- [ ] **Step 2:** Add the `kernel` and `vmtest` jobs of `.github/workflows/vmtest-spike.yml` to `ci.yml` (matrix `version: [5.15.227, 6.1.193]`, kernel image cache, vmtest binary pinned to v0.18.0 with its sha256 checked, KVM step, smoke run, broken-program run). `vmtest` must run on pull requests too.
- [ ] **Step 3:** Pin: when a new 5.15.x or 6.1.x is wanted, change the version in the matrix; the cache key follows the script hash and version.
- [ ] **Step 4:** README "Supported kernels": 5.15 and 6.1 tested in CI, 6.8 on the development machine.
- [ ] **Step 5:** Spec 12.8: add the spike result above.
- [ ] Commit: `ci: run smoke tests on 5.15 and 6.1 in vmtest`.

### Task 6: Release workflow, changelog, version

*Model: Sonnet · effort: medium*

**Files:** Create `.github/workflows/release.yml`, `CHANGELOG.md`, `COPYING`; modify `src/common.h`, `README.md`

- [ ] **Step 1:** `release.yml`: on push of tags `v*`, on `ubuntu-22.04` (oldest glibc we support, so the `.deb` runs on 22.04+): checkout with submodules, install deps, `make`, `make test`, `make deb`, `sha256sum` file, create the GitHub release with `gh release create` attaching the `.deb` and the checksum; release notes = the tag's section of `CHANGELOG.md`.
- [ ] **Step 2:** `CHANGELOG.md` (Keep a Changelog format) with `0.1.0`: the two subcommands, `--json`, `.deb`, supported kernels, measured overhead (link to README tables).
- [ ] **Step 3:** `COPYING`: short text that the project is `GPL-2.0 OR BSD-2-Clause`, full texts in `LICENSES/`, vendored `json_writer` and libbpf under their own SPDX lines.
- [ ] **Step 4:** `XBNCH_VERSION` `"0.1.0-dev"` → `"0.1.0"`.
- [ ] Commit: `release: prepare v0.1.0`. **Do not tag.**

### Task 7: Tag v0.1.0 (owner)

*Model: none, owner action, Claude prepares the commands*

- [ ] **Step 1:** Claude checks: all CI jobs green on the release commit, `make check` clean, both integration suites pass on the VDS, `make bench` and `make bench-why` gates still PASS (numbers into README if they moved).
- [ ] **Step 2:** Owner signs off the new commits and merges the branch into `main` (Claude gives the one-line commands, as before: `git rebase --signoff <base>` and push).
- [ ] **Step 3:** Owner creates and pushes the tag: `git tag -a v0.1.0 -m "xbnch 0.1.0" && git push origin v0.1.0`. The release workflow builds and publishes the `.deb`.
- [ ] **Step 4:** Claude downloads the published `.deb` on the VDS, installs it, runs `xbnch why -d 3` and `xbnch syscalls -d 1`, and reports.

## Order and estimates

Task 0 first (it can change Task 5). Then 1 → 2 → 3 → 4 → 5 → 6 → 7. Tasks 3 and 4 do not depend on 1–2 and may run in parallel with them if subagents are used.

| Task | Kind | Model · effort |
|------|------|----------------|
| 0 Spike vmtest | research | Opus · medium |
| 1 JSON layer | code | Sonnet · medium |
| 2 `--json` CLI | code | Sonnet · medium |
| 3 install + man | code | Sonnet · low |
| 4 `.deb` | code | Sonnet · medium |
| 5 vmtest CI | code | Opus · high |
| 6 release workflow | code | Sonnet · medium |
| 7 tag | owner | – |
