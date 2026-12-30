# 鏡 (KAGAMI) 仕様書 — 03. チェッカー カタログ

Checker の ID 体系、欠陥チェッカー、標準ルール、テイント、カスタムルール、メトリクスを定義する。

---

## 1. Checker メタデータ スキーマ

| フィールド | 型 | 説明 |
|---|---|---|
| `id` | string | 安定 ID(例: `KGM-NUL-001`) |
| `name` | string | 表示名(例: `FORWARD_NULL`) |
| `kind` | enum | `defect` / `rule` / `metric` |
| `category` | string | 分類(下記カタログ見出し) |
| `engine` | enum | `symbolic` / `dataflow` / `taint` / `lint` / `concurrency` / `metric` |
| `integrity` | 1–4 | 既定の整合度(integrity 下限設定で上書き可) |
| `impact` | High/Medium/Low | 既定の影響 |
| `cwe` | int[] | 対応 CWE |
| `standards` | map | `{ "MISRA-C:2012": ["11.4"], "CERT-C": ["ARR30-C"], ... }` |
| `defaultEnabled` | bool | 既定有効 |
| `groups` | string[] | enable group(`style`/`modernize`/`performance`/`security`/… 06-oss-parity §12) |
| `fixable` | bool | fix-it を出力するか(§6) |
| `phase` | P1–P4 | 提供 Phase |
| `docs` | string | 説明(検出内容・例・FP パターン・回避策) |

---

## 2. Defect Checker カタログ

Impact/Integrity は既定値。`Phase` は初提供 Phase。

### 2.1 NULL / ポインタ

| ID | Name | 説明 | Integrity | Impact | CWE | Phase |
|---|---|---|---|---|---|---|
| KGM-NUL-001 | FORWARD_NULL | NULL になりうる値が分岐検査なし/検査経路外で逆参照 | 3–4 | High | 476 | P1 |
| KGM-NUL-002 | NULL_RETURNS | 返り値の NULL 検査なし(呼び出し側での) | 3 | Medium | 476 | P1 |
| KGM-NUL-003 | DEREF_AFTER_NULL | NULL 代入後(検査なし)の逆参照 | 4 | High | 476 | P1 |
| KGM-NUL-004 | NULL_ARITH | NULL/未初期化ポインタの演算 | 2 | Medium | 468 | P1 |
| KGM-NUL-005 | COMPARE_BEFORE_ASSIGN | 初期化前に NULL 比較(誤った検査) | 3 | Medium | 571 | P2 |
| KGM-NUL-006 | NULL_ASSIGN_THEN_CHECK | 代入直後の NULL 検査(デッド検査) | 3 | Low | 570 | P2 |

### 2.2 メモリ / リソース

| ID | Name | 説明 | Integrity | Impact | CWE | Phase |
|---|---|---|---|---|---|---|
| KGM-MEM-001 | LEAK | malloc/new 系で取得後、全経路で解放されない | 3–4 | High/Medium | 401 | P1 |
| KGM-MEM-002 | RESOURCE_LEAK | fd / socket / FILE* / popen / DIR* / mmap の解放漏れ(lock は未対応) | 3 | Medium | 404, 775 | P2 |
| KGM-MEM-003 | USE_AFTER_FREE | free/delete 後の参照、close 後の stream / descriptor の使用 | 4 | High | 416, 672, 910 | P1 |
| KGM-MEM-004 | DOUBLE_FREE | 同一ポインタの二度目解放、stream / descriptor の二重 close | 4 | High | 415, 675, 1341 | P1 |
| KGM-MEM-005 | INVALID_FREE | heap 外(変数/配列/文字列/alloca)や block の途中の解放 | 4 | High | 590, 761 | P2 |
| KGM-MEM-006 | DELETE_MISMATCH | 確保と解放の系統の不一致(malloc↔delete、new↔delete[]、popen↔fclose など) | 4 | High | 762 | P2 |
| KGM-MEM-007 | ALLOC_SIZE_MISMATCH | realloc/calloc/memcpy 系のサイズ不一致 | 3 | High | 131 | P2 |
| KGM-MEM-008 | SMART_PTR_MISUSE | unique_ptr の二重所有/shared_ptr サイクル/weak_ptr ロールバック漏れ | 3 | Medium | 672 | P2 |

### 2.3 バッファ / 配列

| ID | Name | 説明 | Integrity | Impact | CWE | Phase |
|---|---|---|---|---|---|---|
| KGM-BUF-001 | FORWARD_BUFFER_OVERFLOW | 末尾超過の書き込み/読み出し | 3–4 | High | 788 | P1 |
| KGM-BUF-002 | BACKWARD_BUFFER_OVERFLOW | 先頭未満のインデックス | 3–4 | High | 788 | P1 |
| KGM-BUF-003 | OFF_BY_ONE | 大小関係の境界誤り(`<`/`<=`、`len`/`len-1`) | 3 | High | 193 | P2 |
| KGM-BUF-004 | BUFFER_SIZE_MISMATCH | 転送関数の size 引数が宛先/ソースと不一致 | 3 | High | 131 | P2 |
| KGM-BUF-005 | MISSING_NUL_TERMINATION | 文字列終端 NUL の欠如(strncpy 等) | 3 | High | 170 | P2 |
| KGM-BUF-006 | STR_FUNC_MISUSE | strcpy/sprintf/strcat 系への未検証/未制限データ | 3 | High | 676/788 | P2 |
| KGM-BUF-007 | VLA_ALLOCA_UNBOUNDED | VLA/alloca のサイズが実行時不定(上限なし) | 2 | Medium | 770 | P3 |

### 2.4 整数 / 算術

| ID | Name | 説明 | Integrity | Impact | CWE | Phase |
|---|---|---|---|---|---|---|
| KGM-INT-001 | INTEGER_OVERFLOW | 加算/乗算/インクリメントでの値域超過 | 3 | High | 190 | P1 |
| KGM-INT-002 | DIV_BY_ZERO | ゼロ除算(定数/変数/除算前条件なし) | 3–4 | High | 369 | P1 |
| KGM-INT-003 | TRUNCATED_CONVERSION | 窄化キャストでの値域超過 | 3 | Medium | 197 | P2 |
| KGM-INT-004 | SIGN_EXTENSION | 符号付き/なし間の符号拡張・比較誤り | 3 | Medium | 195/190 | P2 |
| KGM-INT-005 | SHIFT_PROBLEM | シフト量 ≥ 幅、負シフト | 4 | Medium | 758 | P2 |
| KGM-INT-006 | WRAPPED_ARITH | ループ内ラウンドオーバー(アンダーフロー含む) | 2 | Medium | 190 | P3 |

### 2.5 未初期化 / 定義性

| ID | Name | 説明 | Integrity | Impact | CWE | Phase |
|---|---|---|---|---|---|---|
| KGM-UNINIT-001 | UNINIT_SCALAR | 未初期化スカラーの読み出し | 3–4 | Medium/High | 457 | P1 |
| KGM-UNINIT-002 | UNINIT_PTR | 未初期化ポインタの参照 | 4 | High | 457 | P1 |
| KGM-UNINIT-003 | UNINIT_MEMBER | 構造体メンバ/フィールドの未初期化 | 3 | Medium | 665 | P2 |
| KGM-UNINIT-004 | UNINIT_VARARGS | 可変引数/出力引数の未設定 | 3 | High | 457 | P2 |

### 2.6 ロジック / デッドコード

| ID | Name | 説明 | Integrity | Impact | CWE | Phase |
|---|---|---|---|---|---|---|
| KGM-LOG-001 | DEAD_CODE | 到達不能な文/分岐 | 4 | Low | 561 | P1 |
| KGM-LOG-002 | DEAD_ERROR_CHECK | 到達不能/常に真・偽のエラー検査 | 4 | Medium | 570 | P1 |
| KGM-LOG-003 | INVERTED_CONDITION | 反転された条件(検査と帰結の矛盾) | 3 | Medium | 571 | P2 |
| KGM-LOG-004 | TAUTOLOGICAL_EXPR | 常に真/偽の式(相同比較、bool 同値) | 4 | Low | 570 | P2 |
| KGM-LOG-005 | SELF_ASSIGNMENT | 自己代入 | 4 | Low | 563 | P2 |
| KGM-LOG-006 | COPY_PASTE | 両分岐が同一(コピーペースト) | 4 | Medium | 482 | P2 |
| KGM-LOG-007 | MISSING_BREAK | 意図の記載がない fallthrough(次の case が値を上書き、または switch 内で 1 か所だけ) | 2–3 | Medium | 484 | P2 |
| KGM-LOG-008 | MISSING_DEFAULT | `x % n` の取り得る値に case がなく default もない(case が設定した変数を後で読む場合) | 2 | Low | 478 | P3 |
| KGM-LOG-009 | IDENTICAL_BRANCHES | 同一の then/else 本文 | 4 | Medium | 482 | P3 |
| KGM-LOG-010 | INFINITE_LOOP | 出口がなく、条件が真のままになると示せるループ(`for(;;)`・`while(1)` は対象外) | 3 | Medium | 835 | P3 |
| KGM-LOG-011 | UNREACHABLE_BRANCH | 条件の矛盾による到達不能分岐 | 4 | Medium | 570 | P3 |
| KGM-LOG-012 | MISLEADING_BLOCK | 迷い込んだ `;`、波括弧がなく見た目と違う実行範囲 | 3 | Medium | 483 | P2 |
| KGM-LOG-013 | OPERATOR_MISUSE | 関数アドレスと null の比較、条件内の定数代入、結果を使わない比較 | 3 | Medium | 480/481/482 | P2 |
| KGM-LOG-014 | UNBOUNDED_RECURSION | 全経路が自分を呼ぶ、または引数を変えずに呼ぶ再帰 | 3 | Medium | 674 | P3 |
| KGM-LOG-015 | REACHABLE_ASSERT | 代入済みの値で必ず失敗する、または未検査の外部入力で失敗する assert(`assert(0)` は対象外) | 3 | Medium | 617 | P3 |
| KGM-LOG-016 | EMPTY_ERROR_BRANCH | 失敗を検査して何もしない(`if (p == NULL) {}`。`;` だけの形は LOG-012) | 3 | Medium | 390 | P2 |

### 2.7 API 誤用

| ID | Name | 説明 | Integrity | Impact | CWE | Phase |
|---|---|---|---|---|---|---|
| KGM-API-001 | ERRNO_NOT_RESET | errno 使用前リセット欠落(検査誤認) | 3 | Medium | 131 | P2 |
| KGM-API-002 | STRCMP_RETURN_VALUE | strcmp/strncmp 戻り値の誤った使い方 | 4 | Medium | 253 | P2 |
| KGM-API-003 | SCANF_RETURN_UNCHECKED | scanf 系戻り値未検査 | 3 | Medium | 252 | P2 |
| KGM-API-004 | REALLOC_MISUSE | realloc 失敗時のポインタ消失(`p = realloc(p, n)`) | 3 | High | 401 | P2 |
| KGM-API-005 | MEMCPY_OVERLAP | 重なる領域への memcpy/strcpy、書き込み先を読む sprintf | 4 | High | 475 | P2 |
| KGM-API-006 | STAT_UNCHECKED | stat/open 等の失敗未検査 | 3 | Medium | 252 | P3 |
| KGM-API-007 | VA_LIST_MISUSE | va_list 初期化/コピー誤り | 3 | High | 628 | P3 |
| KGM-API-008 | UNCHECKED_RETURN | 失敗が重要な戻り値の破棄(権限変更・chroot・fgets/fread/recv・lock・rename)。`(void)` で抑止 | 1–4 | High–Low | 252/273 | P2 |
| KGM-API-009 | WRONG_RETURN_CHECK | 戻り値を誤った値と比較(`fgets == EOF`、`fputs == 0`、size_t `< 0`、`open != 0`) | 2–4 | Medium/Low | 253 | P2 |
| KGM-API-010 | SIZEOF_POINTER | ポインタの sizeof をバッファ長に使う、`sizeof(sizeof)` | 4 | Medium | 467 | P2 |
| KGM-API-011 | POINTER_SCALING | バイト数を要素ポインタに加算(二重スケーリング) | 3 | High | 468 | P2 |
| KGM-API-012 | FORMAT_ARGUMENT_MISMATCH | printf/scanf 系の引数の数・型の不一致 | 3–4 | High/Low | 685/686/688 | P2 |
| KGM-API-013 | CALL_SIGNATURE_MISMATCH | 引数の数が異なる関数型へキャストして呼ぶ、種類の違う数値へのポインタを渡す | 4 | High | 685/843 | P2 |
| KGM-API-014 | MEMSET_ARGUMENTS | memset の値と長さの取り違え | 3–4 | High/Medium | 628 | P2 |
| KGM-API-015 | PATH_BUFFER_SIZE | realpath / Path* の出力先が PATH_MAX・MAX_PATH 未満 | 4 | High | 785 | P2 |

### 2.8 並行(Concurrency)

| ID | Name | 説明 | Integrity | Impact | CWE | Phase |
|---|---|---|---|---|---|---|
| KGM-CONC-001 | DATA_RACE | ロックなしの同時アクセス(グローバル/静的) | 2–3 | High | 362 | P3 |
| KGM-CONC-002 | MISSING_LOCK | 保護対象変数のロック取得欠落 | 3 | High | 662 | P3 |
| KGM-CONC-003 | LOCK_ORDER_DEADLOCK | 二重ロックの順序矛盾(デッドロック) | 3 | High | 667 | P3 |
| KGM-CONC-004 | ATOMIC_MISUSE | atomic/ memory_order の誤用 | 2 | Medium | 682 | P3 |
| KGM-CONC-005 | LOCK_MISUSE | 二重ロック・二重解除・未ロックの解除・早期 return でのロック保持(関数内) | 3 | High | 764/765/832/667 | P3 |

### 2.9 C++ 語義

| ID | Name | 説明 | Integrity | Impact | CWE | Phase |
|---|---|---|---|---|---|---|
| KGM-CXX-001 | DANGLING_REFERENCE | 局所オブジェクト/一時オブジェクトへの参照返却 | 4 | High | 562 | P2 |
| KGM-CXX-002 | ITERATOR_INVALIDATION | コンテナ変更後のイテレータ使用 | 3 | High | 672 | P3 |
| KGM-CXX-003 | SLICING | 基底→派生コピーでのスライシング | 3 | Medium | 588 | P3 |
| KGM-CXX-004 | VIRTUAL_IN_CTOR_DTOR | ctor/dtor からの virtual 呼び出し | 4 | High | 588 | P3 |
| KGM-CXX-005 | MOVE_AFTER_MOVE | 移動後の对象の再使用(値確認) | 3 | Medium | 672 | P3 |
| KGM-CXX-006 | EXCEPTION_SAFETY_LEAK | throw 経路での解放漏れ(RAW new) | 3 | High | 401 | P3 |
| KGM-CXX-007 | SHALLOW_COPY_OWNER | 所有権オブジェクトの shallow copy(二重解放等) | 3 | High | 672 | P3 |
| KGM-CXX-008 | RETURN_REF_LOCAL | 局所参照/参照メンバの返却 | 4 | High | 562 | P3 |
| KGM-CXX-009 | BROAD_CATCH | `catch(...)` / `std::exception` の握りつぶし(再送出・main は除く) | 1 | Low | 396 | P2 |
| KGM-CXX-010 | EMPTY_CATCH | 空の catch | 1–3 | Medium/Low | 390/391 | P2 |
| KGM-CXX-011 | GENERIC_THROW | `std::exception` そのものの送出 | 2 | Low | 397 | P2 |

### 2.10 テイント(セキュリティ) — 詳細は §3

| ID | Name | 説明 | CWE | Phase |
|---|---|---|---|---|
| KGM-TNT-001 | FORMAT_STRING | 未検証/未制限の形式文字列が printf 系へ | 134 | P2 |
| KGM-TNT-002 | COMMAND_INJECTION | system/exec/popen/_wsystem 等へのテイント引数 | 78 | P2 |
| KGM-TNT-003 | PATH_TRAVERSAL | ファイルパス操作へのテイント(../ 許容) | 22 | P2 |
| KGM-TNT-004 | SQL_INJECTION | 文字列連結 SQL へのテイント | 89 | P3 |
| KGM-TNT-005 | UNTRUSTED_COPY | バッファ関数へのテイント(長さ検証なし) | 120/788 | P2 |
| KGM-TNT-006 | DYNAMIC_ALLOCATION_UNBOUNDED | サイズ検証なしの alloc/memcpy | 770 | P3 |
| KGM-TNT-007 | LDAP_INJECTION | LDAP 検索フィルタへのテイント | 90 | P2 |
| KGM-TNT-008 | UNTRUSTED_LIBRARY_PATH | `dlopen`/`LoadLibrary`・`PATH` 系 `setenv`/`putenv` へのテイント | 114/426/427 | P2 |
| KGM-TNT-009 | EXTERNAL_CONFIG_CONTROL | ホスト名などのシステム設定へのテイント | 15 | P2 |
| KGM-TNT-010 | UNTRUSTED_LOOP_BOUND | 上限なしのテイント値によるループ回数・待ち時間 | 606/400 | P2 |

組み込みの source は、呼び出し側を見られない通常の関数の引数を含まない(T-91)。`main` の `argv` と、入力を読むライブラリ呼び出しだけを source とする。`rand` は攻撃者の入力として扱わず、整数オーバーフローと除算の判定にだけ使う。

### 2.11 セキュリティ設定・危険な API

| ID | Name | 説明 | Integrity | Impact | CWE | Phase |
|---|---|---|---|---|---|---|
| KGM-SEC-001 | DANGEROUS_FUNCTION | gets、tmpnam/mktemp/tempnam、getlogin、DNS 名による判断 | 2–4 | High–Low | 242/377/558/247 | P2 |
| KGM-SEC-002 | INSECURE_PERMISSIONS | mode なしの O_CREAT、全員書込可の mode、umask(0)、Win32 の全権限要求 | 2–4 | High–Low | 732/560/272/284 | P2 |
| KGM-SEC-003 | SIGNAL_UNSAFE_HANDLER | シグナルハンドラ(と同一 TU の呼び先)の async-signal-safe でない呼び出し | 3 | Medium | 479/364 | P2 |
| KGM-SEC-004 | WEAK_CRYPTO | DES/3DES/RC2/RC4/ECB、MD5/SHA-1、2048 bit 未満の鍵、パディングなし RSA | 2–4 | Medium/Low | 327/328/326/780 | P2 |
| KGM-SEC-005 | WEAK_RANDOM | rand() の値が鍵・IV・salt になる | 4 | High | 338 | P2 |
| KGM-SEC-006 | HARDCODED_SECRET | 認証・暗号 API に届くリテラル、password 等の名の変数のリテラル | 2–4 | High/Medium | 259/321/798 | P2 |
| KGM-SEC-007 | CLEARTEXT_SECRET | 受信・ファイル読込したまま復号せずに使うパスワード | 3 | Medium | 319/256 | P2 |
| KGM-SEC-008 | MISSING_CRYPTO_STEP | 作成していない/データを入れていないハッシュからの鍵導出 | 4 | Medium | 325 | P2 |

### 2.12 ポインタと型

| ID | Name | 説明 | Integrity | Impact | CWE | Phase |
|---|---|---|---|---|---|---|
| KGM-PTR-001 | POINTER_DIFFERENT_OBJECTS | 別オブジェクトを指すポインタの減算・大小比較 | 4 | Medium | 469 | P2 |
| KGM-PTR-002 | FIXED_ADDRESS | volatile でないポインタへの固定アドレス代入 | 3 | Medium | 587 | P2 |
| KGM-PTR-003 | OBJECT_TYPE_CAST | オブジェクトより大きい型・非互換な型へのキャスト | 3–4 | High/Low | 588/843 | P2 |
| KGM-PTR-004 | LAYOUT_ASSUMPTION | スカラーの番地からの演算で隣を参照 | 3 | High | 188 | P2 |
| KGM-PTR-005 | PARSED_ADDRESS | 文字列から変換した数値をポインタにする | 3 | High | 822 | P2 |

2.7–2.12 の T-93 分(API-002/003/005/008–015、LOG-016、CXX-001・009–011、CG-007、SEC、PTR)は
経路を追わず AST と定数値で判定する(`src/kagami/checkers/ast_checker.h`)。

---

## 3. テイント モデル

### 3.1 Source / Sink / Sanitizer(既定モデル、YAML で定義)

| 層 | 例(標準モデル) |
|---|---|
| **Source** | 関数引数(呼び出し側が未検証の値)、`getenv`、`read`/`recv`/`fread`、`scanf` 系、`strtok`、ファイル/ソケット/共有メモリ読み込み、CLI 引数(`argv`)、`qsort`/`bsearch` の比較コールバック結果 |
| **Sink** | `strcpy`/`strcat`/`sprintf`/`vsprintf`/`memcpy`(size 検証なし)、`system`/`exec*`/`popen`/`_wsystem`/`WinExec`、`fopen`/`open`/`unlink`(パス)、`eval` 系、SQL 文字列生成(`sqlite3_exec` 連結)、`atoi` 系(値域検証なし) |
| **Sanitizer** | 範囲/長サニタイズ(`strlcpy`、`snprintf`、明示的な境界検査)、許可リスト(値の列挙検査)、`isalpha` 等の文字種検査、エスケープ関数、検証済み関数の要約(呼び出し側が検査している場合の除去) |

### 3.2 伝搬規則

- 式・代入・引数渡しの伝搬(引数→返り値、引数→出力引数、構造体フィールド)。
- コンテナ(配列/文字列)の要素レベル伝搬(部分 sanitize の考慮)。
- 関数間は要約経由(再探索なし)。テイントの「純度」(source からの深さ)を保持し、深度上限で枝刈り。

---

## 4. 標準ルール(Rule Checker)

### 4.1 Rule Pack 一覧

| Pack | 内容 | Phase |
|---|---|---|
| MISRA-C:2012 | 16 ディレクティブ+約 143 ルール(Required/Decision)。自動判定サブセット + deviation 運用 | P2(core)→ P3(full) |
| MISRA-C:2023 | 2012 + 改正/新ルール | P3 |
| MISRA-C++:2023 | C++ 版(直近版) | P3 |
| AUTOSAR-CPP14 | 約 350 ルール | P3 |
| CERT-C | 13 分類(PRE/INT/EXP/FLP/STR/MEM/ARR/ENV/FIL/SIG/DCL/POS)の自動判定サブセット | P2(core)→ P3(full) |
| CERT-C++ | C++ 版 | P3 |
| JSF-AV-C++ / HIC++ | 航空宇宙系 | P4 |
| CWE-Top25 / OWASP | マッピング中心( defect checker との対応)+ 一部ルール | P2(マッピング)→ P4(ルール) |
| DISA-STIG | 設定/OS 呼出関連の補助ルール | P4 |

### 4.2 ルール判定種

| 種 | 説明 | 例 |
|---|---|---|
| `auto` | 完全自動判定 | MISRA C:2012 R11.4(void* → 関数ポインタ代入) |
| `assisted` | 自動+補助情報(データフロー結果等)で判定、一部要確認 | R11.8(const 引数のポインタ演算) |
| `manual` | レポートに「要レビュー」として列挙(自動判定不可) | R1.3、R16.1 等の文書系 |

- 各 Pack のカバレッジはレポートで `自動判定数 / 補助 / 要確認` を表示(Parasoft/Coverity 同様の監査ビュー)。

### 4.3 Deviation(準拠例外)

- 単位: ルール×(ファイル/関数/範囲)または fingerprint。
- フィールド: `reason`(必須)、`approver`、`justification`、`expires`。
- レポート: deviation 一覧・期限切れ・承認フロー(ダッシュボード操作)。

---

## 5. スタイル/保守性チェッカー(KGM-STY-*)

clang-tidy readability/misc 系 + cppcheck style 系と同等。enable group: `style`(命名は `naming`、未使用関数は `unusedFunction`、インクルードは `missingInclude`)。
P1 でコア約 15、P2 で残を実装(合計 ≥ 20 で FR-STY-001 AC 充足)。

| ID | Name | 説明 | Group | Phase |
|---|---|---|---|---|
| KGM-STY-001 | UNUSED_VARIABLE | 未使用ローカル変数(CWE-563) | style | P1 |
| KGM-STY-002 | UNUSED_PARAMETER | 未使用パラメータ | style | P1 |
| KGM-STY-003 | UNUSED_FUNCTION | 未使用関数(全体到達性: entry/export/vtable 不reach) | unusedFunction | P1 |
| KGM-STY-004 | UNUSED_STRUCT_MEMBER | 未使用構造体メンバ | style | P1 |
| KGM-STY-005 | UNUSED_INCLUDE | 未使用インクルード | style | P1 |
| KGM-STY-006 | UNUSED_TYPEDEF | 未使用 typedef | style | P2 |
| KGM-STY-007 | REDUNDANT_ASSIGNMENT | 読まれる前に上書きされる代入(CWE-563、整合度 2) | style | P1 |
| KGM-STY-008 | REDUNDANT_CODE | 到達不能/重複文 | style | P1 |
| KGM-STY-009 | DUPLICATE_BRANCH | 同一の then/else 分岐(CFG) | style | P1 |
| KGM-STY-010 | DUPLICATE_EXPRESSION | 重複式(同一演算の繰り返し) | style | P1 |
| KGM-STY-011 | UNKNOWN_EVALUATION_ORDER | 順序未規定の演算子(&&/\|\|/三項) | style | P1 |
| KGM-STY-012 | REDUNDANT_BREAK | 末尾の冗長 break/continue | style | P1 |
| KGM-STY-013 | USELESS_COMPARISON | 常に真/偽の比較(bool 同値等) | style | P1 |
| KGM-STY-014 | IMPLICIT_INT_CONVERSION | 安全性/幅を損なう暗黙変換 | style | P1 |
| KGM-STY-015 | FLOAT_ARGUMENT_PROMOTION | float→double 引数 promotion(math 関数) | style | P1 |
| KGM-STY-016 | NARROWING_CONVERSION_INIT | 初期化/代入時の narrowing | style | P2 |
| KGM-STY-017 | IDENTIFIER_NAMING | 命名規則違反(設定駆動、§5.1) | naming | P2 |
| KGM-STY-018 | MAGIC_NUMBER | マジックナンバー(許可リスト設定) | style | P2 |
| KGM-STY-019 | CONST_PARAMETER | const 適格な引数 | style | P2 |
| KGM-STY-020 | MEMBER_CONSTNESS | const 適格メンバ関数 | style | P3 |
| KGM-STY-021 | VARIABLE_SHADOWING | 外側変数のシャドー | style | P2 |
| KGM-STY-022 | OPERATOR_SHADOW | 演算子 shadow(組み込み/ユーザー) | style | P2 |
| KGM-STY-023 | MISSING_INCLUDE | 未解決シンボルのインクルード欠落 | missingInclude | P1 |
| KGM-STY-024 | MISSING_INCLUDE_SYSTEM | システムインクルード欠落(scan モード) | missingInclude | P3 |
| KGM-STY-025 | MISSING_INCLUDE_GUARD | インクルードガード/pragma once 欠落 | style | P2 |
| KGM-STY-026 | DEAD_INITIALIZATION | 初始化後に読み出し前の再代入 | style | P2 |

### 5.1 命名規則設定

```yaml
# kagami.yaml
style:
  naming:
    enabled: true
    functions: snake_case          # snake_case | camelCase | PascalCase | regex
    types: { suffix: "_t|_T" }
    members: "m_[A-Za-z0-9]*"      # regex も可
    parameters: snake_case
    variables: snake_case
    macros: "^[A-Z][A-Z0-9_]*$"
    enums: snake_case
    namespaces: snake_case
```

---

## 6. モダナイズ + Fix-it(KGM-MOD-*)

clang-tidy modernize 系と同等。**fix 可能Checker** は修正候補(`Fix{edits, confidence}`)を出力し、`kagami fix` で適用する(§02-architecture §5.4、06-oss-parity §5)。
既定: MOD 系 fix 有効、STY 系 fix はオプトイン。

| ID | Name | 説明 | Fix | Phase |
|---|---|---|---|---|
| KGM-MOD-001 | USE_NULLPTR | NULL → nullptr | Y | P2 |
| KGM-MOD-002 | USE_OVERRIDE | 仮引数一致 virtual に override | Y | P2 |
| KGM-MOD-003 | USE_FINAL | final 適格(非継承 クラス) | Y | P2 |
| KGM-MOD-004 | USE_EQUALS_DEFAULT | 自明な特殊メンバ関数 | Y | P2 |
| KGM-MOD-005 | USE_DELETE | 禁止意図の特殊メンバ関数 | Y | P2 |
| KGM-MOD-006 | LOOP_CONVERT | インデックスループ → range-for | Y | P2 |
| KGM-MOD-007 | MAKE_UNIQUE | new → make_unique | Y | P2 |
| KGM-MOD-008 | MAKE_SHARED | new → make_shared | Y | P2 |
| KGM-MOD-009 | EMPLACE_BACK | push_back(X) → emplace_back(...) | Y | P2 |
| KGM-MOD-010 | REDUNDANT_VOID_ARG | (void) 仮引数 → () | Y | P2 |
| KGM-MOD-011 | USE_ENUM | 整数定数 → enum | Y | P2 |
| KGM-MOD-012 | UNNEEDED_MEMBER_INIT | 自明メンバ初期化子の削除 | N | P2 |
| KGM-MOD-013 | UNIQUE_PTR_RETURN | 生ポインタ返却 → unique_ptr(助言) | N | P2 |
| KGM-MOD-014 | USE_STD_MOVE | 移動適格な return/引数 | Y | P2 |
| KGM-MOD-015 | REDUNDANT_C_STYLE_CAST | C スタイル → C++ キャスト | Y | P2 |
| KGM-MOD-016 | DEPRECATED_QT_HEADERS | 旧 Qt ヘッダ(サブセット) | Y | P2 |
| KGM-MOD-017 | PREFER_BOOL_LITERAL | bool 文脈の 0/1 → true/false | Y | P2 |
| KGM-MOD-018 | USE_AUTO | 冗長な型修飾 → auto(助言) | N | P3 |

---

## 7. パフォーマンスチェッカー(KGM-PRF-*)

clang-tidy performance 系と同等。enable group: `performance`。エンジン: データフロー + CFG(ループ検出)+ 要約。

| ID | Name | 説明 | Phase |
|---|---|---|---|
| KGM-PRF-001 | MOVE_CONST_ARG | const への move(無効 move) | P3 |
| KGM-PRF-002 | INEFFICIENT_STRING_CONCAT | ループ内文字列連結(→append/reserve) | P3 |
| KGM-PRF-003 | TYPE_PROMOTION_MATH_FN | float 引数の math 関(double 版へ) | P3 |
| KGM-PRF-004 | NO_AUTOMATIC_MOVE | 一時オブジェクトの値渡し(→move/参照) | P3 |
| KGM-PRF-005 | UNNECESSARY_VALUE_PARAM | 大型 struct/containers の値渡し(→const&) | P3 |
| KGM-PRF-006 | FASTER_STRING_FIND | 1 文字 find(→ char 版) | P3 |
| KGM-PRF-007 | ENUM_SIZE | enum の背後型(内存) | P3 |
| KGM-PRF-008 | IMPLICIT_WIDENING | 式 evaluations での widened 演算 | P3 |
| KGM-PRF-009 | CONTAINER_COUNT | count() vs find() | P3 |
| KGM-PRF-010 | RESERVE_IN_LOOP | ループ前 reserve | P3 |
| KGM-PRF-011 | AVOID_NEGATION | && と || の否定書き(可読性+速度) | P3 |
| KGM-PRF-012 | SWAP_SWAP | swap の二重呼び出し | P3 |

---

## 8. cppcoreguidelines / Portability(KGM-CG-* / KGM-PRT-*)

### 8.1 cppcoreguidelines サブセット(KGM-CG-*,group: `style` 内、P3)

| ID | Name | 説明 |
|---|---|---|
| KGM-CG-001 | RULE_OF_THREE_FIVE | デストラクタ/コピー/ムーブの不揃い |
| KGM-CG-002 | SPECIAL_MEMBER_FUNCTIONS | 特殊メンバ関数の宣言欠落/過剰 |
| KGM-CG-003 | OWNERSHIP_RAW_POINTER | 所有権の raw pointer(→smart pointer) |
| KGM-CG-004 | BOUNDS_CHECKING | 範囲検証欠落(→span/gsl) |
| KGM-CG-005 | VIRTUAL_DTOR | 基底クラス virtual dtor 欠落 |
| KGM-CG-006 | NARROWING_ASSIGNMENT | 代入・初期化の narrowing(CG 版) |
| KGM-CG-007 | CATCH_BY_REFERENCE | 例外の catch by value |
| KGM-CG-008 | AVOID_GOTO | goto の不使用(関数内) |
| KGM-CG-009 | PURE_INTERFACES | 純 virtual インターフェース |
| KGM-CG-010 | NO_MACRO_HEADERS | マクロを含むヘッダの制限 |

### 8.2 Portability(KGM-PRT-*,group: `portability`,P3)

| ID | Name | 説明 |
|---|---|---|
| KGM-PRT-001 | WIN32_TYPE_USAGE | DWORD/LONG/HANDLE の持ち方(32/64) |
| KGM-PRT-002 | PLATFORM_INT_WIDTH | long/long long・size_t フォーマット依存 |
| KGM-PRT-003 | POSIX_ONLY_API | POSIX 専用 API の非 POSIX 経路 |
| KGM-PRT-004 | ALIGNMENT_PACKING | アライメント/パッキング假定 |
| KGM-PRT-005 | ENDIANNESS | エンディアン假定ヘルパ |
| KGM-PRT-006 | VLA_PORTABILITY | VLA/alloca のポータビリティ |
| KGM-PRT-007 | CHAR_SIGNEDNESS | char 符号性假定 |
| KGM-PRT-008 | STACK_SIZE | 再帰/スタック使用量(組込み) |

Platform Profile(§9)と連携し、ターゲットごとの sizeof/型幅で判定。

---

## 9. Library 挙動モデル

エンジン共通の関数セマンティクス(§02-architecture §3.7、06-oss-parity §8)。

### 9.1 定義ファイル(例)

```yaml
# .kagami/libraries/posix-unsafe.yaml
functions:
  - name: "strcpy|strcat|sprintf"
    taint: { role: sink }
  - name: "getenv"
    taint: { role: source }
  - name: "malloc|calloc"
    memory: { allocates: true, ownership: caller }
  - name: "printf"
    formatStrings: { arg: 0, varargs: 1 }
  - name: "fopen"
    returns: { nullOnFailure: true }
```

### 9.2 組み込みモデル

libc、libstdc++/libc++、win32、pthread、よくある OSS(curl、sqlite3、zlib、openssl サブセット)。

### 9.3 拡張

- cppcheck `.cfg` import: `kagami libs import <file.cfg>`(P3)。
- Platform Profile: `win32 / win64 / unix64 / arm64 / eabi*`(型幅・API マスク)。
- テイント source/sink/sanitizer は §3 のモデルと同一スキーマで定義(二重管理しない)。

---

## 10. カスタムルール

### 5.1 宣言的ルール(YAML)

```yaml
# rules/custom/no-memcpy-with-unknown-size.yaml
rule:
  id: CUSTOM-0001
  name: memcpy-size-unverified
  message: "memcpy の size 引数が宛先サイズと一致しない、または検証されていない"
  cwe: [131, 788]
  impact: High
  engines: [symbolic, dataflow]
match:
  call:
    function: "memcpy|memmove"          # 呼び出し名(正規表現)
  where:
    - arg: 2                             # 第 3 引数
      kind: expr
      not: { isSizeOf: { ofArg: 1 } }   # sizeof(宛先) と一致しない
    - any:
        - isConstant: { max: 1024 }      # 定数リテラルで制限されない
        - hasValidation: true            # データフロー結果: 検証痕跡あり
```

- 述語(ビルトイン): `isConstant` / `isSizeOf` / `hasValidation` / `isRange` / `typeIs` / `pointsTo` / `taintedBy` / `inFunction` 等。
- 条件は AST 式・CFG 条件・データフロー結果・要約を参照可能。

### 5.2 C++ Plugin SDK

- `Checker` 継承 + フック(§02-architecture §5.2)。
- 動的ロード: `kagami_plugin_v1` ABI、`kagami rules load <path>`。
- サンプル: `samples/checkers/` に 5 本以上(デッドコード、独自 API、テイント sink 追加)。

### 5.3 Rule Pack の編集

- Pack = YAML(ルール集合 + 既定設定 + 説明)。組み込み Pack とユーザー Pack をマージ可能。
- `kagami rules pack list|show`、`kagami rules set <pack>`。

---

## 11. メトリクス(Metric Checker)

| メトリクス | 単位 | 説明 |
|---|---|---|
| Cyclomatic Complexity (CC) | 関数 | CFG のサイクル数 |
| NPATH | 関数 | 実行パス数(上限付き) |
| Halstead Volume/Difficulty | 関数 | 演算子/オペランド統計 |
| Maintainability Index | 関数/ファイル | 総合指標 |
| Comment Ratio | ファイル | コメント行/全行 |
| Fan-in / Fan-out | 関数/ファイル | 依存数 |
| Depth of Inheritance | クラス | 継承階層 |
| LOC / SLOC | 関数/ファイル | 物理/論理行 |
| Top-N Risk | ファイル | defect 重み+複雑度の合成リスク |

- 出力: HTML ダッシュボード、JSON、`kagami metrics`。

---

## 12. Phase 別提供マトリクス(要約)

| Phase | Defect Checker | STY(スタイル) | MOD + Fix | PRF/CG/PRT | Rule Pack | テイント | メトリクス |
|---|---|---|---|---|---|---|---|
| P1 | NUL/MEM/BUF/INT/UNINIT/LOG の基本(約 25) | style コア(約 15: 未使用/冗長/変換/インクルード) | — | — | — | — | 基本(CC, LOC) |
| P2 | + リソース/API/CXX 一部、BUF/INT 強化 | + 命名/マジック/シャドー(≥ 20) | fix-it v1(fix 可能 ≥ 15) | — | MISRA C:2012 core、CERT C core、CWE マッピング | TNT-001/002/003/005 | 全メトリクス |
| P3 | + 並行/CXX 完全/LOG 完全 | + constness/システム include 完全 | fix 拡張 + STY fix オプトイン | PRF/CG/PRT + Platform Profile | MISRA C++:2023、AUTOSAR C++14、MISRA C:2023、CERT 完全 | TNT-004/006 | + リスク合成 |
| P4 | 調整・FP 低減 | — | Lua スクリプトルール | — | JSF-AV/HIC++/DISA | 拡張モデル | 監査レポート統合 |

(詳細な per-checker の Phase は §2・§5–§8 の各表。)