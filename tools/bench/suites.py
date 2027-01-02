"""Readers of the benchmark suites. Each yields the cases kbench.py describes.

split(key) must be called with a key shared by near-identical cases, so that
one half of a family is never tuned on while the other half is held out.
"""
import collections
import concurrent.futures
import glob
import hashlib
import itertools
import json
import os
import re
import shutil
import zlib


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


# Header names as Windows sources spell them, where MinGW spells them otherwise.
WINDOWS_SPELLINGS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "wincase")


def _windows_args(root, cxx):
    args = ["--target=x86_64-w64-mingw32", "-isystem", MINGW, "-isystem", WINDOWS_SPELLINGS]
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
    # A case for Windows, which a build for Windows would compile: the suite
    # marks them "w32". The wide-character ones below do not compile for Linux
    # either (exec, open, LoadLibrary, getenv and snprintf of wide strings).
    wide = "wchar_t" in stem and (
        group.split("_")[0] in ("CWE23", "CWE36", "CWE78", "CWE114", "CWE426", "CWE427")
        or "environment" in stem or "snprintf" in stem)
    headers = [u for u in files if u.startswith("src/testcases/") and u.endswith(".h")]
    if wide or "w32" in stem or any(_needs_windows(os.path.join(root, pre + s))
                                    for s in sources + headers):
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


# The .set files of the categories SV-COMP 2026 runs for a property
# (bench-defs, tag svcomp26, benchmark-defs/*.xml). Left out: the Juliet set
# (measured by the `juliet` suite) and the demo category of Huawei challenges.
_SV_REACH = ["Arrays", "BitVectors", "ControlFlow", "ECA", "Floats", "Heap", "Loops",
             "Recursive", "Sequentialized"]
SV_SETS = {
    "valid-memsafety": [
        "Arrays", "Heap-Termination", "VerifyThis-Loops", "VerifyThis-Recursive", "Heap",
        "LinkedLists", "Loops", "ControlFlow", "ControlFlow-Termination", "Recursive",
        "SoftwareSystems-coreutils", "SoftwareSystems-DeviceDriversLinux64",
        "SoftwareSystems-BusyBox", "SoftwareSystems-OpenBSD", "SoftwareSystems-uthash",
        "Concurrency"],
    "valid-memcleanup": [
        "Heap", "LinkedLists", "VerifyThis-Loops", "VerifyThis-Recursive",
        "SoftwareSystems-uthash"],
    "no-overflow": [
        *_SV_REACH, "BitVectors-Termination", "ControlFlow-Termination", "Heap-Termination",
        "LinkedLists", "VerifyThis-Loops", "VerifyThis-Recursive", "XCSP",
        "SoftwareSystems-AWS-C-Common", "SoftwareSystems-DeviceDriversLinux64",
        "SoftwareSystems-BusyBox", "SoftwareSystems-coreutils", "SoftwareSystems-uthash",
        "Concurrency"],
    "termination": [
        *_SV_REACH, "BitVectors-Termination", "ControlFlow-Termination", "Heap-Termination",
        "ProductLines", "SoftwareSystems-DeviceDriversLinux64", "SoftwareSystems-uthash"],
    "no-data-race": ["Concurrency"],
}
# property -> (group prefix, CWEs of a violation, CWEs judged on a correct program)
SV_JUDGED = {
    "valid-memsafety": ("MemSafety", None, [119, 476, 416, 401]),
    "valid-memcleanup": ("MemSafety", [401], [401]),
    "no-overflow": ("NoOverflow", [190, 191], [190, 191]),
    "termination": ("Termination", [835], [835]),
    "no-data-race": ("NoDataRace", [362], [362]),
}
# Reading an uninitialized pointer is a dereference violation, but reading an
# uninitialized scalar is none, so 457 is not judged on correct programs.
SV_SUBPROPERTY = {
    "valid-deref": [119, 476, 416, 457],
    "valid-free": [415, 590],
    "valid-memtrack": [401],
}

# --- families of one program, for the split ------------------------------

_SV_VERDICT_WORDS = {
    "true", "false", "safe", "unsafe", "bad", "good", "buggy", "bug", "incorrect", "correct",
    "fixed", "ok", "racy", "race", "racefree", "negated", "harness", "incomplete", "nt", "t",
    "both", "alloca", "ll", "recursified", "unwindbound", "valuebound", "bounded",
    "unbounded", "nondet", "alt", "simplified", "usafe",
}


def sv_family(rel):
    """A name shared by the variants of one program (rel: path of the .yml)."""
    directory, name = rel.split("/")[-2], os.path.splitext(rel.split("/")[-1])[0]
    if directory.startswith("eca-"):
        m = re.match(r"Problem(\d+)", name)
        if m:
            return "eca:" + m.group(1)
    if directory == "product-lines":
        return "product-lines:" + name.split("_")[0]
    if directory == "pthread-wmm":
        return "wmm:" + re.match(r"[a-z]*", name).group(0)
    if directory.startswith(("ldv-", "ddv-")):
        # One kernel module, checked for several rules and kernel versions.
        m = re.search(r"(?:drivers|sound|(?<![a-z])fs|(?<![a-z])net)[-_]{1,2}[a-z].*", name)
        if m:
            path = re.split(r"\.ko|-ko(?![a-z])|\.cil|---|--\d|\.tar", m.group(0))[0]
            return "module:" + re.split(r"-+", path.rstrip("-"))[-1].lower()
    if name.startswith("s3_"):  # one OpenSSL state machine, in three directories
        return "openssl-s3"
    if "coreutils" in directory or directory.startswith("busybox"):
        words = [w for w in re.split(r"[-_]", name) if w not in ("instrumented", "interval")]
        return "utility:" + words[0]
    name = re.sub(r"\.(?:c|i)\.[pv]\+[a-z-]+-reducer|\+[a-z-]+-reducer", "", name)
    name = re.sub(r"\.(?:cil|out|ko|pals|ufo|opt|oepc|wvr|c|i|v|p)(?![a-z])|-amalgamation", "",
                  name).lower()
    name = re.sub(r"(?:unwind|value)bound\d+|bounded-?\d+", "", name)
    # Numbers of up to two digits number variants; longer ones name a program.
    name = re.sub(r"(?<!\d)\d{1,2}[a-z]?(?![\da-z])|(?<!\d)\d{1,2}(?!\d)", " ", name)
    words = [w for w in re.split(r"[-_. +]+", name) if w and w not in _SV_VERDICT_WORDS]
    if words[:1] == ["pals"]:
        words = [w for w in words if w not in ("opt", "var", "start", "time")][:2]
    if not any(len(w) > 1 for w in words):
        words = [directory, *words]
    return "-".join(words)


_C_TOKEN = re.compile(rb"""//[^\n]*|/\*.*?\*/|("(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*')""", re.S)
_LINE_MARKER = re.compile(rb"^[ \t]*#[ \t]*(?:line[ \t]+)?\d+[^\n]*", re.M)


def sv_signature(path):
    """(hash of the text, hashes of its lines), both without comments, line
    markers and white space."""
    with open(path, "rb") as f:
        text = f.read()
    text = _C_TOKEN.sub(lambda m: m.group(1) or b" ", _LINE_MARKER.sub(b"", text))
    lines = {zlib.crc32(b"".join(line.split()))
             for line in text.split(b"\n") if len(line.strip()) > 6}
    return hashlib.sha256(b"".join(text.split())).hexdigest(), lines


def sv_near_pairs(lines, threshold=0.7, common=40):
    """Pairs of files that share most of their distinctive lines (those in at
    most `common` files, which leaves preprocessed headers out)."""
    count = collections.Counter(h for hs in lines.values() for h in hs)
    rare = {f: [h for h in hs if count[h] <= common] for f, hs in lines.items()}
    holders = collections.defaultdict(list)
    for f in sorted(rare):
        for h in rare[f]:
            holders[h].append(f)
    shared = collections.Counter(pair for fs in holders.values()
                                 for pair in itertools.combinations(fs, 2))
    return [(a, b) for (a, b), n in shared.items()
            if n >= 10 and n >= threshold * (len(rare[a]) + len(rare[b]) - n)]


def sv_split_keys(tasks):
    """{yml: key}; tasks is {yml: [source files]}. Tasks of one family name, or
    holding the same or nearly the same source, get the same key."""
    parent = {}

    def find(x):
        while parent.setdefault(x, x) != x:
            parent[x] = parent[parent[x]]
            x = parent[x]
        return x

    def join(a, b):
        a, b = find(a), find(b)
        if a != b:
            parent[max(a, b)] = min(a, b)

    files = sorted({f for fs in tasks.values() for f in fs})
    with concurrent.futures.ProcessPoolExecutor(4) as pool:
        signatures = dict(zip(files, pool.map(sv_signature, files, chunksize=16)))
    for yml, sources in tasks.items():
        for f in sources:
            join("name:" + sv_family(yml), "text:" + signatures[f][0])
    for a, b in sv_near_pairs({f: s[1] for f, s in signatures.items()}):
        join("text:" + signatures[a][0], "text:" + signatures[b][0])
    return {yml: find("name:" + sv_family(yml)) for yml in tasks}


def _sv_members(croot):
    """{property: set of .yml paths relative to croot's parent}."""
    listed = {}
    for name in sorted({s for sets in SV_SETS.values() for s in sets}):
        paths = listed[name] = set()
        try:
            with open(os.path.join(croot, name + ".set"), encoding="utf-8") as f:
                patterns = [line.strip() for line in f]
        except FileNotFoundError:
            continue
        for pattern in patterns:
            if pattern and not pattern.startswith("#"):
                found = glob.glob(os.path.join(croot, pattern))
                paths.update("c/" + os.path.relpath(p, croot).replace("\\", "/")
                             for p in found if p.endswith(".yml"))
    return {prop: set().union(*(listed[s] for s in sets)) for prop, sets in SV_SETS.items()}


def svcomp(root, split):
    """SV-COMP 2026 tasks of the checked-out directories, one case per property."""
    members = _sv_members(os.path.join(root, "c"))
    tasks = {}
    for rel in sorted(set().union(*members.values())):
        path = os.path.join(root, rel)
        inputs, properties, model = _sv_task(path)
        if not inputs or model not in ("ILP32", "LP64"):
            continue
        files = [os.path.normpath(os.path.join(os.path.dirname(rel), p)).replace("\\", "/")
                 for p in inputs]
        judged = [p for p in properties
                  if p["property"] in SV_JUDGED and rel in members[p["property"]]
                  and p.get("expected_verdict") in ("true", "false")]
        if judged and all(os.path.isfile(os.path.join(root, f)) for f in files):
            tasks[rel] = (files, judged, model)
    keys = sv_split_keys({rel: [os.path.join(root, f) for f in t[0]] for rel, t in tasks.items()})
    for rel, (files, properties, model) in tasks.items():
        for p in properties:
            prop = p["property"]
            prefix, violated, correct = SV_JUDGED[prop]
            bad = p["expected_verdict"] == "false"
            sub = p.get("subproperty", prop)
            if not bad:
                group, cwes = "correct", correct
            elif prop == "valid-memsafety":
                group, cwes = sub, SV_SUBPROPERTY.get(sub, correct)
            else:
                group, cwes = (prop if prop == "valid-memcleanup" else "violating"), violated
            yield {"id": rel + "#" + prop, "group": f"{prefix}/{group}", "cwes": cwes,
                   "bad": bad, "files": files,
                   "args": ["-m32" if model == "ILP32" else "-m64"], "match": "file",
                   "split": split(keys[rel])}


PREPARE = {"castle": castle, "juliet": juliet, "svcomp": svcomp}


def _sqlite_as_one(root):
    """SQLite is meant to be compiled as one unit: its files use each other's
    static names. A copy of the tree in `one/`, whose headers can be included
    again, and `all.c`, which includes the sources in the order of its own
    tool/mksqlite3c.tcl. Lines stay as they are."""
    tree = os.path.join(root, "x/sqlite-3.21-buggy")
    shutil.rmtree(os.path.join(root, "one"), ignore_errors=True)
    where = {}
    for top, dirs, files in os.walk(tree):
        dirs.sort()
        below = os.path.relpath(top, tree)
        for f in files:
            if not f.endswith((".c", ".h")):
                continue
            with open(os.path.join(top, f), encoding="latin-1", newline="") as source:
                text = source.read()
            if f.endswith(".h"):
                text += "\n#pragma once\n"
            copy = os.path.normpath(os.path.join("one", below, f)).replace(os.sep, "/")
            if below.split(os.sep)[0] in (".", "src", "ext"):
                where.setdefault(f, []).append(copy)
            os.makedirs(os.path.dirname(os.path.join(root, copy)), exist_ok=True)
            with open(os.path.join(root, copy), "w", encoding="latin-1", newline="") as out:
                out.write(text)
    with open(os.path.join(tree, "tool/mksqlite3c.tcl"), encoding="latin-1") as f:
        order = re.search(r"^foreach file \{(.*?)^\} \{", f.read(), re.S | re.M).group(1).split()
    with open(os.path.join(root, "all.c"), "w", encoding="utf-8") as f:
        f.write("#define SQLITE_CORE 1\n#define SQLITE_AMALGAMATION 1\n"
                "#define SQLITE_PRIVATE static\n")
        for name in order:
            if re.fullmatch(r"\w+\.[ch]", name):
                # `src` before `ext`, and both before what the build generated.
                best = min(where[name], key=lambda c: (not c.startswith("one/src/"),
                                                       not c.startswith("one/ext/"), c))
                f.write(f'#include "{best}"\n')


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
        tree = ("one" if name == "sqlite" else
                "x/wireshark-1.2-" + ("buggy" if bad else "fixed"))
        lines = {tree + "/" + p: ns for p, ns in r["lines"].items()}
        sources = [p for p in lines if p.endswith((".c", ".cpp"))]
        if name == "sqlite":
            sources = ["all.c"]
            args = ["-I", "."]
            for d in ("", "/src", "/ext/fts3", "/ext/rtree", "/ext/icu", "/ext/session", "/ext/rbu"):
                args += ["-I", tree + d]
            args += ["-DSQLITE_OS_UNIX=1", "-DHAVE_CONFIG_H"]
        else:
            args = ["-I", tree, "-I", tree + "/epan", "-DHAVE_CONFIG_H", "-DINET6",
                    "-D_U_=__attribute__((unused))"]
        yield {"id": r["id"], "group": "SATE6-" + name, "cwes": r["cwes"],
               "bad": bad, "files": sources, "args": args, "match": "lines", "lines": lines,
               "split": half, "shared": True, "clean_lines_only": not bad}


def sate6_sqlite(root, split):
    _sqlite_as_one(root)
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
