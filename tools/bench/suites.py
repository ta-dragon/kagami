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


PREPARE = {"castle": castle, "juliet": juliet}


def _sate6(root, split, name):
    """SARD trace locations in the shared buggy and fixed source trees."""
    truth_dir = os.path.join(os.path.dirname(__file__), "truth")
    def read(suffix):
        with open(os.path.join(truth_dir, f"sate6-{name}{suffix}.json"), encoding="utf-8") as f:
            return json.load(f)
    records = [(r, True) for r in read("")]
    if name == "wireshark":
        records += [(r, False) for r in read("-fixed")]
    # Join connected cases by their source paths across both trees.
    parent = list(range(len(records)))
    def find(i):
        while parent[i] != i:
            parent[i] = parent[parent[i]]
            i = parent[i]
        return i
    owners = {}
    for i, (r, _) in enumerate(records):
        for path in r["lines"]:
            if path in owners:
                parent[find(i)] = find(owners[path])
            else:
                owners[path] = i
    components = {}
    for i, (r, _) in enumerate(records):
        components.setdefault(find(i), set()).update(r["lines"])
    for i, (r, bad) in enumerate(records):
        half = split("sate6-" + name + ":" + "|".join(sorted(components[find(i)])))
        tree = ("x/sqlite-3.21-buggy" if name == "sqlite" else
                "x/wireshark-1.2-" + ("buggy" if bad else "fixed"))
        lines = {tree + "/" + p: ns for p, ns in r["lines"].items()}
        sources = [p for p in lines if p.endswith((".c", ".cpp"))]
        if name == "sqlite":
            args = ["-I", tree, "-I", tree + "/src", "-I", tree + "/ext/rtree",
                    "-I", tree + "/ext/icu", "-DSQLITE_OS_UNIX=1", "-DHAVE_CONFIG_H"]
        else:
            args = ["-I", tree, "-I", tree + "/epan", "-DHAVE_CONFIG_H", "-DINET6",
                    "-D_U_=__attribute__((unused))"]
        yield {"id": r["id"], "group": "SATE6-" + name, "cwes": r["cwes"],
               "bad": bad, "files": sources, "args": args, "match": "lines", "lines": lines,
               "split": half, "shared": True, "clean_lines_only": not bad}


def sate6_sqlite(root, split):
    return _sate6(root, split, "sqlite")


def sate6_wireshark(root, split):
    return _sate6(root, split, "wireshark")


PREPARE.update({"sate6_sqlite": sate6_sqlite, "sate6_wireshark": sate6_wireshark})
