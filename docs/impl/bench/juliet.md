# Remaining misses on Juliet and CASTLE (T-100)

Release KAGAMI, WSL Ubuntu, 2027-01-01. Tests: [t100_test.cpp](../../../tests/bench/t100_test.cpp).
Causes were found in tune cases only. Holdout cases were scored, never read.

## Juliet misses by cause

All 31,302 tune cases. "Before" is `e47ae21`.

| cause | missed before | missed after | state |
|---|---|---|---|
| value through a container, class member, virtual call, constructor or destructor (flows 72-74, 81-84) | 3379 | 206 | fixed |
| integer overflow, sign, truncation or loop bound from an outside value | 1092 | 1092 | T-97c |
| guideline or opinion: untrusted search path, cleartext data, privileges, races, comments, malicious code (506, 510, 511) | 916 | 916 | accepted: the code does not say it is wrong |
| did not compile: a Windows case built for Linux, or a header not found | 505 | 20 | fixed in the runner |
| other flow variants of a mistake found elsewhere | 326 | 326 | open |
| global, or struct passed by value (45, 67, 68) | 298 | 63 | fixed |
| memory never written (457, 665, 758) | 259 | 259 | open: `alloca`, `new` and `strcat` rules exist, see below |
| rare constructs: sentinel, pointer scaling, write-what-where, float conversion, iterator after clear | 224 | 224 | open |
| result of `printf`, `puts`, `fputs`, `fwrite` and the like ignored | 216 | 216 | accepted: noise on real code |
| wide or unterminated data given to a narrow function | 146 | 146 | open |
| Windows handle never closed, or closed by the wrong function | 136 | 136 | open: no such resource kind |
| result checked against the wrong value (253), which only intent tells | 126 | 108 | accepted |
| range of `rand()` or of a 64-bit type | 96 | 96 | accepted: no defect on a 64-bit build |
| handle of `CreateMutex` or a named pipe kept, not tested, only closed | 72 | 72 | accepted: closing null does no harm. A discarded result is reported |
| array written in part by a loop | 66 | 66 | open |
| `_wfopen` not known to open | 38 | 0 | fixed |
| freed or mismatched memory | 31 | 2 | fixed |
| assertion that fixed values make false | 18 | 18 | open |
| total | 7944 | 3966 | |

Nine cases found before are missed now. They were counted as found because of
`UNUSED_VARIABLE` on an object declared for its constructor, which was wrong
(the same report was on the good variants).

## Fixed

- Destructors of local objects run when the function is left. Virtual calls go to
  the one override of a known class.
- Values stay in `std::vector`, `list`, `deque` and the like while their elements
  agree, and in a map by constant key. Added at the merge: writes through
  `front()`, `back()`, `at()` and references, a range-`for` over the container,
  and `assign`/`insert` of a range, all of which gave wrong reports before.
- A copy of plain data is not a call. Writing a global by name keeps what is known
  of other text.
- `_wfopen`, `_wfdopen`, `_wpopen`. `&p[0]` given to a function after `free(p)`.
- A discarded `CreateMutex`, `CreateNamedPipe` or `CreateFile` result; `putwc`
  compared with 0.
- A class object with a constructor or destructor is not an unused variable.
- Runner: cases marked `w32`, and wide-character `getenv` and `snprintf` cases, are
  analysed for a Windows target (1,856 of 64,098 cases more); headers included from
  `.h` files are seen; `Winldap.h` is found under that spelling.

## Left out

Reporting unwritten `alloca` and `new` memory, and `strcat` onto an array nobody
wrote, finds about 110 more tune cases and added no report on SecVulEval. It also
reports 30 more good variants: those where a global defined outside the case
decides whether the write happens, as `malloc` and stack arrays are already
reported. The rules are out because clean hits must not rise; reverting the commit
"T-100: leave alloca, new and append rules out" brings them back.

## Results

4,000-case Juliet sample unless stated. "Old list" separates the analyser from the
runner change.

| suite | before tune / holdout | after, old list | after, new list |
|---|---|---|---|
| Juliet recall | 74.3% / 70.2% | 84.4% / 80.3% | 86.5% / 81.7% |
| Juliet clean hits | 31, 54 | 31, 55 | 31, 55 |
| Juliet all tune cases, recall | 74.6% (23358) | | 87.3% (27327) |
| Juliet all tune cases, clean hits | 499 | | 484 |
| CASTLE recall | 65.6% / 57.0% | 65.6% / 57.0% | |
| CASTLE clean hits | 0/43, 5/57 | 0/43, 5/57 | |

The table was measured before the merge. Merged with T-95 and T-96: Juliet (old
list) 84.7% / 80.4%, clean hits 31 and 55; CASTLE 65.6% / 55.8%, clean hits 0/43
and 2/57.

- One more holdout clean hit: two more in CWE190, one fewer in CWE563. The tune
  half shows no new CWE190 report on a good function.
- SecVulEval tune: 6/387 and 12/387 as before. No new report; 24
  `UNUSED_VARIABLE` reports gone.
- cJSON 1. zlib 130 (131). Run time on both is unchanged (zlib 1.4 s).

## CASTLE tune misses

| cause | cases |
|---|---|
| sensitive data, swapped arguments, races, resource limits, type confusion: opinion or intent | 10 |
| arithmetic or assertion through loops, recursion or floating point | 5 |
| right report on another line | 4 |
| found under another family (253), path traversal, credential written into a query | 3 |

## T-105: reports on good variants

12,000-case sample, base `7b0db2f`, 2027-01-02. Clean hits: tune 92 → 76 of 5,843,
holdout 157 → 126 of 6,157. Recall is unchanged (87.1% / 83.4%). The 16 tune cases
fixed are `INTEGER_OVERFLOW` on a square guarded by `abs(x) <= sqrt(limit)`.

| left (tune) | cases | why it stays |
|---|---:|---|
| `HARDCODED_SECRET` | 24 | the report is right: the key is written in the good function too |
| `LEAK`, `UNINIT_MEMBER`, `BACKWARD_BUFFER_OVERFLOW`, `UNINIT_PTR`, `DIV_BY_ZERO`, `RESOURCE_LEAK` | 35 | safe only because of two flags or functions defined outside the case, which the unit does not show |
| `FORMAT_STRING` | 16 | a sink defined apart from its callers prints its parameter as the format; that is what the rule reports |
| `UNINIT_SCALAR` | 1 | the report is right: an uninitialized value is copied |
