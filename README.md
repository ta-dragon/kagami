# 鏡 (KAGAMI)

**C/C++ 静的解析ツール** — Parasoft C/C++test と Black Duck Coverity に挑む。

> コードベースをそのまま映し、その奥の欠陥まで照らす。

- **欠陥検出の深さ**(Coverity 級): マルチ TU・ライブラリ境界をまたぐパスセンシティブ解析、関数間要約、テイント追跡
- **標準準拠の広さ**(Parasoft 級): MISRA C/C++、CERT C/C++、AUTOSAR C++14、CWE/OWASP、deviation 運用、監査レポート
- **スタイル/モダナイズ+自動修正**(clang-tidy / cppcheck 級): 未使用・冗長・命名チェック、modernize + fix-it(`kagami fix`)、Library Model、Check Level、diff-aware
- **運用**: CLI + 内蔵 Web ダッシュボード、増分解析、quality gate、CI ファースト

## 実装方針(決定事項)

| 項目 | 決定 |
|---|---|
| 実装言語 | C++20 |
| Frontend | Clang(libclang 埋め込み)+ 自作ミドルエンド(IR/CFG/SSA/呼び出しグラフ) |
| MVP の狙い | Coverity 型の深い欠陥検出 + MISRA/CERT 主要ルール |
| 成果物 | CLI(`kagami`)+ HTML/SARIF/JSON レポート + Web ダッシュボード |

## ドキュメント

| 規格 | 内容 |
|---|---|
| [docs/spec/00-overview.md](docs/spec/00-overview.md) | 概要・競合分析・ゴール・用語 |
| [docs/spec/01-requirements.md](docs/spec/01-requirements.md) | 機能要件(FR)・非機能要件(NFR) |
| [docs/spec/02-architecture.md](docs/spec/02-architecture.md) | アーキテクチャ(Capture / Frontend / ミドルエンド / エンジン / バックエンド) |
| [docs/spec/03-checkers.md](docs/spec/03-checkers.md) | チェッカー カタログ(欠陥・標準・テイント・カスタムルール・メトリクス) |
| [docs/spec/04-interfaces.md](docs/spec/04-interfaces.md) | CLI・設定・レポート形式・SARIF・ダッシュボード API |
| [docs/spec/05-roadmap.md](docs/spec/05-roadmap.md) | Phase 0–4 ロードマップ・ベンチマーク・リスク |
| [docs/spec/06-oss-parity.md](docs/spec/06-oss-parity.md) | OSS Parity: clang-tidy / cppcheck 同等機能(スタイル・fix-it・Library Model・Check level・diff-aware 等) |

## 使い方(構想)

```console
# 1. ビルドを傍受して取り込む
kagami build -- cmake --build build -j 16

# 2. 解析する
kagami analyze --baseline <snap-id> --jobs 16

# 3. レポート / ダッシュボード
kagami report --format html
kagami report --format sarif
kagami serve
```

## ビルド(Linux x64)

```bash
bash tools/fetch-llvm.sh ~/llvm-pinned      # cmake/Versions.cmake の版を取得
export KAGAMI_LLVM_ROOT=~/llvm-pinned
cmake --preset linux
cmake --build --preset linux --parallel
ctest --preset linux -E sqlite
```

必要環境: CMake ≥ 3.26、Ninja、GCC または Clang(C++20)。PowerShell(`pwsh`)がない場合、`Acceptance.BenchSmoke` は登録されない。

## ビルド(Windows)

```console
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DKAGAMI_LLVM_ROOT="C:/Program Files/LLVM"
cmake --build build --config Debug
ctest --test-dir build -C Debug
```

必要環境: CMake ≥ 3.26、Visual Studio 2022(MSVC)、LLVM(libclang)。

```console
kagami parse samples\c_basic.c --cfg     # IR + CFG ダンプ
kagami parse samples\cpp17.cpp --json    # JSON ダンプ
kagami parse samples\external\zlib\deflate.c -Isamples\external\zlib --bench 5
```

### サンプルプロジェクト(外部)

```console
pwsh tools/fetch-samples.ps1   # zlib + cJSON + sqlite amalgamation → samples/external/
```

### Fuzz ハーネス(Phase 0)

```console
# 60 秒セッション(corpus 蓄積 + crash 検出、supervisor/child 方式)
build\tools\fuzz\Debug\kagami_fuzz.exe --fuzz --corpus samples\fuzz --out fuzz-out --time-limit-sec 60
# crash 再現
build\tools\fuzz\Debug\kagami_fuzz.exe --once fuzz-out\crashes\crash-1.cpp
```

詳細は [docs/impl/0002](docs/impl/0002-phase0-fuzz-harness.md)。

## ステータス

- [x] 仕様(Draft 1.0)
- [x] Phase 0: Clang 埋め込み spike — `kagami parse`(libclang C API backend、LLVM 23.1.5)IR/CFG ダンプ、fuzz ハーネス(5 分 14,450 入力 crash 0)、サンプル 5 種(zlib/cJSON/sqlite/自作/壊しコード)完走
- [ ] Phase 1: MVP
- [ ] Phase 2: 関数間・テイント・標準準拠
- [ ] Phase 3: 深掘り
- [ ] Phase 4: 監査・エンタープライズ

詳細は [docs/spec/05-roadmap.md](docs/spec/05-roadmap.md)、frontend 方式の決定は [docs/impl/0001](docs/impl/0001-frontend-backend-libclang-capi.md)、fuzz 設計は [docs/impl/0002](docs/impl/0002-phase0-fuzz-harness.md)、Phase 1 のタスク分割(56 小タスク・テスト先行)は [docs/impl/0003](docs/impl/0003-phase1-task-breakdown.md) を参照。