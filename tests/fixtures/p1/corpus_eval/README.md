# corpus_eval — independent evaluation corpus (T-78, review finding R06)

Hand-written good/bad cases. Labels come from C/C++ semantics and the checker
definitions in `docs/spec/03-checkers.md`, and were committed before `kagami`
was first run on any of these files.

**Rules**

- Never change a label because of tool output. Change it only when the language
  semantics say it is wrong, in its own commit that explains why.
- Do not tune a checker against `holdout/`. It is for reporting only.
- No scripted variants: a new case needs a new code shape or a new reason.
- All cases of one `family` stay in the same split.

**Limits.** The cases declare the few library functions they need and include
only `stddef.h`, so noise from system headers is not measured. Every case is a
single file. The author is one AI model. A second pass by the same model, judging
shuffled comment-stripped copies without the labels, reviewed every case
(T-78a, `docs/impl/corpus-eval-review.csv`). No human has reviewed any label.

**Sidecar** (`<source>.expected`)

```
# origin: hand-written
# author: <who wrote it>
# reviewer: <who checked it; not empty, pending or the author>
# target: <checker id> positive|negative
# family: <code shape family>
# reason: <why the label is right>
# review-note: <optional: why the label is still debatable>
<checker id> <line>[|<alternative line>...]     # one defect
allow <checker id> <line>                        # overlap: neither TP nor FP
```

**Defect line.** Dereference, use, access or arithmetic: that line. For
OFF_BY_ONE (also as an `allow` overlap) the line with the wrong boundary
expression is accepted too. Double free:
the second release. Leak: the allocation, or the exit that drops the last
pointer. Unused variable or function: the declaration. Dead code: the first
unreachable statement. Dead check: the condition.

`allow` is used only where two checker definitions describe the same fault at
the same place (for example an unchecked `malloc` result is both NULL_RETURNS
and FORWARD_NULL) or where the fault makes the guarded body dead.
