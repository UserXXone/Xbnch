# xbnch: Skeleton + `xbnch syscalls` Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A buildable, tested `xbnch` binary whose `syscalls` subcommand reports per-syscall counts, errors, latency and log2 histograms for a command, a PID or the whole system, with overhead measured against `strace -c`.

**Architecture:** One C binary (`xbnch`) with subcommands. Kernel side is a libbpf CO-RE BPF object (`syscalls.bpf.c`) attached to `raw_tp/sys_enter` and `raw_tp/sys_exit`, aggregating into per-CPU maps; no per-event data goes to user space. User space loads it via a bpftool-generated skeleton, reads the maps at the end (or every interval) and prints a table. Reusable pieces live in `src/lib/` (future `libxbnch`).

**Tech Stack:** C11, clang 18 (`-target bpf`), libbpf v1.8.0 (git submodule, statically linked), bpftool (system, `BPFTOOL ?= bpftool`), GNU make, plain-C unit test harness, bash integration tests.

**Spec:** `docs/superpowers/specs/2026-11-21-xbnch-design.md` (sections 2, 5, 8.1, 8.2, 8.4, 9, 12). The `why` subcommand, `--json`, `.deb` packaging and vmtest CI get their own plan after this one.

## Global Constraints

- Every source file starts with `// SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause` (`#` comment for Makefile/shell). BPF license string: `"Dual BSD/GPL"`.
- Kernel coding style (tabs, 80 cols preferred); `checkpatch.pl --no-tree -f` must report 0 errors on `src/`.
- Code, comments, CLI output, README, commit messages: English.
- Minimum kernel 5.15 with `CONFIG_DEBUG_INFO_BTF=y`; x86_64 only in v0.1.
- Root required in v0.1. Without privilege: one-line message, exit code 2.
- Exit codes: 0 ok, 1 usage error, 2 environment error (privilege, BTF, load failure).
- No runtime dependency besides libc, libelf, zlib (libbpf is static).
- Version string: `xbnch 0.1.0-dev`.
- Commits: author is the git-configured owner; message ends with `Assisted-by: Claude Code`; **never add `Signed-off-by`** (the owner adds it, spec 12.9).
- Overhead gate (spec G3, updated 2026-11-21): typical workloads (gzip, make) < 5 % slowdown; every workload ≥ 10× less slowdown than `strace -c -f`; syscall-dense workloads (getppid loop, tar) are measured and published without the 5 % gate. Measurement: default mitigations, workload pinned with `taskset -c 1`, median of 5 runs.

## Review Focus

1. **Command fails to start** (`xbnch syscalls -- /nonexistent`): prints `xbnch: cannot run '/nonexistent': No such file or directory`, exits 127, never hangs waiting on the child. Test in Task 5.
2. **Threads that exit inside a syscall that never returns** (`exit`, `exit_group`): their `start` entries must be removed, or the map fills up on long runs. Test in Task 5 (map count back to 0 after a 2000-thread workload).
3. **Ctrl+C during `-- COMMAND`**: SIGINT reaches both; xbnch prints results collected so far and exits 130 after reaping the child. Test in Task 6.
4. **No privilege / no BTF**: clear message, exit 2, before any partial output. Test in Task 5.
5. **`-p` with a PID that does not exist or exits mid-trace**: nonexistent → `xbnch: no such process: 99999`, exit 1; exits mid-trace → stop and print results. Test in Task 6.

## File Structure

```
Makefile                      build, test, test-integration, bench, clean
LICENSES/GPL-2.0  LICENSES/BSD-2-Clause
README.md
.gitmodules                   libbpf submodule
libbpf/                       submodule @ v1.8.0
scripts/gen-syscall-names.sh  unistd_64.h -> src/lib/syscall_names.c (generated, gitignored)
.github/workflows/ci.yml      build (clang, gcc), unit tests, checkpatch
src/xbnch.c                   main, subcommand dispatch, --version/--help
src/common.h                  xb_err(), exit codes, xb_check_env()
src/env.c                     privilege + BTF checks
src/cmd_syscalls.c            `syscalls` CLI, loader, map reading
src/bpf/syscalls.h            structs/constants shared by BPF and user space
src/bpf/syscalls.bpf.c        BPF programs
src/lib/hist.c/.h             log2 histogram slot + printing
src/lib/syscall_names.h       lookup API (impl generated)
src/lib/sctable.c/.h          syscall stats table: merge, sort, print
tests/unit/test.h             tiny assert harness
tests/unit/test_hist.c  test_syscall_names.c  test_sctable.c
tests/integration/sc_workload.c   deterministic syscall workload
tests/integration/run.sh          root-only integration tests
bench/overhead.sh                 baseline vs xbnch vs strace -c
```

---

### Task 1: Project skeleton, build system, CI

*Model: Sonnet · effort: low*

**Files:**
- Create: `Makefile`, `LICENSES/*`, `README.md`, `.gitignore`, `.gitmodules`, `libbpf` (submodule), `src/xbnch.c`, `src/common.h`, `tests/unit/test.h`, `.github/workflows/ci.yml`

**Interfaces:**
- Produces: `make` → `./xbnch`; `make test` builds and runs every `tests/unit/test_*.c` linked against `src/lib/*.o`; `make test-integration` runs `tests/integration/run.sh` (root); `make check` runs checkpatch. Pattern rules: `src/bpf/%.bpf.c` → `build/%.bpf.o` → `build/%.skel.h`.
- Produces in `src/common.h`: `#define XB_EXIT_OK 0`, `XB_EXIT_USAGE 1`, `XB_EXIT_ENV 2`; `void xb_err(const char *fmt, ...)` prints `xbnch: <msg>\n` to stderr.
- Produces in `tests/unit/test.h`: `TEST(name)`, `ASSERT_EQ_INT(a, b)`, `ASSERT_EQ_STR(a, b)`, `RUN_TESTS()`; failing assert prints file:line and exits 1.

- [ ] **Step 1:** `git submodule add https://github.com/libbpf/libbpf.git libbpf && git -C libbpf checkout v1.8.0`.
- [ ] **Step 2:** Makefile: build `libbpf/src` statically into `build/libbpf/` (`make -C libbpf/src BUILD_STATIC_ONLY=1 OBJDIR=... DESTDIR=... install`), generate `build/vmlinux.h` with `$(BPFTOOL) btf dump file /sys/kernel/btf/vmlinux format c` (overridable `VMLINUX_H=`), `CC ?= cc`, `CLANG ?= clang`, flags `-g -O2 -Wall -Wextra -std=gnu11`, link `-lelf -lz`.
- [ ] **Step 3:** `src/xbnch.c`: `xbnch --version` prints `xbnch 0.1.0-dev`; `xbnch --help` / no args lists subcommands (`syscalls`); unknown subcommand → `xbnch: unknown command 'foo'` + exit 1.
- [ ] **Step 4:** Verify: `make && ./xbnch --version` → `xbnch 0.1.0-dev`; `./xbnch foo; echo $?` → `1`.
- [ ] **Step 5:** CI workflow on `ubuntu-24.04`: install `clang llvm libelf-dev zlib1g-dev linux-tools-common linux-tools-generic`, checkout with submodules, matrix `CC: [clang, gcc]`, `make && make test`, then download `scripts/checkpatch.pl`, `spelling.txt`, `const_structs.checkpatch` from torvalds/linux and run `make check`. Use the runner's BTF (`/sys/kernel/btf/vmlinux` exists on GitHub runners).
- [ ] **Step 6:** README: one paragraph what xbnch is, build steps, requirements (spec 5), license line. Commit: `build: add project skeleton, build system and CI`.

### Task 2: Shared BPF/user structs and log2 histogram

*Model: Sonnet · effort: medium*

**Files:**
- Create: `src/bpf/syscalls.h`, `src/lib/hist.h`, `src/lib/hist.c`, `tests/unit/test_hist.c`

**Interfaces:**
- Produces in `src/bpf/syscalls.h` (usable from BPF via `vmlinux.h` types and from user space via `<linux/types.h>`):
  ```c
  #define XB_HIST_SLOTS   32
  #define XB_MAX_SYSCALLS 512
  struct xb_sc_stat {
  	__u64 count;
  	__u64 errors;
  	__u64 total_ns;
  	__u64 max_ns;
  	__u64 hist[XB_HIST_SLOTS];
  };
  struct xb_tid_nr { __u32 tid; __u32 nr; };
  ```
- Produces in `src/lib/hist.h`: `static inline __u32 xb_hist_slot(__u64 v)` (header-only so BPF can include it); `void xb_hist_print(FILE *f, const __u64 *slots, int nslots, const char *unit)`.

- [ ] **Step 1: Failing tests** in `test_hist.c`:
  - `xb_hist_slot(0) == 0`, `(1) == 1`, `(2) == 2`, `(3) == 2`, `(4) == 3`, `(1023) == 10`, `(1024) == 11`, `(~0ULL) == 31` (clamped).
  - `xb_hist_print` with slots `{0,0,3,1}` and unit `"ns"` produces exactly:
    ```
        ns               : count    distribution
         2 -> 3          : 3        |****************************************|
         4 -> 7          : 1        |*************                           |
    ```
    (bcc `print_log2_hist` layout; leading empty slots skipped; bar width 40.)
- [ ] **Step 2:** `make test` → FAIL (undefined).
- [ ] **Step 3:** Implement. `xb_hist_slot`: 0 for 0, else `64 - __builtin_clzll(v)`, clamp to `XB_HIST_SLOTS - 1`. Must be BPF-verifier friendly (no loops; `__builtin_clzll` is fine with clang BPF target).
- [ ] **Step 4:** `make test` → PASS. Commit: `lib: add log2 histogram and shared syscall stat types`.

### Task 3: Syscall name table

*Model: Sonnet · effort: low*

**Files:**
- Create: `scripts/gen-syscall-names.sh`, `src/lib/syscall_names.h`, `tests/unit/test_syscall_names.c`; Modify: `Makefile`, `.gitignore`

**Interfaces:**
- Produces: `const char *xb_syscall_name(unsigned int nr, char *buf, size_t len)` returns a static name or writes `syscall_<nr>` into `buf` and returns `buf`. `int xb_syscall_nr(const char *name)` returns nr or -1 (used by `--hist`).

- [ ] **Step 1: Failing tests:** `0 → "read"`, `39 → "getpid"`, `110 → "getppid"`, `231 → "exit_group"`, `9999 → "syscall_9999"`; `xb_syscall_nr("getppid") == 110`, `xb_syscall_nr("nope") == -1`.
- [ ] **Step 2:** `make test` → FAIL.
- [ ] **Step 3:** Script reads `${UNISTD_H:-/usr/include/x86_64-linux-gnu/asm/unistd_64.h}`, emits a `static const char *const names[]` designated-initializer array (`[39] = "getpid",`) into `build/syscall_names.c`; Makefile rule generates and compiles it.
- [ ] **Step 4:** `make test` → PASS. Commit: `lib: generate x86_64 syscall name table`.

### Task 4: Stats table (merge, sort, print)

*Model: Sonnet · effort: medium*

**Files:**
- Create: `src/lib/sctable.h`, `src/lib/sctable.c`, `tests/unit/test_sctable.c`

**Interfaces:**
- Consumes: `struct xb_sc_stat`, `xb_syscall_name`.
- Produces:
  ```c
  struct xb_sc_row { __u32 tid; __u32 nr; struct xb_sc_stat st; };
  void xb_sc_merge(struct xb_sc_stat *dst, const struct xb_sc_stat *src); /* sum counts/hist, max of max_ns */
  void xb_sc_sort(struct xb_sc_row *rows, size_t n);  /* total_ns desc, then count desc, then nr asc */
  void xb_sc_print(FILE *f, const struct xb_sc_row *rows, size_t n, int top, bool per_thread);
  ```
- [ ] **Step 1: Failing tests:**
  - merge: two stats `{count 2, total 10, max 7, hist[3]=2}` + `{count 1, total 5, max 9, hist[4]=1}` → `{3, 15, 9, hist[3]=2, hist[4]=1}`.
  - sort: totals `{5, 50, 50}` with counts `{1, 1, 2}` → order index `2, 1, 0`.
  - print, one row nr 110 `count 10000, errors 0, total 1500000 ns, max 9000 ns`, `per_thread=false`:
    ```
    SYSCALL                 COUNT    ERRORS     TOTAL(ms)     AVG(us)     MAX(us)
    getppid                 10000         0         1.500       0.150       9.000
    ```
    With `per_thread=true` a `TID` column (width 8) comes first. `top=0` means all rows.
- [ ] **Step 2:** FAIL. **Step 3:** Implement (fixed-width `%-20s%10llu%10llu%14.3f%12.3f%12.3f`; rows with `count == 0` skipped). **Step 4:** PASS. Commit: `lib: add syscall stats table`.

### Task 5: BPF program + `xbnch syscalls -- COMMAND`

*Model: Sonnet · effort: medium. If the verifier rejects the program for more than two attempts, switch to Opus · effort: high.*

**Files:**
- Create: `src/bpf/syscalls.bpf.c`, `src/cmd_syscalls.c`, `src/env.c`, `tests/integration/sc_workload.c`, `tests/integration/run.sh`; Modify: `src/xbnch.c`, `src/common.h`, `Makefile`

**Interfaces:**
- Consumes: Tasks 2–4.
- Produces in BPF (`syscalls.bpf.c`):
  - rodata: `const volatile __u32 targ_tgid; const volatile bool trace_all; const volatile bool follow; const volatile bool per_thread;`
  - maps: `start` (HASH, `__u32 tid` → `struct { __u64 ts; __u32 nr; }`, 65536); `stats` (PERCPU_ARRAY, `XB_MAX_SYSCALLS` × `struct xb_sc_stat`); `tracked` (HASH, `__u32 tgid` → `__u8`, 16384); `tstats` (PERCPU_HASH, `struct xb_tid_nr` → `struct xb_sc_stat`, 65536).
  - programs: `SEC("raw_tp/sys_enter")`, `SEC("raw_tp/sys_exit")`, `SEC("tp_btf/sched_process_fork")` (adds child tgid to `tracked` when `follow` and parent tgid tracked), `SEC("tp_btf/sched_process_exit")` (deletes the exiting tid from `start`; deletes tgid from `tracked` when the group leader exits).
- Produces in `src/common.h`: `int xb_check_env(void)` returns 0 or prints the reason and returns `XB_EXIT_ENV` (checks: euid 0 or `CAP_BPF`, `/sys/kernel/btf/vmlinux` readable).
- Produces: `int cmd_syscalls(int argc, char **argv)`.

- [ ] **Step 1: Workload** `sc_workload.c`: `syscall(SYS_getppid)` × 10000, `close(-1)` × 3, `nanosleep(10 ms)` × 5, then spawn 2000 threads that each call `pthread_exit` right away; exit 0.
- [ ] **Step 2: Failing integration tests** in `run.sh` (`set -e`, skip with message if not root), parsing the table with `awk`:
  - `getppid` COUNT == 10000.
  - `close` ERRORS == 3.
  - `nanosleep` (raw `SYS_nanosleep`) COUNT == 5 and AVG(us) between 10000 and 20000.
  - After the run, xbnch's `--debug-maps` stderr line `start entries: 0` (see Step 4).
  - `./xbnch syscalls -- /nonexistent` exits 127 with `xbnch: cannot run '/nonexistent': No such file or directory`.
  - Run as `nobody` via `setpriv --reuid=nobody --clear-groups ./xbnch syscalls -- true` → exit 2, stderr contains `requires root`.
- [ ] **Step 3:** `sudo make test-integration` → FAIL.
- [ ] **Step 4: Implement.**
  - BPF filter (first thing in both raw_tp handlers): `trace_all` → pass; `follow` → `tracked` lookup on tgid; else `tgid == targ_tgid`. Exit handler: look up and delete `start[tid]` (missing → return), `delta = now - ts`, error when `ret < 0 && ret >= -4095`, update `stats[nr]` (bounds-check `nr < XB_MAX_SYSCALLS`) or `tstats` when `per_thread`.
  - `-- COMMAND` flow: create pipe → `fork()` → child blocks reading the pipe, then `execvp` (on failure writes errno to a second CLOEXEC pipe and `_exit(127)`) → parent opens skeleton with `targ_tgid = child`, `follow = true`, loads, inserts child into `tracked`, attaches, closes the pipe write end → `waitpid` → read and print. Exit code: 127 on exec failure, else 0 (the child's exit status is printed as `Command exited with status N`).
  - Map read: for each nr sum per-CPU values with `xb_sc_merge`, build rows, `xb_sc_sort`, `xb_sc_print`. Progress line `Traced '<cmd>' (pid <n>) for <s> s.` goes to stderr so stdout is only the table. The command path is resolved before the fork, so PATH search does not appear as failed `execve` calls.
  - Hidden flag `--debug-maps` prints `start entries: <n>` to stderr at the end (used by the test).
- [ ] **Step 5:** `sudo make test-integration` → PASS; `make test` still PASS. Commit: `syscalls: trace a command with per-syscall counts and latency`.

### Task 6: `-p PID`, `-f`, `-a`, `-d`, `-i`, Ctrl+C

*Model: Sonnet · effort: medium*

**Files:**
- Modify: `src/cmd_syscalls.c`, `tests/integration/run.sh`

**Interfaces:**
- Consumes: Task 5 BPF rodata/maps.
- Produces CLI: `xbnch syscalls [-p PID [-f] | -a | -- COMMAND] [-d SECONDS] [-i SECONDS] [-t] [--top N] [--hist SYSCALL]` (`-t`, `--hist` wired in Task 7). `-p`, `-a`, `--` are mutually exclusive; none given → usage error exit 1.

- [ ] **Step 1: Failing tests:**
  - Start `sc_workload --loop` (new flag: repeat the getppid loop forever, 1 ms sleep between batches), `xbnch syscalls -p $PID -d 2` → `getppid` COUNT > 0, exit 0.
  - `xbnch syscalls -p 99999 -d 1` → exit 1, stderr `xbnch: no such process: 99999`.
  - `xbnch syscalls -a -d 1` → some row present, exit 0.
  - `-i 1 -d 3` → exactly 3 table headers in stdout.
  - Ctrl+C: `xbnch syscalls -- sleep 30 & sleep 1; kill -INT -$PGID` → output contains `SYSCALL` header, exit 130, no `sleep` left running.
  - Target exits mid-trace: `-p` on a `sleep 1` with `-d 5` → returns in < 3 s with results.
  - `-f`: `-p $SHELLPID -f` where the shell then runs `sc_workload` → getppid COUNT == 10000.
- [ ] **Step 2:** FAIL. **Step 3:** Implement with `getopt_long`; `-p` checks `kill(pid, 0)`; `-f` sets `follow` and seeds `tracked`; poll loop with `-i` printing and zeroing maps between intervals; SIGINT/SIGTERM handler sets a flag; stop when the target's `/proc/<pid>` disappears. **Step 4:** PASS. Commit: `syscalls: add pid, system-wide, interval and duration modes`.

### Task 7: `-t` per-thread and `--hist`

*Model: Sonnet · effort: low*

**Files:**
- Modify: `src/cmd_syscalls.c`, `tests/integration/run.sh`

- [ ] **Step 1: Failing tests:** `-t -- sc_workload` → output has a `TID` column and at least one row with `getppid`; `--hist nanosleep -- sc_workload` → output contains `distribution` and a row `8388608 -> 16777215` with count 5 (10 ms sits in that slot); `--hist nope` → exit 1, `xbnch: unknown syscall 'nope'`.
- [ ] **Step 2:** FAIL. **Step 3:** Implement: `per_thread` reads `tstats` via `bpf_map_get_next_key`; `--hist` prints `xb_hist_print` for that nr after the table. Map-full: if `tstats` reaches max entries print `warning: per-thread table full, some threads not shown`. **Step 4:** PASS. Commit: `syscalls: add per-thread breakdown and latency histograms`.

### Task 8: Run the traced command as the invoking user

*Model: Sonnet · effort: low*

**Files:**
- Modify: `src/cmd_syscalls.c`, `tests/integration/run.sh`

- [ ] **Step 1: Failing tests** (run as root): `SUDO_UID=65534 SUDO_GID=65534 ./xbnch syscalls -- id -u` → output contains `65534`; `./xbnch syscalls -u nobody -- id -u` → `65534`; `-u nosuchuser -- true` → exit 1, `xbnch: no such user: nosuchuser`.
- [ ] **Step 2:** FAIL. **Step 3:** In the child before `execvp`: if `-u` given use `getpwnam`, else if `SUDO_UID`/`SUDO_GID` set use them; `initgroups`/`setgroups`, `setgid`, `setuid`; failure → `_exit(126)`. **Step 4:** PASS. Commit: `syscalls: drop privileges for the traced command`.

### Task 9: Overhead benchmark and gate

*Model: Opus · effort: high (measurement correctness matters, spec G3)*

**Files:**
- Create: `bench/overhead.sh`, `bench/getppid_loop.c`; Modify: `README.md`, `Makefile` (`make bench`)

- [ ] **Step 1:** `bench/overhead.sh` runs each workload 5× pinned with `taskset -c 1` in three modes (baseline, `xbnch syscalls -- CMD`, `strace -c -f -o /dev/null CMD`), reports median wall time and slowdown %. Workloads: (a) `getppid_loop` 10 M calls (worst case), (b) `tar -cf /dev/null /usr/include` (many open/read), (c) `gzip -c` of a 200 MB file to `/dev/null`, (d) `make -C <this repo> clean all` with `-j1`.
- [ ] **Step 2:** Run on the VDS. Gate (updated): (c), (d) slowdown < 5 %; all four ≤ 1/10 of strace's slowdown; (a), (b) published. If the gate fails: profile with `bpftool prog profile` / `perf stat` on the BPF programs, fix (e.g. avoid `start` hash lookups via `BPF_MAP_TYPE_TASK_STORAGE` when the kernel has it) and re-run. Stop and report to the owner if still failing after two optimization rounds.
- [ ] **Step 3:** Put the result table (kernel, CPU, VM type, numbers including the (a) worst case) in README under "Overhead". Commit: `bench: measure overhead against strace`.

### Task 10: Style and release hygiene for the first milestone

*Model: Opus · effort: high (kernel-style review before anyone outside sees the code)*

**Files:**
- Modify: whatever `checkpatch.pl` and the review flag

- [ ] **Step 1:** `make check` → 0 errors, warnings either fixed or justified in the commit message.
- [ ] **Step 2:** `make clean && make && make test && sudo make test-integration` from a fresh clone with `--recurse-submodules` → all PASS; build with `CC=gcc` (install `build-essential` first) → PASS.
- [ ] **Step 3:** README: usage examples with real output from the VDS for `-- COMMAND`, `-p`, `--hist`.
- [ ] **Step 4:** Commit `docs: usage examples and style fixes`, push the branch, and give the owner the one-line sign-off command for all commits since `3c9f84b`.
