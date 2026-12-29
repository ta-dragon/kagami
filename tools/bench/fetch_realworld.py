#!/usr/bin/env python3
"""Fetch the revisions of the real-project cases and make their compile arguments.

  fetch_realworld.py LIST.jsonl --work DIR --root DIR [--write-truth FILE]
                     [--sysroot DIR]... [--project NAME]... [--jobs N]

LIST is a candidate list (select_realworld.py) or a committed list in
tools/bench/truth/. DIR/git holds bare clones (made on demand), DIR/ref one
configured checkout per project. ROOT gets one small tree per revision (headers,
the affected file and what `configure` generated) and manifest.jsonl, which the
`secvuleval` and `llm4security` readers of suites.py turn into cases.

Linux, Python standard library. `configure`/cmake of the fetched projects is run
to generate headers; nothing else of theirs is. Do not start this script with
the current directory inside fetched data.
"""
import argparse
import bisect
import collections
import concurrent.futures
import difflib
import json
import os
import re
import shutil
import subprocess
import sys

REPOS = {
    "vim": "vim/vim", "gpac": "gpac/gpac", "ImageMagick": "ImageMagick/ImageMagick",
    "ImageMagick6": "ImageMagick/ImageMagick6", "radare2": "radareorg/radare2",
    "tcpdump": "the-tcpdump-group/tcpdump", "FFmpeg": "FFmpeg/FFmpeg", "mruby": "mruby/mruby",
    "libtiff": "vadz/libtiff", "jasper": "jasper-software/jasper",
    "htmldoc": "michaelrsweet/htmldoc", "libarchive": "libarchive/libarchive",
    "WavPack": "dbry/WavPack", "libgd": "libgd/libgd", "openjpeg": "uclouvain/openjpeg",
    "LibRaw": "LibRaw/LibRaw", "FreeRDP": "FreeRDP/FreeRDP", "OpenSC": "OpenSC/OpenSC",
    "rdesktop": "rdesktop/rdesktop", "file": "file/file", "curl": "curl/curl",
    "libmobi": "bfabiszewski/libmobi", "krb5": "krb5/krb5", "yara": "VirusTotal/yara",
    "oniguruma": "kkos/oniguruma", "mujs": "ccxvii/mujs", "lua": "lua/lua",
    "neomutt": "neomutt/neomutt", "leptonica": "DanBloomberg/leptonica",
    "imageworsener": "jsummers/imageworsener", "libvncserver": "LibVNC/libvncserver",
    "nDPI": "ntop/nDPI", "hwloc": "open-mpi/hwloc", "opusfile": "xiph/opusfile",
    "Bento4": "axiomatic-systems/Bento4", "cJSON": "DaveGamble/cJSON",
    "openssl": "iamihalcea/openssl", "shadowsocks-libev": "shadowsocks/shadowsocks-libev",
    "tengine": "alibaba/tengine", "libsass": "sass/libsass", "optee_os": "OP-TEE/optee_os",
    "miniupnp": "miniupnp/miniupnp", "transmission": "transmission/transmission",
    "binutils-gdb": "https://sourceware.org/git/binutils-gdb.git", "SDL-1.2": "libsdl-org/SDL-1.2",
    "wabt": "WebAssembly/wabt", "coturn": "coturn/coturn", "poco": "pocoproject/poco",
}

AUTOGEN = "test -x configure || autoreconf -fi"
CMAKE = ("cmake -S . -B _b -DCMAKE_PREFIX_PATH=$S/usr -DCMAKE_LIBRARY_ARCHITECTURE=x86_64-linux-gnu")

# configure: shell commands run in the reference checkout.
# include: directories of a tree searched for headers; "." is the tree's top.
RECIPES = {
    "vim": {"configure": ["./configure --disable-gui --without-x",
                          "cd src && make auto/osdef.h || true"],
            "include": ["src", "src/proto", "src/auto"], "define": ["HAVE_CONFIG_H"]},
    "gpac": {"configure": ["./configure"], "include": [".", "include"],
             "define": ["GPAC_HAVE_CONFIG_H"]},
    "ImageMagick": {"configure": ["./configure --without-perl"], "include": ["."],
                    # gone from glibc; old revisions include it
                    "stubs": {"xlocale.h": "#include <locale.h>\n"},
                    "define": ["MAGICKCORE_HDRI_ENABLE=1", "MAGICKCORE_QUANTUM_DEPTH=16",
                               "_MAGICKDLL_=0", "HAVE_CONFIG_H"]},
    "ImageMagick6": {"configure": ["./configure --without-perl"], "include": ["."],
                     "define": ["MAGICKCORE_HDRI_ENABLE=0", "MAGICKCORE_QUANTUM_DEPTH=16",
                                "HAVE_CONFIG_H"]},
    "radare2": {"configure": ["./configure"],
                "stubs": {"libr/include/r_version.h":
                          "#define R2_VERSION \"0\"\n#define R2_VERSION_COMMIT 0\n"
                          "#define R2_GITTAP \"\"\n#define R2_GITTIP \"\"\n#define R2_BIRTH \"\"\n"
                          "#define R2_VERSION_MAJOR 0\n#define R2_VERSION_MINOR 0\n"
                          "#define R2_VERSION_PATCH 0\n#define R2_VERSION_NUMBER 0\n",
                          "shlr/sdb/src/sdb_version.h": "#define SDB_VERSION \"0\"\n"},
                "include": ["libr/include", "shlr", "shlr/sdb/src", "shlr/sdb/include",
                            "libr/include/sflib", "shlr/capstone/include", "shlr/java",
                            "shlr/zip/include"],
                "define": []},
    "tcpdump": {"configure": [AUTOGEN, "./configure"], "include": ["."],
                "define": ["HAVE_CONFIG_H", "_U_="]},
    "FFmpeg": {"configure": ["./configure --disable-x86asm --disable-doc || ./configure --disable-yasm --disable-doc",
                             "make libavutil/ffversion.h || true"], "include": ["."],
               "define": ["HAVE_AV_CONFIG_H", "_ISOC99_SOURCE", "_GNU_SOURCE"]},
    "mruby": {"configure": [], "include": ["include"], "define": []},
    "libtiff": {"configure": [AUTOGEN, "./configure"], "include": ["libtiff", "tools"],
                "define": ["HAVE_CONFIG_H"]},
    "jasper": {"configure": [CMAKE + " -DJAS_ENABLE_SHARED=true || (" + AUTOGEN + " && ./configure)"],
               "include": ["src/libjasper/include", "_b/src/libjasper/include"],
               "define": []},
    "htmldoc": {"configure": [AUTOGEN, "./configure"], "include": ["."], "define": []},
    "libarchive": {"configure": [CMAKE], "include": ["libarchive", "_b", "libarchive_fe"],
                   "define": ["HAVE_CONFIG_H"]},
    "WavPack": {"configure": [AUTOGEN + " || true", "test -x configure && ./configure || true"],
                "include": [".", "include", "src"], "define": []},
    "libgd": {"configure": [CMAKE], "include": ["src", "_b", "_b/src"], "define": []},
    "openjpeg": {"configure": [CMAKE], "include": ["src/lib/openjp2", "_b/src/lib/openjp2",
                                                   "src/bin/common", "_b/src/bin/common"],
                 "define": []},
    "LibRaw": {"configure": [], "include": ["."], "define": []},
    "FreeRDP": {"configure": [CMAKE + " -DWITH_SERVER=OFF -DWITH_FFMPEG=OFF -DWITH_CUPS=OFF"
                              " -DWITH_PULSE=OFF -DWITH_ALSA=OFF -DWITH_X11=OFF -DWITH_WAYLAND=OFF"
                              " -DWITH_GSTREAMER_1_0=OFF -DWITH_LIBSYSTEMD=OFF -DWITH_PCSC=OFF || true"],
                "include": ["include", "winpr/include", "_b/include", "_b/winpr/include", "_b"],
                "define": []},
    "OpenSC": {"configure": [AUTOGEN, "./configure --disable-doc"],
               "include": ["src", "."], "define": ["HAVE_CONFIG_H"]},
    "rdesktop": {"configure": [AUTOGEN + " || true", "./configure || true"], "include": ["."],
                 "define": []},
    "file": {"configure": [AUTOGEN, "./configure", "make -C src magic.h || true"], "include": [".", "src"],
             "define": ["HAVE_CONFIG_H"]},
    "curl": {"configure": [CMAKE], "include": ["include", "lib", "src", "_b/lib", "_b/include"],
             "define": ["HAVE_CONFIG_H", "BUILDING_LIBCURL"]},
    "libmobi": {"configure": [AUTOGEN, "./configure --without-libxml2"], "include": [".", "src"],
                "define": ["HAVE_CONFIG_H"]},
    "krb5": {"configure": ["cd src && autoreconf -fi -I $S/usr/share/aclocal && ./configure"],
             "include": ["src/include", "src/lib/gssapi/generic", "src/lib/gssapi/krb5",
                         "src/lib/gssapi/mechglue"],
             "define": []},
    "yara": {"configure": [AUTOGEN, "./configure"], "include": [".", "libyara", "libyara/include"],
             "define": []},
    "oniguruma": {"configure": [AUTOGEN, "./configure"], "include": [".", "src"], "define": []},
    "mujs": {"configure": [], "include": ["."], "define": []},
    "lua": {"configure": [], "include": ["."], "define": ["LUA_USE_LINUX"]},
    "neomutt": {"configure": ["./configure --disable-doc --disable-idn || ./configure --disable-doc"], "include": ["."],
                "define": ["HAVE_CONFIG_H", "_GNU_SOURCE"]},
    "leptonica": {"configure": [AUTOGEN + " || true", "./configure || true"],
                  "include": [".", "src"], "define": ["HAVE_CONFIG_H"]},
    "imageworsener": {"configure": [], "include": ["src", "."], "define": []},
    "libvncserver": {"configure": [CMAKE + " || (" + AUTOGEN + " && ./configure)"],
                     "include": [".", "include", "common", "_b", "_b/include"], "define": []},
    "nDPI": {"configure": ["sh autogen.sh || true", "test -f Makefile || ./configure || true"],
             "include": ["src/include", "src/lib", "src/lib/third_party/include"],
             "define": ["NDPI_LIB_COMPILATION"]},
    "hwloc": {"configure": [AUTOGEN, "./configure"], "include": ["include", "."], "define": []},
    "opusfile": {"configure": [AUTOGEN, "./configure || true"], "include": [".", "include"],
                 "define": []},
    "Bento4": {"configure": [], "include": ["Source/C++/Core", "Source/C++/Codecs",
                                            "Source/C++/Crypto", "Source/C++/MetaData"],
               "define": []},
    "cJSON": {"configure": [], "include": ["."], "define": []},
    "openssl": {"configure": ["./config"], "include": [".", "include", "crypto/include"],
                "define": ["OPENSSLDIR=\"/usr/local/ssl\""]},
    "shadowsocks-libev": {"configure": [AUTOGEN, "./configure --disable-documentation || true"],
                          "include": ["src", ".", "libcork/include", "libipset/include"],
                          "define": ["HAVE_CONFIG_H"]},
    "tengine": {"configure": ["./configure --without-http_rewrite_module"],
                "include": ["src/core", "src/event", "src/event/modules", "src/os/unix", "objs",
                            "src/http", "src/http/modules"], "define": []},
    "libsass": {"configure": [], "include": ["include", "src"], "define": []},
    "optee_os": {"configure": [], "include": ["core/include", "lib/libutils/ext/include",
                                              "lib/libutee/include", "core/arch/arm/include",
                                              "lib/libutils/isoc/include", "core/lib/libtomcrypt/include"],
                 "define": []},
    "miniupnp": {"configure": ["cd miniupnpc && (make miniupnpcstrings.h || true)"],
                 "include": ["miniupnpc", "miniupnpc/include"], "define": []},
    "transmission": {"configure": [CMAKE + " -DENABLE_GTK=OFF -DENABLE_QT=OFF || true"],
                     "include": [".", "libtransmission", "_b", "third-party",
                                 "third-party/dht", "third-party/libutp/include"],
                     "define": ["_GNU_SOURCE"]},
    "binutils-gdb": {"configure": [
        "mkdir -p _b && cd _b && ../configure --disable-gdb --disable-gdbserver --disable-sim"
        " --disable-nls && make -s configure-bfd configure-binutils && make -s -C bfd bfd.h"],
        "include": ["include", "bfd", "binutils", "_b/bfd", "_b/binutils"],
        "define": ["HAVE_CONFIG_H"]},
    "SDL-1.2": {"configure": [AUTOGEN + " || true", "./configure"],
                "include": ["include", "src", "src/video", "src/video/x11"], "define": []},
    "wabt": {"configure": [CMAKE + " -DBUILD_TESTS=OFF || true"],
             "include": [".", "_b", "include", "_b/include"], "define": []},
    "coturn": {"configure": ["./configure || true"],
               "include": ["src", "src/apps/common", "src/client", "src/server", "src/apps/relay"],
               "define": []},
    "poco": {"configure": [], "include": ["Foundation/include", "Foundation/src"], "define": []},
}

HEADERS = (".h", ".hh", ".hpp", ".hxx", ".inc", ".def", ".inl", ".pro")


def url_of(project):
    u = REPOS[project]
    return u if u.startswith("https://") else f"https://github.com/{u}.git"


def git(repo, *args, data=None):
    return subprocess.run(["git", "--git-dir", repo, *args], input=data, capture_output=True,
                          check=True).stdout


def bare_clone(work, project):
    repo = os.path.join(work, "git", project + ".git")
    if not os.path.isdir(repo):
        subprocess.run(["git", "clone", "--quiet", "--bare", "--no-tags", url_of(project), repo],
                       check=True, env={**os.environ, "GIT_TERMINAL_PROMPT": "0"})
    return repo


def has_commit(repo, rev):
    """Make `rev` and its parent available; some fixes are on no branch."""
    for attempt in (0, 1):
        try:
            git(repo, "rev-parse", "--verify", "--quiet", rev + "^^{commit}")
            return True
        except subprocess.CalledProcessError:
            if attempt:
                return False
            subprocess.run(["git", "--git-dir", repo, "fetch", "--quiet", "--no-tags", "origin", rev],
                           capture_output=True, env={**os.environ, "GIT_TERMINAL_PROMPT": "0"})


def extract(repo, rev, dest, wanted):
    """Write the headers of `rev` and the files in `wanted` below dest. Links inside
    the tree become copies of their target; nothing is written outside dest."""
    entries = {}
    for item in git(repo, "ls-tree", "-r", "-z", "--full-tree", rev).split(b"\0"):
        if item:
            meta, path = item.split(b"\t", 1)
            mode, kind, sha = meta.split()
            if kind == b"blob":
                entries[path.decode("utf-8", "replace")] = (mode, sha.decode())
    links = {}
    link_names = [p for p, (m, _) in entries.items() if m == b"120000"]
    for path, data in cat(repo, [entries[p][1] for p in link_names], link_names):
        links[path] = os.path.normpath(os.path.join(os.path.dirname(path), data.decode("utf-8", "replace")))

    def resolve(path):
        for _ in range(8):
            parts = path.split("/")
            for i in range(1, len(parts) + 1):
                head = "/".join(parts[:i])
                if head in links:
                    path = os.path.normpath("/".join([links[head], *parts[i:]]))
                    break
            else:
                return path
        return path

    plan = {p: p for p, (m, _) in entries.items()
            if m != b"120000" and (p.endswith(HEADERS) or p.endswith(".h.in") or p in wanted)}
    for link, _ in links.items():
        target = resolve(link)
        if target in entries and target.endswith(HEADERS):
            plan[link] = target
        else:  # a link to a directory
            for p in list(entries):
                if p.startswith(target + "/") and p.endswith(HEADERS):
                    plan[link + p[len(target):]] = p
    names = [p for p in plan if not os.path.normpath(p).startswith(("..", "/"))]
    for path, data in cat(repo, [entries[plan[p]][1] for p in names], names):
        out = os.path.join(dest, path)
        os.makedirs(os.path.dirname(out), exist_ok=True)
        with open(out, "wb") as f:
            f.write(data)


def cat(repo, shas, names):
    if not shas:
        return
    data = git(repo, "cat-file", "--batch", data=("\n".join(shas) + "\n").encode())
    pos = 0
    for name in names:
        end = data.index(b"\n", pos)
        size = int(data[pos:end].split()[2])
        yield name, data[end + 1:end + 1 + size]
        pos = end + 2 + size


def configure(work, project, repo, rev, name, log):
    """A configured checkout; returns it and the headers configuring generated."""
    ref = os.path.join(work, "ref", name)
    done = os.path.join(ref, ".t87-configured")
    if not os.path.exists(done):
        shutil.rmtree(ref, ignore_errors=True)
        subprocess.run(["git", "clone", "--quiet", "--shared", "--no-checkout", repo, ref], check=True)
        subprocess.run(["git", "-C", ref, "checkout", "--quiet", "--force", rev], check=True,
                       capture_output=True)
        with open(os.path.join(work, "ref", name + ".log"), "w") as f:
            for command in RECIPES[project]["configure"]:
                try:
                    code = subprocess.run(["sh", "-c", command], cwd=ref, stdout=f, stderr=f,
                                          timeout=420).returncode
                except subprocess.TimeoutExpired:
                    code = -9
                if code:
                    log.append(f"{project}: `{command[:60]}` exit {code}")
                    break
        open(done, "w").close()
    listed = subprocess.run(["git", "-C", ref, "ls-files", "-z", "--others"], capture_output=True,
                            check=True).stdout.decode("utf-8", "replace").split("\0")
    return ref, [p for p in listed if p.endswith(HEADERS)]


def blank(text):
    """The text with comments, literals, directives and #else branches spaced out,
    so that brackets can be matched. Line numbers are kept."""
    text = re.sub(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'',
                  lambda m: re.sub(r"[^\n]", " ", m.group()), text, flags=re.S)
    out, stack, continued = [], [], False
    for line in text.split("\n"):
        stripped = line.lstrip()
        directive = continued or stripped.startswith("#")
        continued = directive and line.rstrip().endswith("\\")
        if stripped.startswith("#"):
            word = re.match(r"#\s*(\w*)", stripped).group(1)
            if word.startswith("if"):
                off = bool(re.match(r"#\s*if\s+0\b", stripped))
                stack.append([off, not off])  # [skipping, a branch was taken]
            elif word in ("else", "elif") and stack:
                stack[-1] = [stack[-1][1], True]
            elif word == "endif" and stack:
                stack.pop()
        out.append("" if directive or any(skip for skip, _ in stack) else line)
    return "\n".join(out)


def closing(text, start, open_, close):
    depth = 0
    for i in range(start, len(text)):
        if text[i] == open_:
            depth += 1
        elif text[i] == close:
            depth -= 1
            if not depth:
                return i
    return -1


def definitions(text, name):
    """(first line, last line) of each definition of `name`."""
    code = blank(text)
    starts = [0, *(m.end() for m in re.finditer("\n", code))]
    line = lambda pos: bisect.bisect_right(starts, pos)
    short = name.split("::")[-1]
    # A name may hold a macro call, "PREFIX_( name)"; spacing varies.
    pattern = r"\s*".join(map(re.escape, re.findall(r"\w+|[^\w\s]", short)))
    for m in re.finditer(r"(?<![\w.>])" + pattern + r"\s*\(", code):
        close = closing(code, m.end() - 1, "(", ")")
        if close < 0:
            continue
        brace = code.find("{", close)
        between = code[close + 1:brace]
        # K&R parameter declarations contain ';'; calls contain operators.
        if brace < 0 or brace - close > 600 or re.search(r"[{}=?+!|]|\)\s*;|^\s*[;,)]", between):
            continue
        end = closing(code, brace, "{", "}")
        if end >= 0:
            yield line(m.start()), line(end)


def enclosing(text, line):
    """(name, first, last) of the function around a line."""
    code = blank(text)
    names = {m.group(1) for m in re.finditer(r"\b([A-Za-z_]\w*)\s*\(", code)}
    names -= {"if", "for", "while", "switch", "sizeof", "return"}
    best = None
    for name in names:
        for first, last in definitions(text, name):
            if first <= line <= last and (best is None or first > best[1]):
                best = (name, first, last)
    return best


def changed(a, b):
    """1-based lines of `a` that `b` changes; an insertion marks its neighbours."""
    lines = set()
    norm = lambda s: [" ".join(x.split()) for x in s]
    for tag, i1, i2, _, _ in difflib.SequenceMatcher(None, norm(a), norm(b), False).get_opcodes():
        if tag == "insert":
            lines.update((max(i1, 1), min(i1 + 1, len(a))))
        elif tag != "equal":
            lines.update(range(i1 + 1, i2 + 1))
    return sorted(lines)


def read(path):
    with open(path, encoding="utf-8", errors="replace", newline="") as f:
        return f.read().split("\n")


def locate(case, old, new):
    """The defective function in both revisions, or a reason why not."""
    a, b = "\n".join(old), "\n".join(new)
    name = case.get("function")
    if not name:  # LLM4Security: a line
        found = enclosing(a, case["line"])
        if not found:
            return "no function around the line"
        name = found[0]
    olds, news = list(definitions(a, name)), list(definitions(b, name))
    if "line" in case:
        olds = [r for r in olds if r[0] <= case["line"] <= r[1]]
    if not olds or not news:
        return "function not found"
    # Of several definitions (#ifdef, overloads) take the pair that differs least but differs.
    pairs = []
    for o in olds:
        for n in news:
            x, y = old[o[0] - 1:o[1]], new[n[0] - 1:n[1]]
            diff = changed(x, y)
            if diff:
                pairs.append((len(diff) + len(changed(y, x)), o, n, diff, changed(y, x)))
    if not pairs:
        return "function unchanged by the fix"
    _, o, n, old_diff, new_diff = min(pairs)
    old_lines = [o[0] - 1 + i for i in old_diff]
    new_lines = [n[0] - 1 + i for i in new_diff]
    if "line" in case:
        where = case["line"] - o[0]
        same = difflib.SequenceMatcher(None, old[o[0] - 1:o[1]], new[n[0] - 1:n[1]], False)
        moved = [n[0] + j + where - i for i, j, size in same.get_matching_blocks()
                 if i <= where < i + size]
        old_lines, new_lines = [case["line"]], moved or new_lines
    return {"function": name, "range": [list(o), list(n)], "lines": [old_lines, new_lines]}


def arguments(project, root, tree, file, sysroots):
    recipe = RECIPES[project]
    args = []
    for d in [os.path.dirname(file) or ".", *recipe["include"]]:
        path = os.path.normpath(os.path.join(tree, d))
        if os.path.isdir(os.path.join(root, path)):
            args += ["-I", path]
    args += [f"-D{d}" for d in recipe["define"]]
    for base in sysroots:
        for sub in ("usr/include", "usr/include/x86_64-linux-gnu", "usr/include/libxml2"):
            if os.path.isdir(os.path.join(base, sub)):
                args += ["-idirafter", os.path.abspath(os.path.join(base, sub))]
    return args


def do_project(project, cases, work, root, sysroots, log):
    repo = bare_clone(work, project)
    groups = collections.defaultdict(list)
    for c in cases:
        groups[c["commit"]].append(c)
    usable = [rev for rev in sorted(groups) if has_commit(repo, rev)]
    for rev in sorted(set(groups) - set(usable)):
        log += [f"{project} {c['file']}: commit not available" for c in groups[rev]]
    if not usable:
        return []
    for c in cases:  # some lists name a file without its directory
        if c["commit"] in usable:
            names = git(repo, "ls-tree", "-r", "-z", "--name-only", c["commit"]).decode("utf-8", "replace").split("\0")
            if c["file"] not in names:
                same = [n for n in names if n.endswith("/" + c["file"])]
                if len(same) == 1:
                    c["file"] = same[0]
    # Projects change: configure an old, a middle and a new revision, and give
    # each tree what was generated at the date nearest to its own.
    date = {r: int(git(repo, "log", "-1", "--format=%ct", r)) for r in usable}
    ordered = sorted(usable, key=date.get)
    picks = sorted({ordered[len(ordered) * k // 6] for k in (1, 3, 5)}, key=date.get)
    refs = [(date[r], *configure(work, project, repo, r + "^", f"{project}@{r[:12]}", log))
            for r in picks]
    out = []
    for rev in usable:
        sides = []
        files = {c["file"] for c in groups[rev]}
        for tag, r in (("v", rev + "^"), ("f", rev)):
            tree = f"{project}/{rev[:12]}{tag}"
            dest = os.path.join(root, tree)
            shutil.rmtree(dest, ignore_errors=True)
            os.makedirs(dest)
            extract(repo, r, dest, files)
            for _, ref, generated in sorted(refs, key=lambda x: abs(x[0] - date[rev])):
                for path in generated:
                    target = os.path.join(dest, path)
                    source = os.path.join(ref, path)
                    if not os.path.exists(target) and os.path.isfile(source):
                        os.makedirs(os.path.dirname(target), exist_ok=True)
                        shutil.copyfile(source, target)
            for path, text in RECIPES[project].get("stubs", {}).items():
                target = os.path.join(dest, path)
                if os.path.isdir(os.path.dirname(target)) and not os.path.exists(target):
                    with open(target, "w") as f:
                        f.write(text)
            sides.append(tree)
        for c in groups[rev]:
            paths = [os.path.join(t, c["file"]) for t in sides]
            if not all(os.path.isfile(os.path.join(root, p)) for p in paths):
                log.append(f"{project} {c['file']}: not in both revisions")
                continue
            found = locate(c, *[read(os.path.join(root, p)) for p in paths])
            if isinstance(found, str):
                log.append(f"{project} {c['file']} {c.get('function', c.get('line'))}: {found}")
                continue
            out.append({**c, **found, "paths": paths,
                        "args": [arguments(project, root, t, c["file"], sysroots) for t in sides]})
    print(f"{project}: {len(out)} of {len(cases)}", flush=True)
    return out


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("list")
    p.add_argument("--work", required=True)
    p.add_argument("--root", required=True)
    p.add_argument("--sysroot", action="append", default=[])
    p.add_argument("--project", action="append")
    p.add_argument("--jobs", type=int, default=4)
    p.add_argument("--write-truth")
    a = p.parse_args()
    work, root = os.path.abspath(a.work), os.path.abspath(a.root)
    for d in (os.path.join(work, "git"), os.path.join(work, "ref"), root):
        os.makedirs(d, exist_ok=True)
    by_project = collections.defaultdict(list)
    with open(a.list, encoding="utf-8") as f:
        for line in f:
            c = json.loads(line)
            c.pop("lines", None)
            if not a.project or c["project"] in a.project:
                by_project[c["project"]].append(c)
    log, done = [], []
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as pool:
        futures = {pool.submit(do_project, k, v, work, root, a.sysroot, log): k
                   for k, v in by_project.items()}
        for fut in concurrent.futures.as_completed(futures):
            try:
                done += fut.result()
            except Exception as e:  # one broken project must not lose the others
                log.append(f"{futures[fut]}: {type(e).__name__}: {str(e)[:300]}")
    done.sort(key=lambda c: (c["project"], c["commit"], c["file"], c["function"]))
    with open(os.path.join(root, "manifest.jsonl"), "w", encoding="utf-8") as f:
        for c in done:
            f.write(json.dumps(c) + "\n")
    with open(os.path.join(root, "fetch.log"), "w", encoding="utf-8") as f:
        f.write("\n".join(sorted(log)) + "\n")
    if a.write_truth:
        with open(a.write_truth, "w", encoding="utf-8", newline="\n") as f:
            for c in done:
                keep = {k: c[k] for k in ("project", "commit", "file", "function", "line", "cwe", "cve")
                        if k in c}
                f.write(json.dumps({**keep, "lines": c["lines"][0]}) + "\n")
    print(f"{len(done)} cases, {len(log)} notes in {root}/fetch.log")


if __name__ == "__main__":
    sys.exit(main())
