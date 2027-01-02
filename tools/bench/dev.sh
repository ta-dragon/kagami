#!/usr/bin/env bash
# Build a checkout on Linux, test it and score the benchmarks.
#   dev.sh <checkout> <name> [build] [test] [bench] [real] [sec] [sv]   (default: build test bench)
# The suites live in $KAGAMI_BENCH (default ~/kagami-bench); copies, builds and
# results go to $KAGAMI_BENCH/dev/<name>. JOBS (default 4) bounds the parallelism
# of build and test. Benchmarks of all checkouts run one after the other, each
# with BENCH_JOBS (default 12), and results of the same sources are reused.
# SAMPLE: number of Juliet cases (default 4000, about a minute; 12000 for the record).
set -euo pipefail
{ # read as a whole: bash reads a script while it runs, and it may be edited meanwhile
src=$(realpath "$1"); name=$2; shift 2
steps=("$@"); [ ${#steps[@]} -gt 0 ] || steps=(build test bench)
bench=${KAGAMI_BENCH:-$HOME/kagami-bench}; jobs=${JOBS:-4}
dir=$bench/dev/$name; tree=$dir/src; build=$dir/build
[ -f "$bench/env.sh" ] && . "$bench/env.sh"   # PATH and KAGAMI_LLVM_ROOT
export PYTHONDONTWRITEBYTECODE=1
mkdir -p "$tree" "$dir/tmp"
files() { # git ls-files; the .git file of a Windows worktree holds a C:/ path
  local dir
  if [ -f "$src/.git" ] && dir=$(sed -n 's/^gitdir: //p' "$src/.git") && [[ $dir == [A-Za-z]:* ]]; then
    dir=$(wslpath "$dir")
    # ls-files only reads. Never run `git init` or `git config` here: it is the shared repository.
    (cd "$src" && GIT_DIR=$dir GIT_WORK_TREE=$src GIT_OPTIONAL_LOCKS=0 GIT_COMMON_DIR=$(realpath "$dir/../..") \
      git -c safe.directory='*' ls-files -co --exclude-standard -z)
  else
    (cd "$src" && git -c safe.directory='*' ls-files -co --exclude-standard -z)
  fi
}
copy() { # tracked and new files only, unchanged ones keep their time stamp
  # Read the checkout once, in parallel: it may be on a slow Windows mount,
  # where comparing the files in place takes a minute.
  local stage=$dir/stage top
  rm -rf "$stage"; mkdir -p "$stage"
  (cd "$src" && files | sort -zu | while IFS= read -r -d '' f; do [ -e "$f" ] && printf '%s\0' "$f"; done) > "$dir/files"
  # Directories first: parallel copies must not race to create them.
  (cd "$stage" && xargs -0 dirname -z < "$dir/files" | sort -zu | xargs -0 mkdir -p)
  (cd "$src" && xargs -0 -n 100 -P 8 cp --parents -t "$stage" < "$dir/files")
  rsync -a --checksum --no-times "$stage/" "$tree/"
  for top in src tests tools; do # drop files removed from the checkout
    rsync -a --checksum --no-times --delete "$stage/$top/" "$tree/$top/"; done
  rm -rf "$stage"
}
score() { # <suite> <root> <kbench run arguments>: run unless the same sources were scored before
  local suite=$1 root=$2 key cache; shift 2
  key=$(cd "$tree" && { echo "$suite $*"; sha256sum < "$root/cases.jsonl"
    find src cmake CMakeLists.txt tools/bench/kbench.py tools/bench/suites.py -type f -print0 | LC_ALL=C sort -z |
      while IFS= read -r -d '' f; do echo "== $f"; tr -d '\r' < "$f"; done; } | sha256sum | cut -c1-16)
  cache=$bench/dev/cache/$suite-$key.jsonl
  mkdir -p "$dir/$suite" "$bench/dev/cache"
  if [ ! -f "$cache" ]; then # a reused result needs no lock
    exec 9> "$bench/dev/bench.lock"
    flock -n 9 || { echo "$suite: waiting for another benchmark run"; flock 9; }
  fi
  if [ -f "$cache" ]; then
    echo "$suite: same sources were scored before"
    cp "$cache" "$dir/$suite/results.jsonl"
  else
    python3 "$tree/tools/bench/kbench.py" run --root "$root" --kagami "$build/bin/kagami" \
      --out "$dir/$suite" --jobs "${BENCH_JOBS:-12}" "$@"
    cp "$dir/$suite/results.jsonl" "$cache.$$" && mv "$cache.$$" "$cache"
  fi
  exec 9>&-
  python3 "$tree/tools/bench/kbench.py" score --root "$root" --out "$dir/$suite" > "$dir/$suite.txt"
  if [ "$suite" = sec ] || [ "$suite" = sv ]; then grep -E '^(TOTAL|PART)' "$dir/$suite.txt" | head -3
  else grep -E '^\[|^TOTAL' "$dir/$suite.txt"; fi
}
for step in "${steps[@]}"; do
  case $step in
    build)
      copy
      [ -f "$build/build.ninja" ] || cmake -G Ninja -S "$tree" -B "$build" -DCMAKE_BUILD_TYPE=Release > "$dir/configure.log"
      cmake --build "$build" -j "$jobs" > "$dir/build.log" || { grep -E 'error|FAILED' "$dir/build.log" | head -40; exit 1; }
      echo "build ok" ;;
    test)
      TMPDIR=$dir/tmp ctest --test-dir "$build" -E sqlite -j "$jobs" --output-on-failure > "$dir/test.log" || true
      grep -E 'tests passed|\(Failed\)|\(Timeout\)|SEGFAULT' "$dir/test.log" ;;
    bench)
      inc=$bench/sysroot/usr/include
      score castle "$bench/castle" "--arg=-isystem" "--arg=$inc" "--arg=-isystem" "--arg=$inc/x86_64-linux-gnu"
      score juliet "$bench/juliet" --batch 8 --sample "${SAMPLE:-4000}" ;;
    real) # number of reports per checker on real code
      for p in cJSON zlib; do
        [ -d "$bench/real/$p" ] || { echo "no $bench/real/$p"; continue; }
        "$build/bin/kagami" analyze "$bench/real/$p" --no-store --allow-partial --jobs "$jobs" --out "$dir/$p.json" > /dev/null || true
        echo "$p: $(grep -c '"fingerprint"' "$dir/$p.json" || true)"
        grep -oE '"name": "[A-Z_]+"' "$dir/$p.json" | sort | uniq -c | sort -nr
      done ;;
    sec) # tune half only: real vulnerabilities
      score sec "$bench/t87/sec" --batch 1 --split tune --timeout 60 ;;
    sv) # tune half only: the SV-COMP sample
      score sv "$bench/svcomp26" --batch 1 --split tune --timeout 20 --sample 2000 \
        "--arg=-idirafter" "--arg=$bench/inc32" "--arg=-idirafter" "--arg=/usr/include/x86_64-linux-gnu" ;;
    *) echo "unknown step $step" >&2; exit 2 ;;
  esac
done
exit
}
