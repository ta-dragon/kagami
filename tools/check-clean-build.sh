#!/usr/bin/env bash
# POSIX counterpart of check-clean-build.ps1: clone the committed HEAD into an
# empty directory and configure, build and test it with the "linux" presets:
# no fetched samples, no leftover build tree (docs/review/0001 R29).
# Uncommitted changes are not checked.
#
#   tools/check-clean-build.sh [-w <work-root>] [-p <parallel>] [-j <test-jobs>] [-k]
set -euo pipefail

work_root=${TMPDIR:-/tmp}
parallel=$(nproc)
test_jobs=4
keep=0
while getopts 'w:p:j:k' opt; do
  case $opt in
    w) work_root=$OPTARG ;;
    p) parallel=$OPTARG ;;
    j) test_jobs=$OPTARG ;;
    k) keep=1 ;;
    *) exit 2 ;;
  esac
done

repo=$(cd "$(dirname "$0")/.." && pwd)
work=$(mktemp -d "$work_root/kc-XXXXXX")
cleanup() {
  if [ "$keep" = 1 ]; then echo "==> kept: $work"; else rm -rf "$work"; fi
}
trap cleanup EXIT

git clone --quiet "$repo" "$work"
cd "$work"
cmake --list-presets
cmake --preset linux
cmake --build --preset linux --parallel "$parallel"
# Tests get their own TMPDIR so concurrent runs cannot collide.
export TMPDIR="$work/build-linux/tmp"
mkdir -p "$TMPDIR"
ctest --preset linux -E sqlite -j "$test_jobs"
echo '==> clean build OK'
