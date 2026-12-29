#!/usr/bin/env bash
# Download the LLVM release pinned in cmake/Versions.cmake (Linux x64) and unpack
# the parts KAGAMI needs. Use the directory as KAGAMI_LLVM_ROOT.
#
#   tools/fetch-llvm.sh <dest-dir> [downloaded-archive]
set -euo pipefail

dest=${1:?usage: tools/fetch-llvm.sh <dest-dir> [archive]}
archive=${2:-}
pins="$(dirname "$0")/../cmake/Versions.cmake"

pin() {
  local value
  value=$(sed -n "s/^set($1 \"\([^\"]*\)\")\r\?$/\1/p" "$pins")
  [ -n "$value" ] || { echo "$1 not found in $pins" >&2; exit 1; }
  echo "$value"
}

version=$(pin KAGAMI_LLVM_VERSION)
sha256=$(pin KAGAMI_LLVM_LINUX64_SHA256)
name="LLVM-$version-Linux-X64.tar.xz"

if [ -z "$archive" ]; then
  work=$(mktemp -d)
  trap 'rm -rf "$work"' EXIT
  archive="$work/llvm.tar.xz"
  curl -sSfL -o "$archive" \
    "https://github.com/llvm/llvm-project/releases/download/llvmorg-$version/$name"
fi
echo "$sha256  $archive" | sha256sum -c - >/dev/null || { echo "hash mismatch: $name" >&2; exit 1; }

mkdir -p "$dest"
# Only what the build and the format check need.
tar -xf "$archive" -C "$dest" --strip-components=1 --wildcards \
  '*/include/clang-c' '*/lib/libclang.so*' '*/lib/clang' \
  '*/bin/clang' '*/bin/clang-[0-9]*' '*/bin/clang-format'
"$dest/bin/clang" --version
