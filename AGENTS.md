# FXtend: 開発の指示（AI のセッション向け。Claude Code は `CLAUDE.md` からこのファイルを読む）

FXtend: 曲の展開をつなぐ効果音（Impact、Riser など）を、小節・拍で決めた長さで鳴らす macOS 用のプラグイン音源（AU / VST3 / スタンドアロン。内蔵のシンセとサンプル）。このリポジトリーは公開されている。

## 最初に読むもの

`FXtend_SPEC.md`（製品仕様の正本）、`README.md`、`development/KIT.md`（共通基盤への依存）、`development/TEST_PLAN.md`。作業の前に `git status` と対象のコミットを確かめ、利用者の未コミットの変更を上書きしない。

## 製品と共通基盤の役割

- **この製品のもの**: 音源エンジン・サンプル・DSP、パラメーターの表（Align を含む 268 個）、プリセットとサンプルのパッケージの形式、FX の種類ごとの色と画面の構成。製品固有の見た目・操作性・音は、共通化のために変えない。
- **共通基盤（CheebowAudioKit-Shared）のもの**: ファイルの安全な保存とロック、JSON の数値の検査、シリーズ共通の UI 部品（テーマ、ノブ・スライダー・選択・トグル、ヘッダー、メニューとダイアログ、フォーカスの見張り）、ビルドの検査（`cmake/CheebowProductBuild.cmake`）など。`CMakeLists.txt` で公開した Shared の完全なコミットを固定して取得する。**Shared の側を直接直さない**（Shared は、保守者の開発リポジトリー CheebowAudioKit から生成される）。共通の部品を製品の中で作り直さない。
- 共通の部品の不具合・不足に当たったら、製品の中で回避の実装を作らず、何が足りないかを記録して利用者に伝える。共通基盤の変更は、利用者の承認を得て、開発リポジトリーの側で行う。その後、その製品だけが新しい Shared の版を固定する（全製品を一斉に更新しない）。

## 日常の開発

1. 枝を作る（`main` へ直接コミットしない）。小さな単位で、テスト → 実装 → ビルド → 回帰テスト。
2. ビルドとテストは README の手順。下の「この製品の決まり」のビルドと検証の安全を必ず守る（自動コピー `OFF`、`CMakeCache.txt` の確認、検証は空の `HOME`・`CFFIXED_USER_HOME`・`TMPDIR`）。
3. 変更に合った深さで検証する（下）。
   ビルドのフォルダー（`build*/`）は、消しても何も失わない一時領域にする。残す配布物・検証の証跡を置かない（保守者は CheebowAudioKit の `artifacts/`・`evidence/` に置く）。安全に再利用できるビルドは再利用し、作業の終わりに不要なものを消す。
4. コミット、push、CI。合格したら `main` へ統合し、統合した枝を消す（どれも利用者の指示・承認の範囲で）。
5. **製品だけの変更では、ほかの製品のビルドや検証、Shared の更新をしない。**
6. 判断と互換性への影響は `development/DECISIONS.md` に書く（`docs/` は製品の紹介ページの旧い置き場所で、開発の記録を置かない）。失敗と未実施を隠さない。実行していない検証を確認済みと書かない。

## 検証の深さ（変更に応じて選ぶ）

| 深さ | いつ | すること |
|---|---|---|
| Quick | 通常の変更 | 差分と影響範囲の確認、arm64 のビルド、変更箇所に関係するテスト、CI |
| Standard | DSP、ホストのパラメーター、状態の復元、ファイル管理、RT 処理に触れた | 影響に応じて必要なものだけ: 全テスト、x86_64（Rosetta 2）、pluginval、PluginLab の音声・状態・パラメーターの比較、サニタイザー。選んだ理由と省いた理由を報告に書く |
| Deep | 正式リリースの前 | 全テスト、両アーキテクチャー、pluginval 強さ 10、配布用ビルドの検証、PluginLab、auval |

- 先送りしない: データの消失、互換性（パラメーターの ID・順序・範囲・既定値・versionHint、プリセットと DAW の状態の保存形式）、RT 安全性は、その変更の工程で確かめる。
- 既存のプリセット・DAW のプロジェクトとの互換性を保つ。前の版で保存したものが同じ音・同じパラメーターで開けることを、自動検証（製品のテスト、PluginLab の公開版との比較）で確かめる。公開版から採った比較の基準（fixture・baseline）を書き換えない。
- 同じコミット・同じバイナリーの合格済みの検証を繰り返さない。DSP に影響しない変更では、全音色の比較を省く。
- 利用者に頼む手動確認は、実際の DAW でしか確かめられず、リリースの判断に重要なもの（既存のプロジェクトを開く、実際の操作感）だけ。自動で確かめられることを頼まない。利用者が持っていない DAW・機材での確認を求めない。

## 保守者の道具（`scripts/kit.sh`）

保守者の環境では、検証・PluginLab・リリースの道具（開発リポジトリー CheebowAudioKit にある。Private）を、このフォルダーから `scripts/kit.sh` で使う。Kit の場所は `CHEEBOW_KIT_DIR`、なければこのリポジトリーの隣の `../CheebowAudioKit`。詳しい手順は `scripts/kit.sh doc` が示す文書。

| コマンド | すること |
|---|---|
| `scripts/kit.sh where` | Kit と製品のコミット、版、固定した Shared |
| `scripts/kit.sh check quick` / `standard --items …` / `deep` | この製品だけのビルドとテスト（`--dry-run` で内容だけ。`--kit local` で手元の Kit の変更を試す） |
| `scripts/kit.sh release plan` / `notes` / `build` / `verify …` / `pluginlab` / `record …` / `status` | リリース候補の作成と検証（記録は Kit の側。このリポジトリーには書かない） |
| `scripts/kit.sh release package` / `dist-check` / `install-check` / `publish` | 署名・公証・配布物の検証・公開（下の承認が要る） |

Kit がない環境（一般の開発者）では、README の手順でビルドとテストを行う。製品のビルドとテストに Kit を必要とする変更をしない。

## 利用者の承認が要る操作

- commit・push・`main` への統合・枝の削除（利用者の指示の範囲を超えて行わない）。force push はしない。
- 署名、公証、インストール、リリースのタグ、GitHub Release、製品ページ・総合サイトの更新。リリースの道具の `--approve-sign`、`--approve-notarize`、`--approve-publish` は、利用者がその操作を明示して承認した後でだけ付ける（動作の確認のために付けない）。インストールは利用者が行う。
- Shared の新しい版の固定、共通基盤の変更、依存（JUCE など）の版の変更。
- 既存のタグ・Release・公開した pkg を消したり上書きしたりしない。

## リリースの流れ（保守者の環境）

1. 版を上げる（`CMakeLists.txt`）。README と `README.md` と `docs/`（GitHub Pages。`main` の `/docs` を公開） の版の表記は、公開の後に直す。
2. 枝 → CI → `main` へ統合。
3. `scripts/kit.sh check deep`、`release build`、`release verify --items static,pluginval,tests,gui --attach-series <Deep の記録>`、`release pluginlab` の手順 → `release record pluginlab …`。ここまでが署名前のリリース候補。
4. リリースノート（利用者に見える変更。内部の整理は書かない。日本語と英語）。
5. 承認の後: `release package`（署名・公証）→ `release dist-check` → 利用者がインストール → `release install-check` → 必要最小限の DAW の確認 → `release publish` → 公開の後の作業。

## 公開リポジトリーへの注意

- 開発者の手元の絶対パス、開発リポジトリーの内部の文書の中身、署名・公証の情報（ID・プロファイル名）、個人の情報を、コード・文書・コミットのメッセージ・CI に書かない。
- 一般の開発者がこのリポジトリーをビルドするのに、Private のリポジトリーを必要としない状態を保つ。

## この製品の決まり（ビルドと検証の安全を含む）

### ビルドと検証：インストール済みプラグインを変えない

`FXTEND_COPY_PLUGIN_AFTER_BUILD` の既定値は `OFF` です（2026-12-07、Kit 段階 6H の H-7。それまでは `ON`）。コピーするのは、`-DFXTEND_COPY_PLUGIN_AFTER_BUILD=ON` を明示したビルドだけです。配布用ビルド、CI（環境変数 `CI`）、`-DCHEEBOW_FORBID_PLUGIN_COPY=ON` を付けた検証用ビルドでは、`ON` は構成が止まります。**既定値を変えても、前に構成したビルドフォルダーのキャッシュに残った `ON` は `ON` のままです**（下の 3 の確認は、今までどおり毎回行う）。`ON` のままビルドすると、ビルドの最後に `~/Library/Audio/Plug-Ins` へ AU と VST3 がインストールされます。2026-12-01 に、引数の渡し方の誤りでこれが起きました（`development/MAINTENANCE_COMPLETION_REPORT.md` §8）。

検証用のビルドでは、必ず次の順に行います。

1. **CMake の引数は、配列または個別の引数として渡す。** 複数の `-D…` を1つの文字列の変数にまとめない。zsh は引用符のない変数を分割しないので、全体が1つ目のオプションの値になり、`OFF` のつもりが「有効」と解釈される。

   ```sh
   args=(-DFXTEND_COPY_PLUGIN_AFTER_BUILD=OFF -DJUCE_COPY_PLUGIN_AFTER_BUILD=OFF)
   cmake -S . -B "$build" "${args[@]}"
   ```

2. **ビルドの前に `CMakeCache.txt` を確かめる。** 次の2行が、どちらも厳密にこのとおりであること。

   ```
   FXTEND_COPY_PLUGIN_AFTER_BUILD:BOOL=OFF
   JUCE_COPY_PLUGIN_AFTER_BUILD:BOOL=OFF
   ```

3. **厳密に `OFF` でなければ、ビルドを中止する。** 値のあとに余分な文字がある、行がない、`ON` である、のどれでも中止する。

   ```sh
   grep -qx 'FXTEND_COPY_PLUGIN_AFTER_BUILD:BOOL=OFF' "$build/CMakeCache.txt" \
     && grep -qx 'JUCE_COPY_PLUGIN_AFTER_BUILD:BOOL=OFF' "$build/CMakeCache.txt" \
     || { echo "auto-copy is not OFF: stop"; exit 1; }
   ```

4. **検証の前後で、インストール済みプラグインが変わっていないことを確かめる。** システム側とユーザー側の両方を見る。ファイルの一覧と更新時刻を前後で比べ、違えば作業を止めて報告する。

   - `/Library/Audio/Plug-Ins/VST3/FXtend.vst3`、`/Library/Audio/Plug-Ins/Components/FXtend.component`（公開版のインストール先）
   - `~/Library/Audio/Plug-Ins/VST3/`、`~/Library/Audio/Plug-Ins/Components/`（自動コピーの行き先。FXtend は通常ここにない）

5. **明示的な許可なしに、プラグインをインストールしない。** コピー、上書き、削除、インストーラーの実行のどれも、その都度の許可が要る。以前の許可は、次の作業には及ばない。

テストだけが必要な場合は、`--target FXtendTests` でテストだけをビルドする（プラグインのコピーは走らない）。

自動コピーの検査（厳密な `ON`／`OFF`、1 つの文字列にまとめた `-D`、配布用ビルド・CI・`-DCHEEBOW_FORBID_PLUGIN_COPY=ON` での `ON`）の本体は、シリーズ共通の CheebowAudioKit-Shared の `cmake/CheebowProductBuild.cmake` で、`scripts/test_cmake_guards.sh` が確かめる（構成だけ。Kit 段階 6H の H-7）。検証用のビルドには `-DCHEEBOW_FORBID_PLUGIN_COPY=ON` も付ける。検証のコマンドは `HOME`・`CFFIXED_USER_HOME`・`TMPDIR` を空のフォルダーにして実行する（`HOME` だけでは、JUCE は本来のホームを使う。2026-12-07 に `~/Library/Caches/FXtendTests` が残った）。

### CheebowAudioKit SDK への依存（development/KIT.md）

- ファイルの安全な保存とフォルダーのロック（SafeFile）と、JSON の数値の検査は CheebowAudioKit SDK の Core を使う。`CMakeLists.txt` で SDK の完全なコミットを固定し、構成のときに中身を確かめる（`<ビルド>/fxtend-kit-source.txt` の `kind=sdk`）。SDK の側を直接直さない（直すのは CheebowAudioKit の開発リポジトリー）。
- `-DFETCHCONTENT_FULLY_DISCONNECTED=ON` は使わない（SDK を取得できない）。公開前の SDK は `-DFXTEND_KIT_SDK_REPOSITORY=file://<ローカルの SDK のリポジトリー>`、Kit と一緒に変えるときだけ `-DFETCHCONTENT_SOURCE_DIR_CHEEBOWAUDIOKIT=<手元の CheebowAudioKit>`。配布用ビルド（`-DFXTEND_DISTRIBUTION_BUILD=ON`、`scripts/package-macos.sh`）は手元の Kit・切断・自動コピーを拒否する（`scripts/test_cmake_guards.sh`）。
- ファイルの書き込みのテストの注入口は、テストのプログラム（`FXtendTests`）だけに入る（`tests/SafeFileFaults.h`）。プラグインに入っていないことは CTest `fxtend_no_test_hooks` が確かめる（プラグインのターゲットもビルドしたフォルダーで実行する）。

### そのほか

- 検証用のビルドと証跡は、Git 管理外の `build-qa/` に置く（`.gitignore` の `build-*/`）。
- 依存ライブラリのソースが手元にあれば（`build-dist/_deps` の `juce-src` と `rubberband-src`）、`FETCHCONTENT_SOURCE_DIR_JUCE` / `_RUBBERBAND` で参照して、取得し直さない。**JUCE は `CMakeLists.txt` で固定した版（9.0.6）でなければ、構成が止まる**（古い `juce-src` が残っているときは、指定を外して取得させる）。Catch2 は手元になく、テストをビルドするときに取得される。
- テストの一時フォルダーは `FXTEND_TEST_TEMP_DIR` で変えられる。
