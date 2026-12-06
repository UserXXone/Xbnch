# xbnch JSON output, schema 1

`xbnch syscalls --json` and `xbnch why --json` print one JSON document.
Every document has `"schema": 1`. An incompatible change bumps the number.

All times are integers in nanoseconds, all sizes integers in bytes, and
percentages numbers with one decimal. Strings from the kernel (process
names) are valid UTF-8: control characters are written as `\u00XX` and
bytes that are not valid UTF-8 are replaced by `?`.

## Common members

| member | meaning |
|--------|---------|
| `schema` | schema version, 1 |
| `tool` | `"xbnch"` |
| `version` | xbnch version |
| `command` | `"syscalls"` or `"why"` |
| `duration_ns` | length of the measured window |
| `dropped` | `why`: updates lost because the process table was full. `syscalls`: 1 if the per-thread table (`-t`) was full and some threads are missing, else 0 |

## `syscalls`

```json
{"schema":1,"tool":"xbnch","version":"0.2.0","command":"syscalls",
 "mode":"all","duration_ns":2000000000,
 "syscalls":[{"name":"read","nr":0,"count":10,"errors":1,
   "total_ns":1000,"avg_ns":100,"max_ns":300}],
 "dropped":0}
```

- `mode`: `"all"`, `"pid"` or `"command"`. `pid` is present in `pid` mode.
- `syscalls` is sorted like the text table (total time, descending) and
  limited by `--top`. Syscalls without calls are left out.
- `tid` is added to every entry with `-t`.
- Calls of 32-bit processes are separate entries named `compat:N`, with
  `"compat": true` and `nr` their i386 number N.
- `hist_ns` is added to the syscall named by `--hist`: a list of
  `[low, high, count]` for the non-empty slots, `low` and `high` in ns
  (both inclusive; slot 0 is `[0, 0]`). The last slot holds every call
  of 2^30 ns (about 1.07 s) or longer: its `high` is `null`.

### Where the JSON goes

It goes to stdout, or to the file given with `-o`. Messages ("Tracing ...",
"Traced ...") stay on stderr. With a COMMAND the document is written after
the command has ended, so it follows the command's own output and never
gets in between; use `-o FILE` to keep them apart. With `-i SECONDS` every
interval is one document on one line (JSON Lines); Ctrl+C ends the last,
partial interval with a complete line.

## `why`

```json
{"schema":1,"tool":"xbnch","version":"0.2.0","command":"why",
 "duration_ns":10000000000,
 "verdict":{"resource":"cpu","text":"CPU contention: ...",
   "culprit":{"pid":4302,"comm":"cc1","ppid":4211,"pcomm":"make"}},
 "psi":{"available":true,"some_pct":{"cpu":62.0,"io":0.0,"memory":0.0}},
 "processes":[{"pid":4302,"comm":"cc1","ppid":4211,"pcomm":"make",
   "cpu_ns":9800000000,"runq_ns":0,"dstate_ns":0,"iowait_ns":0,
   "reclaim_ns":0,"read_bytes":1258291,"write_bytes":422000,"rss_growth_bytes":12582912}],
 "dropped":0}
```

- `verdict.resource`: `"cpu"`, `"io"`, `"memory"` or `"none"`.
  `verdict.text` is the sentence of the text output.
- `verdict.culprit` is `null` when no process is named. It is the top CPU
  user (`cpu`), the top disk user, else the top I/O waiter (`io`), and for
  `memory` the largest RSS grower if it grew at least 64 MiB, else the
  process stalled longest in reclaim. The text may name a second process
  that `culprit` does not hold.
- `psi.some_pct` is absent when `psi.available` is false.
- `dstate_ns` is all uninterruptible sleep; `iowait_ns` is the part of it
  spent waiting for I/O (the `IO-WAIT` column). `D-OTHER` in the text
  output is `dstate_ns - iowait_ns`.
- Added in 0.2.0 without a new schema number, since no field changed
  meaning: `iowait_ns`, the `compat` entries of `syscalls`, and `null` as
  `high` of the last `hist_ns` slot (it held a wrong bound before). A
  reader that requires an integer there must allow `null`.
- `processes` holds the top `--top` rows of the WAITING table and of the
  CONSUMING table (all rows with `--top 0`), in WAITING order (total of
  `runq_ns`, `dstate_ns` and `reclaim_ns`, descending). Rows with no waiting
  and no consumption are left out. `rss_growth_bytes` can be negative;
  for a process that started and ended inside the window it is the peak
  growth (see README, Known limits).
