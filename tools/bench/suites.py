"""Readers of the benchmark suites. Each yields the cases kbench.py describes.

split(key) must be called with a key shared by near-identical cases, so that
one half of a family is never tuned on while the other half is held out.
"""
import concurrent.futures
import glob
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


# Headers of a MinGW-w64 installation next to the suite, for the Windows cases.
MINGW = "../mingw/usr/share/mingw-w64/include"
MINGW_CXX = "../mingw/usr/lib/gcc/x86_64-w64-mingw32"
WINDOWS_HEADER = re.compile(r"#\s*include\s*<(windows|winsock2?|process|direct|winldap|wincrypt)\.h>", re.I)


def _needs_windows(path):
    """A Windows header is included although _WIN32 was not asked for."""
    guards = []
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            text = line.lstrip()
            if re.match(r"#\s*if", text):
                guards.append("_WIN32" in text and "ifndef" not in text)
            elif re.match(r"#\s*else", text) and guards:
                guards[-1] = False
            elif re.match(r"#\s*endif", text) and guards:
                guards.pop()
            elif WINDOWS_HEADER.match(text) and not any(guards):
                return True
    return False


def _windows_args(root, cxx):
    args = ["--target=x86_64-w64-mingw32", "-isystem", MINGW]
    versions = os.path.join(root, MINGW_CXX)
    if cxx and os.path.isdir(versions):
        std = f"{MINGW_CXX}/{sorted(os.listdir(versions))[-1]}/include/c++"
        args = [args[0], "-isystem", std, "-isystem", std + "/x86_64-w64-mingw32", *args[1:]]
    return args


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
    args = ["-I", pre + "src/testcasesupport", "-DINCLUDEMAIN"]
    # The wide-character cases of these groups pass wide strings to functions
    # that take them on Windows only (exec, open, LoadLibrary).
    wide = "wchar_t" in stem and group.split("_")[0] in ("CWE23", "CWE36", "CWE78", "CWE114",
                                                         "CWE426", "CWE427")
    if wide or any(_needs_windows(os.path.join(root, pre + s)) for s in sources):
        args += _windows_args(root, sources[0].endswith(".cpp"))
    return {"id": f"{stem}#{name.split('-')[0]}", "group": group.split("_")[0], "cwes": cwes,
            "bad": True, "files": [pre + s for s in sources], "dirs": [f"x/{name}"],
            "args": args, "match": "juliet",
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


SV_PROPERTIES = {
    "valid-memsafety": [119, 476, 416, 457, 401],
    "valid-deref": [119, 476, 416, 457],
    "valid-free": [415, 590],
    "valid-memtrack": [401],
    "valid-memcleanup": [401],
    "no-overflow": [190, 191],
    "no-data-race": [362],
    "termination": [835],
    "def-behavior": [758],
}


def _sv_scalar(value):
    return value.strip().strip("'\"")


def _sv_task(path):
    """Read the task-definition YAML subset, without interpreting YAML as code."""
    inputs, properties, current, model = [], [], None, None
    section = None
    with open(path, encoding="utf-8") as f:
        for raw in f:
            line = raw.rstrip()
            if not line.strip() or line.lstrip().startswith("#"):
                continue
            if not line.startswith(" "):
                key, _, value = line.partition(":")
                section = key
                if key == "input_files" and value.strip():
                    value = value.strip()
                    if value.startswith("[") and value.endswith("]"):
                        inputs.extend(_sv_scalar(x) for x in value[1:-1].split(","))
                    else:
                        inputs.append(_sv_scalar(value))
                continue
            s = line.strip()
            if section == "input_files" and s.startswith("- "):
                inputs.append(_sv_scalar(s[2:]))
            elif section == "properties":
                if s.startswith("- property_file:"):
                    current = {"property": os.path.splitext(os.path.basename(_sv_scalar(s.split(":", 1)[1])))[0]}
                    properties.append(current)
                elif current is not None and ":" in s:
                    key, value = s.split(":", 1)
                    current[key] = _sv_scalar(value)
            elif section == "options" and s.startswith("data_model:"):
                model = _sv_scalar(s.split(":", 1)[1])
    return inputs, properties, model


def svcomp(root, split):
    """SV-COMP tasks in checked-out directories selected by the suite .set files."""
    croot = os.path.join(root, "c")
    tasks = set()
    for setfile in sorted(glob.glob(os.path.join(croot, "*.set"))):
        if os.path.basename(setfile).startswith("Unused_"):
            continue
        with open(setfile, encoding="utf-8") as f:
            for line in f:
                pattern = line.strip()
                if pattern and not pattern.startswith("#") and not pattern.startswith("!"):
                    tasks.update(glob.glob(os.path.join(croot, pattern), recursive=True))
    for path in sorted(tasks):
        if not path.endswith(".yml") or "/Juliet_Test/" in path.replace("\\", "/"):
            continue
        inputs, properties, model = _sv_task(path)
        if not inputs or model not in ("ILP32", "LP64"):
            continue
        files = [os.path.relpath(os.path.join(os.path.dirname(path), p), root).replace("\\", "/")
                 for p in inputs]
        if not all(os.path.isfile(os.path.join(root, p)) for p in files):
            continue
        rel = os.path.relpath(path, root).replace("\\", "/")
        # Keep numeric and true/false suffix variants in the same split.
        stem = os.path.splitext(os.path.basename(path))[0]
        stem = re.sub(r"(?:[-_](?:\d+[a-z]?|true|false|safe|unsafe|valid|invalid))+$", "", stem, flags=re.I)
        for p in properties:
            group = p["property"]
            verdict = p.get("expected_verdict")
            if group not in SV_PROPERTIES or verdict not in ("true", "false"):
                continue
            subtype = p.get("subproperty", group) if verdict == "false" else group
            cwes = SV_PROPERTIES.get(subtype, SV_PROPERTIES[group])
            yield {"id": rel + "#" + group, "group": group, "cwes": cwes,
                   "bad": verdict == "false", "files": files,
                   "args": ["-m32" if model == "ILP32" else "-m64"], "match": "file",
                   "split": split(os.path.dirname(rel) + "/" + stem)}


PREPARE = {"castle": castle, "juliet": juliet, "svcomp": svcomp}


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


PREPARE.update({"secvuleval": _realworld, "llm4security": _realworld})
