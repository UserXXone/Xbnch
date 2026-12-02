# xbnch: Upstream and Library Roadmap

**Goal:** After v0.1.0, move xbnch toward the kernel ecosystem in steps that
can actually land: small upstream patches first (trust), a reusable library
(libxbnch), a proposal to libbpf-tools, and kernel patches only where xbnch
proves a real gap.

**Not a goal:** merging xbnch as a whole into the kernel tree. The kernel
rarely takes new tools; the realistic homes are libbpf-tools (iovisor/bcc)
and, for real gaps, the kernel itself.

## Global Constraints

- Every upstream patch follows `Documentation/process/submitting-patches.rst`
  and, for BPF, `Documentation/bpf/bpf_devel_QA.rst` (bpf vs bpf-next tree,
  `[PATCH bpf-next]` subject prefix, selftests with every change).
- AI use follows `Documentation/process/coding-assistants.rst`: Claude never
  adds `Signed-off-by`; the owner reviews, signs and sends every patch
  themselves. Kernel patches state the use of Claude Code in a sentence of
  the commit message, not with an `Assisted-by:` trailer, which
  checkpatch.pl rejects (owner's decision, 2026-12-02).
- Nothing is sent to a mailing list or opened as an upstream PR by Claude.
  Claude prepares the patch and the command; the owner sends it.
- The owner's email is used only in their own git and send-email config on the
  VDS, never in files committed to this repo.
- Stop and ask before any step that is public and hard to undo (mailing
  list mail, upstream PR, public issue).

---

### Phase A: Tooling and reading (owner + Claude)

*Model: Sonnet · effort: low*

- [ ] **A1:** Clone `bpf-next` (shallow, on the VDS, outside this repo) and
  check that `make -C tools/testing/selftests/bpf` builds or record why not
  (3 GB RAM may be too little: then build in GitHub Actions like the
  vmtest kernels).
- [ ] **A2:** Install and configure `b4` and `git send-email` for the owner
  (SMTP: the owner decides which provider; credentials stay out of chat).
- [ ] **A3:** Short reading notes in `docs/upstream.md`: patch format, tree
  choice, how review works on bpf@vger.kernel.org, how to answer reviews,
  v2/v3 versioning, the coding-assistants rules.
- [ ] **A4:** Subscribe/follow bpf@vger.kernel.org through lore.kernel.org
  (no mail needed) for a few weeks to learn the tone.

### Phase B: First upstream patches (trust)

*Model: Opus · effort: high (each patch is reviewed by maintainers)*

- [ ] **B1: Find candidates, do not invent them.** Sources: libbpf and
  bpftool GitHub issues, `TODO`s and documentation gaps in
  `tools/bpf/bpftool/Documentation`, selftests that are flaky or missing
  coverage for features xbnch uses (`bpf_iter_task`, `tp_btf`, task local
  storage, PSI-related tracepoints), and problems we hit ourselves while
  building xbnch. Output: a ranked list with links, effort and risk. The
  owner picks.
- [ ] **B2:** First patch: smallest useful one (a doc fix or a selftest).
  Claude writes it, runs `checkpatch.pl --strict` and the relevant
  selftests (in vmtest), the owner reviews, signs and sends.
- [ ] **B3:** Handle review: Claude drafts the v2, the owner decides and
  answers on the list themselves.

### Phase C: libxbnch

*Model: Opus · effort: high (an API is hard to change later)*

- [ ] **C1: Plan first** (separate plan file): which parts become the
  library (`syscalls` and `why` collection and verdict logic), the public
  C API (opaque handles, versioned, no libbpf types in the API), error
  model, threading, how the CLI becomes a user of the library.
- [ ] **C2:** Implement behind the existing CLI with no output change
  (existing tests prove it), add `libxbnch.so` + `.a`, a header, pkg-config
  file, symbol versioning, API tests.
- [ ] **C3:** Release 0.2.0 with the library.

### Phase D: Proposal to libbpf-tools

*Model: Opus · effort: medium*

- [ ] **D1: Overlap study.** libbpf-tools already has `syscount` (counts and
  latency per syscall). Compare it with `xbnch syscalls` (errors, per
  thread, histogram, JSON, command mode) and decide: improve `syscount`
  upstream, or not at all. `xbnch why` has no direct counterpart: check
  what exists (`runqlat`, `offcputime`, `biolatency`, PSI users).
- [ ] **D2:** If there is a gap, open a discussion issue in iovisor/bcc
  first (owner sends), then a PR with a libbpf-tools style port.

### Phase E: Kernel gaps found by xbnch

*Model: Opus · effort: high*

- [ ] **E1:** Keep a list in `docs/kernel-gaps.md` of things xbnch had to
  work around (missing tracepoint fields, data only available through
  `/proc`, per-task PSI not existing, etc.), each with evidence.
- [ ] **E2:** For a gap that matters to more users than xbnch, write an RFC
  patch with numbers from xbnch. The owner sends it as `[RFC PATCH]`.

## Order

A → B (repeat B as long as useful) and C in parallel → D → E when the list
from E1 has a real item.

| Phase | Kind | Model · effort |
|-------|------|----------------|
| A tooling and reading | setup | Sonnet · low |
| B first patches | upstream code | Opus · high |
| C libxbnch | code (plan first) | Opus · high |
| D libbpf-tools | study + code | Opus · medium |
| E kernel gaps | upstream code | Opus · high |
