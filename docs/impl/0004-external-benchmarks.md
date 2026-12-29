# External benchmarks (E14)

How KAGAMI is measured on public suites it was not written for. Status of the
tasks is in [0003](0003-phase1-task-breakdown.md).

## Suites

| suite | version | truth | reader |
|---|---|---|---|
| Juliet C/C++ | 1.3.1, SARD 116 | CWE per case; `bad` and `good*` functions | `juliet` |
| SATE6 Wireshark / SQLite | SARD 119 / 118 | file and line per case | T-85 |
| CASTLE C250 | 1.1 | CWE and lines; 100 clean programs | `castle` |
| SV-COMP | tag `svcomp26` | verdict per property and program | T-86 |
| SecVulEval, LLM4Security | 2025 / 2026 | function, statement or line in real projects | `secvuleval`, `llm4security`; see [bench/realworld.md](bench/realworld.md) |

The suites are third-party files and are not committed.

## Method

`tools/bench/kbench.py` (Linux, Python standard library) has three steps:

```bash
python3 tools/bench/kbench.py prepare castle --root ~/kagami-bench/castle
python3 tools/bench/kbench.py run --root ~/kagami-bench/castle --kagami <release build>/bin/kagami --out ~/kagami-bench/out/castle
python3 tools/bench/kbench.py score --root ~/kagami-bench/castle --out ~/kagami-bench/out/castle --list 50
```

- **recall**: cases with a defect in which a report of the right CWE family is on the defect.
- **near**: right family, but on a line the suite does not name.
- **clean hit**: clean programs (Juliet: cases, for their `good*` functions) with a report of the case's family.
- **FDR**: wrong reports / judged reports.
- **other**: reports of another family. The suites do not say whether these are right.
- Real projects (`function` match): a report inside the function that was fixed. One
  the fixed function has too does not count. **recall** is the strict variant (within
  2 lines of a changed line), **near** is elsewhere in the function.

## Rules against tuning to the suites

1. Cases are split in half by a hash. The flow variants of one Juliet mistake stay in one half.
2. While the analyser is being improved, only the tune half is looked at. The
   holdout half may be scored, but its cases are neither listed nor read.
3. No checker may use names or comments of a suite (`bad`, `good`, `CWE...`, `POTENTIAL FLAW`).
4. A gain that raises wrong reports on the clean programs or on cJSON/zlib is not a gain.
