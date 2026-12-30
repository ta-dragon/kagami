"""Draw reports of a scored run at random and show the code around them.

    sample_reports.py <suite root> <results.jsonl> CHECKER[,CHECKER...] [N] [seed]

One report per project, file and function. Only for runs of the tune half.
"""
import collections
import json
import os
import random
import sys

root, results, checkers = sys.argv[1:4]
count = int(sys.argv[4]) if len(sys.argv) > 4 else 6
random.seed(int(sys.argv[5]) if len(sys.argv) > 5 else 1)
found = collections.defaultdict(dict)
with open(results, encoding="utf-8") as f:
    for line in f:
        for d in json.loads(line).get("defects", []):
            key = (d["file"].split("/")[0], os.path.basename(d["file"]), d["function"])
            found[d["checker"]].setdefault(key, d)
for checker in checkers.split(","):
    keys = sorted(found[checker])
    print("#####", checker, len(keys), collections.Counter(k[0] for k in keys).most_common(5))
    for key in random.sample(keys, min(count, len(keys))):
        d = found[checker][key]
        print("---", d["file"], d["line"], d["function"], "|", d["note"][:160])
        with open(os.path.join(root, d["file"]), encoding="utf-8", errors="replace") as f:
            text = f.read().split("\n")
        for i in range(max(0, d["line"] - 8), min(len(text), d["line"] + 4)):
            print((">" if i == d["line"] - 1 else " ") + text[i].replace("\t", "  ")[:120])
