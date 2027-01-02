#!/usr/bin/env python3
"""Missed cases of a real-project suite with the diff of their fix (tune half, part "make").

  python3 -I show_misses.py <suite root> <results.jsonl> [--seed N] [--first A] [--last B]
                            [--cwe 125,787] [--id TEXT] [--lines N]

Without --last only the counts per CWE are printed.
"""
import argparse
import collections
import difflib
import json
import os
import random
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import kbench  # noqa: E402


def load(path):
    with open(path, encoding="utf-8") as f:
        return {r["id"]: r for r in map(json.loads, f)}


def function_text(root, case):
    (path, _), = case["lines"].items()
    first, last = case["range"]
    with open(os.path.join(root, path), encoding="latin-1") as f:
        return f.read().split("\n")[first - 1:last]


def found(case, other, results):
    (path, _), = other["lines"].items()
    first, last = other["range"]
    fixed = [{**d, "in_range": d["file"] == path and first <= d["line"] <= last}
             for d in results.get(other["id"], {}).get("defects", [])]
    mine = results.get(case["id"], {}).get("defects", [])
    return any(v == "tp" for v, _ in kbench.judge_function(case, mine, fixed))


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("root")
    p.add_argument("results")
    p.add_argument("--seed", type=int, default=1)
    p.add_argument("--first", type=int, default=0)
    p.add_argument("--last", type=int, default=0)
    p.add_argument("--cwe", default="")
    p.add_argument("--id", default="")
    p.add_argument("--lines", type=int, default=40)
    a = p.parse_args()
    cases, results = load(os.path.join(a.root, "cases.jsonl")), load(a.results)
    wanted = {int(c) for c in a.cwe.split(",") if c}
    total, hits, missed = collections.Counter(), collections.Counter(), []
    for case in cases.values():
        if case["split"] != "tune" or not case["bad"]:
            continue
        if kbench.part_of(case["group"]) != "make":
            continue
        if (wanted and not wanted & set(case["cwes"])) or a.id not in case["id"]:
            continue
        cwe = case["cwes"][0] if case["cwes"] else 0
        total[cwe] += 1
        if found(case, cases[case["pair"]], results):
            hits[cwe] += 1
        else:
            missed.append(case)
    for cwe, n in total.most_common():
        print(f"CWE-{cwe}: {hits[cwe]} of {n} found")
    missed.sort(key=lambda c: c["id"])
    random.Random(a.seed).shuffle(missed)
    for case in missed[a.first:a.last]:
        before, after = (function_text(a.root, c) for c in (case, cases[case["pair"]]))
        diff = list(difflib.unified_diff(before, after, n=3, lineterm=""))[2:]
        print(f"\n### {case['id']} {case['cwes']} {case.get('cve')} {len(before)} lines")
        print("\n".join(line[:160] for line in diff[:a.lines]))


if __name__ == "__main__":
    main()
