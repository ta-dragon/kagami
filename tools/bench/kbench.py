#!/usr/bin/env python3
"""Measure KAGAMI on external benchmark suites. Standard library only; Linux.

  kbench.py prepare <suite> --root DIR           write DIR/cases.jsonl
  kbench.py run --root DIR --kagami BIN --out D  analyse the cases
  kbench.py score --root DIR --out D             print the scores

A case (one line of cases.jsonl) is
  id     unique name                group   what per-group scores are keyed on
  cwes   CWE numbers of the defect  bad     True when the case has a defect
  files  sources, relative to root  args    compiler arguments
  match  how a report is judged:
           "juliet"  a report outside every good* function/file is on the defect
           "lines"   a report on one of `lines` ({file: [line, ...]}) is
           "file"    any report in the case is
           "function" a report within `range` (first, last line) is, unless the
                     case's `pair` (the fixed function) has one of the same
                     checker too; "near" when not within 2 lines of `lines`
  split  "tune" or "holdout"

Only reports whose CWE family equals that of the case are judged; others are
counted as `other`, because the suites do not say whether they are right.

Cases of the holdout split must not be looked at while the analyser is being
improved: `score` lists case names for the tune split only.
"""
import argparse
import collections
import concurrent.futures
import hashlib
import json
import os
import shutil
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import suites  # noqa: E402

# CWEs that name the same mistake at different levels of detail. A report counts
# for a case when both fall into one family.
FAMILIES = {
    "buffer": [119, 120, 121, 122, 123, 124, 125, 126, 127, 129, 131, 170, 193, 242,
               466, 676, 680, 785, 786, 787, 788, 805, 806, 823],
    "null": [476, 690, 395],
    "free": [415, 416, 590, 761, 763, 825, 562, 762],
    "leak": [401, 404, 771, 772, 773, 775],
    "int": [190, 191, 128],
    "conv": [192, 194, 195, 196, 197, 681, 704, 843],
    "shift": [1335, 758],
    "div": [369],
    "uninit": [456, 457, 665, 824, 908],
    "path": [22, 23, 36, 73, 59],
    "cmdi": [77, 78, 88],
    "sqli": [89],
    "format": [134],
    "recursion": [674],
    "loop": [835, 834, 606],
    "alloc": [400, 770, 789],
    "crypto": [325, 326, 327, 328, 338],
    "secret": [256, 259, 319, 321, 522, 798, 312],
    "retval": [252, 253, 273, 390, 391, 394],
    "args": [628, 685, 686, 687, 688, 683],
    "race": [362, 364, 366, 367, 667, 764, 765, 832, 833, 414],
    "assert": [617],
    "untrusted-ptr": [822, 587, 588],
    "dead": [561, 570, 571],
}
FAMILY = {c: name for name, cs in FAMILIES.items() for c in cs}


def family(cwe):
    return FAMILY.get(int(cwe), f"cwe{cwe}")


def split_of(key):
    """Stable half/half split; `key` must be equal for near-identical cases."""
    return "tune" if hashlib.sha256(key.encode()).digest()[0] < 128 else "holdout"


def load_cases(root, pattern=None, split=None):
    with open(os.path.join(root, "cases.jsonl"), encoding="utf-8") as f:
        cases = [json.loads(line) for line in f]
    if pattern:
        cases = [c for c in cases if pattern in c["id"] or pattern == c["group"]]
    if split:
        cases = [c for c in cases if c["split"] == split]
    return cases


def run_batch(kagami, root, work, index, cases, timeout, extra):
    """Analyse a batch; one that fails or times out is halved to find the case."""
    tmp = os.path.join(work, f"b{index}")
    shutil.rmtree(tmp, ignore_errors=True)
    os.makedirs(tmp)
    db = [{"directory": root, "file": os.path.join(root, f),
           "arguments": ["cc", *c["args"], *extra, "-c", os.path.join(root, f)]}
          for f, c in {f: c for c in cases for f in c["files"]}.items()]
    cdb = os.path.join(tmp, "compile_commands.json")
    with open(cdb, "w", encoding="utf-8") as f:
        json.dump(db, f)
    out = os.path.join(tmp, "out.json")
    store = ["--project", root, "--db", os.path.join(tmp, "k.db")]
    start = time.time()
    log = ""
    code = -1
    try:
        for cmd in ([kagami, "capture", "--compile-db", cdb, "--snapshot", "s", *store],
                    [kagami, "analyze", "--captured", "s", *store, "--allow-partial",
                     "--format", "json", "--out", out]):
            p = subprocess.run(cmd, capture_output=True, text=True, errors="replace",
                               timeout=timeout, cwd=tmp)
            log += p.stdout + p.stderr
            code = p.returncode
            if code not in (0, 1):
                break
    except subprocess.TimeoutExpired:
        code = -9
    seconds = time.time() - start
    if code not in (0, 1) or not os.path.exists(out):
        shutil.rmtree(tmp, ignore_errors=True)
        if len(cases) == 1:
            return {cases[0]["id"]: {"error": f"exit {code}", "log": log[-600:],
                                     "seconds": seconds}}
        mid = len(cases) // 2
        res = run_batch(kagami, root, work, f"{index}l", cases[:mid], timeout, extra)
        res.update(run_batch(kagami, root, work, f"{index}r", cases[mid:], timeout, extra))
        return res
    with open(out, encoding="utf-8", errors="replace") as f:
        report = json.load(f)
    owner = collections.defaultdict(list)  # several cases may share a file
    for c in cases:
        for f in c["files"]:
            owner[os.path.normpath(f)].append(c["id"])
    # A header belongs to the case whose directory holds it.
    dirs = {d: c["id"] for c in cases for d in c.get("dirs", [])}
    res = {c["id"]: {"defects": [], "seconds": seconds / len(cases)} for c in cases}
    for fn in report:
        # Errors of a partly parsed file: KAGAMI is silent in the functions hit.
        for d in fn.get("diagnostics", []):
            path = d["file"]
            path = os.path.normpath(os.path.relpath(path, root) if os.path.isabs(path) else path)
            for case in owner.get(os.path.normpath(fn["file"]), []):
                res[case].setdefault("diagnostics", []).append([path, d["line"], d["message"][:100]])
        for d in fn.get("defects", []):
            path = d["location"]["file"]
            path = os.path.normpath(os.path.relpath(path, root) if os.path.isabs(path) else path)
            for case in owner.get(path) or [
                    i for p, i in dirs.items() if path.startswith(p + "/")][:1]:
                res[case]["defects"].append({
                    "checker": d["checker"]["name"], "cwe": d["taxonomy"]["cwe"],
                    "file": path, "line": d["location"]["line"], "function": d["function"],
                    "integrity": d["integrity"], "note": "; ".join(d.get("notes", []))[:200]})
    shutil.rmtree(tmp, ignore_errors=True)
    return res


def cmd_run(a):
    root = os.path.abspath(a.root)
    cases = load_cases(root, a.filter, a.split)
    if a.sample and a.sample < len(cases):  # stable subset, spread over the groups
        cases.sort(key=lambda c: hashlib.sha256(c["id"].encode()).digest())
        cases = cases[:a.sample]
    cases.sort(key=lambda c: c["id"])
    os.makedirs(a.out, exist_ok=True)
    batches = [cases[i:i + a.batch] for i in range(0, len(cases), a.batch)]
    start = time.time()
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as pool, \
            open(os.path.join(a.out, "results.jsonl"), "w", encoding="utf-8") as f:
        futures = [pool.submit(run_batch, os.path.abspath(a.kagami), root,
                               os.path.join(os.path.abspath(a.out), "work"), i, b, a.timeout, a.arg)
                   for i, b in enumerate(batches)]
        for fut in concurrent.futures.as_completed(futures):
            for case, r in fut.result().items():
                f.write(json.dumps({"id": case, **r}) + "\n")
    print(f"{len(cases)} cases in {time.time() - start:.0f} s")


def judge(case, defect):
    """'tp', 'fp', 'other', or 'near' (right mistake, a line the suite does not name)."""
    fams = {family(c) for c in case["cwes"]}
    if not fams & {family(c) for c in defect["cwe"]}:
        return "other"
    if case["match"] == "juliet":
        base = os.path.basename(defect["file"]).lower()
        return "fp" if "good" in defect["function"].lower() or "good" in base else "tp"
    if not case["bad"]:
        return "fp"
    if case["match"] == "lines":
        return "tp" if defect["line"] in case["lines"].get(defect["file"], []) else "near"
    return "tp"


def judge_function(case, defects, fixed_defects):
    """Verdicts for the "function" match. A report that the other version of
    the function has too ("same") says nothing about the defect."""
    fams = {family(c) for c in case["cwes"]}
    (path, lines), = case["lines"].items()
    first, last = case["range"]

    def distance(d):
        return min((abs(d["line"] - n) for n in lines), default=last)

    mine = [d for d in defects if fams & {family(c) for c in d["cwe"]} and d["file"] == path
            and first <= d["line"] <= last]
    verdicts = [("other", d) for d in defects if d not in mine]
    if not case["bad"]:
        return verdicts + [("fp", d) for d in mine]
    theirs = collections.Counter(
        d["checker"] for d in fixed_defects
        if fams & {family(c) for c in d["cwe"]} and d["in_range"])
    for d in sorted(mine, key=distance, reverse=True):
        if theirs[d["checker"]]:
            theirs[d["checker"]] -= 1
            verdicts.append(("same", d))
        else:
            verdicts.append(("tp" if distance(d) <= 2 else "near", d))
    return verdicts


def pct(a, b):
    return f"{100 * a / b:5.1f}%" if b else "    -"


def cmd_score(a):
    root = os.path.abspath(a.root)
    cases = {c["id"]: c for c in load_cases(root)}
    rows = collections.defaultdict(collections.Counter)
    missed, wrong = [], []
    others = collections.Counter()
    with open(os.path.join(a.out, "results.jsonl"), encoding="utf-8") as f:
        results = {r["id"]: r for r in map(json.loads, f)}
        for r in results.values():
            c = cases[r["id"]]
            if a.filter and a.filter not in c["id"] and a.filter != c["group"]:
                continue
            if c["match"] == "function":
                other = cases[c["pair"]]
                (path, _), = other["lines"].items()
                lo, hi = other["range"]
                fixed = [{**d, "in_range": d["file"] == path and lo <= d["line"] <= hi}
                         for d in results.get(c["pair"], {}).get("defects", [])]
                verdicts = judge_function(c, r.get("defects", []), fixed)
            else:
                verdicts = [(judge(c, d), d) for d in r.get("defects", [])]
            n = collections.Counter(v for v, _ in verdicts)
            for key in ((c["split"], c["group"]), (c["split"], "TOTAL")):
                t = rows[key]
                t["errors"] += "error" in r
                t["bad"] += c["bad"]
                t["near"] += c["bad"] and not n["tp"] and n["near"] > 0
                t["hit"] += c["bad"] and n["tp"] > 0
                # Juliet cases hold good functions next to the bad one.
                t["clean"] += not c["bad"] or c["match"] == "juliet"
                t["dirty"] += (not c["bad"] or c["match"] == "juliet") and n["fp"] > 0
                t["same"] += c["bad"] and n["same"] > 0
                t["tp"] += n["tp"]
                t["fp"] += n["fp"]
                t["other"] += n["other"]
            if c["split"] == "tune":
                if c["bad"] and not n["tp"]:
                    missed.append(c["id"])
                wrong += [(c["id"], d) for v, d in verdicts if v == "fp"]
                others.update(d["checker"] for v, d in verdicts if v == "other")
    for split in ("tune", "holdout"):
        keys = sorted(k for k in rows if k[0] == split and k[1] != "TOTAL")
        if not keys:
            continue
        print(f"\n[{split}]\n{'group':44} {'recall':>18} {'near':>4} {'clean hit':>16} {'FDR':>7} "
              f"{'other':>6} {'err':>4}")
        for k in [*keys, (split, "TOTAL")]:
            t = rows[k]
            print(f"{k[1][:44]:44} {pct(t['hit'], t['bad'])} {t['hit']:>5}/{t['bad']:<5} {t['near']:>4} "
                  f"{pct(t['dirty'], t['clean'])} {t['dirty']:>4}/{t['clean']:<5}"
                  f"{pct(t['fp'], t['fp'] + t['tp'])} {t['other']:>6} {t['errors']:>4}")
    for split in ("tune", "holdout"):
        if rows[split, "TOTAL"]["same"]:
            print(f"[{split}] cases with a report that is there before and after the fix: "
                  f"{rows[split, 'TOTAL']['same']}")
    if a.list:
        print("\n[tune] missed:")
        print("\n".join(sorted(missed)[:a.list]))
        print("\n[tune] wrong reports:")
        for i, d in wrong[:a.list]:
            print(f"{i} {d['checker']} {d['file']}:{d['line']} {d['function']}: {d['note']}")
        print("\n[tune] unjudged reports:", dict(others.most_common()))


def main():
    p = argparse.ArgumentParser(description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("prepare")
    s.add_argument("suite", choices=sorted(suites.PREPARE))
    s.add_argument("--root", required=True)
    s = sub.add_parser("run")
    s.add_argument("--root", required=True)
    s.add_argument("--kagami", required=True)
    s.add_argument("--out", required=True)
    s.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 2) - 4))
    s.add_argument("--batch", type=int, default=40)
    s.add_argument("--timeout", type=int, default=300)
    s.add_argument("--sample", type=int, default=0, help="analyse only N cases")
    s.add_argument("--filter")
    s.add_argument("--split", choices=["tune", "holdout"])
    s.add_argument("--arg", action="append", default=[], help="extra compiler argument")
    s = sub.add_parser("score")
    s.add_argument("--root", required=True)
    s.add_argument("--out", required=True)
    s.add_argument("--filter")
    s.add_argument("--list", type=int, default=0, metavar="N",
                   help="also list N missed cases and wrong reports (tune only)")
    a = p.parse_args()
    if a.cmd == "prepare":
        root = os.path.abspath(a.root)
        n = 0
        with open(os.path.join(root, "cases.jsonl"), "w", encoding="utf-8") as f:
            for case in suites.PREPARE[a.suite](root, split_of):
                f.write(json.dumps(case) + "\n")
                n += 1
        print(f"{n} cases")
    else:
        {"run": cmd_run, "score": cmd_score}[a.cmd](a)


if __name__ == "__main__":
    main()
