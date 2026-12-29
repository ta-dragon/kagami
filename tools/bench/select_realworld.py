#!/usr/bin/env python3
"""Choose the SecVulEval and LLM4Security cases (a one-off; needs pyarrow).

  select_realworld.py secvuleval PARQUET OUT.jsonl
  select_realworld.py llm4security CLONE OUT.jsonl

OUT holds one candidate per line. fetch_realworld.py fetches the revisions,
drops what it cannot locate and writes the final list to tools/bench/truth/.
Only the choice is made here; nothing of the data sets' source text is kept.
"""
import collections
import glob
import hashlib
import json
import os
import re
import sys

from fetch_realworld import RECIPES, REPOS

# The CWE families of kbench.py that KAGAMI has checkers for.
CWES = {476, 119, 120, 121, 122, 125, 787, 415, 416, 401, 190, 369, 457, 908}
SUFFIXES = (".c", ".cc", ".cpp", ".cxx")
CVES_PER_PROJECT = 45
FUNCTIONS_PER_CVE = 4


def stable(key):
    return hashlib.sha256(key.encode()).hexdigest()


def secvuleval(parquet):
    import pyarrow.parquet as pq

    rows = pq.read_table(parquet, columns=["idx", "project", "filepath", "commit_id", "func_name",
                                           "is_vulnerable", "cve_list", "cwe_list",
                                           "fixed_func_idx"]).to_pylist()
    by_idx = {int(r["idx"]): r for r in rows}
    per_project = collections.defaultdict(lambda: collections.defaultdict(list))
    for r in rows:
        cwes = sorted({int(c.split("-")[1]) for c in r["cwe_list"] or [] if re.match(r"CWE-\d+$", c)})
        project = r["project"]
        if not (r["is_vulnerable"] and CWES & set(cwes) and project in RECIPES
                and r["filepath"].endswith(SUFFIXES) and r["fixed_func_idx"] is not None):
            continue
        fixed = by_idx.get(int(r["fixed_func_idx"]))
        if not fixed or fixed["func_name"] != r["func_name"] or fixed["filepath"] != r["filepath"]:
            continue
        cve = (r["cve_list"] or ["?"])[0]
        per_project[project][cve].append(
            {"project": project, "commit": r["commit_id"], "file": r["filepath"],
             "function": r["func_name"], "cwe": cwes, "cve": cve})
    for project, cves in sorted(per_project.items()):
        for cve in sorted(cves, key=stable)[:CVES_PER_PROJECT]:
            seen = set()
            for case in sorted(cves[cve], key=lambda c: (c["commit"], c["file"], c["function"])):
                key = (case["file"], case["function"])
                if key not in seen and len(seen) < FUNCTIONS_PER_CVE:
                    seen.add(key)
                    yield case


def llm4security(clone):
    """The non-kernel C and C++ entries with a file and line."""
    path = os.path.join(clone, "data/in_house/c/vulnerabilities.json")
    with open(path, encoding="utf-8") as f:
        data = json.load(f)
    cwe = {"NPD": [476], "MLK": [401], "UAF": [416], "UBI": [457], "IntOver": [190], "OOB": [787]}
    for kind, entries in data.items():
        for e in entries:
            name = e["repo_name"].strip("/")
            if name == "linux" or name not in REPOS:
                continue
            for where in e["localization"].split(";"):
                file, line = where.strip().split("#")
                yield {"project": name, "commit": e["commit_id"].rstrip("^"), "file": file,
                       "line": int(line), "cwe": cwe[kind], "cve": ""}


def main():
    suite, source, out = sys.argv[1:]
    cases = list({"secvuleval": secvuleval, "llm4security": llm4security}[suite](source))
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        for c in cases:
            f.write(json.dumps(c) + "\n")
    print(f"{len(cases)} candidates, {len({c['cve'] for c in cases})} CVEs")
    print(collections.Counter(c["project"] for c in cases).most_common())


if __name__ == "__main__":
    main()
