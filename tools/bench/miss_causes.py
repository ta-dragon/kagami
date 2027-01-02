#!/usr/bin/env python3
"""Where the engine stopped in the missed cases of a real-project suite.

  kbench.py run --root ROOT --kagami BIN --out OUT --batch 1 --split tune --engine-log
  python3 -I miss_causes.py ROOT OUT/results.jsonl [--list STAGE]

Each missed case gets the first stage that explains it, from the notes of
`analyze --engine-log` at the lines the fix changed (2 lines around them).
Counts cover the whole tune half; `--list` names cases of part "make" only.
"""
import argparse
import collections
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import kbench  # noqa: E402
from show_misses import found, load  # noqa: E402

MEMORY = {"buffer"}


def stages(case, result):
    """(stage, notes at the defect)"""
    if "error" in result:
        return "no result (crash or time limit)", set()
    entries = result.get("engine") or []
    if not entries:
        return "function not seen (not parsed)", set()
    e = entries[0]
    if not e["explored"]:
        return "function has no flow graph", set()
    (_, lines), = case["lines"].items()
    near = {n + d for n in lines for d in range(-2, 3)}
    notes = {w for entry in entries for n, ws in entry["lines"].items() if int(n) in near for w in ws}
    after = {w for entry in entries for n, ws in entry["lines"].items()
             if lines and int(n) >= min(lines) for w in ws}
    if not e["lines"]:
        return "nothing noted in the function", notes
    if e["truncated"] and not notes:
        return "step limit before the line", notes
    return None, notes | {"later " + w for w in after}


def cause(case, result):
    stage, notes = stages(case, result)
    flags = []
    if result.get("engine"):
        e = result["engine"][0]
        flags = [f for f in ("incomplete", "truncated") if e.get(f)]
    if stage:
        return stage, flags
    family = {kbench.family(c) for c in case["cwes"]}
    here = {w for w in notes if not w.startswith("later ")}
    later = {w[6:] for w in notes if w.startswith("later ")}
    for where, ws in (("at the line", here), ("later in the function", later)):
        kinds = {w.split(":")[0] for w in ws}
        if family & MEMORY and kinds & {"index", "deref", "library"}:
            marks = {":".join(w.split(":")[1:3]) for w in ws if w.split(":")[0] in ("index", "deref", "library")}
            for key in ("position-unknown:input", "length-unknown:input", "position-unknown",
                        "length-unknown", "size-unknown", "not-judged", "judged"):
                hit = sorted(m for m in marks if m.startswith(key))
                if hit:
                    return f"memory {where}: {key}", flags
        if "null" in family and "null" in kinds:
            marks = {w for w in ws if w.startswith("null:")}
            return f"pointer {where}: " + ("may be null" if "null:yes" in marks else
                                          "origin unknown" if "null:unknown" in marks else "not null"), flags
        if "free" in family and "release" in kinds:
            return f"release {where}: " + ("known block" if "release:known" in ws else "unknown block"), flags
        if "div" in family and "divide" in kinds:
            return f"division {where}: " + "/".join(sorted(w[7:] for w in ws if w.startswith("divide"))), flags
        if "int" in family and "operator" in kinds:
            return f"arithmetic {where}: " + ("on input" if "operator:input" in ws else "origin unknown"), flags
    return "no event of the kind of the defect", flags


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("root")
    p.add_argument("results")
    p.add_argument("--list", default="")
    a = p.parse_args()
    cases, results = load(os.path.join(a.root, "cases.jsonl")), load(a.results)
    table = collections.defaultdict(collections.Counter)
    for c in cases.values():
        if c["split"] != "tune" or not c["bad"] or c["id"] not in results:
            continue
        if found(c, cases[c["pair"]], results):
            continue
        why, flags = cause(c, results[c["id"]])
        family = kbench.family(c["cwes"][0]) if c["cwes"] else "-"
        for row in (why, "ALL"):
            table[row]["all"] += 1
            table[row][family if family in ("buffer", "null", "free", "int", "div") else "rest"] += 1
            for f in flags:
                table[row][f] += 1
        if a.list and a.list in why and kbench.part_of(c["group"]) == "make":
            print(c["id"], c["cwes"], why, flags)
    columns = ["all", "buffer", "null", "free", "int", "div", "rest", "incomplete", "truncated"]
    print(f"{'':58}" + "".join(f"{k:>11}" for k in columns))
    for row, n in sorted(table.items(), key=lambda kv: -kv[1]["all"]):
        print(f"{row:58}" + "".join(f"{n[k] or '':>11}" for k in columns))


if __name__ == "__main__":
    main()
