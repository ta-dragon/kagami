# KAGAMI Phase 1 徹底レビュー:指摘・検出テスト・完了条件

- 対象:`main` の `34393a7`(2026-12-29 時点)。ソース、仕様(docs/spec 00–06)、実装計画、テスト、CI を対象にした。
- 指摘は 34 件。各指摘を「①修正すべきこと」「②検出するテスト」「③完了条件」でまとめた。
- 本レビューではソースも仕様も変更していない。追加したのはこのファイルだけ。

## 1. 結論

**Phase 1 は「完了」とは言えない。Phase 2(関数間・テイント・標準準拠)に入る前に、共通の解析基盤を直すことを勧める。**

部品とその単体テストは揃っている。しかし部品どうしがつながっておらず、製品としての主経路が動いていない。理由は次の 4 つである。

1. **解析結果が保存されない。** `analyze` は DB に書かないので、`report`・`diff`・`triage`・`serve` には扱うデータがない(R01)。
2. **記号実行エンジンが使われていない。** `executeFunction` を呼ぶ checker はなく、各 checker が独自に文を順に走査している。このため、早期 return や if/else という基本的な分岐で誤検出と見逃しが起きる(R02)。
3. **失敗しても成功と報告する。** ヘッダが見つからない TU や構文エラーの TU があっても終了コードは 0 で、gate も通る(R05)。
4. **「検出率 100%・誤検出率 0%」は精度の証拠にならない。** 400 件のコーパスの実体は 38 種類で、正解ラベルは KAGAMI 自身の出力から作られている(R06)。

### 実測した根拠

| 確認したこと | 結果 |
|---|---|
| 既存テスト(`ctest -E sqlite`、Debug) | 534/534 合格 |
| 本書の C++ テスト(複製したリポジトリに追加して実行) | 105 件中 **89 件が失敗**。残る 16 件は現状で合格 |
| cJSON の解析 | 461 件を報告、重複を除くと 327 か所 |
| zlib の解析 | 6,256 件を報告、重複を除くと 1,980 か所。`corecrt_wstdio.h` と `stdio.h` だけで 3,186 件 |
| 新規 clone からの CMake 生成 | 失敗(R29) |

## 2. 本書の使い方

- **確認の区分**:`実行` は実際に動かして再現したもの、`コード` はコードや文書を読んで判断したもの。
- **優先度**:`P0` は Phase 2 着手前に必須。`P1` は Phase 1 を完了と呼ぶために必要。`P2` は品質と保守のための改善。
- **テストの状態**:`RED` は現状で失敗する(=問題を検出できている)。`GREEN` は現状で合格する対照で、修正後も壊してはならない。
- C++ のテストは §3 の共通部と各指摘のコードを順に並べると、1 つの `tests/review_test.cpp` になる。その形でビルドして実行した。
- 全指摘に共通する完了条件は次の 3 つ。各指摘の③では繰り返さない。
  1. 指摘のテストがすべて GREEN になる。
  2. 既存テストがすべて合格する。誤った挙動を期待値にしている既存テストは、理由を残して直す。
  3. `docs/impl/0003` にタスクを追記してから着手し、終わったら Status を更新する(AGENTS.md の規約)。

### 指摘一覧

| ID | 優先度 | 確認 | 指摘 |
|---|---|---|---|
| R01 | P0 | 実行 | 解析結果が DB に保存されず、後続コマンドが何も扱えない |
| R02 | P0 | 実行 | 記号実行エンジンが未接続で、checker が経路を区別しない |
| R03 | P0 | 実行 | CFG の辺が抜け、到達できるコードを DEAD_CODE とする |
| R04 | P0 | 実行 | frontend が式と文の子を捨て、C++ をほとんど解析できない |
| R05 | P0 | 実行 | 解析に失敗した TU があっても成功と報告し、gate も通す |
| R06 | P0 | 実行 | コーパスが精度を測っておらず、「100% / 0%」に根拠がない |
| R07 | P0 | 実行 | 整数をポインタとして扱う |
| R08 | P0 | 実行 | 所有権を渡しただけのメモリをリークとする |
| R09 | P0 | 実行 | NULL を返す関数のモデルが逆になっている |
| R10 | P0 | 実行 | 古い値が残り、同名の別変数も混ざる |
| R11 | P0 | 実行 | 未初期化の検査が、初期化を認識できない |
| R12 | P1 | 実行 | 使われている関数を UNUSED_FUNCTION とする |
| R13 | P0 | 実行 | 整数の幅・符号と値域の計算が誤っている |
| R14 | P1 | 実行 | ヒープのバッファ超過を検出しない |
| R15 | P0 | 実行 | システムヘッダと重複の報告に埋もれ、位置もずれる |
| R16 | P0 | 実行 | fingerprint が欠陥を区別できず、無関係な編集で変わる |
| R17 | P0 | 実行 | DB の構造が、2 回目以降の解析と報告に耐えない |
| R18 | P1 | 実行 | 増分解析が変更を見落とす |
| R19 | P1 | 実行 | triage の履歴が消え、次の snapshot に引き継がれない |
| R20 | P1 | 実行 | suppression が解析に効かない |
| R21 | P1 | 実行 | 設定ファイルが使われず、仕様の例もエラーになる |
| R22 | P0 | 実行 | ビルド情報を解析に使えない |
| R23 | P1 | 実行 | 解析予算が働かず、働けば残りの関数を捨てる |
| R24 | P0 | 実行 | executor 自体が落ち、値も誤る |
| R25 | P1 | 実行 | ダッシュボードに欠陥が表示されない |
| R26 | P0 | 実行 | Windows のパスの扱いで gate を素通りし、日本語名は解析できない |
| R27 | P1 | 実行・コード | CWE・標準規約・重大度の対応が誤っている |
| R28 | P1 | 実行 | serve が別サイトからの更新を受け付け、1 接続で止まる |
| R29 | P0 | 実行 | 新規 clone からビルドできない |
| R30 | P1 | 実行・コード | 性能の受入が、実際の性能を測っていない |
| R31 | P1 | 実行・コード | 仕様どうしが矛盾している |
| R32 | P1 | 実行 | P1 の未実装が「完了」と記録されている |
| R33 | P2 | コード | libclang C API を続けるかどうかの判断基準がない |
| R34 | P2 | 実行 | fuzz が parse までしか通らない |

### 推奨する修正順

Codex(gpt-6.3-astra)にも設計判断を相談した。「checker を 1 つずつ直すより共通基盤が先」という点で、私の判断と一致した。

| 段階 | 内容 | 指摘 | 次へ進む条件 |
|---|---|---|---|
| S0 | 偽の成功を止める。ビルドと CI を再現可能にする | R05、R26、R29 | 壊れた TU で exit 2、新規 clone でビルドが通る |
| S1 | IR と CFG を正しくする | R03、R04 | 三項、短絡、switch、loop、try、lambda の golden test が通る |
| S2 | 宣言 ID をキーにした共通の経路別状態を作る | R02、R10、R13、R23、R24 | 実行不能な経路の除外と、経路間の状態の独立を確認 |
| S3 | NULL・ゼロ除算・リーク・二重解放を先に移し、残りを続ける | R07–R09、R11、R12、R14、R27 | checker 独自の状態追跡をなくす |
| S4 | capture → analyze → DB → diff → gate をつなぐ | R01、R15–R22、R25、R28 | 実 DB の E2E テストが通る |
| S5 | 独立した正解で精度と性能を測り直す | R06、R30–R34 | 測定値で Phase 1 の完了を再判定 |

**Phase 2 の着手条件は S0–S3 と、R06 の独立コーパスの完成とする。** 要約の永続化と baseline には S4 も要る。R06 のコーパス作成は S1 と並行して始めるとよい。

## 3. テストの共通部

`tests/CMakeLists.txt` に次の 2 つを追加する。

```cmake
# add_executable(kagami_tests ...) に review_test.cpp を追加し、定義を 1 つ増やす
target_compile_definitions(kagami_tests PRIVATE KAGAMI_EXE="$<TARGET_FILE:kagami>")
add_dependencies(kagami_tests kagami)
```

`tests/review_test.cpp` の先頭(`_popen` は Windows 用。Linux 対応時は `popen` に切り替える):

```cpp
// tests/review_test.cpp — レビュー指摘の検出テスト。
#include "analysis/corpus.h"
#include "analysis/driver.h"
#include "backend/fingerprint.h"
#include "backend/incremental.h"
#include "backend/snapshot.h"
#include "backend/store.h"
#include "capture/cdb.h"
#include "capture/config.h"
#include "cli/analyze.h"
#include "cli/triage.h"
#include "dashboard/serve.h"
#include "engine/executor.h"
#include "frontend/clang_frontend.h"
#include "ir/ir_dump.h"
#include "midend/cfg.h"
#include "midend/range.h"
#include "report/sarif.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace kagami;
namespace fs = std::filesystem;

namespace {

/// テストごとに独立した一時ディレクトリ。
struct TempDir {
  fs::path root;
  TempDir() {
    static int n = 0;
    const auto* t = ::testing::UnitTest::GetInstance()->current_test_info();
    std::string tag = std::string(t->test_suite_name()) + "_" + t->name();
    std::replace(tag.begin(), tag.end(), '/', '_');
    root = fs::temp_directory_path() / ("kagami_" + tag + "_" + std::to_string(n++));
    fs::remove_all(root);
    fs::create_directories(root);
  }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(root, ec);
  }
  std::string write(const std::string& rel, const std::string& text) const {
    const fs::path p = root / rel;
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
    return p.generic_string();
  }
  std::string path(const std::string& rel) const { return (root / rel).generic_string(); }
};

std::string slurp(const std::string& p) {
  std::ifstream in(p, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), {}};
}

/// 既定の全 checker で 1 ファイルを解析し、そのファイル内の defect だけ返す。
std::vector<analysis::Defect> analyzeSource(const std::string& src, const std::string& ext = "c") {
  TempDir tmp;
  const std::string file = tmp.write("t." + ext, src);
  frontend::ClangFrontend fe;
  frontend::ParseOptions po;
  if (ext != "c")
    po.clangArgs = {"-std=c++20"};
  auto parsed = fe.parse(file, po);
  EXPECT_TRUE(parsed.ok) << parsed.error;
  analysis::CheckerRegistry registry;
  EXPECT_TRUE(cli::registerDefaultCheckers(registry));
  std::vector<analysis::Defect> out;
  for (auto& r : analysis::runAnalysis(parsed.tu, registry).results)
    for (auto& d : r.defects)
      if (fs::path(d.location.file).filename() == fs::path(file).filename())
        out.push_back(d);
  return out;
}

std::string describe(const std::vector<analysis::Defect>& ds) {
  std::string s;
  for (const auto& d : ds)
    s += "  " + d.checker.name + " " + d.function + ":" + std::to_string(d.location.line) + "\n";
  return s.empty() ? "  (none)\n" : s;
}

/// kagami.exe を実行し、終了コードと stdout+stderr を返す。
struct CliRun {
  int code = -1;
  std::string out;
};
CliRun runCli(const std::string& args) {
  CliRun r;
  const std::string cmd = "\"\"" KAGAMI_EXE "\" " + args + " 2>&1\"";
  FILE* p = _popen(cmd.c_str(), "rb");
  if (!p)
    return r;
  char buf[4096];
  while (size_t n = fread(buf, 1, sizeof buf, p))
    r.out.append(buf, n);
  r.code = _pclose(p);
  return r;
}

/// 真理値表の 1 行。checkers は "A|B"(いずれか)または "*"(style 以外の全 checker)。
struct Case {
  const char* name;
  const char* ext;
  const char* checkers;
  bool expected; ///< true = 検出すること / false = 報告しないこと
  const char* src;
};
void PrintTo(const Case& c, std::ostream* os) { *os << c.name; }

class Review : public ::testing::TestWithParam<Case> {};

TEST_P(Review, TruthTable) {
  const Case& c = GetParam();
  const auto defects = analyzeSource(c.src, c.ext);
  const std::string want = std::string("|") + c.checkers + "|";
  const bool hit = std::any_of(defects.begin(), defects.end(), [&](const auto& d) {
    if (want == "|*|")
      return d.checker.id.rfind("KGM-STY-", 0) != 0;
    return want.find("|" + d.checker.name + "|") != std::string::npos;
  });
  EXPECT_EQ(hit, c.expected) << c.src << "\nreported:\n" << describe(defects);
}

#define KAGAMI_REVIEW_CASES(ID, ...)                                                               \
  const Case ID##_cases[] = {__VA_ARGS__};                                                         \
  INSTANTIATE_TEST_SUITE_P(ID, Review, ::testing::ValuesIn(ID##_cases),                            \
                           [](const auto& info) { return std::string(info.param.name); })

} // namespace
```

## 4. 指摘

### R01 [P0] 解析結果が DB に保存されず、後続コマンドが何も扱えない

確認:実行

#### ① 修正すべきこと

`analyze` には `--db` がなく、JSON などのファイルを書くだけで終わる。`createSnapshot` は `backend/snapshot.cpp` で定義されているが、CLI からは呼ばれない。`report`・`snapshot`・`diff`・`triage`・`serve` は既定で空の `:memory:` DB を開く。存在しない snapshot を指定した `report` も `[]` を返して exit 0 になる。`rules set` も「変更した」と表示するが、次の起動では元に戻る。

- `analyze` の最後に、fingerprint の計算、snapshot の作成、defect・位置・イベント・診断・TU の保存を 1 トランザクションで行う。
- 仕様 04 §1 のとおり、全コマンドで同じ既定 DB(`.kagami/`)と `--db` を使う。
- 存在しない ID はエラーにする。`rules set` は保存先を持たせるか、保存されないならエラーにする。

#### ② 検出するテスト

```cpp
TEST(R01, AnalyzePersistsAndEveryCommandSeesTheSnapshot) {
  TempDir t;
  t.write("src/a.c", "int f(void){ int *p=0; return *p; }\n");
  const std::string db = " --db \"" + t.path("k.db") + "\"";
  const auto a = runCli("analyze \"" + t.path("src") + "\" --out \"" + t.path("r.json") + "\"" + db);
  ASSERT_EQ(a.code, 0) << a.out;

  const auto list = runCli("snapshot list" + db);
  EXPECT_NE(list.out.find("snapshots: 1"), std::string::npos) << list.out;
  const auto triage = runCli("triage list" + db);
  EXPECT_NE(triage.out.find("KGM-NUL-001"), std::string::npos) << triage.out;
  const auto rep = runCli("report --format json" + db);
  EXPECT_NE(rep.out.find("KGM-NUL-001"), std::string::npos) << rep.out;
  EXPECT_NE(rep.out.find("a.c"), std::string::npos) << "DB 経由でも位置が残ること: " << rep.out;
}

TEST(R01, UnknownSnapshotIsAnError) {
  TempDir t;
  EXPECT_NE(runCli("report no-such-snapshot --format json --db \"" + t.path("k.db") + "\"").code, 0);
}
```

**実行結果**:RED 2 件。

#### ③ 完了条件

- `analyze` → `snapshot list` → `report` → `triage set` → 再 `analyze` → `diff` が、同じ DB に対する 1 本の CTest で通る。
- 保存の途中で失敗させたとき、snapshot が 1 件も残らない。
- `src/kagami/cli` の外でしか使われない保存 API がない。

---

### R02 [P0] 記号実行エンジンが未接続で、checker が経路を区別しない

確認:実行

#### ① 修正すべきこと

`engine/executor.cpp` の `executeFunction` を呼ぶのは自身とテストだけである。checker は `EngineKind::Symbolic` を名乗るが、実体は文を順に見る独自の走査である。その結果、`if(n) free(p); else free(p);` を High の二重解放とし、片側だけの free によるリークは見逃す。`if(p && *p)` も誤検出する。

既存 executor をつなぐだけでは直らない。heap が全経路で共有され、分岐条件で状態を絞らず、変数を名前で識別しているためである。

- 宣言 ID とメモリ領域 ID をキーにした状態、経路別の heap、条件による絞り込み、合流、予算を持つ共通エンジンを作る。
- checker は「逆参照」「解放」「関数の出口」などのフックだけを実装する。構文だけで判定する lint は対象外。
- 最初に NULL、DIV_BY_ZERO、LEAK、DOUBLE_FREE を移し、結果を確認してから残りを移す。

#### ② 検出するテスト

```cpp
#define FREE_DECL "extern void* malloc(unsigned long long); extern void free(void*); extern int cond(void);\n"
KAGAMI_REVIEW_CASES(
    R02,
    // --- 経路ごとの状態:誤検出してはならない ---
    Case{"free_then_return", "c", "USE_AFTER_FREE|DOUBLE_FREE", false,
         FREE_DECL "void f(void){ int *p=malloc(4); if(!p) return; if(cond()){ free(p); return; } *p=1; free(p); }"},
    Case{"exclusive_free", "c", "DOUBLE_FREE", false,
         FREE_DECL "void f(int n){ void *p=malloc(4); if(n) free(p); else free(p); }"},
    Case{"short_circuit_guard", "c", "FORWARD_NULL|DEREF_AFTER_NULL", false,
         "int f(void){ int *p=0; if(p && *p) return 1; return 0; }"},
    Case{"div_guarded", "c", "DIV_BY_ZERO", false,
         "int f(int x,int z){ if(z==0) return 0; return x/z; }"},
    // --- 経路ごとの状態:見逃してはならない ---
    Case{"null_on_one_path", "c", "FORWARD_NULL|DEREF_AFTER_NULL", true,
         FREE_DECL "int f(int *q){ int *p=q; if(cond()) p=0; return *p; }"},
    Case{"null_branch_deref", "c", "FORWARD_NULL|DEREF_AFTER_NULL", true,
         "int f(int *p){ if(p==0){ return *p; } return 0; }"},
    Case{"leak_early_return", "c", "LEAK", true,
         FREE_DECL "int f(void){ int *p=malloc(4); if(!p) return 1; if(cond()) return 2; free(p); return 0; }"},
    Case{"leak_one_branch", "c", "LEAK", true,
         FREE_DECL "void f(int n){ void *p=malloc(4); if(n) free(p); }"},
    Case{"div_zero_one_path", "c", "DIV_BY_ZERO", true,
         FREE_DECL "int f(int x){ int z=0; if(cond()) z=1; return x/z; }"},
    // --- 対照(現状でも正しい。回帰させないこと) ---
    Case{"control_double_free", "c", "DOUBLE_FREE", true,
         FREE_DECL "void f(void){ void *p=malloc(4); free(p); free(p); }"});

TEST(R02, InfeasiblePathIsPruned) {
  TempDir t;
  frontend::ClangFrontend fe;
  auto parsed = fe.parse(t.write("a.c", "int f(void){ int x=0; if(x) return 1; return 2; }\n"));
  ASSERT_TRUE(parsed.ok);
  auto* fn = ir::findDecl(parsed.tu, "f");
  ASSERT_TRUE(fn);
  auto cfg = midend::buildCfg(fn);
  analysis::AnalysisBudget budget;
  EXPECT_EQ(engine::executeFunction(*cfg, *fn, budget).paths.size(), 1u);
}
```

**実行結果**:RED 8 件、GREEN(対照)3 件:`div_guarded`、`null_branch_deref`、`control_double_free`。

#### ③ 完了条件

- 経路に依存する checker が、変数名をキーにした独自の状態表を持たない(コードレビューで確認)。
- 報告されるイベント列が、原因から問題箇所まで実際に実行できる 1 本の経路になっている。
- 予算や経路数の上限で打ち切ったとき、その関数名が結果に出る。

---

### R03 [P0] CFG の辺が抜け、到達できるコードを DEAD_CODE とする

確認:実行

#### ① 修正すべきこと

`midend/cfg.cpp` に 4 つの誤りがある。

- `buildCompound(..., unsigned cur)` が現在ブロックを値渡しで受け取る。本体の中に `if` や loop があると、最後のブロックから合流先や loop 先頭への辺が張られない。
- 入れ子の `{ }` でも同じ理由で、後続が到達不能になる。
- `default` のない `switch` に、どの case にも一致しないときの辺がない。
- `brkTarget` が loop より switch を優先するため、switch 内の loop の `break` が switch の外へ飛ぶ。

cJSON では 134 件、zlib では 1,204 件の DEAD_CODE が出ており、主因はこれらと考えられる。例外、RAII、noreturn の辺もない(FR-MID-003)。

- ブロック構築関数は「終端ブロック」を返す形にし、`break` と `continue` の行き先は 1 つのスタックで管理する。
- `for` の初期化・条件・更新は、子の位置から推測せず、frontend で役割を付けて渡す。

#### ② 検出するテスト

```cpp
KAGAMI_REVIEW_CASES(
    R03,
    Case{"nested_if_in_for", "c", "DEAD_CODE", false,
         "extern int c(void); extern void x(void);\nvoid f(int n){ for(int i=0;i<n;i++){ if(c()) x(); } x(); }"},
    Case{"nested_block", "c", "DEAD_CODE", false,
         "extern int c(void); extern void x(void);\nvoid f(void){ { if(c()) return; } x(); }"},
    Case{"switch_no_default", "c", "DEAD_CODE", false,
         "int f(int n){ switch(n){ case 1: return 1; } return 0; }"},
    Case{"code_after_return", "c", "DEAD_CODE", true, // 対照
         "extern void x(void);\nint f(void){ return 0; x(); }"});

namespace {
std::set<std::string> reachableLabels(const midend::Cfg& cfg, const std::string& from) {
  std::set<unsigned> seen;
  std::vector<unsigned> work;
  for (const auto& b : cfg.blocks)
    if (b.label == from)
      work.push_back(b.id);
  while (!work.empty()) {
    const unsigned id = work.back();
    work.pop_back();
    if (!seen.insert(id).second)
      continue;
    for (const auto& e : cfg.blocks.at(id).succs)
      work.push_back(e.target);
  }
  std::set<std::string> out;
  for (unsigned id : seen)
    out.insert(cfg.blocks.at(id).label);
  return out;
}
std::unique_ptr<midend::Cfg> cfgOf(ir::TranslationUnit& tu, const char* name) {
  auto* fn = ir::findDecl(tu, name);
  return fn ? midend::buildCfg(fn) : nullptr;
}
} // namespace

TEST(R03, LoopBackEdgeSurvivesNestedIf) {
  TempDir t;
  frontend::ClangFrontend fe;
  auto r = fe.parse(t.write("a.c", "extern int c(void); extern void x(void);\n"
                                   "void f(void){ while(c()){ if(c()) x(); } }\n"));
  auto cfg = cfgOf(r.tu, "f");
  ASSERT_TRUE(cfg);
  EXPECT_TRUE(reachableLabels(*cfg, "after-if").count("while.cond"))
      << midend::dumpCfgText(*cfg);
}

TEST(R03, BreakInLoopInsideSwitchLeavesTheLoopOnly) {
  TempDir t;
  frontend::ClangFrontend fe;
  auto r = fe.parse(t.write("a.c", "extern int c(void); extern void x(void);\n"
                                   "void f(int n){ switch(n){ case 1: while(c()){ if(c()) break; } x(); break; } }\n"));
  auto cfg = cfgOf(r.tu, "f");
  ASSERT_TRUE(cfg);
  EXPECT_TRUE(reachableLabels(*cfg, "then").count("after-while")) << midend::dumpCfgText(*cfg);
}
```

**実行結果**:RED 5 件、GREEN(対照)1 件:`code_after_return`。

#### ③ 完了条件

- `for` の各部を省略した 8 通り、`if` の初期化子付き形式、`do`、`goto`、`switch` のフォールスルーについて CFG の golden test がある。
- cJSON と zlib の DEAD_CODE を全件見直し、正しくないものが 0 件。
- `exit` や `abort` の後が到達不能になり、`try` の本体から各 `catch` への辺がある。

---

### R04 [P0] frontend が式と文の子を捨て、C++ をほとんど解析できない

確認:実行

#### ① 修正すべきこと

`frontend/clang_frontend.cpp` の `default:` は、`UnexposedExpr`/`UnexposedStmt` のときだけ子を取り込む。三項演算子、`new`/`delete`、`try`/`catch`、range-for、lambda の中身は IR に現れない。`NULL` マクロのキャストも null と認識しない。演算子はトークン文字列から切り出しているため、`1 /*ok*/ / d` のようにコメントが入ると解析できない。

- 未対応の種類でも必ず子を取り込み、種類ごとの未対応件数を診断に出す。
- 三項、`new`/`delete`、`try`、range-for、lambda、`nullptr` に専用の IR ノードを作る。
- 演算子は `clang_getCursorBinaryOperatorKind` と `clang_getCursorUnaryOperatorKind` で取得する。
- `sizeof` など評価されない式には印を付け、実行時の欠陥を報告しない。

#### ② 検出するテスト

```cpp
KAGAMI_REVIEW_CASES(
    R04,
    Case{"nullptr_method", "cpp", "FORWARD_NULL|DEREF_AFTER_NULL", true,
         "struct A{ int m(){ int* p=nullptr; return *p; } };"},
    Case{"nullptr_try", "cpp", "FORWARD_NULL|DEREF_AFTER_NULL", true,
         "int f(){ int* p=0; try { return *p; } catch(...) { return 1; } }"},
    Case{"nullptr_lambda", "cpp", "FORWARD_NULL|DEREF_AFTER_NULL", true,
         "int f(){ auto g=[]{ int* p=0; return *p; }; return g(); }"},
    Case{"nullptr_range_for", "cpp", "FORWARD_NULL|DEREF_AFTER_NULL", true,
         "int f(){ int a[2]={1,2}; int* p=0; int s=0; for(int v:a) s+=v+*p; return s; }"},
    Case{"ternary_deref", "c", "FORWARD_NULL|DEREF_AFTER_NULL", true,
         "int f(int c){ int *p=0; return c ? *p : 0; }"},
    Case{"null_macro", "c", "FORWARD_NULL|DEREF_AFTER_NULL", true,
         "#define NULL ((void*)0)\nint f(void){ int *p=NULL; return *p; }"},
    Case{"new_leak", "cpp", "LEAK", true, "void f(){ int* p=new int(1); *p=2; }"},
    Case{"use_after_delete", "cpp", "USE_AFTER_FREE", true,
         "int f(){ int* p=new int(1); delete p; return *p; }"},
    Case{"double_delete", "cpp", "DOUBLE_FREE", true, "void f(){ int* p=new int(1); delete p; delete p; }"},
    Case{"delete_is_a_use", "cpp", "UNUSED_VARIABLE", false, "void f(int* q){ int* p=q; delete p; }"},
    Case{"range_for_is_a_use", "cpp", "UNUSED_VARIABLE", false,
         "int f(){ int a[2]={1,2}; int s=0; for(int v:a) s+=v; return s; }"},
    Case{"commented_operator", "c", "DIV_BY_ZERO", true,
         "int f(void){ int d=0; int x=1 /*ok*/ / d; return x; }"},
    Case{"unevaluated_sizeof", "c", "DIV_BY_ZERO", false,
         "int f(void){ int d=0; int x=(int)sizeof(1/d); return x; }"});
```

**実行結果**:RED 13 件。

#### ③ 完了条件

- cJSON、zlib と C++ のサンプルで、子を捨てたノードが 0 件であることをテストで確認できる。
- 仕様が対象とする C++ 構文ごとに、欠陥あり・なしの組が 1 つ以上ある。

---

### R05 [P0] 解析に失敗した TU があっても成功と報告し、gate も通す

確認:実行

#### ① 修正すべきこと

存在しない `#include` や構文エラーがあっても、`analyze` は警告を出さず exit 0 を返す。`-ferror-limit=1` で Fatal になった TU では「0 functions、gate passed、exit 0」になった。`parse` は Fatal を診断に記録しつつ `ok=true` を返し、`backend/parallel.cpp` は `ok` しか見ていない。CI では、壊れた解析が合格に見える。

- TU の状態を `complete`・`partial`・`failed` で持ち、診断とともに保存・表示する。
- 終了コードは「設定の誤り 3 > TU の失敗 2 > gate 違反 1 > 成功 0」の順に決める。他の TU の解析は続ける(FR-CAP-004 と FR-CI-003 の両立)。
- 失敗 TU があるときの gate は「判定不能」とする。その TU の既存 defect を `fixed` にしない。
- 移行中の現場向けに、明示的な `--allow-partial` を用意する。

#### ② 検出するテスト

```cpp
TEST(R05, BrokenTuIsReportedAndExitCodeIs2) {
  TempDir t;
  t.write("ok.c", "int g(void){ int *p=0; return *p; }\n");
  t.write("bad.c", "#include \"no_such_header.h\"\nint f(void){ return 0; }\n");
  const auto r = runCli("analyze \"" + t.root.generic_string() + "\" --out \"" + t.path("o/r.json") + "\"");
  EXPECT_EQ(r.code, 2) << r.out;
  EXPECT_NE(r.out.find("no_such_header.h"), std::string::npos) << r.out;
  EXPECT_NE(slurp(t.path("o/r.json")).find("KGM-NUL-001"), std::string::npos)
      << "正常な TU の結果は残ること";
}

TEST(R05, GateMustNotPassWhenTheTuFailed) {
  TempDir t;
  t.write("a.c", "int a = ;\nint b = ;\n");
  const auto r = runCli("analyze \"" + t.root.generic_string() + "\" --out \"" + t.path("o/r.json") +
                        "\" --clang-arg -ferror-limit=1 --gate-max-defects 0");
  EXPECT_EQ(r.code, 2) << r.out;
  EXPECT_EQ(r.out.find("gate passed"), std::string::npos) << r.out;
}
```

**実行結果**:RED 2 件。

#### ③ 完了条件

- error 以上の診断がある TU は、JSON・SARIF・HTML・CLI のすべてに、ファイル名と最初の診断が出る。
- FR-CAP-004 の受入条件(壊れた TU 3 種を含むプロジェクト)が CTest になっている。
- `--allow-partial` を付けたときだけ、失敗 TU があっても exit 0 または 1 になる。

---

### R06 [P0] コーパスが精度を測っておらず、「100% / 0%」に根拠がない

確認:実行

#### ① 修正すべきこと

- 400 件は 38 種類のテンプレートの複製で、違いは末尾のコメントと数字だけである。
- T-70 のコミット文に「ラベルは既定 checker の実行結果から作った」とある。検出率が 100% になるのは当然である。
- 正解自体も誤っている。`kgm_1020.c` の `leakBranchGood` は `n<=0` で必ずリークするが、ラベルがない。所有権を返すだけの関数がリークとされた例もある。
- `fp_rate` は「誤報÷全報告」であり、一般には FDR と呼ぶ。偽陽性率(FPR)とは別の値である。

対応:

- 現在の 400 件は「挙動が変わっていないか」を見る回帰テストと位置づけ、精度の根拠から外す。
- Juliet などの公開テスト、実際のバグ修正の前後、ツールの出力を見ずに書いた良否の組で、新しいコーパスを作る。
- テンプレートと出典の単位で開発用と評価用に分け、評価用の結果を見て checker を調整しない。

#### ② 検出するテスト

```cpp
namespace {
std::vector<std::string> corpusFiles() {
  std::vector<std::string> v;
  for (const auto& e : fs::directory_iterator(std::string(KAGAMI_P1_FIXTURES_DIR) + "/corpus"))
    if (e.path().extension() == ".c")
      v.push_back(e.path().generic_string());
  std::sort(v.begin(), v.end());
  return v;
}
} // namespace

TEST(R06, CorpusCasesAreStructurallyUnique) {
  std::set<std::string> unique;
  const auto files = corpusFiles();
  for (const auto& f : files) {
    std::string s = std::regex_replace(slurp(f), std::regex(R"(/\*[^]*?\*/|//[^\n]*)"), "");
    s = std::regex_replace(s, std::regex(R"([0-9]+)"), "N");
    unique.insert(std::regex_replace(s, std::regex(R"(\s+)"), " "));
  }
  EXPECT_GE(unique.size(), 400u) << "files=" << files.size();
}

TEST(R06, LabelsAgreeWithTheIndependentOracle) {
  const auto files = corpusFiles();
  const auto it = std::find_if(files.begin(), files.end(), [](const std::string& f) {
    return fs::path(f).filename() == "kgm_1020.c";
  });
  ASSERT_NE(it, files.end());
  // leakBranchGood: n<=0 で必ずリークする。人が読めば分かる欠陥が正解に入っていること。
  const auto label = analysis::loadExpected(*it);
  std::istringstream in(slurp(*it));
  std::string line;
  int no = 0, alloc = 0;
  bool inFn = false;
  while (std::getline(in, line)) {
    ++no;
    inFn = inFn || line.find("leakBranchGood") != std::string::npos;
    if (inFn && !alloc && line.find("malloc") != std::string::npos)
      alloc = no;
  }
  ASSERT_GT(alloc, 0);
  EXPECT_TRUE(std::any_of(label.expected.begin(), label.expected.end(), [&](const auto& e) {
    return e.checker == "KGM-MEM-001" && e.line == alloc;
  })) << "expected KGM-MEM-001 at line " << alloc;
}
```

**実行結果**:RED 2 件。

#### ③ 完了条件

- 構造の異なるケースが 400 件以上あり、ラベルごとに出典・作成者・確認者が記録されている。
- 評価用だけで集計し、checker ごとの陽性・陰性の件数、Recall、FDR、95% 信頼区間を出力する。分母が 0 なら `N/A` とする。
- 評価用で P1 の目標(Recall 75% 以上、FDR 20% 以下)を満たす。Codex は信頼区間の端で判定する案を推奨した。これは現仕様より厳しいので、採否は仕様で決める。
- AGENTS.md の「100.00% / 0.00%」に、回帰テストの値であることを明記する。

---

### R07 [P0] 整数をポインタとして扱う

確認:実行

#### ① 修正すべきこと

`int i=0; i++` を High の NULL_ARITH とする。`int rc=0; … if(rc)` を「NULL 検査は無意味」とし、構造体の変数を UNINIT_PTR とする。値 0 を null と見なすときに型を確かめていないためである。cJSON では 19 か所、zlib では 110 か所の NULL_ARITH があり、抜き出した 8 件はすべて整数だった。

- 変数の正規化した型(typedef を解決したもの)を状態に持たせる。
- NULL 系と UNINIT_PTR はポインタ型だけを対象にする。

#### ② 検出するテスト

```cpp
KAGAMI_REVIEW_CASES(
    R07,
    Case{"int_counter_is_not_pointer", "c", "NULL_ARITH", false,
         "int f(int n){ int i, s=0; for(i=0;i<n;i++) s=s+i; return s; }"},
    Case{"int_flag_check", "c", "NULL_ASSIGN_THEN_CHECK|DEAD_ERROR_CHECK", false,
         "extern int cond(void);\nint f(void){ int rc=0; if(cond()) rc=1; if(rc) return 1; return 0; }"},
    Case{"int_uninit_is_not_ptr", "c", "UNINIT_PTR", false,
         "struct S{int a;}; int f(void){ struct S s; s.a=1; return s.a; }"},
    Case{"null_pointer_arith", "c", "NULL_ARITH", true, // 対照
         "int* f(void){ int *p=0; p++; return p; }"});
```

**実行結果**:RED 3 件、GREEN(対照)1 件:`null_pointer_arith`。

#### ③ 完了条件

- cJSON と zlib の NULL_ARITH、NULL_ASSIGN_THEN_CHECK、UNINIT_PTR に、ポインタ以外の変数が 1 件も出ない。
- typedef されたポインタと整数の両方をテストしている。

---

### R08 [P0] 所有権を渡しただけのメモリをリークとする

確認:実行

#### ① 修正すべきこと

確保したポインタを `return` する、`*out` に入れる、構造体のフィールドに入れる、のどれでもリークと報告する。C では普通の書き方なので、ほぼすべての生成関数が誤検出になる。RESOURCE_LEAK も同じである。

- 戻り値、出力引数、引数経由のフィールド、グローバル変数への代入、中身の分からない関数への引き渡しを「所有権の移転」として扱う。
- 判断できない移転は integrity を下げるか、報告しない。

#### ② 検出するテスト

```cpp
KAGAMI_REVIEW_CASES(
    R08,
    Case{"returned", "c", "LEAK", false,
         "extern void* malloc(unsigned long long);\nvoid* f(void){ void *p=malloc(4); return p; }"},
    Case{"out_param", "c", "LEAK", false,
         "extern void* malloc(unsigned long long);\nvoid f(void **o){ void *p=malloc(4); *o=p; }"},
    Case{"stored_in_field", "c", "LEAK", false,
         "extern void* malloc(unsigned long long); struct S{void*b;};\nvoid f(struct S*s){ void *p=malloc(4); s->b=p; }"},
    Case{"file_returned", "c", "RESOURCE_LEAK", false,
         "typedef struct F FILE; extern FILE* fopen(const char*,const char*);\nFILE* f(void){ FILE *p=fopen(\"a\",\"r\"); return p; }"},
    Case{"plain_leak", "c", "LEAK", true, // 対照
         "extern void* malloc(unsigned long long);\nvoid f(void){ int *p=malloc(4); *p=1; }"});
```

**実行結果**:RED 4 件、GREEN(対照)1 件:`plain_leak`。

#### ③ 完了条件

- 移転の種類ごとに「渡した」「渡していない経路が残る」の組がある。
- zlib の LEAK 13 か所と RESOURCE_LEAK 7 か所を人手で判定し、所有権の移転による誤検出が 0 件。

---

### R09 [P0] NULL を返す関数のモデルが逆になっている

確認:実行

#### ① 修正すべきこと

- `malloc` の結果を「必ず非 NULL」と扱うため、**必要な NULL 検査を「常に偽」と報告する**。指示どおりに消すと、利用者のコードにバグが入る。
- 反対に、検査なしの `malloc` の逆参照は報告しない。
- 検査済みの引数を「NULL を返す関数の戻り値」とする。

対応:

- `malloc`・`calloc`・`realloc`・`fopen` などを「NULL の可能性あり」とする関数モデルを、データとして持つ。
- NULL_RETURNS の対象を、実際に関数の戻り値から来た値に限る。
- 同じ TU の関数は、NULL を返すかどうかの要約を作って使う。

#### ② 検出するテスト

```cpp
KAGAMI_REVIEW_CASES(
    R09,
    Case{"checked_parameter", "c", "NULL_RETURNS", false,
         "int f(char *p){ if(!p) return 0; return *p; }"},
    Case{"malloc_check_is_useful", "c", "DEAD_ERROR_CHECK|NULL_ASSIGN_THEN_CHECK|NULL_RETURNS", false,
         "extern void* malloc(unsigned long long); extern void free(void*);\n"
         "int f(void){ int *p=malloc(4); if(!p) return 1; *p=1; free(p); return 0; }"},
    Case{"unchecked_malloc", "c", "NULL_RETURNS|FORWARD_NULL", true,
         "extern void* malloc(unsigned long long); extern void free(void*);\n"
         "void f(void){ int *p=malloc(4); *p=1; free(p); }"},
    Case{"static_callee_returns_null", "c", "NULL_RETURNS|FORWARD_NULL", true,
         "static int* g(int c){ static int v; if(c) return 0; return &v; }\nint f(int c){ int *p=g(c); return *p; }"});
```

**実行結果**:RED 4 件。

#### ③ 完了条件

- 標準ライブラリの主要な確保・取得関数について、「検査あり」「検査なし」の組が合格する。
- `malloc` 直後の NULL 検査を不要とする報告が、cJSON と zlib で 0 件。

---

### R10 [P0] 古い値が残り、同名の別変数も混ざる

確認:実行

#### ① 修正すべきこと

右辺の値が分からない代入(関数呼び出しなど)をしても、以前の値域が残る。`int r=0; do { r=cond(); if(r) … }` を「常に偽」とするのはこのためである。loop 内の代入や `&r` を渡した呼び出しも反映しない。状態のキーが変数名なので、内側のブロックにある同名の変数が外側を上書きする。

- 値が分からない代入、`&x` を渡した呼び出し、loop の合流では、必ず値を「不明」に戻す。
- 状態のキーを、名前から宣言 ID(`clang_getCursorReferenced` の先の宣言)に変える。

#### ② 検出するテスト

```cpp
KAGAMI_REVIEW_CASES(
    R10,
    Case{"overwritten_by_call", "c", "DEAD_ERROR_CHECK|NULL_ASSIGN_THEN_CHECK", false,
         "extern int cond(void);\nint f(void){ int r=0; do { r=cond(); if(r) continue; } while(r); return r; }"},
    Case{"pointer_reassigned_in_loop", "c", "DEAD_ERROR_CHECK|NULL_ASSIGN_THEN_CHECK", false,
         "extern int* nx(int*);\nint f(int *h){ int *p=0; while(h){ p=h; h=nx(h); } if(p) return 1; return 0; }"},
    Case{"address_passed", "c", "DEAD_ERROR_CHECK|NULL_ASSIGN_THEN_CHECK", false,
         "extern void out(int*);\nint f(void){ int r=0; out(&r); if(r) return 1; return 0; }"},
    Case{"shadowed_name", "c", "FORWARD_NULL|DEREF_AFTER_NULL", false,
         "int f(void){ int x=1; int *p=&x; { int *p=0; (void)p; } return *p; }"});
```

**実行結果**:RED 4 件。

#### ③ 完了条件

- `=`・複合代入・`++`・出力引数・loop・`goto` のそれぞれで、古い値が残らないことをテストしている。
- 名前をキーにした状態表が `src/kagami/checkers` と `src/kagami/engine` に残っていない。

---

### R11 [P0] 未初期化の検査が、初期化を認識できない

確認:実行

#### ① 修正すべきこと

`out(&v)` で受け取った値、フィールドに代入した構造体、`static` のローカル変数を未初期化とする。引数 `s` について `s->b=1; return s->a;` と書くだけで、`s->a` を未初期化とする。zlib では、UNINIT_SCALAR 178 か所と UNINIT_MEMBER 309 か所(プロジェクト内のファイルのみ、重複除去後)に膨らんでいる。

- 追跡の対象を、自動記憶域にあり初期化子を持たない変数に限る。引数の指す先は初期化済みと仮定する。
- `&v` を関数へ渡したら「初期化された可能性あり」とする。
- 構造体と配列は、フィールドや要素の単位で状態を持つ。

#### ② 検出するテスト

```cpp
KAGAMI_REVIEW_CASES(
    R11,
    Case{"out_parameter", "c", "UNINIT_SCALAR", false,
         "extern void out(int*);\nint f(void){ int v; out(&v); return v; }"},
    Case{"aggregate_member_write", "c", "UNINIT_SCALAR|UNINIT_MEMBER", false,
         "struct S{int a;int b;};\nint f(void){ struct S s; s.a=1; return s.a; }"},
    Case{"member_through_parameter", "c", "UNINIT_MEMBER", false,
         "struct S{int a;int b;};\nint f(struct S *s){ s->b=1; return s->a; }"},
    Case{"static_local_is_zeroed", "c", "UNINIT_SCALAR", false,
         "int* f(void){ static int v; return &v; }\nint g(void){ static int v; return v; }"},
    Case{"uninit_one_path", "c", "UNINIT_SCALAR", true, // 対照
         "extern int cond(void);\nint f(void){ int v; if(cond()) v=1; return v; }"});
```

**実行結果**:RED 4 件、GREEN(対照)1 件:`uninit_one_path`。

#### ③ 完了条件

- `memset`・`memcpy`・`scanf` と、自作関数の出力引数をテストしている。
- cJSON と zlib の UNINIT 系から 50 件を無作為に選んで判定し、誤検出が 20% 以下。

---

### R12 [P1] 使われている関数を UNUSED_FUNCTION とする

確認:実行

#### ① 修正すべきこと

三項演算子の中だけで呼ばれる関数と、関数ポインタの表に入れた関数を「未使用」とする。cJSON では `parse_object` や `print_object` など、実際に使われている関数が並ぶ。R04 で捨てられた子の中にある参照を数えていないことが一因である。

- 呼び出しだけでなく、関数へのすべての参照(アドレス取得、初期化子、代入)を到達元に数える。

#### ② 検出するテスト

```cpp
KAGAMI_REVIEW_CASES(
    R12,
    Case{"called_in_ternary", "c", "UNUSED_FUNCTION", false,
         "static int g(int x){ return x; }\nint f(int x){ return x ? g(x) : 0; }"},
    Case{"address_in_table", "c", "UNUSED_FUNCTION", false,
         "static int g(int x){ return x; }\nint (*table[1])(int)={ g };\nint f(int x){ return table[0](x); }"},
    Case{"really_unused", "c", "UNUSED_FUNCTION", true, // 対照
         "static int g(int x){ return x; }\nint f(int x){ return x; }"});
```

**実行結果**:RED 2 件、GREEN(対照)1 件:`really_unused`。

#### ③ 完了条件

- cJSON と zlib の UNUSED_FUNCTION を全件確認し、参照のある関数が 0 件。
- T-82 の統合時に実測した次の形も報告しない(未対応): ファイルスコープ変数の初期化子、既定メンバ初期化子、コンストラクタの初期化リスト、既定引数からの呼び出し。無名名前空間・ローカルクラスのコンストラクタ、デストラクタ、仮想関数の override。(メンバ呼び出し `s.f()` とローカルクラスのメソッド内からの呼び出しは対応済み。)

---

### R13 [P0] 整数の幅・符号と値域の計算が誤っている

確認:実行

#### ① 修正すべきこと

- 値域が 64 bit 固定なので、`int` の `2147483647+1` を検出しない。
- `(unsigned)-1` のような明示的で定義済みの変換を切り捨てとする。
- typedef を解決しないので、`ush`(unsigned short)の範囲を `[-32768, 32767]` とする。
- `rangeMod` は除数の範囲のうち最小の絶対値を使うため、`x % [2,10]` の上限が 1 になる。正しい上限は 9 である。
- 値域が不明(64 bit の全範囲)のときも「確実なオーバーフロー」と報告した例が cJSON と zlib にある。本書のテストの `unknown_range_is_not_evidence` では再現しなかったため、実コードから最小例を切り出して追加する必要がある(例:`cJSON.c:756`)。

対応:

- 対象環境の型の幅と符号を、libclang の正規型から取得して値域に持たせる。演算ごとに整数拡張と通常の算術変換を適用する。
- 「不明」と「全範囲と確認済み」を別の値にし、不明だけを根拠に報告しない。
- `rangeMod` は最大の絶対値を使う。

#### ② 検出するテスト

```cpp
KAGAMI_REVIEW_CASES(
    R13,
    Case{"int_max_plus_one", "c", "INTEGER_OVERFLOW", true,
         "int f(void){ int a=2147483647; int b=a+1; return b; }"},
    Case{"unsigned_wrap_is_defined", "c", "INTEGER_OVERFLOW", false,
         "unsigned f(void){ unsigned a=4294967295u; unsigned b=a+1u; return b; }"},
    Case{"explicit_unsigned_cast", "c", "TRUNCATED_CONVERSION", false,
         "unsigned f(void){ unsigned n=(unsigned)-1; return n; }"},
    Case{"typedef_unsigned_short", "c", "TRUNCATED_CONVERSION", false,
         "typedef unsigned short ush;\nush f(void){ ush n=(ush)0xffff; return n; }"},
    Case{"unknown_range_is_not_evidence", "c", "INTEGER_OVERFLOW|SHIFT_PROBLEM", false,
         "int f(int n,int k){ int i=0; while(n--) i++; for(;k>0;k--) i--; int b=19-i; return b+(1<<((8-k)&7)); }"},
    Case{"real_truncation", "c", "TRUNCATED_CONVERSION", true, // 対照
         "char f(void){ int a=300; char c=(char)a; return c; }"});

TEST(R13, ModuloOfDivisorIntervalIsSound) {
  midend::IntRange a, b;
  a.valid = b.valid = true;
  a.lo = 0;
  a.hi = 100;
  b.lo = 2;
  b.hi = 10;
  EXPECT_TRUE(midend::rangeMod(a, b).range.contains(9)) << "9 % 10 == 9";
}
```

**実行結果**:RED 4 件、GREEN(対照)3 件:`unsigned_wrap_is_defined`、`unknown_range_is_not_evidence`、`real_truncation`。

#### ③ 完了条件

- 小さな範囲(例:-8 から 8)の全区間の組で、`+ - * / %` の結果が総当たりの実計算をすべて含む。
- 8・16・32・64 bit の符号あり・なしについて、境界値のテストがある。
- cJSON と zlib の INTEGER_OVERFLOW と SHIFT_PROBLEM に、全 64 bit 範囲を根拠とする報告が 0 件。

---

### R14 [P1] ヒープのバッファ超過を検出しない

確認:実行

#### ① 修正すべきこと

固定長配列は検出できるが、`malloc(4)` した領域への `p[4]=1` を見逃す。C の実バグで多いのはヒープ側である。

- メモリ領域に大きさ(バイト)を持たせ、要素の大きさ・ポインタ演算・添字から範囲を判定する。
- `memcpy`・`memset`・`strcpy` などの書き込み量も同じ仕組みで扱う。

#### ② 検出するテスト

```cpp
KAGAMI_REVIEW_CASES(
    R14,
    Case{"expression_index", "c", "FORWARD_BUFFER_OVERFLOW", true,
         "int f(void){ int a[4]; int n=4; int i=n*1; a[i]=1; return a[2+2]; }"},
    Case{"index_in_return", "c", "FORWARD_BUFFER_OVERFLOW", true,
         "int f(void){ int a[4]={0}; return a[4]; }"},
    Case{"macro_index", "c", "FORWARD_BUFFER_OVERFLOW", true,
         "#define BIG 4\nint f(void){ int a[BIG]; a[BIG]=1; return 0; }"},
    Case{"heap_buffer", "c", "FORWARD_BUFFER_OVERFLOW", true,
         "extern void* malloc(unsigned long long); extern void free(void*);\n"
         "void f(void){ char *p=malloc(4); if(!p) return; p[4]=1; free(p); }"},
    Case{"guarded_index", "c", "BACKWARD_BUFFER_OVERFLOW", false,
         "int f(int n){ int a[4]={0}; int i=0; while(n--) i++; if(i==0||i>4) return 0; return a[i-1]; }"},
    Case{"off_by_one_loop", "c", "FORWARD_BUFFER_OVERFLOW", true, // 対照
         "int f(void){ int a[4]; for(int i=0;i<=4;i++) a[i]=0; return 0; }"});
```

**実行結果**:RED 1 件、GREEN(対照)5 件:`expression_index`、`index_in_return`、`macro_index`、`guarded_index`、`off_by_one_loop`。

#### ③ 完了条件

- ヒープ、スタック、グローバル、構造体内の配列について、末尾ちょうど・1 超過・先頭より前の 3 点をテストしている。
- `sizeof(int)*n` の形の確保を扱える。

---

### R15 [P0] システムヘッダと重複の報告に埋もれ、位置もずれる

確認:実行

#### ① 修正すべきこと

- `#include <stdio.h>` と `<stdlib.h>` だけの正しいプログラムで 108 件を報告する。zlib の 6,256 件のうち 3,186 件は 2 つのシステムヘッダのものである。
- 同じヘッダの欠陥を、取り込んだ TU の数だけ報告する。
- `clang_getSpellingLocation` を使うため、マクロを使った箇所ではなくマクロの定義行を指すことがある。
- 結果のない関数も JSON に出る(zlib で 84,271 行中 80,305 行、全体 33.8 MB)。

対応:

- FR-CAP-005 のとおりシステムヘッダを区別し、既定では報告しない。`--header-filter` を実装する。
- 同じヘッダの欠陥は 1 件にまとめ、取り込んだ TU は発生元として残す。
- 位置は展開箇所(`clang_getExpansionLocation`)を主とし、マクロ定義は補足とする。
- 結果のない行は出力せず、関数数は集計値として出す。

#### ② 検出するテスト

```cpp
TEST(R15, HeaderDefectIsReportedOnceAcrossTus) {
  TempDir t;
  t.write("h.h", "static inline int bad(void){ int *p=0; return *p; }\n");
  t.write("a.c", "#include \"h.h\"\nint a(void){ return bad(); }\n");
  t.write("b.c", "#include \"h.h\"\nint b(void){ return bad(); }\n");
  ASSERT_EQ(runCli("analyze \"" + t.root.generic_string() + "\" --out \"" + t.path("o/r.json") + "\"").code, 0);
  const std::string json = slurp(t.path("o/r.json"));
  const std::regex id("\"id\":\\s*\"KGM-NUL-001\"");
  EXPECT_EQ(std::distance(std::sregex_iterator(json.begin(), json.end(), id), std::sregex_iterator()), 1);
}

TEST(R15, SystemHeadersAreNotReported) {
  TempDir t;
  t.write("a.c", "#include <stdio.h>\n#include <stdlib.h>\nint main(void){ puts(\"x\"); return 0; }\n");
  const auto r = runCli("analyze \"" + t.root.generic_string() + "\" --out \"" + t.path("o/r.json") + "\"");
  EXPECT_NE(r.out.find(" 0 defects reported"), std::string::npos) << r.out;
}

TEST(R15, MacroFindingPointsAtTheUse) {
  const auto ds = analyzeSource("#define DEREF(q) (*(q))\n\nint f(void){ int *p=0; return DEREF(p); }\n");
  ASSERT_FALSE(ds.empty());
  for (const auto& d : ds)
    EXPECT_EQ(d.location.line, 3) << d.checker.name;
}
```

**実行結果**:RED 3 件。

#### ③ 完了条件

- cJSON と zlib で、既定の設定ではシステムヘッダの報告が 0 件、同じファイル・行・checker の重複が 0 件。
- 解析した関数の数に、宣言だけの関数を含めない。

---

### R16 [P0] fingerprint が欠陥を区別できず、無関係な編集で変わる

確認:実行

#### ① 修正すべきこと

fingerprint は関数内の全イベントを並べ替えてハッシュしている。そのため、同じ関数にある同種の 2 件は同じ値になり、無関係な文を 1 つ足すと両方が変わる。ファイルを含まないので、別ファイルにある同名の `static` 関数も衝突する。JSON では常に空(cJSON 461 件、zlib 6,256 件とも)である。triage・baseline・差分はすべてこの値が前提なので、保存を始める前に直す必要がある。

次の要素で v2 を作る:

- 方式の版、checker ID、定義ファイルのプロジェクト相対パス、引数の型まで含む関数の識別子(USR を基に、位置に依存する部分を除く)
- 問題箇所の式を正規化したものと、対象の変数・フィールド
- 欠陥の原因になったイベントだけを、実行順のまま
- それでも同じになる場合だけ、同一グループ内の出現順

行番号と内部の採番は含めない。ファイルの移動は、snapshot 間の対応付けで引き継ぐ。

#### ② 検出するテスト

```cpp
namespace {
std::vector<std::string> fps(const std::string& src, const std::string& checker) {
  std::vector<std::string> v;
  for (const auto& d : analyzeSource(src))
    if (d.checker.name == checker)
      v.push_back(backend::fingerprintOf(d));
  return v;
}
} // namespace

TEST(R16, TwoDefectsInOneFunctionDiffer) {
  const auto v = fps("int f(void){\n int d=0;\n int x=1/d;\n int y=2/d;\n return x+y;\n}\n", "DIV_BY_ZERO");
  ASSERT_EQ(v.size(), 2u);
  EXPECT_NE(v[0], v[1]);
}

TEST(R16, UnrelatedStatementKeepsIdentity) {
  const auto a = fps("int f(void){\n int d=0;\n int x=1/d;\n return x;\n}\n", "DIV_BY_ZERO");
  const auto b = fps("int f(void){\n int d=0;\n int z=42;\n int x=1/d;\n (void)z;\n return x;\n}\n", "DIV_BY_ZERO");
  ASSERT_EQ(a.size(), 1u);
  ASSERT_EQ(b.size(), 1u);
  EXPECT_EQ(a[0], b[0]);
}

TEST(R16, SameNamedStaticsInDifferentFilesDiffer) {
  analysis::Defect a, b;
  a.checker.id = b.checker.id = "KGM-NUL-001";
  a.function = b.function = "init";
  a.location.file = "src/a.c";
  b.location.file = "src/b.c";
  EXPECT_NE(backend::fingerprintOf(a), backend::fingerprintOf(b));
}

TEST(R16, JsonReportCarriesTheFingerprint) {
  TempDir t;
  t.write("a.c", "int f(void){ int *p=0; return *p; }\n");
  ASSERT_EQ(runCli("analyze \"" + t.root.generic_string() + "\" --out \"" + t.path("o/r.json") + "\"").code, 0);
  EXPECT_FALSE(std::regex_search(slurp(t.path("o/r.json")), std::regex("\"fingerprint\":\\s*\"\"")));
}
```

**実行結果**:RED 4 件。

#### ③ 完了条件

- 空行の挿入、無関係な文の追加、関数の並べ替えで値が変わらない。
- オーバーロード、テンプレートの特殊化、匿名 namespace で値が分かれる。
- 同じ欠陥の値が JSON・SARIF・DB で一致し、空の値が 0 件。
- 方式の版が DB に保存され、版の違う snapshot の比較はエラーまたは移行になる。

---

### R17 [P0] DB の構造が、2 回目以降の解析と報告に耐えない

確認:実行

#### ① 修正すべきこと

- `defect.id` が DB 全体の主キーなので、同じ ID を次の snapshot に保存できない。
- `compareSnapshots` は fingerprint をキーにした map を使うため、同じ値の複数件が 1 件に減る。
- 位置、関数名、イベント、注記を保存しない。表(`defect_event`、`defect_location`)はあるが、使われていない。
- 外部キーとスキーマの版がない。snapshot を消しても `compilation_unit` の行が残る。

対応:

- 主キーを `(snapshot_id, id)` にする。欠陥そのものの表と、snapshot ごとの出現の表に分けるのが望ましい。
- 位置・イベント・注記・診断を保存し、外部キーと連鎖削除を有効にする。
- `PRAGMA user_version` で版を管理し、移行処理を用意する。

#### ② 検出するテスト

```cpp
TEST(R17, SameDefectIdMayExistInTwoSnapshots) {
  backend::Store s;
  ASSERT_TRUE(s.open());
  backend::DefectRecord d;
  d.id = "df-1";
  d.fingerprint = "fp";
  d.checkerId = "KGM-NUL-001";
  d.impact = "High";
  d.state = "new";
  backend::SnapshotRecord s1, s2;
  s1.id = "s1";
  s2.id = "s2";
  ASSERT_TRUE(backend::createSnapshot(s, s1, {d})) << s.error;
  EXPECT_TRUE(backend::createSnapshot(s, s2, {d})) << s.error;
  EXPECT_EQ(s.listDefects("s2").size(), 1u);
}

TEST(R17, DiffKeepsMultiplicity) {
  backend::Store s;
  ASSERT_TRUE(s.open());
  backend::DefectRecord a, b;
  a.id = "1";
  b.id = "2";
  a.fingerprint = b.fingerprint = "same";
  backend::SnapshotRecord base, target;
  base.id = "base";
  target.id = "target";
  ASSERT_TRUE(backend::createSnapshot(s, base, {}));
  ASSERT_TRUE(backend::createSnapshot(s, target, {a, b})) << s.error;
  EXPECT_EQ(backend::compareSnapshots(s, "base", "target").added.size(), 2u);
}
```

**実行結果**:RED 2 件。

#### ③ 完了条件

- `analyze` 直後の JSON と、DB から作った JSON の内容が一致する。
- snapshot を削除したあと、その ID を参照する行がどの表にも残らない。
- 1 つ前の版の DB を開くと移行され、未来の版の DB は変更せずエラーになる。

---

### R18 [P1] 増分解析が変更を見落とす

確認:実行

#### ① 修正すべきこと

再解析が未実装であることは AGENTS.md に記載済みで、ここでは繰り返さない。それとは別に、変更の検出自体に誤りがある。

- ヘッダを変えても、それを取り込む TU を「変更なし」とする。
- コンパイルオプションの変更を見ていない。
- 削除した TU の行が DB に残る。
- 解析の成否に関係なくハッシュを更新するので、解析に失敗した変更が次回から「変更なし」になる。

対応:

- `clang_getInclusions` で依存ファイルを記録し、「TU とその依存ファイルの内容、オプション、ツールの版」をキーにする。
- 結果の保存が成功したときだけキーを更新する。既存の snapshot は上書きせず、新しく作る。

#### ② 検出するテスト

```cpp
TEST(R18, HeaderChangeInvalidatesDependentTu) {
  TempDir t;
  t.write("h.h", "#define X 1\n");
  t.write("a.c", "#include \"h.h\"\nint f(void){ return X; }\n");
  t.write("b.c", "int g;\n");
  backend::Store s;
  ASSERT_TRUE(s.open());
  backend::IncrementalOptions o;
  o.dir = t.root.generic_string();
  ASSERT_EQ(backend::incrementalScan(s, o).changed.size(), 2u);
  t.write("h.h", "#define X 2\n");
  const auto r = backend::incrementalScan(s, o);
  ASSERT_EQ(r.changed.size(), 1u);
  EXPECT_EQ(fs::path(r.changed[0]).filename(), "a.c");
}

TEST(R18, DeletedTuDisappears) {
  TempDir t;
  t.write("a.c", "int a;\n");
  t.write("b.c", "int b;\n");
  backend::Store s;
  ASSERT_TRUE(s.open());
  backend::IncrementalOptions o;
  o.dir = t.root.generic_string();
  backend::incrementalScan(s, o);
  fs::remove(t.root / "b.c");
  backend::incrementalScan(s, o);
  EXPECT_EQ(s.listCompilationUnits(o.snapshotId).size(), 1u);
}
```

**実行結果**:RED 2 件。

#### ③ 完了条件

- オプションの変更、解析失敗後の再実行、KAGAMI の更新でも再解析される。
- 乱数で選んだ 20 種類以上の編集について、増分の結果が全体解析と完全に一致する。

---

### R19 [P1] triage の履歴が消え、次の snapshot に引き継がれない

確認:実行

#### ① 修正すべきこと

ログの ID が `triage-<defect>-<state>` で `INSERT OR REPLACE` を使うため、同じ状態に戻すと以前の記録とコメントが消える。時刻は常に空である。fingerprint で指定しても、最初の 1 行しか更新しない。

- ログは追記だけにし、連番の ID と UTC の時刻を持たせる。
- 状態は snapshot の行ではなく、欠陥(fingerprint)に持たせる。
- 仕様にある Suppressed と Recurrent、および期限切れの処理を実装する。

#### ② 検出するテスト

```cpp
namespace {
void seedTriage(backend::Store& s) {
  ASSERT_TRUE(s.open());
  for (const char* snap : {"s1", "s2"}) {
    backend::SnapshotRecord r;
    r.id = snap;
    backend::DefectRecord d;
    d.id = std::string("d-") + snap;
    d.snapshotId = snap;
    d.fingerprint = "FP1";
    d.checkerId = "KGM-NUL-001";
    d.impact = "High";
    d.state = "new";
    ASSERT_TRUE(backend::createSnapshot(s, r, {d})) << s.error;
  }
}
cli::TriageResult setState(backend::Store& s, const char* state) {
  cli::TriageOptions o;
  o.command = "set";
  o.selector = "FP1";
  o.state = state;
  return cli::triage(s, o);
}
} // namespace

TEST(R19, HistoryIsAppendOnlyAndTimestamped) {
  backend::Store s;
  seedTriage(s);
  for (const char* st : {"confirmed", "new", "confirmed"})
    ASSERT_EQ(setState(s, st).exitCode, 0);
  const auto logs = s.listTriageLogs();
  EXPECT_EQ(logs.size(), 3u);
  for (const auto& l : logs)
    EXPECT_FALSE(l.at.empty());
}

TEST(R19, FingerprintStateAppliesToEverySnapshot) {
  backend::Store s;
  seedTriage(s);
  ASSERT_EQ(setState(s, "fp").exitCode, 0);
  for (const auto& d : s.listDefects())
    EXPECT_EQ(d.state, "fp") << d.id;
}
```

**実行結果**:RED 2 件。

#### ③ 完了条件

- `fp` にした欠陥が、次の `analyze` のあとも `fp` のままである。
- 修正済みの欠陥が再び出たとき、`recurrent` になる。
- 期限を過ぎた判定が `new` に戻る。テストでは時刻を外から与える。

---

### R20 [P1] suppression が解析に効かない

確認:実行

#### ① 修正すべきこと

`isSuppressed` は定義されているが、`analyze` から呼ばれない。仕様 04 §3 のインライン指定、ブロック指定、関数・範囲・式の指定、期限も未実装で、`reason` がなくてもエラーにならない。

- 解析後の共通処理として、設定ファイルとインラインの両方を適用する。
- `reason` は必須とし、期限切れの指定は無効にして警告する。
- 抑止した件数を表示し、SARIF の `suppressions` に出す。

#### ② 検出するテスト

```cpp
TEST(R20, InlineSuppressionHidesTheDefect) {
  TempDir t;
  t.write("a.c", "int f(void){ int *p=0;\n"
                 "  // kagami: suppress KGM-NUL-001 reason=\"test\"\n"
                 "  return *p; }\n"
                 "int g(void){ int *p=0; return *p; }\n");
  const auto r = runCli("analyze \"" + t.root.generic_string() + "\" --out \"" + t.path("o/r.json") + "\"");
  EXPECT_NE(r.out.find(" 1 defects reported"), std::string::npos) << r.out;
}
```

**実行結果**:RED 1 件。

#### ③ 完了条件

- 仕様 04 §3 の YAML とコメントの例が、そのままテストの入力になっている。
- `reason` がない指定は exit 3 になり、期限切れの指定では欠陥が再び報告される。
- 何にも当たらなかった指定を一覧できる。

---

### R21 [P1] 設定ファイルが使われず、仕様の例もエラーになる

確認:実行

#### ① 修正すべきこと

`analyze` に `--config` がない。`config validate` は、仕様の例にある `checkLevel: normal` を不正とし、1–3 の整数だけを受け付ける。その一方で、壊れた YAML は正しいと判定する。行単位の文字列検索で読んでいるためである。

- YAML パーサを導入し、仕様 04 §2 の構造を型として定義する。未知のキーは位置付きのエラーにする。
- `fast`・`normal`・`exhaustive` に統一する。コード側の `Deep` も合わせる。
- 優先順は CLI、プロジェクト設定、既定値の順とし、最終的な設定を snapshot に記録する。

#### ② 検出するテスト

```cpp
TEST(R21, SpecExampleConfigIsAccepted) {
  TempDir t;
  const std::string p = t.write("k.yaml", "analysis:\n  checkLevel: normal\ncheckers:\n  exclude: [KGM-NUL-001]\n");
  const auto c = capture::loadConfig(p);
  EXPECT_TRUE(c.error.empty()) << c.error;
  ASSERT_EQ(c.checkerEnabled.count("KGM-NUL-001"), 1u);
  EXPECT_FALSE(c.checkerEnabled.at("KGM-NUL-001"));
}

TEST(R21, MalformedConfigIsRejected) {
  TempDir t;
  EXPECT_FALSE(capture::loadConfig(t.write("k.yaml", "checkers:\n  exclude: [KGM-NUL-001\nnot yaml: : [\n")).error.empty());
}

TEST(R21, AnalyzeHonoursConfig) {
  TempDir t;
  t.write("src/a.c", "int f(void){ int *p=0; return *p; }\n");
  const std::string cfg = t.write("k.yaml", "checkers:\n  exclude: [KGM-NUL-001]\n");
  const auto r = runCli("analyze \"" + t.path("src") + "\" --out \"" + t.path("r.json") + "\" --config \"" + cfg + "\"");
  EXPECT_EQ(r.code, 0) << r.out;
  EXPECT_EQ(slurp(t.path("r.json")).find("KGM-NUL-001"), std::string::npos);
}
```

**実行結果**:RED 3 件。

#### ③ 完了条件

- 仕様 04 §2 の例の全文が読み込める。未実装の項目は、黙って無視せず警告する。
- `config init` で作ったファイルが `config validate` を通る。

---

### R22 [P0] ビルド情報を解析に使えない

確認:実行

#### ① 修正すべきこと

P1 の要件である `kagami build` と `kagami capture` が存在しない。部品の `runBuild` と `loadCompileDB` は、テストからしか呼ばれない。`-D` や `-I` をファイルごとに渡せないので、実際のビルドとは違うコードを解析することになる。

compile_commands.json の読み取りも、JSON パーサではなく文字列検索である。文字列の中に `}` があると以降の項目を失う。空白を含む引数を引用符なしでつなぎ、`directory` を使わず、1 ファイルに 1 つの構成しか持てない。

- JSON ライブラリで読み取り、引数は配列のまま持つ。
- `directory` を基準にパスを解決し、同じファイルの別構成も保持する。
- `capture` と `build` を CLI に追加し、`analyze <snapshot>` でファイルごとの引数を使う。
- `runBuild` の一時ログ名は実行ごとに変え、親プロセスの環境変数を書き換えない。

#### ② 検出するテスト

```cpp
TEST(R22, CompileCommandsJsonIsParsedAsJson) {
  TempDir t;
  const std::string p = t.write("compile_commands.json",
      R"([{"directory":"/w","file":"a.c","arguments":["cc","-DM=\"}\"","-I","my dir","-c","a.c"]},)"
      R"({"directory":"/w","file":"b.c","command":"cc -DB=1 -c b.c"}])");
  const auto db = capture::loadCompileDB(p);
  EXPECT_TRUE(db.error.empty()) << db.error;
  ASSERT_EQ(db.tuToCommand.size(), 2u);
  EXPECT_NE(capture::lookupCommand(db, "b.c").find("-DB=1"), std::string::npos);
}

TEST(R22, CaptureCompileDbFeedsFlagsToTheParser) {
  TempDir t;
  const std::string src = t.write("a.c", "#ifdef BAD\nint f(void){ int *p=0; return *p; }\n#endif\n");
  const std::string cdb = t.write("compile_commands.json",
      "[{\"directory\":\"" + t.root.generic_string() + "\",\"file\":\"" + src +
      "\",\"command\":\"cc -DBAD -c a.c\"}]");
  const std::string db = " --db \"" + t.path("k.db") + "\"";
  EXPECT_EQ(runCli("capture --compile-db \"" + cdb + "\" --snapshot s1" + db).code, 0);
  const auto r = runCli("analyze s1 --out \"" + t.path("r.json") + "\"" + db);
  EXPECT_NE(slurp(t.path("r.json")).find("KGM-NUL-001"), std::string::npos) << r.out;
}
```

**実行結果**:RED 2 件。

#### ③ 完了条件

- CMake が生成した compile_commands.json で、cJSON と zlib の全 TU が診断エラー 0 件で解析できる。
- `build` を 2 つ同時に実行しても結果が混ざらない。
- 応答ファイル(`@file`)と clang-cl 形式の引数をテストしている。

---

### R23 [P1] 解析予算が働かず、働けば残りの関数を捨てる

確認:実行

#### ① 修正すべきこと

`AnalysisBudget::consume` を呼ぶのは、未接続の executor だけである。実際の checker は予算をまったく消費しないので、上限がないのと同じである。もし消費すると、予算は TU 全体で共有されるため、大きな関数が 1 つあるだけで以降の関数が解析されない。

- 予算を関数ごとに割り当て、使い切った関数だけを「打ち切り」と記録して次へ進む。
- 仕様の時間上限(`funcTimeoutSec`)とメモリ上限を実装する。

#### ② 検出するテスト

```cpp
TEST(R23, ExhaustedBudgetIsPerFunctionNotPerTu) {
  // 予算を 1 関数で使い切る checker と、最後の関数を見る checker。
  struct Greedy final : analysis::Checker {
    analysis::CheckerMeta m;
    std::vector<std::string>* seen;
    explicit Greedy(std::vector<std::string>* s) : seen(s) { m.id = "T-1"; }
    const analysis::CheckerMeta& meta() const override { return m; }
    std::vector<analysis::Defect> analyzeFunction(const ir::Node& fn, analysis::AnalysisBudget& b) override {
      seen->push_back(fn.name);
      if (fn.name == "huge")
        b.consume(1000);
      return {};
    }
  };
  TempDir t;
  frontend::ClangFrontend fe;
  auto parsed = fe.parse(t.write("a.c", "int huge(void){return 0;}\nint small(void){return 1;}\n"));
  std::vector<std::string> seen;
  analysis::CheckerRegistry reg;
  reg.add(std::make_unique<Greedy>(&seen));
  analysis::DriverOptions o;
  o.budget.steps = 100;
  const auto r = analysis::runAnalysis(parsed.tu, reg, o);
  EXPECT_TRUE(r.budgetExhausted);
  EXPECT_NE(std::find(seen.begin(), seen.end(), "small"), seen.end());
}

TEST(R23, RealCheckersConsumeBudget) {
  TempDir t;
  frontend::ClangFrontend fe;
  auto parsed = fe.parse(t.write("a.c", "int f(int n){ int s=0; while(n--) s+=n; return s; }\n"));
  auto* fn = ir::findDecl(parsed.tu, "f");
  ASSERT_TRUE(fn);
  analysis::CheckerRegistry reg;
  ASSERT_TRUE(cli::registerDefaultCheckers(reg));
  analysis::AnalysisBudget b;
  for (auto* c : reg.enabled())
    if (c->meta().engine == analysis::EngineKind::Symbolic)
      c->analyzeFunction(*fn, b);
  EXPECT_GT(b.stepsUsed, 0u);
}
```

**実行結果**:RED 2 件。

#### ③ 完了条件

- 打ち切った関数の名前と理由が、CLI の表示とレポートに出る。
- 分岐を 1,000 個持つ生成コードが、設定した時間内に終わる。
- 時間で打ち切った結果が決定性の検査を壊さない(判定はステップ数で行い、時間は安全弁とする)。

---

### R24 [P0] executor 自体が落ち、値も誤る

確認:実行

#### ① 修正すべきこと

R02 で接続する前に直す必要がある。現在は CLI から到達しないため、表面化していない。

- 最小値 ÷ -1 で整数例外(0xC0000095)が起き、プロセスが落ちる。
- C++ の暗黙の `this` を通したメンバ参照で、null を参照して落ちる(0xC0000005)。
- `x += 2` のあと、`x` が `2` になる。
- 関数間の引数を、呼び出し元ではなく呼び出し先の環境で評価する(`evalValue(v.ops[i], cvars)`、639 行付近)。

対応:定数計算を R13 の幅付き演算に統一し、オーバーフローを検査する。複合代入は旧値を使う。引数は呼び出し元の環境で評価する。子がないメンバ参照は、暗黙の `this` として扱う。

#### ② 検出するテスト

```cpp
namespace {
std::string finalValue(const std::string& src, const std::string& var) {
  TempDir t;
  frontend::ClangFrontend fe;
  auto parsed = fe.parse(t.write("a.c", src));
  std::map<std::string, const ir::Node*> fns;
  for (auto* n : ir::collectFunctions(parsed.tu))
    fns[n->name] = n;
  auto* fn = ir::findDecl(parsed.tu, "f");
  if (!fn)
    return "no f";
  auto cfg = midend::buildCfg(fn);
  analysis::AnalysisBudget b;
  engine::ExecutorOptions o;
  o.interproc = &fns;
  const auto r = engine::executeFunction(*cfg, *fn, b, o);
  const auto it = r.finalState.find(var);
  if (it == r.finalState.end())
    return "unset";
  return it->second.isConst() ? std::to_string(it->second.constVal) : it->second.expr;
}
} // namespace

TEST(R24, CompoundAssignmentUsesTheOldValue) {
  EXPECT_EQ(finalValue("int f(void){ int x=1; x+=2; return x; }\n", "x"), "3");
}
TEST(R24, ArgumentsAreEvaluatedInTheCaller) {
  EXPECT_EQ(finalValue("int g(int a){ return a+1; }\nint f(void){ int z=5; int r=g(z); return r; }\n", "r"), "6");
}
TEST(R24, MinDividedByMinusOneDoesNotCrash) {
  const auto v = finalValue(
      "long long f(void){ long long x=-9223372036854775807LL; x=x-1; long long y=x/-1; return y; }\n", "y");
  EXPECT_NE(v, "no f");
}
TEST(R24, ImplicitThisDoesNotCrash) {
  TempDir t;
  frontend::ClangFrontend fe;
  auto parsed = fe.parse(t.write("a.cpp", "struct A{ int v; int f(){ v=1; int x=v; return x; } };\n"));
  for (auto* fn : ir::collectFunctions(parsed.tu)) {
    auto cfg = midend::buildCfg(fn);
    ASSERT_TRUE(cfg);
    analysis::AnalysisBudget b;
    engine::executeFunction(*cfg, *fn, b);
  }
}
```

**実行結果**:RED 4 件。

#### ③ 完了条件

- 小さな式を乱数で作り、実際にコンパイルして実行した値と、executor の定数の結果が 1,000 件以上で一致する。
- `samples/` の全関数を executor に通しても落ちない。

---

### R25 [P1] ダッシュボードに欠陥が表示されない

確認:実行

#### ① 修正すべきこと

ページは JSON を `<script type="application/json">` に埋め込むだけで、描画する処理がない。利用者に見えるのは見出しとリンクだけである。`GET /api/defects/{id}` は 404 で、`cwe` などの絞り込みと URL エンコードされた検索条件も使えない。HTML レポートも JSON を `<pre>` に出しているだけである。

- 一覧(絞り込み・並べ替え)、詳細(ソースと経路)、triage 操作を描画する。HTML レポートも同じ部品で作る。
- `GET /api/defects/{id}` と、仕様 04 の絞り込み条件を実装する。検索条件は URL デコードする。
- 一覧はページ単位で返し、詳細ページに全件を埋め込まない。

#### ② 検出するテスト

```cpp
TEST(R25, DashboardPagesRenderDefectsForHumans) {
  backend::Store s;
  seedTriage(s);
  analysis::CheckerRegistry reg;
  ASSERT_TRUE(cli::registerDefaultCheckers(reg));
  const auto page = dashboard::handleGet("/defects", s, reg);
  ASSERT_EQ(page.httpStatus, 200);
  // データ埋め込み用 script を除いた、画面に出る HTML だけを見る。
  const std::string visible = std::regex_replace(
      page.body, std::regex("<script type=\"application/json\"[^>]*>[^]*?</script>"), "");
  EXPECT_NE(visible.find("KGM-NUL-001"), std::string::npos) << visible;
}
TEST(R25, SingleDefectEndpointAndQueryFilters) {
  backend::Store s;
  seedTriage(s);
  analysis::CheckerRegistry reg;
  ASSERT_TRUE(cli::registerDefaultCheckers(reg));
  EXPECT_EQ(dashboard::handleGet("/api/defects/d-s1", s, reg).httpStatus, 200);
  EXPECT_NE(dashboard::handleGet("/api/defects?checker=KGM%2DNUL%2D001", s, reg).body.find("FP1"),
            std::string::npos);
  EXPECT_EQ(dashboard::handleGet("/api/defects?cwe=476", s, reg).httpStatus, 200);
}
```

**実行結果**:RED 2 件。

#### ③ 完了条件

- ブラウザの自動テストで、一覧から欠陥を開き、経路を確認し、状態を変えて、再読み込み後も残ることを確認している。
- 欠陥の文言に `<script>` を含めても実行されない。
- 6,000 件の DB で、一覧が 2 秒以内に表示される。

---

### R26 [P0] Windows のパスの扱いで gate を素通りし、日本語名は解析できない

確認:実行

#### ① 修正すべきこと

- `--diff-hunk 'ctl\a.c|1|1'` のように `\` で書くと、欠陥が対象外とされて **gate が通る**。`/` で書けば正しく失敗する。
- `日本語.c` のように ASCII 以外を含むパスは解析できない。
- SARIF の `uri` に `\` と空白をそのまま書く。URI として不正なため、GitHub Code Scanning などで位置が結び付かないおそれがある。
- `--diff-aware <ref>` は git を呼ばず、変更範囲を手で渡す必要がある。

対応:

- パスを「プロジェクト相対・`/` 区切り・UTF-8」に正規化する関数を 1 つ作り、比較・保存・出力のすべてで使う。
- コマンドラインは `wmain` で受け取り、libclang には UTF-8 で渡す。
- SARIF は RFC 3986 に従ってエスケープし、`uriBaseId` を付ける。
- 指定した hunk のファイルが解析対象に 1 つもなければ exit 3 にする。`git diff` から範囲を自動で取得する。

#### ② 検出するテスト

```cpp
TEST(R26, SarifUriIsAValidUriReference) {
  report::Report rep;
  analysis::AnalysisResult row;
  analysis::Defect d;
  d.checker.id = "KGM-NUL-001";
  d.location.file = "src\\my dir\\a.c";
  d.location.line = 1;
  row.defects.push_back(d);
  rep.results.push_back(row);
  const std::string j = report::sarifToJson(rep).json;
  EXPECT_NE(j.find("src/my%20dir/a.c"), std::string::npos) << j;
}

TEST(R26, NonAsciiPathIsAnalyzed) {
  TempDir t;
  const fs::path p = t.root / fs::path(u8"日本語.c");
  std::ofstream(p) << "int f(void){ int *q=0; return *q; }\n";
  const auto r = runCli("analyze \"" + t.root.generic_string() + "\" --out \"" + t.path("o/r.json") + "\"");
  EXPECT_EQ(r.code, 0) << r.out;
}

TEST(R26, DiffHunkMatchesRegardlessOfSeparator) {
  TempDir t;
  std::string file = t.write("a.c", "int f(void){ int *p=0; return *p; }\n");
  std::replace(file.begin(), file.end(), '/', '\\');
  const auto r = runCli("analyze \"" + t.root.generic_string() + "\" --out \"" + t.path("o/r.json") +
                        "\" --gate-max-defects 0 --diff-aware main --diff-hunk \"" + file + "|1|1\"");
  EXPECT_EQ(r.code, 1) << r.out;
}
```

**実行結果**:RED 3 件。

#### ③ 完了条件

- 絶対・相対、`/`・`\`、ドライブ名の大文字・小文字、別ディレクトリの同名ファイルについて、hunk と関数の両方の絞り込みをテストしている。
- 出力した SARIF が、公式の 2.1.0 スキーマ検証に合格する。

---

### R27 [P1] CWE・標準規約・重大度の対応が誤っている

確認:実行・コード

#### ① 修正すべきこと

監査に使う情報なので、誤りは製品の信頼に直結する。

| 対象 | 現状 | あるべき値 |
|---|---|---|
| 常に真 / 常に偽の検査 | CWE-570 / 571(逆) | 571 / 570 |
| NULL の逆参照 | CERT MEM03-C | EXP34-C |
| リーク | CERT MEM03-C | MEM31-C |
| 二重解放 | CERT MEM03-C | MEM30-C(要原典確認) |
| ゼロ除算 | CERT INT34-C | INT33-C |
| 整数オーバーフロー | MISRA C 10.8、C++ 0-1-1 | 該当しないため削除 |
| DIV_BY_ZERO、INTEGER_OVERFLOW、UNINIT_PTR の影響度 | Medium | High(仕様 03) |
| NULL_ARITH、NULL_RETURNS の影響度 | High | Medium(仕様 03) |
| USE_AFTER_FREE、DOUBLE_FREE の integrity | 2 | 4(仕様 03) |

対応:対応表を 1 つのデータファイルにまとめ、checker・仕様の表・SARIF をそこから作る。integrity は、R02 の移行後に実際の根拠の強さに合わせて付ける。

#### ② 検出するテスト

```cpp
TEST(R27, TaxonomyMatchesTheStandards) {
  auto find = [](const char* src, const char* name) {
    for (const auto& d : analyzeSource(src))
      if (d.checker.name == name)
        return d;
    return analysis::Defect{};
  };
  const auto null = find("int f(void){ int *p=0; return *p; }", "FORWARD_NULL");
  ASSERT_FALSE(null.taxonomy.standards.empty());
  EXPECT_EQ(null.taxonomy.standards[0].second[0], "EXP34-C");
  const auto div = find("int f(void){ int d=0; int x=1/d; return x; }", "DIV_BY_ZERO");
  ASSERT_FALSE(div.taxonomy.standards.empty());
  EXPECT_EQ(div.taxonomy.standards[0].second[0], "INT33-C");
  EXPECT_EQ(div.impact, analysis::Impact::High); // spec 03 KGM-INT-002
  const auto taut = find("int f(void){ int d=0; if(d==0) return 1; return 0; }", "DEAD_ERROR_CHECK");
  ASSERT_FALSE(taut.taxonomy.cwe.empty());
  EXPECT_EQ(taut.taxonomy.cwe[0], 571) << "常に真は CWE-571";
}
```

**実行結果**:RED 1 件。

#### ③ 完了条件

- 対応表の各行に、原典の版と参照先が書かれている。
- 仕様 03 の表と `rules list` の ID・名称・影響度・CWE が、全 checker で一致する(CI で確認)。

---

### R28 [P1] serve が別サイトからの更新を受け付け、1 接続で止まる

確認:実行

#### ① 修正すべきこと

127.0.0.1 だけで待ち受けているが、`Host` と `Origin` を確かめない。DNS リバインディングなどで、悪意のあるページから triage の状態を書き換えられるおそれがある。`Host: evil.example` の PATCH が成功することを確認した。また、1 本ずつ処理してタイムアウトもないため、何も送らない接続が 1 本あると他の要求が止まる。小文字のヘッダ名と、分割して届く本体も扱えない。

- `Host` は許可リストで、更新系は `Origin` とトークンでも確認する。
- 実績のある HTTP ライブラリに置き換え、受信の時間制限・サイズ上限・同時接続を設ける。

#### ② 検出するテスト

```cmake
find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_test(NAME Serve.Security COMMAND Python3::Interpreter
  ${CMAKE_CURRENT_SOURCE_DIR}/serve_security_test.py $<TARGET_FILE:kagami>)
```

`tests/serve_security_test.py`:

```python
"""usage: serve_security_test.py <kagami.exe> — 終了コード 0 で合格。標準ライブラリのみ。"""
import os, socket, subprocess, sys, tempfile, time

exe, fails = sys.argv[1], []
with socket.socket() as s:
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
db = os.path.join(tempfile.mkdtemp(), "k.db")
srv = subprocess.Popen([exe, "serve", "--db", db, "--port", str(port)],
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

def connect():
    for _ in range(50):
        try:
            c = socket.create_connection(("127.0.0.1", port), timeout=3)
            return c
        except OSError:
            time.sleep(0.1)
    raise SystemExit("server did not start")

def request(*parts):
    """parts を別々の TCP セグメントで送り、応答の先頭行を返す。"""
    with connect() as c:
        try:
            for i, p in enumerate(parts):
                if i:
                    time.sleep(0.3)
                c.sendall(p)
            return c.recv(4096).split(b"\r\n")[0].decode()
        except OSError as e:
            return "ERR " + type(e).__name__

def check(name, got, want):
    ok = any(w in got for w in want)
    print(("ok   " if ok else "FAIL ") + name + ": " + got)
    if not ok:
        fails.append(name)

try:
    host = b"Host: 127.0.0.1:%d\r\n" % port
    body = b'{"state":"fp"}'
    patch = b"PATCH /api/defects/none HTTP/1.1\r\n"
    length = b"Content-Length: %d\r\n\r\n" % len(body)
    # 1. 正当な要求(存在しない id なので 404)
    check("same-origin", request(patch + host + length + body), ["404"])
    # 2. DNS rebinding / 別オリジンからの更新は拒否
    check("foreign Host", request(patch + b"Host: evil.example\r\n" + length + body), ["403", "421"])
    check("foreign Origin", request(patch + host + b"Origin: http://evil.example\r\n" + length + body), ["403"])
    # 3. ヘッダ名は大文字小文字を区別しない。本体が分割到着しても読み切る
    check("lower-case split body", request(patch + host + length.lower(), body), ["404"])
    # 4. 無言の接続が 1 本あっても他の利用者を待たせない
    idle = connect()
    time.sleep(0.2)
    check("idle peer", request(b"GET /api/rules HTTP/1.1\r\n" + host + b"\r\n"), ["200"])
    idle.close()
finally:
    srv.kill()
sys.exit(1 if fails else 0)
```

実行結果:正当な要求の 1 項目だけが合格し、`foreign Host`・`foreign Origin`・`lower-case split body`・`idle peer` の 4 項目が失敗した(**RED**)。

#### ③ 完了条件

- 上のスクリプトが exit 0 になる。
- 上限を超えるヘッダと本体に 431 と 413 を返し、サーバーは動き続ける。

---

### R29 [P0] 新規 clone からビルドできない

確認:実行

#### ① 修正すべきこと

- `src/CMakeLists.txt` は `samples/external/sqlite/sqlite3.c` をコンパイルするが、`samples/external/` は gitignore の対象である。CI は、取得処理を Configure と Build の **後** に置いている。
- `CMakePresets.json` は `"minor": 26` と書くべき所が `"26": 0` で、CMake が読み込みを拒否する。
- `libclang.dll` を前提にしており、Linux で frontend が有効にならない見込み(コードから判断)。NFR-PORT は P1 に Linux を含む。
- CI は LLVM の版を固定していない。

対応:

- SQLite は `third_party/` に置くか、版とハッシュを固定した FetchContent で取得する。サンプル用のコードと、製品の依存を分ける。
- Presets を直し、CI でも同じ preset を使う。
- LLVM の版を固定し、Linux のジョブを追加する。

#### ② 検出するテスト

CI の最初のジョブとして実行する(PowerShell):

```powershell
$ErrorActionPreference = 'Stop'
$work = Join-Path ([IO.Path]::GetTempPath()) ("kagami-clean-" + [guid]::NewGuid())
git clone --quiet . $work
if ($LASTEXITCODE) { exit 1 }
Push-Location $work
try {
  cmake --list-presets;                    if ($LASTEXITCODE) { exit 1 }
  cmake --preset default;                  if ($LASTEXITCODE) { exit 1 }
  cmake --build --preset default --parallel; if ($LASTEXITCODE) { exit 1 }
  ctest --preset default -E sqlite;        if ($LASTEXITCODE) { exit 1 }
} finally { Pop-Location }
```

このスクリプト全体は実行していない。同じ手順のうち次の 2 つを新規 clone で行い、どちらも失敗した(**RED**)。

- `cmake --list-presets` → `Invalid extra field "26" in "cmakeMinimumRequired"`
- `cmake -S . -B … -G "Visual Studio 17 2022"` → `Cannot find source file: …/samples/external/sqlite/sqlite3.c`

#### ③ 完了条件

- 上の手順が、Windows と Linux の CI で、サンプルを事前に取得しなくても通る。
- LLVM と SQLite の版がリポジトリ内の 1 か所で決まり、`kagami version` に表示される。

---

### R30 [P1] 性能の受入が、実際の性能を測っていない

確認:実行・コード

#### ① 修正すべきこと

- `StyleBudget.SpeedRatio` が比べるのは、空の loop を回す模擬 checker である。実際の checker で測ると、style-only は約 2.1 倍で、仕様の 5 倍に届かない(cJSON、Debug、3 回の中央値)。
- `Acceptance.RecordedBudgets` は、CSV に書かれた過去の数値を読むだけである。
- bench の「incremental」はハッシュ計算の時間で、再解析を含まない(AGENTS.md に記載済み)。
- roadmap は「約 10 万行の C と C++ を 1 つずつ」を求めるが、測定対象は 2 つとも C で規模も小さい。

対応:Release ビルドと実際の checker で測る。C++ のプロジェクトを加え、メモリの最大値も記録する。style-only が遅い主因は解析時間の大半を占める parse とみられるため、5 倍が妥当かどうかも見直す(R31)。

#### ② 検出するテスト

`tools/check-style-speed.py`:

```python
"""usage: check-style-speed.py <kagami.exe> <dir> <必要倍率> — 実 checker での style-only 速度比。0 で合格。"""
import os, statistics, subprocess, sys, tempfile, time

exe, src, need = sys.argv[1], sys.argv[2], float(sys.argv[3])
out = os.path.join(tempfile.mkdtemp(), "r.json")

def median_ms(*extra):
    ms = []
    for _ in range(3):
        t = time.perf_counter()
        subprocess.run([exe, "analyze", src, "--out", out, "--jobs", "1", *extra],
                       check=True, stdout=subprocess.DEVNULL)
        ms.append((time.perf_counter() - t) * 1000)
    return statistics.median(ms)

full, style = median_ms(), median_ms("--style-only")
print(f"full={full:.0f}ms style={style:.0f}ms ratio={full / style:.2f} need={need}")
sys.exit(0 if full / style >= need else 1)
```

実行結果:`full=2150ms style=1014ms ratio=2.12 need=5.0`(**RED**)。

#### ③ 完了条件

- Release ビルドで、仕様に定めた倍率以上になる。
- 約 10 万行の C と C++ の各 1 件について、行数・コア数・時間・最大メモリ・コミットを記録している。
- 増分の時間が、変更の検出から再解析・保存までを含む。
- CI で前回の記録より 20% 以上遅くなると失敗する。

---

### R31 [P1] 仕様どうしが矛盾している

確認:実行・コード

#### ① 修正すべきこと

| 箇所 | 矛盾 | 提案 |
|---|---|---|
| 01 NFR-PERF | 65,000 LOC/分/コアと「100 万行・16 コア・15 分」が一致しない。後者は約 4,200 LOC/分/コア | 15 分のほうに統一し、前者は削除 |
| 01 NFR-PERF | lint は「3 倍以上」、style は「5 倍以上」 | 両者の違いを定義するか、1 つにまとめる |
| 01 NFR-PREC と 05 | P1 の検出率が 85% と 75% | 05 の段階目標に統一 |
| 06 §3・§12 と 03 | missingInclude が STY-018/019 と STY-023/024 | 03 に統一 |
| 02・03・00 の MISRA の例 | R11.4 を「void\*→関数ポインタ」とする。R11.4 はポインタと整数の変換 | 関数ポインタの例は R11.1 に変更 |
| 03 §189–191 | R11.8 を「ポインタ演算」、R16.1 を「文書系」とする | R11.8 は const/volatile の除去。R16.1 は switch の形(要原典確認) |
| 03 の CWE | INVALID_FREE と DELETE_MISMATCH が 468、先頭側の超過が 788 | 590/763、762、786(要原典確認) |
| 02・05 と実装 | LLVM 19.x 固定に対し、実際は 23.1.5 | 実際に固定する版を記載 |
| 03 §10 | 小節の番号が 5.1–5.3 | 10.1–10.3 に修正 |

#### ② 検出するテスト

`tools/check-spec.py`(R32 と共用):

```python
"""usage: check-spec.py <repo> <kagami.exe> — 仕様・実装・進捗表の食い違いを列挙する。0 で合格。"""
import json, re, subprocess, sys
from pathlib import Path

repo, exe = Path(sys.argv[1]), sys.argv[2]
read = lambda p: (repo / p).read_text(encoding="utf-8")
errors = []

# 1. P1 checker はすべて登録済みであること
spec = read("docs/spec/03-checkers.md")
rows = [[c.strip() for c in l.strip().strip("|").split("|")] for l in spec.splitlines() if l.startswith("| KGM-")]
p1 = {r[0]: r[1] for r in rows if r[-1] == "P1"}
rules = subprocess.run([exe, "rules", "list"], capture_output=True, text=True).stdout
have = set(re.findall(r"KGM-[A-Z]+-\d+", rules))
for i in sorted(set(p1) - have):
    errors.append(f"P1 checker 未実装: {i} {p1[i]}")

# 2. 06 が missingInclude に割り当てた ID が、03 の missingInclude 群と一致すること
want = {r[0] for r in rows if "missingInclude" in r}
for line in read("docs/spec/06-oss-parity.md").splitlines():
    m = re.search(r"missingInclude.*KGM-STY-(\d+)/(\d+)", line)
    if m and {f"KGM-STY-{n}" for n in m.groups()} != want:
        errors.append(f"ID 不一致(06): {line.strip()} / 03 は {sorted(want)}")

# 3. P1 の CLI コマンドが存在すること(unknown command にならない)
for cmd in ("build", "capture"):
    out = subprocess.run([exe, cmd], capture_output=True, text=True, errors="replace")
    if "unknown command" in out.stdout + out.stderr:
        errors.append(f"P1 コマンド未実装: {cmd}")

# 4. CMakePresets.json の最低バージョン欄
cm = json.loads(read("CMakePresets.json"))["cmakeMinimumRequired"]
if set(cm) - {"major", "minor", "patch"}:
    errors.append(f"CMakePresets.json: 不正なキー {sorted(set(cm) - {'major', 'minor', 'patch'})}")

print("\n".join(errors) or "ok")
sys.exit(1 if errors else 0)
```

実行結果:ID の不一致 2 件、P1 checker の未実装 13 件、P1 コマンドの未実装 2 件、Presets の不正キー 1 件を報告し、exit 1(**RED**)。性能値と MISRA の説明は機械的に判定できないため、人手で確認する。

#### ③ 完了条件

- 上のスクリプトが exit 0 になり、CI で毎回動く。
- 表の全行について、採用した値と理由が仕様の変更履歴に残っている。
- MISRA・CERT・CWE の記述を、原典を持つ人が確認している。

---

### R32 [P1] P1 の未実装が「完了」と記録されている

確認:実行

#### ① 修正すべきこと

T-01…T-71 はすべて `[x]` だが、仕様で P1 とされる次のものがない。

- style 系の checker 13 件(STY-002、004、005、007–015、023)
- `kagami build` と `kagami capture`(R22)、`analyze` の `--config`、`--enable`、`--check-level` など
- インライン suppression(R20)

README は Phase 1 が未完了で「56 タスク」、0003 は「計 73 タスク」としながら ID は T-71 までで、数も合わない。

- 未実装の項目を 1 つずつ「実装する」か「P2 へ移す」かに決め、仕様とタスク表の両方に反映する。
- 要件 ID → タスク → テスト名の対応表を作り、テストのない要件を完了にしない。

#### ② 検出するテスト

R31 の `tools/check-spec.py` の検査 1 と 3 が該当する。`P1 checker 未実装: KGM-STY-002 UNUSED_PARAMETER` など 13 件と、コマンド 2 件を検出した(**RED**)。

#### ③ 完了条件

- `check-spec.py` が exit 0 になる。
- P1 の全要件に、対応するテスト名または延期の決定が書かれている。
- README・AGENTS.md・0003 の状態とタスク数が一致する。

---

### R33 [P2] libclang C API を続けるかどうかの判断基準がない

確認:コード

#### ① 修正すべきこと

ADR 0001 は C++ API への移行手順を示しているが、いつ、何をもって移るかが決まっていない。R04 と R10 の修正は C API でも可能なので、すぐに移る必要はない。ただし、次は C API では足りない可能性が高い。

- 暗黙変換の種類と変換前後の型(MISRA の essential type に必要)
- 暗黙のデストラクタ、一時オブジェクト、例外時の後始末を含む CFG
- テンプレートの具体化、仮想呼び出しの解決、マクロ展開の履歴

**推奨**(Codex と同じ結論):当面は C API を維持し、Phase 2 の前に同じ IR を出す C++ API 版を小さく試作して比べる。なお、現在の LLVM の配布物には C++ API のヘッダが含まれないため、入手方法も決める必要がある。

#### ② 検出するテスト

両方の実装に同じ入力を与えるテストを作る。次は比較の骨子で、`makeFrontend` は R33 で新設するため、**現状ではコンパイルできず未実行**である。

```cpp
class FrontendParity : public ::testing::TestWithParam<const char*> {};

TEST_P(FrontendParity, SemanticFactsArePresent) {
  TempDir t;
  const std::string file = t.write("a.cpp",
      "struct R{ ~R(); };\n"
      "void g(long long);\n"
      "void f(int i){ R r; g(i); }\n");           // 暗黙変換と暗黙デストラクタ
  auto parsed = makeFrontend(GetParam())->parse(file);
  ASSERT_TRUE(parsed.ok) << parsed.error;
  const std::string ir = ir::dumpText(parsed.tu);
  EXPECT_NE(ir.find("ImplicitCast IntegralCast int -> long long"), std::string::npos) << ir;
  EXPECT_NE(ir.find("ImplicitDtor R::~R"), std::string::npos) << ir;
}
INSTANTIATE_TEST_SUITE_P(Backends, FrontendParity, ::testing::Values("libclang-c", "clang-cpp"));
```

#### ③ 完了条件

- 上の 3 分野について、2 つの方式の可否・速度・メモリ・配布サイズを並べた結果が ADR に記録されている。
- Phase 2 で必要なルールごとに、使う方式が決まっている。
- 必要な情報が取れないルールを「準拠」と表示しない。

---

### R34 [P2] fuzz が parse までしか通らない

確認:実行

#### ① 修正すべきこと

`tools/fuzz/fuzz_main.cpp` は frontend の `parse` だけを呼ぶ。CFG・checker・レポートは対象外である。R24 の 2 つのクラッシュは、fuzz が executor まで届いていれば見つけられた種類の問題である。既存の種 `samples/fuzz` は、`analyze` では落ちないが、executor に通すと落ちる(下のテスト)。

- 子プロセスで parse → CFG → executor → 全 checker → JSON/SARIF まで通す。
- compile_commands.json、設定ファイル、HTTP 要求の読み取りにも、それぞれ入口を作る。
- Clang の AddressSanitizer と UndefinedBehaviorSanitizer を使うジョブを加える。

#### ② 検出するテスト

まず、全関数を CFG と executor に通すテストを加える(`review_test.cpp` の末尾に追加する)。

```cpp
TEST(R34, WholePipelineSurvivesTheSeedCorpus) {
  analysis::CheckerRegistry reg;
  ASSERT_TRUE(cli::registerDefaultCheckers(reg));
  for (const char* dir : {"/fuzz", "/broken.c", "/cpp17.cpp"}) {
    const fs::path root = std::string(KAGAMI_SAMPLES_DIR) + dir;
    std::vector<fs::path> files;
    if (fs::is_directory(root)) {
      for (const auto& e : fs::recursive_directory_iterator(root))
        if (e.is_regular_file()) files.push_back(e.path());
    } else {
      files.push_back(root);
    }
    for (const auto& f : files) {
      SCOPED_TRACE(f.generic_string());
      frontend::ClangFrontend fe;
      auto parsed = fe.parse(f.generic_string());
      if (!parsed.ok) continue;
      for (auto* fn : ir::collectFunctions(parsed.tu)) {
        if (auto cfg = midend::buildCfg(fn)) {
          analysis::AnalysisBudget b = analysis::budgetForLevel(analysis::CheckLevel::Fast);
          engine::executeFunction(*cfg, *fn, b);
        }
      }
      analysis::runAnalysis(parsed.tu, reg);
    }
  }
}
```

**実行結果**:RED。`samples/` の既存ファイルだけでアクセス違反(0xC0000005)が起きた。§1 の件数には含めていない。

#### ③ 完了条件

- 上のテストが合格し、CI の 60 秒の fuzz が全工程を通る。
- Sanitizer を有効にして 1 時間動かし、報告が 0 件。
- 見つかったクラッシュの入力が、回帰テストとして残っている。

## 5. 今回確認していないこと

- sqlite のテスト(`KAGAMI_FULL_SAMPLES=1`)は実行していない。
- Release ビルド、Linux、GitHub Actions 上での動作は試していない。R29 の CI の指摘は、手元の新規 clone で同じ手順を行った結果に基づく。
- `ssa`・`da`・`value`・`manifest`・`macros` と一部の checker は、コードを通読していない。ただし checker は 25 個とも、プローブ・cJSON・zlib の実行対象には含まれている。
- cJSON と zlib の全報告を人手で正誤判定してはいない。そのため、実プロジェクトでの誤検出率は数値で示していない。
- CWE・CERT・MISRA のうち、CERT の EXP34-C・MEM31-C・INT33-C と MISRA C:2012 の R11.1・R11.4・R11.8・R10.8 は公開資料で題名を確認した。CWE の番号と MISRA R16.1 は手元の知識による。修正時に原典で確かめること。

参照した資料:[SEI CERT C 2016](https://resources.sei.cmu.edu/downloads/secure-coding/assets/sei-cert-c-coding-standard-2016-v01.pdf)、[MathWorks CERT C 一覧](https://www.mathworks.com/help/bugfinder/cert-c-rules-and-recommendations.html)、[SciTools MISRA C 2012 一覧](https://docs.scitools.com/codecheck/MISRA_C_2012.html)、[MathWorks MISRA C:2012 一覧](https://www.mathworks.com/help/bugfinder/misra-c-2012-reference.html)
