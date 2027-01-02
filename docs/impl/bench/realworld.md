# Real projects: SecVulEval and LLM4Security (T-87)

First measurement, 2026-12-30. Analyser: release build of `65b4fd8` (`src/` is
unchanged up to the commit that adds this file). WSL Ubuntu 22.04, libclang 23.1,
16 cores, shared with other work.

## Result

A case is one function that a fix changed. **Found** means a report of the CWE's
family inside that function which the fixed function does not also have.
**Strict** means such a report within 2 lines of a line the fix changes.

| | SecVulEval tune | SecVulEval holdout | LLM4Security tune | LLM4Security holdout |
|---|---|---|---|---|
| cases | 387 | 418 | 18 | 11 |
| found, strict | 5 (1.3%) | 0 | 1 (5.6%) | 1 (9.1%) |
| found, in the function | 6 (1.6%) | 2 (0.5%) | 1 | 1 |
| fixed functions with a report of the family | 15 (3.9%) | 5 (1.2%) | 0 | 0 |
| FDR over judged reports | 83.9% | 100% | 0% | 0% |
| cases with the same report before and after | 14 | 5 | 0 | 0 |
| file parses without any error | 338 (87%) | 326 (78%) | 8 | 1 |
| errors elsewhere in the file only | 42 | 75 | 9 | 8 |
| errors inside the function | 3 | 9 | 0 | 2 |
| analyser failed (vulnerable side) | 4 | 8 | 1 | 0 |

"Parses" is that of the vulnerable revision. KAGAMI says nothing in a function
with an error, and analyses the others of the same file.

Run time: the 1,610 SecVulEval analyses (two per case) take 190–290 s with 4
jobs; LLM4Security's 58 take 4–6 s. Peak memory of the run is below 200 MB.

The "found" cases were matched by position and CWE family. Nobody has checked
that each report describes the CVE's mechanism, so read them as an upper bound.

SecVulEval tune by family (cases, strict, in function): buffer 279/3/4, null
49/2/2, free 33/0/0, int 28/0/0, div 9/0/0, leak 2/0/0, uninit 2/0/0.

## Analyser failures

After the fix below a rerun of the tune half had no failure and the same score.
Both were segmentation faults, reproducible, and lose the whole translation unit:

- **fixed when merging** (`T84.RecordsHoldingTheirOwnCopyDoNotCrash`): unbounded
  recursion between `Engine::escape` and `Engine::escapeContents`
  (stack overflow; seen with gdb in mujs `jsdtoa.c`, `js_strtod`, commit
  `833b6f1672b4`);
- mruby `src/class.c` (`mrb_class_real`, `faa4eaf6803b`, and others) and nDPI
  files (holdout; not examined) also exit with SIGSEGV. Whether these have the
  same cause was not checked.

LLM4Security's `libsass` case is a `.hpp` template with no translation unit of its
own; it counts as a failure above.

## Why cases are missed (tune half only)

### Over all 387 SecVulEval tune cases

The engine's exploration limits cut **the vulnerable function itself in 161 cases
(42%)**; 146 had other functions cut, 80 none. A cut function is analysed only in
part. How many of the 161 would be found with higher limits is not known: that is
the first thing worth measuring.

Measured afterwards (SecVulEval tune, limits raised from 48 to 192 states per
block, 20,000 to 200,000 steps, 64 to 256 forks): the same totals, 5 found and 15
fixed functions reported, in 220 s instead of 97 s. The limits are not what hides
these defects at present, so they stay as they are.

### 68 missed cases read

52 SecVulEval (one per project and commit, in hash order) and 16 LLM4Security.
One main cause each, judged from the fix's diff; the list is at the end. The
probes below were run to see what the analyser lacks.

| cause: what the analyser lacks | cases |
|---|---|
| **untrusted length or index**: the size of a caller's buffer, or that a value read from input is unbounded (no taint, no buffer-size parameter) | 14 |
| **nothing wrong locally**: a wrong constant, state or logic whose failure is elsewhere, or a contract only callers can break | 14 |
| **field or other-object sizes**: an index or length bounded by a struct field or by the size of another object | 9 |
| **project allocator or release wrapper** not known to allocate, free or return null (`xmalloc`, `av_realloc_array`, `sc_file_free`) | 7 |
| **other effect of a callee**: frees, returns null, or changes state | 7 |
| **library API not modelled**: `XFree`, `XCreateGC`, `CPU_ALLOC`, `sscanf` `%s`, `toupper`'s domain, `av_strtok` | 7 |
| **integer overflow or truncation** of a value with no known range | 5 |
| **loop or string reasoning**: pointer stride, NUL scan, symbolic bound, `strlen(s) - 1` | 4 |
| no translation unit | 1 |

Parse failure explains few misses: 3 errors inside the function and 4 failures of
the analyser among the 387.

### Probes

Minimal functions, same build. Reported: use after `free` through a struct field;
unchecked `malloc`; leak on an early return; null from a function of the same file;
constant and loop-bound array overflow; a parameter index with a wrong guard;
constant `memcpy` overflow.

Not reported:

```c
XFree(h->image); return h->image->pitch;            /* unknown release function */
char *p = xmalloc(4); if (c) return -1; free(p);    /* unknown allocator */
may_free(h); return h->image->pitch;                /* callee frees, same file */
if (i > h->image->pitch) return 0; return h->buf[i];/* field as bound */
scanf("%zu", &n); p = malloc(n * 16);               /* input overflows */
if (v[strlen(v) - 1] == ',')                        /* index -1 on "" */
```

The last two may be out of the enabled checkers' scope by design.

### What this suggests

In order of expected gain per effort, as a hypothesis to test:

1. Fix the two crashes (done; the holdout half was not rerun).
2. Measure with higher limits; 42% of vulnerable functions are cut (done: no gain).
3. Summaries for free / allocate / return-null effects, plus a user-extensible
   list of allocator and release names (14 of 68).
4. Models for more library APIs (7 of 68).
5. Sizes of buffers given by parameters and fields, with taint (23 of 68). This
   is the largest group and the hardest.

About a fifth of the cases (14 of 68) show no local error at all, so a perfect
function-level analyser would still miss them.

## Wrong reports on real code

After T-92 and T-94, 28 reports of the memory and arithmetic checkers in the tune half
were drawn at random and read with a few lines around them (not a full audit). Patterns that are wrong in general:

| pattern | example | state |
|---|---|---|
| `array[i]` is taken for the same object after `i++`: a loop that frees each element is a double free | krb5 `free_berdata` | open where the element type does not parse (T-97b) |
| deleting while iterating (uthash `HASH_ITER` + `HASH_DEL` + `free`): use after free | nDPI `deleteReceivers` | T-97b |
| a loop bound is compared with an array the loop does not index by its counter; "one iteration too few" | LibRaw `foveon_sd_load_raw`, FFmpeg `viv_read_packet` | T-97a |
| a one-element array at the end of a record (`sections[1]`) stands for a longer one | binutils `elf.c` | T-97a |
| `if (s == NULL) s = "";` then a loop over `s` stopped by the NUL | libarchive `set_str` | not wrong: it reads two bytes of a one-byte string |
| `if (a - b > 1) p = buf + a - 2 - b;`: a tested difference is forgotten | radare2 `string_scan_range` | T-97a |
| a pointer to array rows into a larger block is held to one row | LibRaw `xtrans_interpolate` | T-97a |
| `if (j == sizeof(buf)) --j;` after a loop that ends there | file `cdf_file_property_info` | open |
| `container_of`: "pointer '0' is null at dereference" for the offset of a member | radare2 `r_core_getreloc` | T-97b |
| `for (i = 0; a[i]; i++) free(a[i]);`: the next element is taken for the freed one | krb5 `free_berdata` | open where the element type does not parse (T-97b) |
| uthash `HASH_DEL(list, r); free(r);` in `HASH_ITER`: the head is taken for the freed item | nDPI `deleteScanners`, `mergeTables`, `cutBackTo` | T-97b |
| a project assertion is not seen as a check | FFmpeg `av_assert2(size)` | open |

True ones among the new checkers: a stream from `popen` closed with
`fclose` (FFmpeg `compute_status`), `descsz >= 4 || descsz <= 20` (file `do_bid_note`),
`p = realloc(p, n)` that loses the block (libarchive, radare2, oniguruma).

### Buffer reports after T-97a

SecVulEval tune, 774 versions of functions. "Before" is the tree with T-88 and T-93
and without T-97a, "after" is the same tree with it:

| reports | before | after |
|---|---:|---:|
| `FORWARD_BUFFER_OVERFLOW` | 416 | 263 |
| `BACKWARD_BUFFER_OVERFLOW` | 265 | 146 |
| `OFF_BY_ONE` | 56 | 2 |
| `STR_FUNC_MISUSE`, `ALLOC_SIZE_MISMATCH` | 31, 12 | 31, 12 |
| fixes found | 8 of 387 | 6 of 387 |
| fixed versions with a report | 16 of 387 | 11 of 387 |

The two finds that are gone were wrong reports on lines the fix happens to touch
(OpenSC `myeid_enc_dec_sym`: "can reach 15 (length 16)"; FFmpeg `track_header`: a loop
counter at -2). CASTLE (51.6% / 45.3%) and Juliet (4,000; 31.9% / 29.5%) recall and
clean hits and the reports on cJSON (1) are unchanged. zlib goes from 128 to 130: two
`SHIFT_PROBLEM` in `examples/enough.c`. Without T-97a, `main` runs out of budget there
and never gets that far; with it `main` is finished.

What changed: `x - x` is 0; signed `+` and `-` keep their range when they might
overflow; a constant shifted by a bounded count and an `&` of two known values are
known; `x > 0 || x == 0` is `x >= 0`; pointer comparisons narrow a pointer; a pointer
offset and an index are not both taken at their largest; a cast to rows does not size
a block or a pointer parameter; the NUL of a literal is known; a loop that did not run
is no evidence about its limit; `strlen` and `strcmp` write nothing in a loop; a
counter from 0 that only goes up stays non-negative; nothing is reported where the
bounds contradict each other; `OFF_BY_ONE` does not guess from arrays the loop does
not index, a constant minus one, or `tail[1]`. In followed calls: a callee's own test
still bounds the caller's value, and what a callee assumed of a value holds for what
is computed from it.

### Judgement of what is left

The forward, backward and off-by-one reports come from 44 distinct functions, so all
of them were judged (one report each, with the code that leads to it) instead of a
sample. **13 right, 6 unclear, 25 wrong: the aim of "mostly right" is not reached.** A
random 40 of the 53 functions with any buffer-family report (string and allocation
checkers included) gave 15 right, 4 unclear, 21 wrong.

| project, function | report | verdict and reason |
|---|---|---|
| Bento4 `ToString` | index 15 of 15 | right: `<=` for `<` |
| FFmpeg `aa_read_header` | `TOC[-1]` | right: fewer than two entries leave the index at -1 |
| FFmpeg `jp2_find_codestream` | index 4 of 4 | right: `||` for `&&` |
| FFmpeg `unpack_vlcs` | index 64 of 64 | right |
| OpenSC `setcos_pin_index_44` | index 55 of 14 | right: `sizeof` passed for the number of elements |
| OpenSC `tcos_compute_signature` | offset -126 | right: the length check is weaker than the buffer |
| file `cdf_clsid_to_mime` | index 1 of 1 | right: the table has no terminator |
| gpac `gf_eac3_parser_bs` | index 6 of 4 | right |
| gpac `hevc_parse_vps_extension` | index 16 of 16 | right |
| htmldoc `pspdf_transform_page` | index 16 of 16 | right: the check only logs |
| libarchive rar `expand` | index 28 of 28 | right: `>` for `>=` |
| libarchive `set_str_utf16be` | 2 bytes of `""` | right |
| yara `_yr_object_lookup` | index 256 of 256 | right |
| gpac `gf_ac3_parser_bs` | index 15 of 8 | unclear: the check is twice too weak, a 3-bit read saves it |
| gpac `long2str` | past the header buffer | unclear: only if the headers outgrow the buffer |
| gpac `nhmldump_config_side_stream`, `nhmldump_configure_pid` | `strcat` past the end | unclear: only for a name of the largest length |
| libmobi `mobi_search_links_kf7`, `mobi_find_attrvalue` | index -1 | unclear: needs an input the caller may exclude |
| vim `ex_else`, `ex_continue`, `ex_catch`, `ex_finally` | index -1 | wrong: vim's own invariant excludes it |
| vim `set_context_in_set_cmd`, `compile_exec` | index -2, offset -1 | wrong: correlated conditions |
| vim `tagstack_shift` | index 20 of 20 | wrong: a field never exceeds the array |
| vim `emacs_tags_new_filename` | index 42 of 42 | wrong: a call given one field is taken to change another |
| leptonica `pixOctreeQuantizePixels`, `pixDitherOctindexWithCmap` | `w - 1` is -1 | wrong: an image has a width |
| imageworsener `put_sample_convert_from_linear` | channel -2 | wrong: the channel is -1 or a real one |
| FFmpeg `jpeg2000_decode_tile` | plane -1 | wrong (cause not reduced) |
| FFmpeg `xor_block` | 8 bytes of 4 | wrong: `(4 - a) & 3` of a non-zero `a` is not 0 |
| oniguruma `disable_noname_group_capture` | index 2 of 2 | wrong: a member used as size and bound is re-read after calls |
| oniguruma `concat_opt_exact_str` | index 24 of 24 | wrong: `i + len <= MAX` with `j < len` is not used for `i + j` |
| libarchive 7zip `read_SubStreamsInfo` | past a block | wrong: the block holds the sum the loop walks |
| OpenSC `cac_cac1_get_certificate` | byte 4196 of 4096 | wrong: needs what the transmit call writes back |
| gpac `AVI_close` | index 97 of 8 | wrong: the count is limited where it grows |
| file `cdf_file_property_info` | index 1025 of 1024 | wrong: `--j` after the loop |
| nDPI `parseOptions` | index 16 of 16 | wrong: the other branch limits the count while filling |
| radare2 `r_core_set_asmqjmps` | index 6 of 6 | wrong: the loop adds at most three characters |
| tcpdump `copy_argv` | 1 byte of 0 | wrong: the two loops over `argv` run alike |
| yara `_yr_re_fiber_sync` | `stack[-1]` | wrong: the opcodes come in pairs |
| yara `re_yy_load_buffer_state`, `re_yypush_buffer_state` | index 1 of 1 | wrong: `memset` of the new block is not read back |

The wrong ones need what one function and these summaries do not have: invariants of
fields and of loops, relations between three values, and what calls write.

### Path reports after T-97b

SecVulEval tune, 774 versions of functions. "Before" is `phase1-review-fixes` with
T-89, T-91 and T-97a (187b8fb), "after" adds T-97b. Unique counts one report per
project, file name, function and line.

| reports | before | after | unique before | unique after |
|---|---:|---:|---:|---:|
| `FORWARD_NULL` | 184 | 94 | 99 | 54 |
| `NULL_RETURNS` | 1,118 | 672 | 505 | 317 |
| `NULL_ARITH` | 77 | 67 | 43 | 42 |
| `USE_AFTER_FREE` | 54 | 0 | 13 | 0 |
| `DOUBLE_FREE` | 22 | 2 | 5 | 1 |
| `LEAK` | 70 | 66 | 36 | 32 |
| `UNINIT_SCALAR` | 62 | 33 | 37 | 23 |
| `UNINIT_PTR` | 14 | 14 | 6 | 6 |
| `UNINIT_MEMBER` | 167 | 91 | 82 | 38 |
| `DIV_BY_ZERO` | 64 | 28 | 28 | 16 |
| `DEAD_ERROR_CHECK` | 859 | 272 | 501 | 147 |
| fixes found | 6 of 387 | 6 of 387 | | |
| fixed versions with a report | 12 of 387 | 12 of 387 | | |

The 13 `USE_AFTER_FREE` and 5 `DOUBLE_FREE` reports before were of three projects and
read as wrong (a correlated global condition, uthash deletion, a flag lost by widening),
except krb5 `free_berdata`, which is still reported: its element type does not parse, so
`a[i]->bv_val` reads as `a[i]`.

The same engine rules move reports of other checkers: `DEAD_CODE` 624 to 576 (the header
of a `for` written by a macro was read as `while (i = 0)`), `FORWARD_BUFFER_OVERFLOW`
263 to 249, `BACKWARD_BUFFER_OVERFLOW` 146 to 140, `INTEGER_OVERFLOW` 106 to 112 (a
64-bit offset read from a file and cast to a signed type no longer counts as non-negative).

The other suites, before and after (recall, and clean cases with a report):

| suite | before tune | after tune | before holdout | after holdout |
|---|---|---|---|---|
| CASTLE recall | 65.6% | 65.6% | 57.0% | 57.0% |
| CASTLE clean | 0 of 43 | 0 of 43 | 5 of 57 | 5 of 57 |
| Juliet (12,000) recall | 74.6% | 74.9% | 70.4% | 71.2% |
| Juliet (12,000) clean | 92 of 5,843 | 92 of 5,843 | 144 of 6,157 | 150 of 6,157 |

cJSON stays at 1 report and zlib at 131. CPU time on the tune half is 4% higher; on
cJSON and zlib the difference is within the noise of a loaded machine.

What a path no longer takes as evidence:

- a test a macro's author wrote: the null or zero it suggests, not the bound it gives;
- a condition taken both ways with nothing written in between;
- a loop that may not have run: the list it walks being empty, what its body sets or fills;
- a test only a callee makes, and a null found only by comparing with another null;
- unlinking a list element leaves the head on it;
- a flag or a tested cursor forgotten by widening;
- an allocation handed to code that is not looked into (it may check);
- a predicate that accepted the pointer;
- an unsigned 64-bit range that ends at the signed maximum being bounded there.

Also: a switch over every enumerator has no other way out, a new block is no local
variable, a compound literal evaluates only its initializer (hand-written `container_of`).

### Judgement of a sample of 40

Drawn uniformly from the 273 unique reports of the eleven checkers above, each read with
the path that leads to it and the code around it. The sample was drawn before the last two
rules (64-bit ranges, zeros compared inside a macro); three of its wrong reports are gone
with them. **As drawn: 23 right, 4 unclear, 13 wrong. Of the 37 still reported: 23 right,
4 unclear, 10 wrong.** "Right" means the report states a true defect or a true dead check,
not that it is the CVE.

| project, function | checker | verdict and reason |
|---|---|---|
| file `cdf_read` | dead check | unclear: dead only where `off_t` and `size_t` are both 64 bits |
| gpac `gf_ac3_parser_bs` | dead check | right: the same bound was tested above |
| gpac `gf_sm_dumper_new` | dead check | right: the enum leaves no other value |
| gpac `gf_sg_proto_get_field_index_by_name` | dead check | right |
| libarchive rar `add_value` | dead check | right: tested just after the assignment |
| libtiff `TIFFReadDirEntryCheckRangeSlong8Long8` | dead check | wrong (gone): a `uint64` can exceed `INT64_MAX` |
| libvncserver `rfbProcessFileTransferReadBuffer` | dead check | right |
| nDPI `serializerUnitTest` | dead check | right |
| oniguruma `compile_bag_memory_node` | dead check | right |
| radare2 `num_callback` | dead check | wrong (gone): the difference of two `ut64` as `st64` may be negative |
| radare2 `init_strtab` | dead check | unclear: dead only in the 32-bit instance of shared code |
| radare2 `store_versioninfo_gnu_verdef` | dead check | right |
| radare2 `r_bin_file_new_from_bytes` | dead check | right |
| binutils `bfd_elf_get_elf_syms` | `DIV_BY_ZERO` | wrong (gone): only the multiplication-overflow macro compared with zero |
| leptonica `pixBlockconvTiled` | `DIV_BY_ZERO` | right: `nx` of 0 passes the guard |
| imageworsener `iw_process_rows_intermediate_to_final` | `FORWARD_NULL` | unclear: the two flags probably exclude it |
| neomutt `finalize_chunk` | `FORWARD_NULL` | wrong: the pointer is set whenever the buffer holds data |
| radare2 `string_scan_range` | `LEAK` | right: `!min` returns without freeing |
| FreeRDP `update_free` | `NULL_ARITH` | right: called on a partly built object |
| ImageMagick `super_fgets_w` | `NULL_ARITH` | wrong: a write through `blen` is taken to change `*b` |
| FreeRDP `sspi_CopyAuthIdentity` | `NULL_RETURNS` | right: `malloc` unchecked |
| gpac `swf_place_obj` | `NULL_RETURNS` | right |
| gpac `gf_xml_sax_parse_intern` | `NULL_RETURNS` | unclear: `strrchr` finds `&` if the state is consistent |
| htmldoc `image_load_png` | `NULL_RETURNS` | right |
| htmldoc `parse_list` | `NULL_RETURNS` | wrong: the callee returns null only for an argument not passed here |
| leptonica `pixFewColorsOctcubeQuantMixed` | `NULL_RETURNS` | right |
| leptonica `pixOctreeQuantByPopulation` | `NULL_RETURNS` | right |
| libarchive rar `read_exttime` | `NULL_RETURNS` | right: `localtime` may return null |
| radare2 `r_core_anal_propagate_noreturn` | `NULL_RETURNS` | right |
| radare2 `r_bin_dwarf_parse_lnp_header` | `NULL_RETURNS` | right |
| radare2 `Pe32_r_bin_pe_check_sections` | `NULL_RETURNS` | right: `realloc` unchecked |
| radare2 `bin_pe_parse_imports` | `NULL_RETURNS` | right |
| radare2 `r_anal_var_get_access_at` | `NULL_RETURNS` | wrong: the callee's precondition macro returns null; the index was checked |
| radare2 `r_anal_var_remove_access_at` | `NULL_RETURNS` | wrong: the same |
| vim `maketitle` | `NULL_RETURNS` | wrong: the same call was tested non-null just before |
| yara `re_yylex` | `NULL_RETURNS` | wrong: the matched rule holds a comma |
| WavPack `ParseWave64HeaderConfig` | `UNINIT_MEMBER` | right: `data` before `fmt` |
| gpac `hevc_parse_vps_extension` | `UNINIT_MEMBER` | wrong: the two loops cover the same elements |
| oniguruma `fix_unset_addr_list` | `UNINIT_MEMBER` | wrong: `num_call` is taken to change between two tests |
| OpenSC `asn1_decode_p15_object` | `UNINIT_PTR` | wrong: the entry types of a copied table are lost |

The wrong ones left: a relation the code keeps that the path does not (neomutt, yara,
gpac, OpenSC: 4), a call or a write taken to change what was tested, or a second call to
answer otherwise (oniguruma, ImageMagick, vim: 3), and a callee whose null return the
caller excludes (htmldoc, radare2 twice: 3).

### Taint and integer reports after T-97c

42 reports of the taint, integer, shift and division checkers: all 27 on the SecVulEval
tune functions and 15 on other source files beside tune cases (598 files, compiled
with the case's arguments, none that a holdout case names). Judged before T-89 was
merged. **20 right, 19 wrong, 3 unclear.**

| where | report | verdict and reason |
|---|---|---|
| leptonica `pixHtmlViewer`, `alltests_reg` | `COMMAND_INJECTION` | right: an argument goes into `system` |
| htmldoc `image_load_bmp` | `UNTRUSTED_COPY` | right: `colormap[EOF]` |
| htmldoc `image_load_gif`, `image_load_bmp` | overflow of a product | right: the largest width and height leave `int` |
| htmldoc `main` | overflow | right: `strtol` kept in an `int` |
| radare2 `__ne_get_resources` | `SHIFT_PROBLEM` | right: a failed read returns `UT16_MAX` |
| radare2 `update_graph_sizes` | overflow | right: a length is not clamped |
| file `get_offset_from_virtaddr`, `doshn` | overflow | right: offset plus size from the file wraps |
| LibRaw `identify` | overflow | right: `i*8` with 16000 by 16000 |
| openjpeg `pgxtoimage`, `pnmtoimage` | overflow | right: numbers from `fscanf` are multiplied |
| openjpeg `opj_pi_next_{rpcl,pcrl,cprl}` | `DIV_BY_ZERO` | right: a known CVE |
| leptonica `pixBlockconvTiled` | `DIV_BY_ZERO` | right: `nx` of 0 |
| jasper `jas_seq2d_create`, `jas_seq2d_input` | overflow | right |
| libgd `gd2time` | `UNTRUSTED_LOOP_BOUND` | right: the count comes from `argv` |
| openjpeg `pgxtoimage`, loop over `w*h` | loop bound | unclear: the allocation bounds it |
| FFmpeg `get_preset_file` | `PATH_TRAVERSAL` | unclear: the user's own `HOME` |
| radare2 `update_node_dimension` | overflow | unclear: needs a title above `INT_MAX` bytes |
| gpac `swf_read_sint`, libvncserver `rfbProcessClientNormalMessage` | `TRUNCATED_CONVERSION` | wrong, fixed: a cast of the same width |
| openjpeg `readuint`, `readushort`, `rawtoimage_common` | conversion, overflow | wrong, fixed: bytes assembled into a word |
| ImageMagick6 `GetImageChannelKurtosis` | `DIV_BY_ZERO` | wrong, fixed: `area != 0.0` was tested |
| libarchive `isint`, `isint_w` | overflow | wrong, fixed: the last digit was checked |
| nDPI `analyzeUnitTest` | overflow | wrong: `rand()*i` is unsigned |
| radare2 `r_bin_dwarf_parse_aranges_raw` (two revisions) | overflow | wrong: `idx + 8` below a buffer length |
| FFmpeg `populate_distribution` | overflow | wrong: the value is a byte plus 1 |
| FFmpeg `mxf_compute_sample_count` | overflow | wrong: excluded by `av_assert2` |
| FFmpeg `print_report` | overflow | wrong: a quotient by `AV_TIME_BASE` is small |
| FFmpeg `open_output_file`, `process_input` | overflow of a difference of times | wrong: option values the program has checked |
| libtiff `setupMap` | overflow | wrong: the range is bounded |
| binutils `bfd_elf_get_elf_syms` | overflow | wrong: a size checked where it was read |
| miniupnp `build_chunked_response` | "may be negative" | wrong: `rand` is bounded and positive |

No `FORMAT_STRING` report on a format parameter of unknown origin appeared on any of
this code, so that rule is unchanged.

### Wrappers and library functions after T-95

"Before" is `phase1-review-fixes` with T-97b (e47ae21) plus T-99, "after" adds
T-95. Tune half; unique counts as above.

| SecVulEval reports | before | after | unique before | unique after |
|---|---:|---:|---:|---:|
| `LEAK` | 66 | 74 | 32 | 38 |
| `NULL_RETURNS` | 672 | 664 | 317 | 313 |
| `DOUBLE_FREE` | 2 | 2 | 1 | 1 |
| `USE_AFTER_FREE` | 0 | 0 | 0 | 0 |
| `FORWARD_BUFFER_OVERFLOW` | 249 | 262 | 89 | 95 |
| `DEAD_ERROR_CHECK` | 272 | 276 | 147 | 149 |
| fixes found | 6 of 387 | 6 of 387 | | |
| fixed versions with a report | 12 of 387 | 12 of 387 | | |

LLM4Security: fixes found 1 to 2 of 18, no fixed version reported, reports 563
to 563. SecVulEval has no new find. The one new find:

- FFmpeg `ass_split_section` (`LEAK`, "heap object never freed"): the block
  `av_realloc_array` returns stays in the local `order` and is never written back
  to `ctx->field_order`. The message names the lost block, not the dangling
  pointer left in the context.

The other six cases of "project allocator or release wrapper" are still missed.
In `parse_stab_struct_fields` and `pr_function_type` the block is passed to
another function before the leaking return, so it counts as handed over; the
other four were not examined.

New reports of the other two checkers, as far as read: the buffer report in
FFmpeg `ff_get_format` is wrong (a loop stopped by a terminator in an
`av_malloc_array` block whose size is now known); the `DEAD_ERROR_CHECK` in
`parse_read_interval` is wrong (a write through a `strchr` result is not seen to
change the string, which shows now that `av_strdup` is known to allocate).

#### Judgement of a sample of 40

Drawn at random from SecVulEval tune (28 `NULL_RETURNS`, 11 `LEAK`, 1
`DOUBLE_FREE`; there is no `USE_AFTER_FREE`), each read with a few lines around
it. **29 right, 9 wrong, 2 unclear.** Two of the wrong ones are gone in the
final version.

| report | checker | judgement |
|---|---|---|
| radare2 `get_debug_info`, `r_core_anal_cycles`, `anal_block_cb`, `Pe32_r_bin_pe_get_entrypoint`, `r_core_anal_propagate_noreturn`, `load_buffer`, `r_cmd_macro_add`, `num_callback`, `set_bin_relocs`, `Pe32_check_unknow`, `fcn_print_verbose`, `r_cmd_parsed_args_new`, `r_bin_dwarf_parse_attr_value` | `NULL_RETURNS` | right: unchecked allocation |
| rdesktop `mcs_send_dpu`; FreeRDP `sspi_ContextBufferAllocTableNew`; gpac `gf_odf_hevc_cfg_read_bs`, `gf_odf_tx3g_read`, `swf_parse_styles`, `gf_m4v_rewrite_par` | `NULL_RETURNS` | right: unchecked allocation |
| FFmpeg `avcodec_open2`; LibRaw `tiff_head`; htmldoc `pdf_start_object` | `NULL_RETURNS` | right: the library call or lookup may fail |
| vim `put_setstring`, `ExpandSettingSubtract`, `stropt_get_newval`, `do_set_option_bool`, `do_set_option_string` | `NULL_RETURNS` | wrong: null only for a hidden option or by a "cannot happen" `return NULL` |
| FFmpeg `get_frag_time` | `NULL_RETURNS` | unclear: depends on an invariant of the index |
| leptonica `makeRGBToIndexTables`, `pixFixedOctcubeQuant256`; OpenSC `authentic_manage_sdo_encode_prvkey`, `authentic_update_blob`, `authentic_sm_get_wrapped_apdu` | `LEAK` | right: lost when a later allocation or step fails |
| FFmpeg `mxf_read_local_tags`; radare2 `__ne_get_resources` | `LEAK` | right |
| FFmpeg `mxf_add_umid_metadata`, `mxf_read_identification_metadata` | `LEAK` | wrong: `av_dict_set` takes the string (fixed) |
| radare2 `r_cmd_alias_set_raw` | `LEAK` | wrong: the block goes into a hash table inside a struct |
| radare2 `r_bin_wasm_get_sections` | `LEAK` | unclear |
| krb5 `free_berdata` | `DOUBLE_FREE` | wrong: the element type does not parse |

### Sizes and lengths (T-96)

New rules: a member counting another member's elements sizes it (from the
allocations of the file); a signed index converted from an unsigned value that was
read, checked only from above; a loop that only the data it reads stops; a copy
into a fixed array by a length from the copied data, or tested against the size
on another path. Also fixed: after a shift the amount was in range, a mask
covering a value keeps it, a counter stepped by one is bounded by its loop test.

SecVulEval tune, before and after T-96: fixes found 6 → 7 of 387, fixed versions
with a report 12 → 12. The new find is gpac `diST_box_read` (CVE-2022-1441: bytes
read into `str[1024]` until a NUL, with no limit). The two reports naming
CVE-2021-30014 in `gf_avc_read_pps_bs_internal` count as "near": they are on the
uses, 3 and 5 lines below the changed checks. LLM4Security tune: no report changed.
Run time (best of 7, the two builds alternating, shared machine): cJSON
284 → 271 ms, zlib 1917 → 2170 ms (1.13x).

The new reports on real code are fewer than 40, so all were judged (distinct
function and message; cJSON has none, zlib lost two wrong ones):

| project, function | report | verdict and reason |
|---|---|---|
| file `do_bid_note` | `descsz` not limited on this path, 20 bytes | right: `||` for `&&` |
| gpac `diST_box_read` | index past 1024 | right: only the data ends the loop |
| gpac `gf_avc_read_pps_bs_internal` | `pps_id` can be negative | right: exp-golomb read, only `>= 255` tested |
| gpac `gf_avc_read_pps_bs_internal` | `sps_id` can be negative | right: the same |
| gpac `avc_parse_slice` | `pps_id` can be negative | right: only `> 255` tested |
| gpac `svc_parse_slice` | `pps_id` can be negative | right: the same |
| gpac `hevc_parse_slice_segment` | `pps_id` can be negative | right: only `>= 64` tested |
| gpac `xml_sax_parse_attribute` | `buffer + att_name_start - 1` reaches byte -1 | wrong: the index is set on every way there unless `current_pos > line_size` |
| libarchive `read_SubStreamsInfo` | `*usizes++` reaches byte 8 of 0 | wrong: with `unpack_streams == 0` no folder has a stream to store |

Seven of nine are right, a small sample from three projects. The last
two rows are the only reports from the member sizes: both come from the new
pairing and both are wrong, so on this code that rule has not paid yet. The
libarchive one replaces an earlier wrong report on the same line ("byte 16 of
8"). The case in the subset that needs member sizes (FreeRDP `glyph_cache_put`)
keeps its block in an array element at an unknown index, which the path engine
does not follow.

Not done: invariants of the values a member holds; arrays inside records with a
count member; globals; a comparison of reads against the end pointer or length
parameter of a buffer (the tcpdump shape); globals overwritten by a new block;
objects freed without the members their release function frees; `memset` of a new
block not read back; `i + len <= MAX` with `j < len`.

### Reads past what was checked (T-96, second part)

New: a forward analysis of each function follows pointers by constant steps and
notes what its checks cover (end pointers, captured-length macros by their
expansion, byte counts paired with a byte pointer); a read beyond that is
reported, unless some check of that pointer has an unknown extent. Member sizes
now report only in a program read whole with no other writer of either member.

Against e47ae21: SecVulEval tune 6 → 9 of 387 (gpac `diST_box_read`, as before;
tcpdump `ikev2_ID_print` and `ikev2_ke_print`, CVE-2017-13690: the generic
header is checked and the longer payload read), fixed versions with a report
12 → 13. CASTLE unchanged, Juliet tune 74.3% → 74.4% (31 clean hits), cJSON 1,
zlib 131 → 129, run time cJSON 1.02x, zlib 1.04x.

Judged, one line per function (15 new, all right):

| function | why it is right |
|---|---|
| FFmpeg `kempf_decode_tile` | `src_size >= 2` checked, then 3 more bytes copied after the first |
| tcpdump `ikev2_ID_print`, `ikev2_ke_print`, `ikev2_auth_print` | 4-byte header checked, 8 bytes read |
| tcpdump `isis_print_extd_ip_reach` | one byte checked, status and prefix length both read |
| tcpdump `lldp_private_8023_print` | `tlv_len >= 4` checked, MTU case reads bytes 4 and 5 |
| tcpdump `l2tp_result_code_print` | `length > 2` checked, a 2-byte error code read at 2 |
| tcpdump `decode_multicast_vpn` | the route distinguisher checked, the AS number after it read |
| file `do_bid_note`, gpac `diST_box_read`, five `pps_id`/`sps_id` | as in the table above |

A first version was wrong four times in twelve: a `void*` context or a count of
elements taken as a number of bytes, `p + 1 < end` taken to hold one byte, and a
captured length computed from the end pointer not followed. All four are fixed
and tested.

Not done: a check that follows the read (`ikev1_attr_print`), a length parameter
that guards only some reads (`isis_print_id`), extents that are not constant,
and the values a member can hold (point 4, skipped).

### Reads past the end of the input (T-101)

Three more kinds of evidence in the same analysis (`checked_bytes.cpp`,
`FORWARD_BUFFER_OVERFLOW`, CWE-125). Each needs the function itself to show that
the end matters.

- **A count named by a check.** `p + n <= end`, also as a captured-length macro,
  says that `n` counts the bytes of `p`. A later test such as `n < 20` then says
  how many are there, and a read past that is reported. Before, such a buffer was
  left alone. With no test of `n` it still is.
- **Read first, checked afterwards.** The second byte or a later one is read
  before any check, and an `if` then checks those bytes. Only `<`, `<=`, `>`, `>=`
  count: not a dispatch on `len == 8`, not a loop condition, and not for a pointer
  made by a step of unknown size.
- **Read after the loop.** `while (p < end && *p != x) p++;` and then `*p` with no
  test of the end. Only `unsigned char` data, and only a bound that is a pointer
  named like an end of a buffer.

Against 7b0db2f (tune half): SecVulEval 9 → 12 of 387 found (libmobi
`mobi_find_attrvalue` and `mobi_search_links_kf7`, CVE-2022-1907; tcpdump
`bgp_attr_print`, CVE-2017-13046), 2 → 3 more in the function (`ikev1_id_print`,
7 lines below the changed check), fixed versions with a report 13 → 14 (radare2
`consume_init_expr`: the fixed function still reads `buf[i]` after its loop),
reports 7,364 → 7,392. The holdout half is unchanged (7 of 418, 5 fixed versions).
CASTLE and Juliet (4,000) are unchanged, cJSON stays at 1 report and zlib at 128.
Best of 5 runs on a shared machine: cJSON 219 → 227 ms, zlib 1224 → 1296 ms.

Judged, every new report. On the SecVulEval tune functions there are only 7, so
the other `.c` files beside them (5,746, read from the clones, none that a case
names) were analysed with both builds; they add 3. **9 right, 1 unclear, 0 wrong**,
a small sample, mostly from tcpdump.

| project, function | verdict and reason |
|---|---|
| libmobi `mobi_find_attrvalue`, `mobi_search_links_kf7` | right: `*data` after `data <= data_end` ended the loop |
| radare2 `consume_init_expr` | right: `buf[i]` with `buf + i` at `max` |
| tcpdump `bgp_attr_print` | right: two bytes read before the check of five |
| tcpdump `ikev1_id_print` | right: `len < 20` tested, 32 bytes read |
| tcpdump `l2tp_q931_cc_print`, `l2tp_ppp_discon_cc_print` | right: read before `length` is looked at |
| tcpdump `print_metailv`, `stp_print_mstp_bpdu` | right: read before the captured-length check |
| FFmpeg `check_pes` | unclear: `*p` may be at `end`; probe buffers are padded |

Tried and dropped, with what they reported:

- a late check from `==` or `!=`: three tcpdump MPTCP printers, whose caller had
  checked the three bytes (wrong);
- a late check from a loop condition: zlib `deflate_rle` (wrong);
- a late check of a pointer picked from a table already checked as a whole:
  binutils `pex64_xdata_print_uwd_codes` (wrong);
- `p < start + length` as an end, `length` being paired with `start`: no new find.

The first version also kept the late reads in what decides whether the analysis
has converged. Large functions then ran out of their budget and lost all their
reports silently; only the sibling files showed it (two reports gone, 23 fewer in
total). The late reads are now carried along without being compared.

Not done: a check of a variable extent after the read (`if (ep < p + totlen)`,
tcpdump `ikev1_attrmap_print`), which looks like a correct record walker whose
caller checked the header; a length that guards some reads and not others
(`mp_dss_print`, `isis_print_id`, radare2 `get_debug_info`); a function with no
check of the end at all (`isakmp_rfc3948_print`); a length the function changed
before using it as the end (`olsr_print`); a length kept in a member beside the
buffer (nDPI `payload_packet_len`).

### Indexes and range checks (T-102)

Reported (`checkers/index_checks.cpp`; conditions are read from the source
order and nesting, not from paths, and one that may exclude the case keeps the
rule quiet):

| rule | checker | integrity |
|---|---|---|
| `s[strlen(s) - 1]`, also through `n = strlen(s)`: `s` read by `fgets`/`read`/`getline`, from `getenv` or an argument of `main` | `BACKWARD_BUFFER_OVERFLOW` | 3 |
| the same of a parameter: the caller may pass `""` | `BACKWARD_BUFFER_OVERFLOW` | 2 |
| `p[n - 1]` with `n` decoded from data (bytes shifted together, byte order calls, `atoi`, loads through a cast, one byte) and nothing excluding 0 | `BACKWARD_BUFFER_OVERFLOW` | 3 |
| used, then tested: `p[s - 1] == c && s > 0`, `x = t[i]; if (i < 0) return;` | `BACKWARD_BUFFER_OVERFLOW` | 3 |
| the same at the end: `b[i] && i < 8` of `char b[8]`, `a[i] != 7 && i < n` of an `int` array | `FORWARD_BUFFER_OVERFLOW` | 3 |
| `if (off + n > len)`: an unsigned sum of the width of a value decoded from data, which nothing limits | `INTEGER_OVERFLOW` | 3 |
| a range check that cannot reject (`i < 0 && i > 9`) of a value then used as index or copy size | `TAUTOLOGICAL_EXPR`, now also CWE-129 | 3 |

Deliberately silent: a string that any condition looks into, that something may
have written, or that is a member or the result of an unknown call; a string or
a list of pointers read up to its terminator (`s[i] && i < max`).

SecVulEval tune, against `7b0db2f`: fixes found 9 → 15 of 387 (tcpdump
`get_next_file`, vim `yank_copy_line`, file `do_bid_note`, FFmpeg
`sdp_parse_fmtp_config_h264`, libarchive `slurp_central_directory`, radare2
`r_bin_ne_get_entrypoints`), fixed versions with a report 13 → 13. CASTLE and
the Juliet sample keep recall and clean hits (Juliet has 7 more reports of
another family; the four on the tune half are true: `buf[atoi(s) - 1]` with
only an upper test), cJSON 1, zlib 128, LLM4Security tune 2 of 18 with no new
report.

SecVulEval holdout, totals only: 7 of 418 found and 5 fixed versions reported,
the same as at `a3863ba` (T-98). The gain is on the half the rules were written
against and has not shown on the other.

Judged: the rules report little on this code, so there is no sample of 20. All
distinct reports on SecVulEval tune functions and 241 source files beside them
were read: 6 of 6 right (the five index finds above and the sum `cd_offset +
cd_size` in libarchive `read_eocd`, which is not the case's function). Two more
came up on the way and were wrong, and the rules were tightened: a sum of two
16-bit fields (FreeRDP `update_read_icon_info`) and an index from a list of
constants in the program (gpac `av1_set_frame_refs`).

Not done: krb5 `krb5_pac_parse` (its file does not parse for lack of headers, so
the sum rule is untested there and has found no case of the suite); an index
from a member of a record read as a whole (radare2 `r_bin_ne_get_relocs`);
pointer forms (`e = s + strlen(s) - 1; *e`); a length from the caller;
`n - k` for `k` above 1.

### Fixed arrays indexed up to a member (T-103)

A pass over the syntax tree (`data_bounds.cpp`, facts from `members.cpp`), so it
also reaches functions the path engine stops in. It reports a subscript of a
fixed array whose index is a member or global, or a counter running up to one,
when the function does not limit it and the file gives one of two reasons:

1. another loop bounded by the same member also stops at the array's size
   (`i < colors && i < 4`), and no `if` or loop here limits the member;
2. the member is set from a read that can give more than the array holds (a
   buffer byte, `get_bits(gb, n)`, `read_u16`, `&m` handed to a reader) and
   nothing in the file tests it.

Integrity 2, CWE-129 with 787 or 125, one report per function and member.

SecVulEval tune, before and after: fixes found 9 → 10 of 387 (LibRaw
`identify_process_dng_fields`, CVE-2020-24870), fixed versions with a report
13 → 14, no report lost, 7397 → 7417 reports. CASTLE, cJSON (1) and zlib (128):
unchanged. Juliet (4,000) was unchanged too, but measured before a last small
cleanup (a loop guard is searched through the whole condition) and not again.
Not measured: SV-COMP and the holdout half of SecVulEval. All new reports (5,
fewer than 20) were judged:

| project, function | report | verdict and reason |
|---|---|---|
| LibRaw `identify_process_dng_fields` | `cc[i]`, `i < colors` | right: the fix of the CVE adds `i < 4` |
| gpac `gf_hevc_read_sps_bs_internal` | `rep_formats[rep_format_idx]`, 16 | right: 8 bits read, never tested |
| gpac `hevc_parse_vps_extension` | 4 elements, `num_output_layer_sets` | right: an exp-golomb number added in |
| gpac `gf_odf_get_text_config` | `compatible_formats[20]` | right: count of 8 bits |
| radare2 `r_bin_dwarf_dump_attr_value` | `dwarf_langs[data]`, 36 | right: a number of the file, unchecked |

Five reports are too few to say how precise the rules are. What was tried on
the tune half and left out, because it did not pay off:

| evidence | reports (unique) | why left out |
|---|---:|---|
| the member is tested against the size somewhere in the file | about 100 | found nothing; the count is tested where it grows |
| read in this function and used without a test | 16 to 38 | mostly wrong: tests in macros, IDs validated by the reader, values that fit |
| a member counter that grows and is never tested | 1 | wrong (bounded by its loop); no find |
| a member with no evidence at all | 108 | as expected, no evidence |
| the whole array's size given to a write that starts inside it | 0 | no find; the radare2 file with it does not parse |

Not done: FreeRDP `update_prepare_order_info` (the value is the caller's
choice), htmldoc `pspdf_prepare_outpages` (a heap array and its global count),
tables indexed by a parameter, indices computed from a member
(`n - 1`, `col + i`), and evidence from other files.

### Releases by declaration, null library results, list walks (T-104)

Reported:

- use after release and double free through a function with no body that is the
  release of an allocator declared in the unit: `void P_free(void*)` (or
  `(void*, file, line)`) next to `P_malloc`, `P_alloc`, `P_realloc`,
  `P_strdup`, ... returning a pointer. A `T**` argument, `&local` and interior
  pointers are left alone;
- `NULL_RETURNS` for more C and POSIX functions (`localtime_r`, `gmtime_r`,
  `getpwnam`, `gethostbyname`, `realpath`, `dlopen`, `wcschr`, ...), and for a
  possibly null result passed to a library function that reads it (`strftime`,
  `strtol`, `strcasecmp`, `fopen`, `sscanf`, `puts`, ...);
- `FORWARD_NULL` for a walk that leaves a list (integrity 2): the head is tested,
  the loop condition reads the next element without the test, and neither the
  condition nor the body tests the pointer or the link.

What the release rule was measured on, and why it needs the allocator:

| definitions in tune trees | release the argument |
|---|---|
| `x_free(T*)` (48) | about 70%: the others release only what `T` holds |
| `x_free(void*)` | nearly all, but `op_attr_bignum_free` releases what `*attr` holds |

The first version trusted the name and `void*`. It made 70 `USE_AFTER_FREE` and 12
`DOUBLE_FREE` reports, and those read were wrong: `av_opt_free(void*)` releases
the options stored in a structure (FFmpeg is checked out in part, so its body was
not among the measured ones). Its partner `av_opt_malloc` does not exist. A
second cause was `mutt_mem_free(void*)`, which is given a `T**` and releases
`*argument`. The price: a project whose allocator has another name (vim: `alloc`,
`vim_strsave`) gets nothing without `--models`.

SecVulEval tune, before (`d657258`) and after: fixes found 9 → 11 of 387 (gpac
`gf_odf_vvc_cfg_read_bs`, mruby `mrb_class_real`; tcpdump `zep_print_ts` is
reported too, but the suite files it as CWE-787, so it does not count), fixed versions with a report 13 → 13, reports 7397 → 7404.
cJSON 1 and zlib 128, unchanged. CASTLE (65.6% / 55.8%, clean 0/43, 2/57), Juliet
4,000 (86.7% / 81.8%, 26/1935, 47/2065) and SV-COMP (61/604, 64/1396) were
unchanged with the first version and **were not measured again** after the
release rule was narrowed.

All new reports of the final version on SecVulEval tune code were judged (distinct
function and message; fewer than 20):

| report | verdict |
|---|---|
| gpac `gf_odf_vvc_cfg_read_bs`, mruby `mrb_class_real`, tcpdump `zep_print_ts` | right: the fixed vulnerabilities |
| vim `u_add_time` (`localtime` of a time from the undo file) | right |
| nDPI `parseOptions` (unchecked `strdup` passed to `fopen`) | right; glibc would not crash |
| nDPI `printFlow` (two), `printResults`; FFmpeg `rtsp_reply_header`; libvncserver `rfbProcessFileTransfer` | right by the standard, hardly possible: the times are current, from a file system or of a narrow range |
| ImageMagick6 `OrderedPosterizeImageChannel` | wrong: the same `strchr` succeeded before |

Lost: one `FORWARD_BUFFER_OVERFLOW` in gpac `AVI_close` (4 copies over commits and
fixed versions; an inner loop reuses the index `j` of the outer one, so the report
was right). Once `gf_free` is a release, the call no longer makes the path engine
read members afresh. The same code with plain `free` is not reported by the
baseline either, so this is how the engine treats every known release. It was not
followed further.

Left out: the buffer one element short. In the two examples (ImageMagick
`format8BIM`, `ReadWPGImage`) no write past the block is in the function; the
over-read is in a callee. Only 3 tune fixes add `+ 1` to an allocation. Also left
out: releases by a typed `x_free(T*)`. The other `CWE-416/415/476/401` misses of
the tune half showed no further cause that is general and frequent.

### Sizes of buffers held in members, and sizes known as a symbol (T-109)

- **Member pairs in libraries.** `o->data = calloc(o->n, sizeof *o->data)` now sizes
  `o->data` in any unit, not only in a whole program (integrity 2: other units may
  write either member). For a record picked by an unknown index (`a[id].data`),
  the count keeps one value per spelling, so `if (i > a[id].n) return;` still holds
  at the access.
- **`i < n` with a block of `n`.** `b[i + 1]`, `*(unsigned *)(b + i)`: reported when
  the comparisons leave the largest index past the end. Not where the index moves in
  steps other than one (sizes are then usually multiples of the step), unless the
  size is input.
- **A size that can be small.** A fixed access (`p[3]`, a 16 byte `memcpy`) of a
  block sized by input that nobody tested for a minimum, or by `n + k` where only a
  small `n` was ruled out. Not in loops.
- **Narrowed sizes.** `uint16_t count = number * 2;` used for the allocation, with an
  index bounded by `number`.

Left out: pairs learnt from guards (`i < o->n` next to `o->data[i]`) without an
allocation, and capacity after `realloc` (`li[level]` after a fixed growth step):
both cannot tell an append at index `n` from the mistake. The size rule first also
took `size > 0` as "can be small"; all the reports this added on real code were
wrong, so it needs the added constant or input.

### Null arguments, unit evidence and owners (T-111)

- A null pointer given to a `mem*`/`str*` function is reported, also through a
  parameter, unless a count argument may be 0.
- A function without a body whose result the unit tests at two of three calls or
  more may return null (`NULL_RETURNS`).
- A function pointer member that most callers test before calling it may be null
  where a caller does not.
- A function that can report failure, and reports success with an untested
  allocation left in a member or `*out`, is reported.

SecVulEval, tune half, before -> after:

| part | found | near | clean hit | FDR |
|---|---|---|---|---|
| make (208) | 13 -> 14 | 2 -> 3 | 13 -> 15 | 60.0% -> 60.5% |
| check (179) | 8 -> 8 | 1 -> 1 | 2 -> 2 | 42.9% -> 42.9% |

cJSON 1 and zlib 128 reports, unchanged. The find is the untested
`gf_filter_pid_get_property` result; the near find is the untested
`codec->close`. Both new clean hits are untested results that are also in the
fixed version. Nothing was found in "check", so this shows no gain on unseen
code.

Judged samples of the new reports (part make, by reading the code): results the
unit usually tests, about 11 of 14 right; untested allocations left with the
caller, 4 of 4; callbacks, 1 of 2 distinct sites; leaks of paired allocators,
about 6 of 10. New null arguments were too few on this code to judge.

Taken out at the merge: leaks of blocks from an allocator known only by its name
next to an `x_free` (`x_malloc`, `x_strdup`, ...). About 77 more reports, four of
ten wrong, and no find.

Tried and dropped: taking size and null from the paired allocator, and modelling
`x_realloc`, added over 1,000 reports on the tune half (524 of them buffer
reports in one project) and clean hits, but no find. Marking the block never null
instead made every ordinary `if (!p)` a dead check.

Not built: `free` of a pointer owned on one path and borrowed on another (one
analysed case). A callee that frees on one path and says so by its result was
already followed. An unchecked `scanf` is already reported where it is.

Known gap: an allocation stored in a member is forgotten at the next call to
unknown code, so `vp3_decode_frame` (the analysed case) stays silent.

### Readers of the program and offsets from input (T-107)

Input used to arrive only through a fixed list of library readers: the same
program with `fread` was reported and with its own reader was silent.

- **Readers without a body** are told by declaration and name: a verb or a
  byte order with a width (`read_u16(s)`, `rb32(s)`, `get_bits(g, 3)`), a
  value returned through a pointer, and `read`/`recv` with a byte buffer and
  a count. A width narrower than the result type stays with the value.
- **Numbers put together from bytes** of a buffer the function was given (or
  one holding input): `p[0] << 8 | p[1]`, `*(uint32_t *)(p + 4)`,
  `memcpy(&n, p, 4)`.
- Input of these two kinds is *guessed*: it does not feed the overflow,
  truncation, loop-bound, allocation-size or moved-pointer reports, and a
  guessed limit still limits.
- **Offsets** from a known source are followed through `t + o`, `q += o`,
  `&t[o]` and a copy's source; a test of the moved pointer limits the offset.
- An unsigned number from input is negative once signed, however it arrived;
  the program's own readers feed the member facts of T-103.
- Tried and left out: an input length compared with nothing as the source
  length of a copy (no report on the tuning cases), or beside a buffer in a
  call of a function without a body (21 reports, no finds).

## The subset

`tools/bench/truth/secvuleval.jsonl` (805 cases, 529 CVEs, 39 projects) and
`llm4security.jsonl` (29 cases, 19 projects): project, fix commit, file, function
(or line), changed lines of the vulnerable revision, CWE, CVE. No source text.
The split is by project and file.

Choice (`select_realworld.py`): vulnerable SecVulEval functions with a fixed
counterpart, a CWE of 476, 119–122, 125, 787, 415, 416, 401, 190, 369, 457 or
908, in a C/C++ file of a project with a build recipe; at most 45 CVEs per
project and 4 functions per CVE. LLM4Security: every non-kernel entry with a file
and line. `fetch_realworld.py` then dropped what it could not fetch or locate.

It is not a random sample: Linux, Chrome, Android, TensorFlow, php-src and others
are absent, and results do not extend to them.

### Left out

- **SecVulEval**: Linux (1,204 CVEs in these families), Chrome, Android,
  TensorFlow, php-src, hhvm and projects without a recipe. 11 candidates were
  lost in fetching: 1 commit not available, 3 functions not located, 7 unchanged
  by the fix.
- **LLM4Security, kernel** (226 entries in `cwe_*_linux.json`, 167 in
  `reposvul_vulnerabilities.json`, 26 in `vulnerabilities.json`; the lists
  overlap). Probe: a 5.19 tree was fetched and `make allmodconfig prepare` ran
  after unpacking `libelf-dev`, but the first file tried
  (`pxa3xx-gcu.c`) belongs to an ARM-only driver and does not build for x86. It
  needs a config per architecture and option and one prepared tree (1.6 GB) per
  commit, over many kernel and compiler generations. Not attempted further.
- **LLM4Security, non-kernel**: 3 of 32 locations (no function around the line in
  FFmpeg `formats.c`; the fix does not change the function in ImageMagick
  `effect.c` and optee_os `ree_fs_ta.c`).
- **LLM4Security, `real_world/c_projects.json`**: whole-project scans (ImageMagick,
  vim, gpac, bitlbee, Linux directories) with no list of defects, so there is
  nothing to judge against.

### Known weaknesses of the compile arguments

One to three revisions of each project are configured and their generated headers
are copied to the nearest revisions by date, so options may differ from a real
build. Parts of krb5, FreeRDP and openssl still lack headers
(`configure` or cmake fails or the layout moved). This lowers "parses" but only
3 tune and 9 holdout vulnerable functions contain an error.

## Commands

No root is needed. The packages unpacked with `apt-get download` + `dpkg -x`:
autoconf automake autotools-dev libtool m4 autoconf-archive pkg-config cmake
cmake-data libarchive13 librhash0 libjsoncpp25 libuv1 flex bison libfl-dev
libsigsegv2 gettext autopoint xsltproc, and the `-dev` packages of pcap (with
libpcap0.8), pcsclite, zlib, bz2, lzma, xml2, ssl, ncurses, png, jpeg-turbo8,
freetype, ev, pcre3, event, curl, sodium, mbedtls, c-ares, uuid, icu, x11, xt,
xext.

```bash
W=~/kagami-bench/t87            # work directory; packages unpacked into $W/sys
. tools/bench/realworld-env.sh $W/sys
for s in secvuleval llm4security; do
  python3 tools/bench/fetch_realworld.py tools/bench/truth/$s.jsonl \
      --work $W --root $W/$s --sysroot $W/sys --jobs 4     # about 4 GB of clones
  python3 tools/bench/kbench.py prepare $s --root $W/$s
  python3 tools/bench/kbench.py run --root $W/$s --kagami <release>/bin/kagami \
      --out $W/out/$s --batch 1 --jobs 4 --timeout 120
  python3 tools/bench/kbench.py score --root $W/$s --out $W/out/$s
done
```

`--batch 1` is required: a case and its fixed counterpart define the same symbols
and must not share a snapshot.

The candidate lists are remade on a machine with `pyarrow`:
`python tools/bench/select_realworld.py secvuleval <parquet> out.jsonl`.

## Cases read

Tune half. `project/commit` and function.

**untrusted length or index** (14)

- `radare2/605785b65dd3/libr/anal/p/anal_cris.c:analop`
- `htmldoc/f12b9666e582/htmldoc/image.cxx:image_load_bmp`
- `radare2/c6d0076c9248/libr/bin/format/elf/elf.c:store_versioninfo_gnu_verneed`
- `tcpdump/cc4a7391c616/print-l2tp.c:l2tp_accm_print`
- `FFmpeg/a5d25faa3f4b/ffserver.c:http_receive_data`
- `FreeRDP/cd1da25a8735/libfreerdp/codec/nsc.c:nsc_rle_decode`
- `tcpdump/3b36ec4e713d/print-vqp.c:vqp_print`
- `yara/83d799804648/libyara/re.c:yr_re_fast_exec`
- `htmldoc/0ddab26a542c/htmldoc/ps-pdf.cxx:parse_table`
- `tcpdump/9be4e0b5938b/print-802_15_4.c:ieee802_15_4_if_print`
- `ImageMagick/a7bb158b7bed/MagickCore/profile.c:SyncExifProfile`
- `tcpdump/a77ff09c4656/print-lldp.c:lldp_mgmt_addr_tlv_print`
- `yara/992480c30f75/libyara/re.c:yr_re_fast_exec`
- `tcpdump/1dcd10aceabb/print-isoclns.c:isoclns_print`

**nothing wrong locally** (14)

- `mujs/edb50ad66f76/jsobject.c:ToPropertyDescriptor`
- `FFmpeg/2080bc337179/libavcodec/utils.c:avcodec_align_dimensions2`
- `libtiff/739dcd28a061/libtiff/tif_dirwrite.c:TIFFWriteDirectorySec`
- `vim/85b6747abc15/src/ex_getln.c:init_ccline`
- `vim/f6d39c31d217/src/mbyte.c:latin_ptr2len`
- `FFmpeg/6b5d3fb26fb4/libavcodec/webp.c:vp8_lossy_decode_frame`
- `gpac/b1042c3eefca/src/media_tools/avilib.c:AVI_read_frame`
- `FFmpeg/bab0716c7f47/libavformat/mxfdec.c:mxf_parse_structural_metadata`
- `vim/96b9bf8f74af/src/ex_eval.c:ex_finally`
- `FFmpeg/8bb11c3ca77b/libavcodec/jpeg2000dec.c:get_siz`
- `leptonica/5ee24b398bb6/src/colorquant1.c:pixFewColorsOctcubeQuantMixed`
- `yara/3119b232c9c4/libyara/re_lexer.c:read_escaped_char`
- `optee_os/e2ec831cb07e/core/crypto/crypto.c:crypto_bignum_free`
- `cJSON/cdc35ebf88c5/cJSON.c:cJSON_AddItemToObject@1793`

**field or other-object sizes** (9)

- `file/1859fdb4e67c/src/cdf.c:cdf_read_short_sector`
- `FreeRDP/d1112c279bd1/libfreerdp/codec/nsc.c:nsc_decode`
- `file/1aec04dbf8a2/src/cdf.c:cdf_read_short_sector_chain`
- `FreeRDP/c0fd449ec087/libfreerdp/cache/glyph.c:glyph_cache_put`
- `krb5/f0c094a1b745/src/lib/krb5/krb/bld_princ.c:build_principal_va`
- `FreeRDP/9301bfe730c6/libfreerdp/core/rdp.c:rdp_read_flow_control_pdu`
- `ImageMagick/3007531bfd32/coders/sun.c:*ReadSUNImage`
- `ImageMagick6/5e409ae7a389/magick/statistic.c:AcquirePixelThreadSet`
- `Bento4/f7ba0dca6228/Source/C++/Core/Ap4Sample.cpp:ReadData@147`

**project allocator or release wrapper** (7)

- `OpenSC/5835f0d4f6c0/src/pkcs15init/pkcs15-authentic.c:authentic_emu_update_tokeninfo`
- `ImageMagick/875044bb78e5/MagickCore/morphology.c:ExpandMirrorKernelInfo@2337`
- `binutils-gdb/0ebc886149c2/binutils/stabs.c:stab_demangle_v3_arg@5470`
- `FFmpeg/c6e1966c1a1a/libavcodec/ass_split.c:ass_split_section@283`
- `binutils-gdb/8a24927bc8db/binutils/stabs.c:parse_stab_struct_fields@2370`
- `optee_os/fe45728c5a33/core/tee/tee_fs_rpc.c:tee_fs_rpc_opendir@379`
- `binutils-gdb/0d02e70b197c/binutils/prdbg.c:pr_function_type@745`

**other effect of a callee** (7)

- `FreeRDP/7d58aac24fe2/libfreerdp/core/rdp.c:rdp_decrypt`
- `radare2/18d1d064bf59/libr/bin/format/ne/ne.c:r_bin_ne_get_symbols`
- `vim/b62dc5e7825b/src/buffer.c:buflist_findpat`
- `libmobi/c0699c8693c4/tools/common.c:print_summary`
- `coturn/13082beae8e8/src/server/ns_turn_server.c:write_to_peerchannel@4138`
- `shadowsocks-libev/32f52dabf99b/src/server.c:remote_recv_cb@1214`
- `coturn/2edc14a19388/src/server/ns_turn_server.c:write_client_connection@4297`

**library API not modelled** (7)

- `neomutt/6296f7153f0c/newsrc.c:nntp_add_group`
- `ImageMagick/07eebcd72f45/MagickCore/locale.c:LocaleUppercase`
- `vim/a63ad78ed31e/src/gui_x11.c:gui_x11_create_blank_mouse`
- `FFmpeg/0c4137bcb742/libavfilter/af_afftfilt.c:config_input@174`
- `SDL-1.2/d7e00208738a/src/video/x11/SDL_x11yuv.c:X11_CreateYUVOverlay@377`
- `hwloc/ac1f8db9a079/hwloc/topology-linux.c:hwloc_linux_set_tid_cpubind@880`
- `vim/a63ad78ed31e/src/gui_x11.c:gui_x11_create_blank_mouse@2234`

**integer overflow or truncation** (5)

- `WavPack/6f8bb34c2993/cli/wave64.c:ParseWave64HeaderConfig`
- `vim/9198c1f2b1dd/src/ex_getln.c:get_list_range`
- `FFmpeg/2b46ebdbff1d/libavformat/asfdec_o.c:parse_video_info`
- `libvncserver/a6788d1da719/libvncserver/scale.c:rfbScaledScreenUpdateRect`
- `libtiff/4bb584a35f87/libtiff/tif_getimage.c:gtStripSeparate`

**loop or string reasoning** (4)

- `FFmpeg/c42a1388a6d1/libavformat/rtpdec_h264.c:sdp_parse_fmtp_config_h264`
- `libtiff/83a4b92815ea/libtiff/tif_pixarlog.c:horizontalDifference8`
- `cJSON/94df772485c9/cJSON.c:parse_string`
- `radare2/1f37c04f2a76/libr/bin/p/bin_elf.c:process_constructors`

**no translation unit** (1)

- `libsass/0537dd2c55fe/src/permutate.hpp:permutate@27`


## T-108: the order of a check and the use it is for

Tune half of SecVulEval, against the state after T-106. Rules were written from
part `make`; of part `check` only the totals were read.

| | found, make | found, check | clean hit, make / check | reports |
|---|---|---|---|---|
| before | 13/208 | 8/179 | 13 / 2 | 7447 |
| after | 17/208 | 8/179 | 14 / 2 | 7481 |

Abilities (all in FORWARD_BUFFER_OVERFLOW):

- One checked byte counts as a check (`p < end`, `len < 1`, `!len`), unless a
  loop condition makes it: that may stand for the whole stride.
- A helper whose body runs from top to bottom reads through its pointer, not
  only one that is a single `return`.
- The first byte read before the test of whether there is one.
- `memcmp` and other functions that only look do not end the analysis of a
  pointer when they stand in a condition.
- A scan bounded by a count (`left && *p != x`, `i < len && s[i] != x`), then a
  read that does not look at the count.
- A byte read in a condition before the part that bounds the position.
- A loop that only the content stops, where the function shows that it knows the
  end of the bytes.
- `len > 0` and counting up to `len` are no limit of a copy length.
- `s[strlen(s) - 1]` of a literal `""`.

Every new report of part `make` was read (10, in 6 functions): all are right.
There are no more than that, so no larger sample was possible.

Found nothing and left out:

- A test for a variable number of bytes (`k > end - p`) leaving the constant
  checks standing. An older test says that an unknown extent may cover any read
  (`T96Checked/variable_extent`), and the score did not change with the rule.
- A check of the start offset only (`off > size`) followed by an access of
  several bytes: no report on any real code.
- A cursor moved by a variable amount since the last test of the end: not built.

Left as it is: `s[strlen(s) - 1]` of a member (`t->data`) is not looked at, and
the literal form made no new report on real code. A form for strings that the
function tests for being empty elsewhere was taken out at the merge: it reported
code that puts another string there (`if (!*s) s = ".";`).

## T-110: callees cut short, loop equalities, skipped initialisers (2027-01-03)

Engine abilities, no new checker:

- A callee that reaches a state or fork limit is explored to the end of the
  limits. Its result is still unknown to the caller; what is found on the way is
  kept. The steps spent beyond the limit are not taken from later calls.
- A local whose declaration is jumped over (`goto`, a `switch` label) is
  uninitialised where it is read.
- When a loop is generalised, a member that equals a variable the loop never
  assigns keeps its value (`data = c->store;` ... `realloc(c->store, n)`).
- In a function explored only in part, a condition that the statements before it
  decide on their own is still reported. `0 && x` and the like are left out.

| SecVulEval tune | make found / clean hit | check found / clean hit | cJSON | zlib |
|---|---|---|---|---|
| before | 13/208, 13 | 8/179, 2 | 1 | 128 |
| after | 13/208, 13 | 9/179, 3 | 1 | 128 |

Part "make" got 9 new reports before the last filter: 5 right, 4 wrong; the
filter removes 3 of the wrong ones. The one left is a buffer report in a callee
that does not use the callee's own range test.

Tried and left out:

- One pass over callees larger than `calleeBlocks` (120), keeping its findings:
  no case found in either part, one new (right) leak report.
- Functions whose defect lines the engine notes nothing at or after
  (`--engine-log`): 8 missed cases of "make", 4 in functions cut by a limit, 2
  that did not parse completely, 2 with nothing to note. Raising the limits is
  known not to pay, so there is nothing general to change.
