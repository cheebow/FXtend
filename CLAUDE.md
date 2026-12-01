# FXtend：作業上の決まり

## ビルドと検証：インストール済みプラグインを変えない

`FXTEND_COPY_PLUGIN_AFTER_BUILD` の既定値は `ON` です。有効なままビルドすると、ビルドの最後に `~/Library/Audio/Plug-Ins` へ AU と VST3 がインストールされます。2026-12-01 に、引数の渡し方の誤りでこれが起きました（`docs/MAINTENANCE_COMPLETION_REPORT.md` §8）。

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

## そのほか

- 検証用のビルドと証跡は、Git 管理外の `build-qa/` に置く（`.gitignore` の `build-*/`）。
- 依存ライブラリのソースが手元にあれば（`build-dist/_deps` の `juce-src` と `rubberband-src`）、`FETCHCONTENT_SOURCE_DIR_JUCE` / `_RUBBERBAND` で参照して、取得し直さない。Catch2 は手元になく、テストをビルドするときに取得される。
- テストの一時フォルダーは `FXTEND_TEST_TEMP_DIR` で変えられる。
