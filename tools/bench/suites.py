"""Readers of the benchmark suites. Each yields the cases kbench.py describes.

split(key) must be called with a key shared by near-identical cases, so that
one half of a family is never tuned on while the other half is held out.
"""
import concurrent.futures
import json
import os
import re


def castle(root, split):
    """CASTLE C250: root is a clone of CASTLE-Benchmark."""
    with open(os.path.join(root, "datasets/CASTLE-C250.json"), encoding="utf-8") as f:
        tests = json.load(f)["tests"]
    for t in tests:
        path = f"datasets/CASTLE-C250/{t['name']}"
        yield {"id": t["name"][:-2], "group": f"CWE-{int(t['cwe']):03}", "cwes": [int(t["cwe"])],
               "bad": bool(t["vulnerable"]), "files": [path], "args": [], "match": "lines",
               "lines": {path: t["lines"]}, "split": split(t["name"])}


JULIET_VARIANT = re.compile(r"_(\d\d)$")


def _juliet_case(root, name):
    base = os.path.join(root, "x", name)
    try:
        with open(os.path.join(base, "manifest.sarif"), encoding="utf-8") as f:
            run = json.load(f)["runs"][0]
    except (FileNotFoundError, NotADirectoryError):
        return None
    files = [a["location"]["uri"] for a in run["artifacts"]]
    sources = [u for u in files if u.startswith("src/testcases/")
               and u.endswith((".c", ".cpp")) and not u.endswith("main_linux.cpp")]
    cwes = sorted({int(r["ruleId"].split("-")[1]) for r in run.get("results", [])
                   if r.get("ruleId", "").startswith("CWE-")})
    if not sources or not cwes:
        return None
    group = sources[0].split("/")[2]
    # CWE401_Memory_Leak__new_char_10a.cpp -> CWE401_Memory_Leak__new_char_10
    stem = re.sub(r"(_\d\d)([a-e]|_bad|_good\w*|_base)?\.\w+$", r"\1", os.path.basename(sources[0]))
    pre = f"x/{name}/"
    return {"id": f"{stem}#{name.split('-')[0]}", "group": group.split("_")[0], "cwes": cwes,
            "bad": True, "files": [pre + s for s in sources], "dirs": [f"x/{name}"],
            "args": ["-I", pre + "src/testcasesupport", "-DINCLUDEMAIN"], "match": "juliet",
            "stem": stem}


def juliet(root, split):
    """Juliet C/C++ 1.3.1: root/x holds the extracted test cases."""
    names = sorted(os.listdir(os.path.join(root, "x")))
    with concurrent.futures.ThreadPoolExecutor(16) as pool:
        for case in pool.map(lambda n: _juliet_case(root, n), names):
            if case:
                # The flow variants (_01 ... _84) of one mistake stay together.
                stem = case.pop("stem")
                yield {**case, "split": split(JULIET_VARIANT.sub("", stem))}


def _realworld(root, split):
    """Real projects: root was made by fetch_realworld.py. Each entry is a case
    with the defect and its counterpart, the same function after the fix."""
    with open(os.path.join(root, "manifest.jsonl"), encoding="utf-8") as f:
        entries = [json.loads(line) for line in f]
    for e in entries:
        ident = f"{e['project']}/{e['commit'][:12]}/{e['file']}:{e['function']}"
        if "line" in e:
            ident += f"@{e['line']}"
        for i, suffix in enumerate(("", "~fixed")):
            path = e["paths"][i]
            yield {"id": ident + suffix, "group": e["project"], "cwes": e["cwe"], "bad": not i,
                   "files": [path], "args": e["args"][i], "match": "function",
                   "function": e["function"], "range": e["range"][i], "lines": {path: e["lines"][i]},
                   "pair": ident + ("" if i else "~fixed"), "cve": e["cve"],
                   # all functions of a file of a project stay together
                   "split": split(f"{e['project']}:{e['file']}")}


PREPARE = {"castle": castle, "juliet": juliet, "secvuleval": _realworld,
           "llm4security": _realworld}
