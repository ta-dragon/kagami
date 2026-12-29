# SV-COMP 2026: preliminary harness experiment

## Repeat with `.i` capture support

The same 380-case population was rerun with the release build including
`b62aa56`, with the same command and options below. Wall time was 11 seconds;
there were zero errors or timeouts. `incomplete` counts source files per case
whose database status is not `complete` (a source used in multiple property
cases is counted more than once). Errors do not have a completeness count.

| split | group | bad hit / bad | clean hit / clean | errors | incomplete |
|---|---|---:|---:|---:|---:|
| tune | no-overflow | 0/23 | 1/46 | 0 | 0 |
| tune | termination | 0/12 | 0/42 | 0 | 0 |
| tune | valid-memsafety | 6/14 | 6/30 | 0 | 1 |
| holdout | def-behavior | 0/2 | 0/0 | 0 | 0 |
| holdout | no-overflow | 0/20 | 0/41 | 0 | 3 |
| holdout | termination | 0/11 | 0/53 | 0 | 1 |
| holdout | valid-memcleanup | 0/3 | 0/1 | 0 | 0 |
| holdout | valid-memsafety | 11/33 | 16/49 | 0 | 1 |

This repeat does not resolve the population, split or tune-only case-review
limitations described below. The observations below refer to the earlier run.

This is an incomplete experiment, not an SV-COMP score or a representative
sample. The checkout at tag `svcomp26` contained only `array-memsafety`,
`array-memsafety-realloc`, `bitvector`, `memsafety`, `memsafety-ext`,
`heap-data` and `loops` plus the top-level `.set` files and properties. The
reader takes the union of checked-out paths matching non-`Unused_` sets, not
the exact property-specific 2026 category definitions. It excludes Juliet.
Widening the checkout changes the population. See the [official category
definitions](https://sv-comp.sosy-lab.org/2026/benchmarks.php).

From the repository root on Linux, with `SVROOT`, `KAGAMI` and `OUT` set to
the clone, release executable and an output directory respectively:

```sh
python3 tools/bench/kbench.py prepare svcomp --root "$SVROOT"
python3 tools/bench/kbench.py run --root "$SVROOT" --kagami "$KAGAMI" --out "$OUT" --jobs 4 --batch 1 --timeout 30
python3 tools/bench/kbench.py score --root "$SVROOT" --out "$OUT" --list 50
```

The 380 property cases took 6 seconds wall clock. Results below are case
counts; a file may appear under more than one property. Errors remain in the
score denominator, so the displayed hit rates must not be read as recall.

| split | property | bad hit / bad | clean hit / clean | errors |
|---|---|---:|---:|---:|
| tune | no-overflow | 0/23 | 0/46 | 30 |
| tune | termination | 0/12 | 0/42 | 33 |
| tune | valid-memsafety | 2/14 | 0/30 | 37 |
| holdout | def-behavior | 0/2 | 0/0 | 0 |
| holdout | no-overflow | 0/20 | 0/41 | 33 |
| holdout | termination | 0/11 | 0/53 | 39 |
| holdout | valid-memcleanup | 0/3 | 0/1 | 4 |
| holdout | valid-memsafety | 5/33 | 0/49 | 71 |

There were 247 errors and no observed timeouts. The harness does not retain
frontend completeness information, so the number of files that parsed
incompletely is **unknown**. A substantial limitation is that capture rejects
`.i` inputs as not being C/C++ compilation units; the reader retains them
rather than silently substituting a different source. Failed cases require
separate treatment before scores are useful.

## Tune-only observations

Among 47 tune bad cases without a matched report, 20 failed capture with
`no C/C++ compilation unit found`; the other 27 completed (17 no-overflow,
8 termination and 2 valid-memsafety). These are outcome counts, not a
validated root-cause classification. For example, the termination cases
include unbounded loops and the overflow cases include arithmetic over
nondeterministic values and loops; the two completed memory cases include
variable-length array bounds. The sample has no judged wrong reports on clean
cases; this does not establish absence of false positives. A systematic
inspection of at least 40 misses and classification of all wrong-report types
remains to be done. Holdout case contents were not inspected.

SV-COMP requires arbitrary values from `__VERIFIER_nondet_*`, and
`__VERIFIER_assume` excludes paths when its condition is false. Failure paths
through `reach_error`, `abort` and `__assert_fail` do not return. KAGAMI has
models for `abort` and `__assert_fail` and recognizes declared noreturn
functions, but no dedicated `__VERIFIER_*` model was found in `src`. The
implications for these cases need individual verification.

## Interpretation and remaining work

Property-to-CWE matching is approximate: a valid-deref violation can involve
null, bounds, freed or uninitialized pointers; memtrack and memcleanup are
both mapped to leak reports even though their lifetime requirements differ.
No-overflow is mapped to integer overflow/underflow, termination to loop, and
def-behavior to CWE-758; these are not equivalent specifications. A matching
report anywhere in a bad file is counted as a hit, even if it describes a
different defect. Conversely, a report in a program clean for one property
is only judged against the mapped family, not all C behavior.

The filename normalization is heuristic and does not prove all related
variants share a split. The YAML subset parser and category selection require
validation against the full tag. Exact property-specific set membership,
variant grouping, parse-completeness tracking, `.i` support, a stable sample
of the full population and a tune-only root-cause review remain outstanding.
