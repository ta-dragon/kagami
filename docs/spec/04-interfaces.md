# 鏡 (KAGAMI) 仕様書 — 04. インターフェース

CLI・設定ファイル・suppression・レポート形式・SARIF・ダッシュボード API・quality gate・保存レイアウトを定義する。

---

## 1. CLI

実行名: `kagami`。全コマンドで共通オプション:

| オプション | 説明 |
|---|---|
| `--project <PATH>` | プロジェクトルート(既定: カレント、`.kagami/` を探す) |
| `--db <PATH>` | ストア/DB の上書き場所 |
| `--jobs <N>` | 並列数(既定: コア数、メモリバジェットで自動調整) |
| `--json` | 機械可読出力(全コマンド) |
| `--verbose` / `-v` | 段階ログ |
| `--no-color` | 色分け無効 |

**既定の DB**(全コマンド共通): `--db` があればそれ。なければ `<project>/.kagami/kagami.db`。
`<project>` は `--project`、なければ `analyze` では解析ディレクトリ、それ以外では `.kagami/` を
持つ最も近いカレントの祖先、どれもなければカレントディレクトリ。DB を作るのは書き込む
コマンド(`capture`・`build`・`analyze`・`incremental`・`rules set`)だけで、ほかのコマンドは DB がなければ
エラー(終了コード 3)になり、ファイルを作らない。`.kagami/` は解析・ハッシュの対象外。

**snapshot ID**: ID を受け取る所では `latest`(最後に解析した snapshot)も使える。
存在しない snapshot・defect の指定は終了コード 3。

### 1.1 `kagami build` — ビルド傍受

```
kagami build [--snapshot <ID>] [--db <PATH>] [--project <DIR>] [--keep-failed] -- <ビルドコマンド…>
  --snapshot <ID>       スナップショット ID(既定: 自動採番 + タイムスタンプ)
  --keep-failed         ビルドが失敗しても、記録できた分を snapshot にする
```

`--` 以降は引数の配列のまま起動する(シェルを介さない。`.cmd`/`.bat` だけは
`cmd.exe` で実行し、`"`・`%`・改行を含む引数は拒否する)。子プロセスの PATH の先頭に、
kagami 自身を `cl`・`clang-cl`・`clang`・`clang++`・`gcc`・`g++`・`cc`・`c++`
(PATH にあるものだけ)として置く。各ラッパは引数(応答ファイルは展開済み。`cl` は
環境変数 `CL`・`_CL_`・`INCLUDE` も)を記録して本物へそのまま渡す。親プロセスの環境は
変更せず、記録は実行ごとの一時ディレクトリに置くので、同時に実行しても混ざらない。

**制限**: コンパイラをフルパスで呼ぶビルド(CMake が生成したもの、MSBuild など)は
傍受できない。その場合は compile_commands.json を `capture` する。

**終了コード**: ビルドが失敗したら、そのビルドの終了コードをそのまま返し、snapshot は
作らない(`--keep-failed` を除く)。コンパイラの呼び出しが 1 件も記録できなければ 2。

### 1.2 `kagami capture` — 直接取り込み

```
kagami capture --compile-db <PATH> [--snapshot <ID>] [--db <PATH>] [--project <DIR>]
```

解析はせず、翻訳単位(TU)の一覧だけを snapshot に保存する。内容は引数の配列、
ディレクトリ、出力名、言語、規格、内容ハッシュ。`--scan` は未実装。

- JSON は厳密に読み、誤りは `line L, column C` または `entry N` を示して終了コード 2。
- `arguments` があればそのまま使う。`command` は、`directory` がドライブ/UNC パスか、
  コンパイラが `cl`・`clang-cl`・`*.exe` なら Windows の規則(MSVC CRT)、
  それ以外は POSIX シェルの引用規則で分割する。応答ファイルも同じ規則。
- 応答ファイル `@file`(UTF-8、BOM 付き UTF-16、入れ子、`directory` 基準)は取り込み時に
  展開する。読めなければ終了コード 2。
- 相対パス(ソース、`-I`・`-isystem`・`-include`・`/I`・`/FI` など)は `directory` 基準。
- 同じファイルの別構成(フロントエンド引数が異なるもの)は別の TU として保持し、両方
  解析する。同じ defect は 1 件にまとめる。
- C/C++ ソース(`.c .cc .cpp .cxx .c++`、または `-x`・`/TP`・`/TC` 指定)のない項目は除く。

**引数の変換**: `cl`・`clang-cl` のコマンドは clang の cl ドライバ
(`--driver-mode=cl`)で解釈する。出力・依存関係・警告・最適化などの指定は捨て、
マクロ、インクルード、言語規格、言語・ターゲットに関わる指定は残す。どちらでもない
指定は渡さず、`analyze` が `ignored compiler options: …` として表示する。
コンパイラ固有の組み込みマクロやシステムインクルード(GCC、クロスコンパイラ)は
再現しない。

**プロジェクトルート**(レポートの相対パスの基準。snapshot に保存する):
`--project`。なければ、全ソースを含む最初のもの — 既定のプロジェクト(`.kagami/` を持つ
祖先、なければカレント)、compile_commands.json のディレクトリ、その親。どれもなければ
全ソースの共通の祖先。

### 1.3 `kagami analyze` — 解析

```
kagami analyze <DIR | snapshot-id | latest-captured>
  --dir <DIR>              引数をディレクトリとして扱う
  --captured <ID>          引数を捕捉済み snapshot として扱う
  --config <PATH>          kagami.yaml(既定: プロジェクト設定)
  --only <ID…>             対象 checker のみ(例: KGM-NUL-001,forward_null)
  --exclude <ID…>          除外
  --min-integrity <1-4>    報告する integrity 下限
  --diff <REF>             差分解析(前 snapshot/ git ref)
  --baseline <ID>          baseline 比較(差分レポート)
  --no-interproc           関数内解析のみ(高速)
  --budget <GB>            メモリバジェット
  --timeout <SEC>          checker 1 関数の時間上限
  --check-level <L>        fast | normal | exhaustive(予算プロファイル)
  --enable <groups>        enable groups(style,modernize,performance,security,…)
  --diff-aware <REF>       diff hunk 内のイベントのみ報告(行レベル)
  --diff-aware-func        diff で触れた関数内の全 defect を報告
  --diff-hunk <FILE|START|END>   行範囲を直接指定(繰り返し可)
  --diff-function <FILE|FUNCTION> 関数を直接指定(繰り返し可)
  --allow-partial          解析できなかった TU があっても終了コード 0/1 にする
  --out <PATH>             レポートの出力先(--no-store のときは必須)
  --snapshot <ID>          作成する snapshot の ID(既存・`latest` は終了コード 3)
  --no-store               snapshot を保存しない
  --header-filter <REGEX>  ヘッダ内の defect を、相対パスが一致するものだけ報告
  --system-headers         システムヘッダも解析・報告する
  --warnings-as-errors     指定 glob の checker を error 化(gate 反映)
```

**入力の区別**: 位置引数は、既存のディレクトリならそのディレクトリ、そうでなければ
`capture`/`build` が作った snapshot の ID(`latest-captured` は未解析の中で最新のもの)。
どちらでもなければ終了コード 3。`<DIR>` の解析は compile_commands.json を自動では使わない。

**捕捉済み snapshot の解析**: TU ごとの引数で解析し(`--clang-arg` は末尾に追加)、
その snapshot に結果を 1 トランザクションで書き込む。書き込めるのは 1 回だけで、解析後の
snapshot は `latest` になる。解析済みの ID をもう一度指定すると終了コード 3。
`--snapshot <新ID>` は同じ TU を新しい snapshot に解析し、`--no-store` は保存せずに
解析する。未解析の snapshot に対する `report`・`diff` は終了コード 3。
取り込み後に内容が変わったソースは件数を表示する。

**ヘッダ**: clang がシステムヘッダと判定するファイル(MSVC/SDK、`-isystem` など)は、
既定では関数本体を解析せず、そこの defect も報告しない(`--system-headers` で有効)。
`--header-filter` は ECMAScript 正規表現の部分一致で、解析ディレクトリからの相対パス
(外側は絶対パス)と比べる。スキャンした TU 内の defect には影響しない。既定は全
プロジェクトヘッダ。除いた件数は `filtered` に含める。正規表現が不正なら終了コード 3。
複数の TU から見つかった同じ defect(checker・ファイル・行・列・関数・注記が一致)は
1 件にまとめ、`occurrenceTus` に TU の一覧を出す
(1 TU だけなら `occurrenceTus` は出さない)。位置はマクロの展開箇所(マクロ引数は
引数を書いた位置)で、定義側の行は `notes` に出す。JSON には defect のない関数の行を
出さない。解析した関数数は本体のある関数だけを数え、CLI の `analyze:` 行に出す。

**保存**: `analyze` は解析後に snapshot を 1 件、1 トランザクションで保存し、
`snapshot: <id>` を表示する(生成 ID は `snap-YYYYMMDD-HHMMSS-<hex 4 桁>`、時刻は UTC)。
内容は関数、defect(位置・イベント・ノート)、TU(状態・診断・include・内容ハッシュ)、
解析オプション、ツール版、作成時刻。保存するのは絞り込み前の全結果で、
`--min-integrity`・`--header-filter`・diff-aware はレポートと gate だけに効く。保存に失敗した場合は
終了コード 2 で、snapshot は残らない。

**issue の履歴**: 同じ fingerprint の defect は 1 つの issue。最初・最後の snapshot と
出現回数を snapshot をまたいで持ち、triage の状態は次の snapshot に引き継ぐ。
同じ内容の解析を繰り返すと、snapshot の canonical hash(出現回数と snapshot ID を含まない)
は一致する。

**TU の状態**: 各 TU は `complete`(error 診断なし)、`partial`(error 診断あり)、
`failed`(fatal 診断、AST なし、読み取り不可)のいずれか。`complete` でない TU は
ファイル名と診断を CLI・JSON・SARIF・HTML に出力し、他の TU の解析は続ける。
gate は `gate inconclusive` となり、`gate passed` は出力しない。`--allow-partial`
を付けると終了コードは 0/1 に戻る(TU の一覧は出力する)。
なお libclang の KeepGoing 解析では、見つからない `#include` は error(`partial`)になる。

**差分指定**: `--diff-aware <REF>` に `--diff-hunk` がなければ
`git diff --unified=0 <REF>` と未追跡ファイル(全行)から範囲を得る。git はシェルを
介さず起動し、`-` で始まる REF は拒否する。`--diff-aware-func` は
`--diff-function` の指定が必要。明示した `--diff-hunk` / `--diff-function` の
ファイルが解析対象の TU・ヘッダに一つもなければ終了コード 3。
相対パスは解析ディレクトリ、次にカレントディレクトリの順で解決する。

**パス**: 引数・内部表現・出力は UTF-8。比較は区切り(`/` `\`)を区別せず、
Windows では大文字・小文字も区別しない。レポート内のパスは解析ディレクトリからの
相対パス(外側のファイルは絶対パス)で、区切りは `/`。

```console
$ kagami analyze snap-20261224-1830-a1b2 --jobs 16
[parse]    142/142 TUs (3.2s)
[midend]   index, CFG, callgraph (2.1s)
[analyze]  11,842 functions, 412,000 paths explored (8.4s)
[store]    1,204 defects (H:87 M:511 L:606), 214 new vs baseline
→ report: kagami report --format html
```

### 1.4 `kagami report` — レポート生成

```
kagami report [snapshot-id]
  --format html|json|sarif|csv|junit   (既定: html)
  # snapshot-id 省略時は最後に解析した snapshot。無ければ終了コード 3。
  # --out 省略時は stdout。同じ解析の JSON は analyze --out の出力と一致する。
  --out <DIR>                           (既定: .kagami/reports/<id>)
  --baseline <ID>                       差分レポート
  --pack <pack>                         特定 Pack のみ
```

### 1.5 `kagami serve` — ダッシュボード

```
kagami serve [snapshot-id]
  --port <N>        (既定: 8710)
  --open            ブラウザ起動
```

### 1.6 `kagami snapshot` — スナップショット管理

```
kagami snapshot list [--limit N]
kagami snapshot show <ID>          # stats・TU 数・defect 内訳・checksum
kagami snapshot delete <ID…>
kagami snapshot export <ID> <OUT>  # バンドル(JSON/zip)
```

### 1.7 `kagami diff` — 差分

```
kagami diff <BASE…SNAP> [--format table|json|sarif]
  # added / fixed / unchanged / unknown を一覧化(状態変化・再出現は未実装)
  # unknown: base にだけある defect のうち、その TU(ヘッダなら include する TU の
  #          どれか)が target で complete でないもの。fixed にはしない。
```

### 1.8 `kagami baseline` — ベースライン

```
kagami baseline create <SNAP> --name <NAME>
kagami baseline apply <NAME|ID>      # プロジェクトの基準に設定
kagami baseline list
```

### 1.9 `kagami triage` — 状態操作

```
kagami triage list [--state new|confirmed|fp|fixed|deferred] [--checker <ID>] [--impact High]
kagami triage set <DEFECT-ID|fingerprint> --state <STATE> [--comment "..."] [--expires <DATE>]
kagami triage log <DEFECT-ID>
```

`list` は issue ごとに最新の出現を 1 行で表示する。`set` の状態は issue に保存し、
過去と以後の snapshot の同じ fingerprint に反映する。

### 1.10 `kagami rules` — ルール管理

```
kagami rules list [--pack MISRA-C:2012] [--kind rule|defect|metric] [--enabled]
kagami rules show <ID|NAME>          # 説明・CWE・標準対応・設定(手動レビュー含む)
kagami rules set <ID> --enabled=false | --impact Low | --integrity 3
kagami rules pack list|show <PACK>
kagami rules load <PLUGIN-DYNLIB>    # プラグイン取り込み
```

`rules set --enabled=true|false` は DB に保存し、以後の `analyze`・`rules`・`serve` が従う
(`--db :memory:` は保存できないので終了コード 3)。

### 1.11 `kagami config` / `kagami metrics`

```
kagami config init [--template minimal|coverity|misra]
kagami config validate
kagami metrics [--format table|json] [--top N] [--by complexity|defects|npath]
```

---

### 1.12 `kagami fix` — 自動修正

```
kagami fix [snapshot-id]
  --only <ID…>             対象 checker(既定: fixable checker、MOD 系が有効)
  --dry-run                patch 预览(既定: 未指定時も dry-run 表示)
  --out <DIR|->            in-place 適用(DIR)または patch 出力(-)
  --verify                 適用後に再パースし検証
  --export-fixes <YAML>    clang-tidy --export-fixes 互換エクスポート
  --diff-aware <REF>       変更行内の defect のみ対象
```

```console
$ kagami fix --only MOD-001,MOD-006 --dry-run
src/core/parser.c:130: NULL → nullptr            [MOD-001] apply
src/core/parser.c:142: loop → range-for          [MOD-006] apply
src/legacy/codec.c:88: (衝突: MOD-001 と重複)   skip
2 fixes applied, 1 skipped
```

### 1.13 `kagami libs` — Library 挙動モデル

```
kagami libs list [--builtin]        # 定義済みモデル一覧
kagami libs show <name>             # 内容表示
kagami libs import <file.cfg>       # cppcheck .cfg import(P3)
kagami libs validate [dir]          # モデル検証
```

---

## 2. 設定ファイル `kagami.yaml`

```yaml
# ===== プロジェクト =====
project:
  name: myfw
  root: .
  include: ["src/**/*.{c,cpp,h,hpp}"]
  exclude:
    - "third_party/**"
    - "tests/**"
    - "**/*_generated.*"

# ===== Capture =====
capture:
  mode: build            # build | compile-db | scan
  compileDb: build/compile_commands.json
  toolchain:
    id: clang            # clang | gcc | msvc (自動検出も可)
    std: [c11, c++17]
    defines: { NDEBUG: "1" }

# ===== 解析 =====
analysis:
  jobs: auto
  budgetGB: 24
  interproc: true
  pathLimit: 100000
  funcTimeoutSec: 10
  checkLevel: normal          # fast | normal | exhaustive(06-oss-parity §9)
  diffAware: null             # git ref(行レベル filter、06-oss-parity §10)

# ===== チェッカー設定 =====
checkers:
  packs:
    - defect-core          # 既定 defect checker 群
    - misra-c:2012
  exclude: [KGM-LOG-010]  # 全体的に無効
  overrides:
    KGM-NUL-001: { impact: High, minIntegrity: 3 }
    KGM-MEM-001: { enabled: true }
    MISRA-C-11-4: { enabled: true, deviationRequired: true }

# ===== Baseline / Gate =====
baseline: snap-20261224-1830-a1b2
gates:
  - name: new-high
    when: { newDefects: { impact: High } }
    limit: 0
  - name: misra-compliance
    when: { pack: "MISRA-C:2012", mode: autoOnly }
    minCompliance: 95.0
  - name: no-new-style-in-changed-lines
    when: { diffAware: "origin/main", newDefects: { group: style } }
    limit: 0

# ===== スタイル/モダナイズ(OSS parity)=====
style:
  groups: [style, modernize]   # 既定 enable groups(06-oss-parity §12)
  naming:
    functions: snake_case
    members: "m_[A-Za-z0-9]*"
    macros: "^[A-Z][A-Z0-9_]*$"
  magicNumbers: { allow: [0, 1, -1] }
warningsAsErrors: ["KGM-MOD-*", "KGM-STY-001"]
libraries:
  dirs: [.kagami/libraries]
  platform: win64              # Platform Profile
pathFilters:
  - path: "src/legacy/**"
    exclude: ["KGM-STY-*", "KGM-MOD-*"]
report:
  headerFilter: "src/.*"       # 触发 TU 一致時のみヘッダ報告

# ===== Suppression =====
suppressions: .kagami/suppressions.yaml

# ===== Dashboard =====
dashboard:
  port: 8710
```

---

## 3. Suppression `.kagami/suppressions.yaml`

```yaml
suppressions:
  - scope: file                       # project | file | function | range | checker | expr
    path: src/legacy/codec.c
    checker: [KGM-MEM-001]            # 省略時: 全 checker
    reason: "third-party 由来。更新は 2027 年まで freeze"
    approver: "taro"
    expires: 2027-12-31

  - scope: function
    function: "parse_header"
    checker: [KGM-NUL-001]
    reason: "呼び出し側で必ず検証(文書化済み)"
    expires: 2027-06-30

  - scope: expr                       # 正規表現で fingerprint 抑止
    checker: [KGM-LOG-002]
    pattern: "parse_.*_field"
    reason: "検査マクロの既知パターン"
```

インライン指定(ソース):

```c
// kagami: suppress KGM-NUL-001 reason="呼び出し側で保証"
p = find_node(key);
```

ブロック指定(cppcheck の `cppcheck-suppress-begin/end` 相当):

```c
/* kagami: suppress-begin KGM-STY-001 reason="コードジェネレータ産出" */
...
/* kagami: suppress-end KGM-STY-001 */
```

---

## 4. Defect データモデル(JSON/DB 共通)

```json
{
  "id": "df-018f3c",
  "fingerprint": "9f2ac4…",
  "checker": { "id": "KGM-NUL-001", "name": "FORWARD_NULL" },
  "taxonomy": { "cwe": [476], "standards": {} },
  "integrity": 4,
  "impact": "High",
  "state": "new",
  "firstSnapshot": "snap-20261201-…",
  "lastSnapshot": "snap-20261224-…",
  "occurrenceCount": 3,
  "location": { "file": "src/core/parser.c", "line": 142, "column": 9 },
  "function": "parse_header",
  "events": [
    { "seq": 1, "kind": "assign", "symbol": "p", "value": "NULL", "loc": "parser.c:130" },
    { "seq": 2, "kind": "branch", "symbol": "p", "condition": "p != NULL", "taken": false, "loc": "parser.c:138" },
    { "seq": 3, "kind": "branch", "symbol": "p", "condition": "p != NULL", "taken": true,  "loc": "parser.c:140" },
    { "seq": 4, "kind": "deref",  "symbol": "p", "loc": "parser.c:142" }
  ],
  "notes": ["分岐検査は else 側でのみ失敗する経路"]
}
```

- `fingerprint` は 02 §6.2 の方式 2。出力では常に非空。
- `id` は解析内で一意(未指定なら `df-` + fingerprint の先頭 16 桁)。DB の主キーは `(snapshot_id, id)`。
- `events` は欠陥の原因になったイベントだけを実行順に並べる。

---

## 5. SARIF 2.1.0 マッピング

| KAGAMI | SARIF |
|---|---|
| rule | `tool.driver.rules[]`: `id`, `name`, `shortDescription`, `properties.{cwe, integrity, impact, standards, pack, kind}` |
| defect | `results[]`: `ruleId`, `level`(impact→error/warning/note), `message`, `locations[0]`, `relatedLocations[]`(根拠パス) |
| events | `results[].codeFlows[].threadFlows[].locations[]` |
| fingerprint | `results[].partialFingerprints.kagami/v2` |
| state/triage | `results[].suppressions[]`(suppressed 時)、`properties.state` |
| fix 候補 | `results[].fixes[]`(artifactChanges、テキスト編集) |
| fixable rule | `rules[].properties.fixable` |
| snapshot | `runs[].automationDetails.id` |
| パス | `artifactLocation.uri` は RFC 3986 の相対参照(percent-encoded)+ `uriBaseId: %SRCROOT%`。解析ディレクトリ外は `file:` URI |
| 解析できなかった TU | `runs[].invocations[].executionSuccessful=false` と `toolExecutionNotifications[]` |

JSON レポートは関数ごとの行の配列。`complete` でない TU は、`defects: []` に
`status` と `diagnostics[]{severity,file,line,column,message}` を加えた行を末尾に追加する
(全 TU が `complete` なら出力は変わらない)。

- GitHub Code Scanning / Advanced Security にそのままアップロード可能。
- `kagami fix --export-fixes <YAML>` は clang-tidy の `--export-fixes` 互換形式で修正を出力。

---

## 6. Web ダッシュボード

### 6.1 ページ構成

| ページ | 内容 |
|---|---|
| Overview | defect 内訳(影響/状態)、新規・解決トレンド、top リスクファイル、Pack 進捗 |
| Defects | フィルタ(影響、integrity、状態、checker、pack、ファイル、CWE)、根源パス・コードハイライト、トリアージ操作 |
| Defect 詳細 | イベント列(ソース付き)、履歴(triage_log)、suppression/deviation、同一 fingerprint の occurrence、**fix preview + 適用**(fixable checker) |
| Rules | ルール一覧、Pack 別、自動/補助/手動の種別、deviation 一覧・承認 |
| Snapshots | 一覧・stats・snapshot 間比較 |
| Metrics | 複雑度分布、ヒートマップ、top-N リスク |
| Baselines | baseline 管理・drift |

### 6.2 REST API(ローカル、`kagami serve`)

| メソッド | パス | 説明 |
|---|---|---|
| GET | `/api/snapshots` | 一覧 |
| GET | `/api/snapshots/{id}` | 詳細+stats |
| GET | `/api/defects?impact=&state=&checker=&pack=&file=&cwe=&q=` | 一覧(ページング) |
| GET | `/api/defects/{id}` | 詳細(events 付) |
| PATCH | `/api/defects/{id}` | triage 操作 `{state, comment, expires}` |
| GET | `/api/rules` / `/api/rules/{id}` | ルール一覧/詳細 |
| GET | `/api/packs` | Pack 一覧・進捗 |
| GET | `/api/suppressions` / POST | suppression 一覧/追加 |
| GET | `/api/baselines` / POST | baseline |
| GET | `/api/diff?base=&snap=` | 差分 |
| GET | `/api/metrics` | メトリクス集計 |
| GET | `/api/events` (SSE) | triage 操作のライブ反映 |

---

## 7. Quality Gate ポリシー

```yaml
gates:
  - name: new-high
    when: { newDefects: { impact: High } }     # baseline からの新規
    limit: 0
  - name: integrity-3-plus
    when: { newDefects: { minIntegrity: 3 } }
    limit: 0
  - name: misra-core
    when: { pack: "MISRA-C:2012", mode: autoOnly }
    minCompliance: 95.0
  - name: no-new-format-string
    when: { newDefects: { checker: KGM-TNT-001 } }
    limit: 0
```

- gate 評価は `kagami analyze --baseline <id>` または `kagami gate`(report 時に評価)で実行。
- 失敗時: 終了コード 1 + gate 違反一覧の出力。

---

## 8. 終了コード

| コード | 意味 |
|---|---|
| 0 | 成功(gate 通過、または gate 未設定) |
| 1 | 解析成功・gate 失敗 |
| 2 | 解析エラー(`partial` / `failed` の TU を含む。`--allow-partial` で 0/1) |
| 3 | 使用方法/設定エラー |

複数に該当する場合の優先順位は 3 > 2 > 1 > 0。

---

## 9. 保存レイアウト(再掲・要約)

```
<project>/.kagami/
 ├── kagami.yaml
 ├── suppressions.yaml
 ├── baselines/
 ├── store/            # コンテンツアドレスストア
 ├── snapshots/<id>/   # manifest.json, db.sqlite, ir/, summaries/, stats.json
 └── reports/<id>/     # index.html 等
```