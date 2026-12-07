# FXtend：作業上の決まり

## ビルドと検証：インストール済みプラグインを変えない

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

## CheebowAudioKit SDK への依存（development/KIT.md）

- ファイルの安全な保存とフォルダーのロック（SafeFile）と、JSON の数値の検査は CheebowAudioKit SDK の Core を使う。`CMakeLists.txt` で SDK の完全なコミットを固定し、構成のときに中身を確かめる（`<ビルド>/fxtend-kit-source.txt` の `kind=sdk`）。SDK の側を直接直さない（直すのは CheebowAudioKit の開発リポジトリー）。
- `-DFETCHCONTENT_FULLY_DISCONNECTED=ON` は使わない（SDK を取得できない）。公開前の SDK は `-DFXTEND_KIT_SDK_REPOSITORY=file://<ローカルの SDK のリポジトリー>`、Kit と一緒に変えるときだけ `-DFETCHCONTENT_SOURCE_DIR_CHEEBOWAUDIOKIT=<手元の CheebowAudioKit>`。配布用ビルド（`-DFXTEND_DISTRIBUTION_BUILD=ON`、`scripts/package-macos.sh`）は手元の Kit・切断・自動コピーを拒否する（`scripts/test_cmake_guards.sh`）。
- ファイルの書き込みのテストの注入口は、テストのプログラム（`FXtendTests`）だけに入る（`tests/SafeFileFaults.h`）。プラグインに入っていないことは CTest `fxtend_no_test_hooks` が確かめる（プラグインのターゲットもビルドしたフォルダーで実行する）。

## そのほか

- 検証用のビルドと証跡は、Git 管理外の `build-qa/` に置く（`.gitignore` の `build-*/`）。
- 依存ライブラリのソースが手元にあれば（`build-dist/_deps` の `juce-src` と `rubberband-src`）、`FETCHCONTENT_SOURCE_DIR_JUCE` / `_RUBBERBAND` で参照して、取得し直さない。**JUCE は `CMakeLists.txt` で固定した版（9.0.6）でなければ、構成が止まる**（古い `juce-src` が残っているときは、指定を外して取得させる）。Catch2 は手元になく、テストをビルドするときに取得される。
- テストの一時フォルダーは `FXTEND_TEST_TEMP_DIR` で変えられる。
