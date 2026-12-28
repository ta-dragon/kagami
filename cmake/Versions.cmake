# The only place that pins third-party versions. CMake includes this file;
# .github/workflows/ci.yml and tools/fetch-samples.ps1 parse the
# `set(NAME "value")` lines, so keep that one-line form.

# LLVM / libclang
set(KAGAMI_LLVM_VERSION "23.1.5")
# clang+llvm-<version>-x86_64-pc-windows-msvc.tar.xz (GitHub release asset)
set(KAGAMI_LLVM_WIN64_SHA256 "62fdada7f6fa2b73856486dfbbdba3d2c1882991621615bcb55c60207611c6d4")

# SQLite (official amalgamation from sqlite.org)
set(KAGAMI_SQLITE_VERSION "3.55.0")
set(KAGAMI_SQLITE_YEAR "2026")
set(KAGAMI_SQLITE_NUMBER "3550000")
set(KAGAMI_SQLITE_SHA256 "c3408626159420e3096ff78825648787eb92e3e1250ecbae1ea096cfeb1fd782")
