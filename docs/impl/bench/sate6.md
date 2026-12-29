# SATE6 first measurement (T-85)

Release KAGAMI, WSL Ubuntu, 2026-12-30. No analyser changes. Cases are assigned
by a hash of connected components of trace file paths, across buggy and fixed
trees, so every shared source file is in one split. This can make the halves
uneven. Only tune misses were inspected below. Reports in the same source are
distributed to all owning cases; each translation unit is analysed once.
For fixed cases only a same-family report at a listed fixed trace location is
counted as wrong. Other locations and other families are not established false
positives. `near` means a same-family report elsewhere in a trace file.

| suite / half | defect hits / cases | near misses | fixed hits / cases | partial cases |
|---|---:|---:|---:|---:|
| SQLite tune | 1 / 13 (7.7%) | 1 | — | 9 |
| SQLite holdout | 3 / 17 (17.6%) | 1 | — | 12 |
| Wireshark tune | 7 / 42 (16.7%) | 7 | 0 / 42 | 0 |
| Wireshark holdout | 1 / 33 (3.0%) | 1 | 0 / 33 | 0 |

SQLite: 8/24 truth-bearing C files parsed completely, 16 partially. Wireshark:
65/65 buggy and 65/65 fixed truth-bearing C files parsed completely. These are
frontend parse results, not a guarantee that analysis explored every path;
the analyser also reported analysis limits in some functions. The SQLite
partial results are included in recall, so these are exploratory numbers, not
comparable accuracy estimates. An additional truth-bearing header is assessed
through its translation unit. SQLite's archive has no fixed tree here.

The SARD suite contains 75 accepted buggy and 75 deprecated fixed Wireshark
records, not 150 accepted buggy records. The fixed manifests paradoxically say
`bad`; the clean interpretation is a deliberate assumption from the suite's
buggy/fixed description. Locations are *trace* lines, not necessarily defect
sinks: matching any trace line can overstate recall and fixed wrong reports.
One buggy Wireshark manifest artifact (`501114`, packet-http.c) has a different
SHA-256 from the shared tree, so its line matching is uncertain. SQLite
`501095` names line 3787 in a 2753-line file, despite the artifact hash matching;
that case cannot match. No positions were silently corrected. Reports shared by
several cases can be counted more than once, so report-based FDR and `other`
are not independent-warning counts.

## Reproduction

Use scratch directories and symlinks to the extracted source trees. All paths
below are shell variables; install dependencies in scratch, without root.
The source trees were already configured and contain generated headers.

```sh
B="$HOME/kagami-bench"
T="$B/t85"
mkdir -p "$T/sqlite/x" "$T/wireshark/x" "$T/sysroot"
ln -sfn "$B/sate6-sqlite/x/sqlite-3.21-buggy" "$T/sqlite/x/sqlite-3.21-buggy"
ln -sfn "$B/sate6-wireshark/x/wireshark-1.2-buggy" "$T/wireshark/x/wireshark-1.2-buggy"
ln -sfn "$B/sate6-wireshark/x/wireshark-1.2-fixed" "$T/wireshark/x/wireshark-1.2-fixed"
(cd "$T" && apt-get download zlib1g-dev && dpkg -x zlib1g-dev*.deb sysroot)
python3 tools/bench/kbench.py prepare sate6_sqlite --root "$T/sqlite"
python3 tools/bench/kbench.py prepare sate6_wireshark --root "$T/wireshark"
python3 tools/bench/kbench.py run --root "$T/sqlite" --kagami "$B/src/rel/bin/kagami" \
  --out "$T/out-sqlite" --jobs 1 --batch 1 --timeout 90
python3 tools/bench/kbench.py run --root "$T/wireshark" --kagami "$B/src/rel/bin/kagami" \
  --out "$T/out-wireshark" --jobs 1 --batch 1 --timeout 90 \
  --arg="-I$T/sysroot/usr/include" --arg="-I$B/sysroot/usr/include" \
  --arg="-I$B/sysroot/usr/include/glib-2.0" \
  --arg="-I$B/sysroot/usr/lib/x86_64-linux-gnu/glib-2.0/include"
python3 tools/bench/kbench.py score --root "$T/sqlite" --out "$T/out-sqlite" --list 100
python3 tools/bench/kbench.py score --root "$T/wireshark" --out "$T/out-wireshark" --list 100
```

Measured run times: SQLite 8 s, Wireshark 57 s; one worker, one source per
batch, 90 s per command. The second run uses GLib headers already unpacked in
`$B/sysroot`. Results and per-file parse diagnostics are written under `out`.
Paths, dependencies, and configuration can vary by machine.

## Tune-only missed cases

The explanations are hypotheses from the listed trace and observed parse
status, not proven internal failure mechanisms. In particular, a same-family
report off the exact trace is a near miss; a partial parse blocks attributing a
miss confidently to a checker. No holdout cases were inspected for this table.

| SQLite ID | Likely gap or limitation |
|---|---|
| 501080 | Partial parse: `sqlite3SharedCacheList` undeclared; copy extent also requires tracking global length and destination capacity. |
| 501088 | Dynamic allocation size uses a global value; no matching buffer-family report at the allocation trace. |
| 501089 | Partial parse: `inodeList` undeclared; copy bounds cannot be assessed reliably. |
| 501093 | Allocation size from global state; no matching allocation/overflow report at the trace. |
| 501095 | Truth line is outside the source; the file also parses partially (`inodeList` undeclared). |
| 501096 | Partial parse in FTS source, including undeclared functions/identifiers; copy length is global. |
| 501099 | Allocation size from a global value; no matching buffer-family report at the trace. |
| 501101 | Partial parse: injected `inodeList` is undeclared. |
| 501103 | Partial parse: `sqlite3SharedCacheList` undeclared at the copy. |
| 501104 | Partial parse: injected `vfsList` is undeclared. |
| 501105 | Partial parse: `sqlite3PendingByte` is undeclared in the FTS translation unit. |
| 501106 | Partial parse: injected `inodeList` is undeclared at the copy. |

| Wireshark ID | Likely gap or limitation |
|---|---|
| 501108 | Model file input length through packet fields and `file_read` into buffer capacity. |
| 501109 | Track packet lengths from file input into the `file_read` destination bound. |
| 501110 | Track nullable `pseudo_header` through structure fields to dereference. |
| 501111 | Track nullable `pseudo_header` through structure fields to dereference. |
| 501112 | Relate `strlen` result zero to `length - 1` array underflow. |
| 501113 | Model `g_free` and the same field's lifetime across calls and error paths. |
| 501117 | Propagate packet-derived pointer offset across `in_cksum` and its loop. |
| 501118 | Propagate an uninitialized pointer through calls to `bytes_to_str` and dereference. |
| 501119 | Track packet-derived pointer offset through `bytes_to_str` into its callee. |
| 501120 | Model `tvb_free` and propagate object lifetime across functions. |
| 501121 | Track unsigned-to-signed length, exceptional flow and resulting field state across calls. |
| 501122 | Propagate packet-derived pointer arithmetic through `tvb_new_subset` and dissector calls. |
| 501123 | Propagate pointer state through `tvb_length` and the Unicode conversion call. |
| 501124 | Track derived pointer differences and lengths across reassembly and tvbuff calls. |
| 501125 | Model `tvb_memdup` allocation extent and loop scanning for a terminator. |
| 501126 | Model `g_free` and track allocation lifetime along separate paths. |
| 501128 | Track fields of an incompletely initialized context through dissector calls. |
| 501129 | Track data pointer lifetime through address macros and conversation structures. |
| 501130 | Track table extent and terminator assumptions through `match_strval` loop. |
| 501131 | Relate packet-derived length to pointer offset and `memcmp` extent. |
| 501133 | Track nullable `nti` through field address and ioctl function call. |
| 501134 | Relate allocation extent to the loop's `i + pen_count` index and updates. |
| 501135 | Track array element count versus byte-size argument into the callee loop. |
| 501150 | Model `tvb_get_ptr` and packet length through the macro and `memcpy`. |
| 501151 | Propagate packet-derived offset into a stored pointer and later use. |
| 501152 | Relate loop iterations and decrementing index to allocated stack extent. |
| 501153 | Track null callback through several dissectors and a structure field. |
| 501155 | Track static structure fields through `call_dissector` into the callee. |
| 501157 | Propagate nullable `nti` across the transaction request calls. |
| 501162 | Relate source string extent to the dynamically grown destination size used by `memcpy`. |
| 501163 | Resolve null function pointer stored in an options table at indirect call. |
| 501168 | Track nullable lookup result through field addresses and a dissector call. |
| 501169 | Model `se_alloc` and `tvb_memcpy`, relating allocation size to copy length. |
| 501174 | Propagate packet-derived offset into a pointer and through subsequent calls. |
| 501178 | Track uninitialized pointer state across conditional writes and dereferences. |
