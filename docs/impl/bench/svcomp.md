# SV-COMP 2026 (T-86, T-86b)

Measured 2026-12-30 with the Release build of `~/kagami-bench/src` (includes `.i`
capture), tag `svcomp26` of sv-benchmarks (`7efe28d`) and of
[bench-defs](https://gitlab.com/sosy-lab/sv-comp/bench-defs) (`1e60f49`).
These are case hit rates of a bug finder on a verification benchmark, not an
SV-COMP score.

## Summary

- Stable sample of 4,000 of 8,123 cases. Tune: 40/604 defective programs hit
  (6.6%), 59/1,396 correct programs reported (4.2%). Holdout: 78/533 (14.6%),
  83/1,467 (5.7%). The halves are different programs; neither is the "truth".
- SV-COMP assumes that `malloc` and `alloca` never fail
  ([rules](https://sv-comp.sosy-lab.org/2026/rules.php)). Without the cases whose
  only judged reports are `NULL_RETURNS`: tune 28/604 (4.6%) and 21/1,396
  (1.5%), holdout 62/533 (11.6%) and 27/1,467 (1.8%).
- 355 of the 564 tune misses (63%) are termination and data-race cases. No
  checker reports CWE-835 or CWE-362 (`INFINITE_LOOP` and `DATA_RACE` are P3 in
  [03-checkers](../../spec/03-checkers.md)).

## Population

A case is one (program, property) pair. Set membership per property is the one of
the SV-COMP 2026 benchmark definitions (`benchmark-defs/*.xml`, the same
categories as on the [benchmarks page](https://sv-comp.sosy-lab.org/2026/benchmarks.php));
it is written down in `SV_SETS` in [suites.py](../../../tools/bench/suites.py).

| property | sets |
|---|---|
| valid-memsafety | Arrays, Heap-Termination, VerifyThis-*, Heap, LinkedLists, Loops, ControlFlow(-Termination), Recursive, SoftwareSystems (coreutils, DeviceDriversLinux64, BusyBox, OpenBSD, uthash), Concurrency |
| valid-memcleanup | Heap, LinkedLists, VerifyThis-*, SoftwareSystems-uthash |
| no-overflow | the reachability sets, the three *-Termination sets, LinkedLists, VerifyThis-*, XCSP, SoftwareSystems (AWS-C-Common, DeviceDriversLinux64, BusyBox, coreutils, uthash), Concurrency |
| termination | the reachability sets, the three *-Termination sets, ProductLines, SoftwareSystems (DeviceDriversLinux64, uthash) |
| no-data-race | Concurrency |

Left out:

- `Juliet_Test`: Juliet is measured by its own reader.
- unreach-call: no KAGAMI checker states that `reach_error` is unreachable. Sets
  used only by it are not checked out (Hardware, Hardness, Combinations,
  Intel-TDX-Module, DeviceDriversLinux64Large as a separate set, Sanity).
- Huawei challenges (demo category), SQLite (in no 2026 category), `Unused_*`
  sets, Java and SV-LIB.
- `def-behavior`, which the first trial read, is not a 2026 property.

| group | tune | holdout |
|---|---:|---:|
| MemSafety/correct | 639 | 724 |
| MemSafety/valid-deref | 204 | 247 |
| MemSafety/valid-free | 12 | 8 |
| MemSafety/valid-memtrack | 57 | 56 |
| MemSafety/valid-memcleanup | 25 | 26 |
| NoOverflow/correct | 1,114 | 1,063 |
| NoOverflow/violating | 278 | 269 |
| Termination/correct | 870 | 535 |
| Termination/violating | 682 | 284 |
| NoDataRace/correct | 335 | 459 |
| NoDataRace/violating | 106 | 130 |

Judging: any report of the CWE family anywhere in a defective program is a hit,
so a hit need not be the intended defect (hits rest largely on `NULL_RETURNS`,
`UNINIT_SCALAR` and `UNINIT_PTR`). CWE-457 counts for a valid-deref violation
but is not judged on correct programs, where reading an uninitialized scalar is
no violation. memtrack and memcleanup are both judged as leaks.

## Split

The split key is shared by (1) a normalised family name (variant numbers, verdict
words, reducer suffixes, one kernel module across kernel versions, one utility,
one product line, the OpenSSL `s3_*` state machine), (2) equal text without
comments, line markers and white space, and (3) 70% or more common distinctive
lines (lines found in at most 40 files, which leaves headers out). There are
1,484 families; 3,044 source files are in tune and 2,448 in holdout.

Checked over all input files and same-named `.c`/`.i` siblings, by program
(no holdout file was read or listed):

| straddling both halves | first reader's key | now |
|---|---:|---:|
| clusters of identical text (of 6) | 4 | 0 |
| family-name clusters (of 1,301) | 366 | 0 |
| file pairs with ≥ 90% common distinctive lines (of 2,717) | 1,266 | 0 |
| file pairs with ≥ 70% (of 6,890) | 3,171 | 0 |
| file pairs with ≥ 50% (of 11,013) | 5,180 | 537 |

The remaining 50% pairs are mostly programs built from one template
(forester-heap 251, BusyBox 39). The key depends on the checked-out population:
changing the sets can move families.

## Running it

```sh
python3 tools/bench/kbench.py prepare svcomp --root "$SVROOT"
python3 tools/bench/kbench.py run --root "$SVROOT" --kagami "$KAGAMI" --out "$OUT/tune" \
  --jobs 4 --batch 1 --timeout 30 --split tune --sample 2000 \
  --arg=-idirafter --arg="$STUBS" --arg=-idirafter --arg=/usr/include/x86_64-linux-gnu
# the same with --split holdout; then concatenate the two results.jsonl and:
python3 tools/bench/kbench.py score --root "$SVROOT" --out "$OUT/all"
```

`STUBS` is a directory holding an empty `gnu/stubs-32.h`; the measuring machine
has no 32-bit glibc headers. Without these two arguments the `.c` sources that
include system headers parse partially. `prepare` takes about one minute,
`--sample` orders cases by a hash of their id.

## Results (sample of 2,000 cases per half)

| group | tune recall | tune correct reported | holdout recall | holdout correct reported |
|---|---:|---:|---:|---:|
| MemSafety | 39/119 (32.8%) | 58/293 (19.8%) | 74/176 (42.0%) | 83/366 (22.7%) |
| · valid-deref | 34/81 | | 63/128 | |
| · valid-free | 0/3 | | 2/5 | |
| · valid-memtrack | 2/23 | | 8/28 | |
| · valid-memcleanup | 3/12 | | 1/15 | |
| NoOverflow | 1/130 (0.8%) | 1/534 (0.2%) | 4/137 (2.9%) | 0/578 |
| Termination | 0/318 | 0/401 | 0/152 | 0/271 |
| NoDataRace | 0/37 | 0/168 | 0/68 | 0/252 |
| **total** | **40/604 (6.6%)** | **59/1,396 (4.2%)** | **78/533 (14.6%)** | **83/1,467 (5.7%)** |

**Run time:** 430 s (tune) and 554 s (holdout) wall clock with 4 jobs, about
65 CPU-minutes in all; median 0.1–0.2 s per case, 95th percentile under 1 s. The
full 8,123 cases would take roughly half an hour.

**Errors** (in the denominators, so they are misses): 37 tune and 58 holdout, all
the 30 s timeout.

- coreutils-v8.31, 10 MB files: 25 tune, 31 holdout.
- goblint-coreutils: 25 holdout. termination-bwb: 2 holdout.
- weaver: 11 tune. All six files double a variable in a loop, which makes the
  analysis itself not terminate (reproducer 12 below; fixed since, see there).
- psyco, 2 MB: 1 tune.

An earlier holdout run also had 59 cases killed by SIGBUS. 49 of them passed and
10 timed out when rerun alone, so the whole half was run again.

**Incomplete** (parsed partially, still analysed): 16 tune and 31 holdout cases,
all `.i` files that GCC accepts and Clang 23 rejects by default: 28 int
conversion, 7 incompatible pointer types, 8 implicit or redeclared library
functions, 3 function pointer types, 1 other. `capture` drops all `-W` options,
so a compilation database cannot relax these errors.

## Wrong reports on correct programs (tune)

221 reports in 59 programs:

| cause | reports | where | repro |
|---|---:|---|---|
| unchecked `malloc` (`NULL_RETURNS`): convention difference, integrity 2 | 91 | weaver, busybox, broom, ldv | 1 |
| linked-list invariant unknown (`USE_AFTER_FREE` 67, `NULL_ARITH` 11) | 78 | uthash | 2, 3 |
| condition wrapper that calls `abort` not applied (buffer overflow) | 14 | goblint-regression | 4 |
| callee "may return null" ignores the calling context or earlier stores | 14 | ldv spi driver, busybox stty | 6 |
| noreturn not inferred through `if (0) ; else abort();` | 12 | busybox od, stty | 7 |
| a defensive null test makes the pointer "may be null" (`FORWARD_NULL`) | 8 | list-simple, memsafety, ldv | 8 |
| bound of `m` depends on `n`, product treated as independent | 2 | array-memsafety | 9 |
| `strlen` of a literal unknown | 1 | busybox dirname | 10 |
| `fopen` never closed: not a memtrack violation (suite mapping, no engine error) | 1 | loop-industry-pattern | – |

Reproducers (each is self-written; the comment names the report that appears):

```c
/* 1. NULL_RETURNS; wrong only under the SV-COMP rule */
void *malloc(unsigned long);
int main(void) { int *p = malloc(sizeof *p); *p = 1; return 0; }

/* 2. USE_AFTER_FREE: the head always has prev == 0 */
void *malloc(unsigned long);
void free(void *);
struct hh { void *prev, *next; };
struct u { int id; struct hh hh; };
int main(void) {
  struct u *users = 0, *u, *tmp;
  for (int i = 0; i < 3; i++) {
    u = malloc(sizeof *u);
    if (!u) return 1;
    u->hh.prev = 0; u->hh.next = users;
    if (users) users->hh.prev = u;
    users = u;
  }
  for (u = users, tmp = users ? users->hh.next : 0; u; u = tmp, tmp = tmp ? tmp->hh.next : 0) {
    struct hh *d = &u->hh;
    if (d->prev == 0 && d->next == 0) {
      users = 0;
    } else {
      if (d->prev) ((struct u *)d->prev)->hh.next = d->next;
      else users = d->next;
      if (d->next) ((struct u *)d->next)->hh.prev = d->prev;
    }
    free(u);
  }
  return users ? users->id : 0;
}

/* 3. NULL_ARITH: d->prev is "null" because it was tested with d->next */
struct n { struct n *prev, *next; };
void f(struct n *d, struct n *tail, char **last) {
  if (d->prev == 0 && d->next == 0) return;
  if (d == tail) *last = (char *)d->prev + 8;   /* tail: next == 0, so prev != 0 */
}

/* 4. FORWARD_ and BACKWARD_BUFFER_OVERFLOW */
void abort(void);
int nondet(void);
static void assume(int c) { if (!c) abort(); }
int slot[10];
int main(void) { int h = nondet(); assume(0 <= h && h < 10); return slot[h]; }

/* 5. NULL_RETURNS although the callee ends the program on null (wrong under any
      rule; `if (!p) abort();` in place of assume() is silent) */
void *malloc(unsigned long);
void abort(void);
static void assume(int c) { if (!c) abort(); }
static int *x(void) { int *p = malloc(4); assume(p != 0); return p; }
int main(void) { *x() = 1; return 0; }

/* 6. NULL_RETURNS: pick(1) cannot return null */
static int a, b;
static int *pick(int k) { if (k == 0) return &a; if (k == 1) return &b; return 0; }
int main(void) { int *p = pick(1); *p = 1; return 0; }

/* 7. FORWARD_BUFFER_OVERFLOW (silent with `{ abort(); }` as the body of die) */
void abort(void);
int nondet(void);
static void die(void) { if (0) ; else abort(); }
int main(void) {
  char t[3] = {1, 2, 3};
  int pos = nondet();
  if (pos < 0 || pos > 3) return 0;
  if (pos == 3) die();
  return t[pos];
}

/* 8. FORWARD_NULL on last->next: node() never returns null */
void *malloc(unsigned long);
void exit(int);
struct n { struct n *next, *prev; };
static struct n *node(void) { struct n *t = malloc(sizeof *t); if (!t) exit(1); return t; }
int main(void) {
  struct n *head = node(), *last = head;
  for (int len = 3; len > 1; len--) {
    struct n *h = node();
    h->next = head;
    if (head) head->prev = h;
    head = h;
  }
  last->next = head;
  return 0;
}

/* 9. INTEGER_OVERFLOW on n * m */
int nondet(void);
int main(void) {
  int n = nondet();
  if (n < 1 || n >= 2147483647 / sizeof(int)) n = 1;
  int m = nondet();
  if (m < 1 || m >= 2147483647 / (sizeof(int) * n)) m = 1;
  for (int j = 0; j < n * m; j++) {}
  return 0;
}

/* 10. FORWARD_BUFFER_OVERFLOW in dead code */
unsigned long strlen(const char *);
int main(void) {
  unsigned long n = strlen("--");
  int r = 0;
  if (n > 2) r = ((const char *)"--")[3];
  return r;
}
```

Found by probing, not among the tune reports:

```c
/* 11. INTEGER_OVERFLOW on a path __VERIFIER_assume excludes */
int __VERIFIER_nondet_int(void);
void __VERIFIER_assume(int);
int main(void) {
  int i = __VERIFIER_nondet_int();
  __VERIFIER_assume(i < 100);
  if (i > 1000) return i * 10000000;
  return 0;
}

/* 12. FIXED when merging (T84.RepeatedDoublingIsAnalyzedInTime): the analysis
       did not finish, because a walk followed both uses of the shared operand */
int x, n;
void g(void) { while (x < n) x = x + x; }
```

## Why defects are missed (tune)

564 defective programs of the tune sample have no matching report:

| area | misses | first reason |
|---|---:|---|
| Termination | 318 | no checker |
| NoOverflow | 129 | value reasoning (below) |
| MemSafety | 80 | 20 timeouts (coreutils), 60 analysed |
| NoDataRace | 37 | no checker |

60 misses were read (MemSafety 22, NoOverflow 14, Termination 18, NoDataRace 6),
drawn by hash and spread over directories; in large drivers only the harness was
read. Counts below are from that sample, not from all 564.

| rank | what is missing | sample | examples (under `c/`) | what would be needed |
|---|---|---|---|---|
| 1 | termination analysis (all 318) | 18/18 | below | `INFINITE_LOOP` for loops without an exit finds only the simplest; the rest needs ranking arguments or a reachable repeating state |
| 2 | leaks of memory held by a global, a heap structure or a callee, also at `return`/`exit`/`abort` | MemSafety 9/22 | `ldv-memsafety/memleaks_test9_2.i`, `forester-heap/dll-sorted-1.i`, `memsafety/global-atexit-3.i` | ownership summaries per function; escape to a global or field followed until overwrite or program end; `atexit` |
| 3 | values that grow in loops or recursion | NoOverflow 7/14 (loop 6, recursion 1) | `termination-nla/cohencu1-both-nt.c`, `loop-zilu/benchmark12_linear.i`, `recursive-simple/id_b5_o10-1.c` | loop summaries or widening that keeps "can reach the type's limit"; recursive summaries |
| 4 | an unknown value is not "any value" | NoOverflow 5/14 | `busybox-1.22.0/uudecode-2.i` (`argc + 1`), `nla-digbench/fermat2.c`, `openssl-simplified/s3_srvr_12.cil.c` | `__VERIFIER_nondet_*` as a source of arbitrary (tainted) values, reported when unguarded; only with rank 8 |
| 5 | sizes of `alloca`, VLA and nondet-length buffers; contents of arrays | MemSafety 5/22 | `array-memsafety/count_down_unsafe.i`, `loops/matrix-2.c`, `array-examples/standard_strcpy_ground-2.i` | symbolic extent (bytes against elements) for `alloca`/VLA; values read from arrays |
| 6 | the defect is inside a callee | MemSafety 3/22 | `memsafety-cve/jhead_1.i`, `memsafety-cve/memcached.i`, `termination-15/cstrncat_reverse_alloca.i` | interprocedural paths with buffer and string-length preconditions |
| 7 | thread model (all 37 race cases) | 6/6 | `pthread-race-challenges/thread-join-array-const-race.i`, `pthread-ext/11_fmaxsymopt-race.i`, `goblint-regression/09-regions_16-arrayloop_rc.i` | thread entries from `pthread_create`, locksets, join, `__VERIFIER_atomic_*` |
| 8 | `__VERIFIER_assume` and program-ending wrappers | precision, reproducers 4 and 11 | | a model for `assume`; apply callee conditions at the call |

The other sampled misses: MemSafety 2 timeouts, 1 concurrent dereference
(`goblint-regression/28-race_reach_86-lists_racing-deref.i`), 2 drivers whose
defect was not located; NoOverflow 2 sites not located.

Termination shapes in the sample: arithmetic on the loop state 6
(`termination-crafted-lit/Urban-WST2013-Fig1.c`,
`termination-bwb/not-04-false.c`); event loops that leave only on a nondet input
6 (`eca-rers2012/Problem14_label59.c`, `locks/test_locks_8.c`); array or heap
contents 2 (`termination-15/array14_alloca.i`); scheduler state machine 1
(`systemc/token_ring.13.cil-2.c`); no exit at all 1 (`loops/sum03-2.i`); loop not
located 2 (product lines).

### Probes

Small programs confirm the gaps. Silent: `x + 1` on an unconstrained nondet
`x`; off-by-one loop over `__builtin_alloca(10 * sizeof(int))` (the same over an
array or `malloc` is reported); use-after-free and double free through a callee;
null or short buffer passed to a callee; `g = malloc(4); g = 0;`; a lost result
of an allocating callee; `free` of a local (`INVALID_FREE` is P2, not
implemented). Reported: constant overflows, and overflows where a comparison
bounds an unknown value near the limit.

### Order of work suggested by the numbers

For correctness: reproducers 12, 7, 5, 4 and 11 are local rules (termination of
the analysis, noreturn inference, callee conditions, one model). For recall on
MemSafety: ownership and leaks (rank 2), then extents of `alloca`/VLA, then
interprocedural preconditions. Termination and race checkers are P3 and are the
largest share of misses only because this suite is half made of them.

## T-105: wrong reports on correct programs

Tune half, sample of 2,000, base `7b0db2f`, 2027-01-02. Tests:
[t105_test.cpp](../../../tests/bench/t105_test.cpp).

Correct programs with a report: 81 → 64 of 1,396. With something other than
`NULL_RETURNS`: 43 → 22. No correct program is newly reported. Recall: 62 → 61 of
604. The lost hit (`forester-heap/sll-rb-sentinel-2`, memcleanup) was a `LEAK` at
`return` on list nodes the engine had lost track of; the memory the property means
is still held at `abort`, which is not reported.

| fixed cause | programs |
|---|---:|
| two blocks of one allocation site compared as if they could be one, or the older one lost when the site was reused (`LEAK`, `FORWARD_NULL`, `DEREF_AFTER_NULL`) | 11 |
| a character read and found not to be NUL was still a possible place of the terminator (buffer overflow, both directions) | 8 |
| a function ending in `assert(0)` or a statement expression that aborts was thought to return; a tested bound on `x + c` did not bound `x`, and an index with one possible value was not that element | 2 |

| left | programs | what is missing |
|---|---:|---|
| uthash: the head has `prev == 0` (`USE_AFTER_FREE`, `NULL_ARITH`) | 6 | a list shape invariant that survives the widened build loop |
| lists where both ends are null or neither is, and a tree of rings (`USE_AFTER_FREE`, `INVALID_FREE`, `DOUBLE_FREE`) | 3 | the same |
| `cstrcmp`: not-NUL known only through `*s1 == *s2` | 2 | equality between two loaded characters |
| `fmaxsym`: `offset % 2 == 0` | 2 | congruences |
| `frrFixed`, `openrazerFixed`: length against string length and size | 2 | relations between variables |
| `dll2n_insert_unequal`: list length | 1 | a length invariant |
| `mult_array`: product of two bounded values (reproducer 9) | 1 | non-linear bounds |
| `spi-tegra20`, `rm-1`, `bzip3Fixed`, `weaver` | 4 | cause not established |
| `aiob_4`: the `fopen` really is never closed | 1 | nothing, the report is right |

`NULL_RETURNS` was left as it is (the suite assumes `malloc` never fails).
