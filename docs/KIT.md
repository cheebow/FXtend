# FXtend と CheebowAudioKit SDK

2026-12-05（CheebowAudioKit 段階 6-4。Kit の決定 D-052、報告 `CheebowAudioKit/docs/COMMONIZATION_6_4_FXTEND_REPORT.md`）。FXtend には設計判断の記録の文書がないので、Kit を使う部分の判断と約束をここに書く。

## 何を Kit から使うか

FXtend は、作者の共通部品 CheebowAudioKit の、公開用の部分（**CheebowAudioKit SDK**、https://github.com/cheebow/CheebowAudioKit-SDK 、AGPL-3.0-or-later）の Core を使う。`CMakeLists.txt` で SDK の完全なコミットを固定し、構成のときに `SDK-MANIFEST.json` と全ファイルの SHA-256 を確かめる（`<ビルド>/fxtend-kit-source.txt` の `kind=sdk`）。Kit のソースの写しは持たない。

固定している SDK: 0.7.0（Kit の段階 6E-4。0.4.0 からの Core の変更は、FXtend が使わない `NumberText`・`ValueText` の追加だけ。0.5.0 以降の共通 UI `juce/` は、まだ使わない）。

| 部品 | Kit から | FXtend に残すもの |
|---|---|---|
| ファイルの安全な保存（`src/SafeFile.*`） | 一時ファイルへの書き込み・fsync・名前の付け方（新規・確認済みの置き換え・上書き）、`moveFileAsNew`、`FolderLock`、`FileStamp`、書き込みの位置を戻す `seek` | juce::File / juce::Result の形、利用者に見える文面（0.1.4 と同じ）、鍵ファイル `.lock` と 3 秒の待ち、一時ファイルの名前 `.fxtend-<16 桁の 16 進>.tmp`、WAV とパッケージの書き出しのための 64 KB の書き込みの溜めとストリーム、保存ダイアログの「置き換える?」の判断（`needsExplicitReplaceQuestion`） |
| JSON の数値の検査（`jsonHasUnsafeNumber`） | Kit の関数（`src/NumberText.h` から同じ名前で使う。もとは FXtend のもの） | — |
| 数値の文字列（`parseDecimal`・`parseInteger`・`parseValueText`・`floatToText`） | 使わない | 全部。Kit の `NumberText`・`ValueText` は前後の空白とアンダーフローを受け付け、`kHz`・`ms`／`s` を換算するので、FXtend の入力の仕様と違う。FMLUME・POLYBRISK と FXtend は同じ規則 |
| パラメーター、状態、プリセット | 使わない | 全部（JUCE の `NormalisableRange` で直接作る。Kit の記述子の表に移すのは構造の書き換えなので、段階 6F で判断する） |

## 意図した動作の違い（0.1.4 から）

1. **新しいファイルの作り方（Kit の K-3）**: 1 回の操作で「なければ作る」ができないディスク（exFAT、一部のネットワーク共有）では、名前を空のファイルで確保してから移す。0.1.4 はこれをロックなしでも行っていた。いまは、その方式の前提（ほかの FXtend を締め出すフォルダーのロック）を Kit が確かめる。プリセットのフォルダーの中（保存・名前の変更・取り込み）は、これまでどおりそのロックの中で行う。ロックを持たない書き込み（WAV の書き出し、プリセットパッケージ、管理するサンプル）は、そのようなディスクに限り、**書く先のフォルダーのロック（`.lock`）を取ってから**作る。そのため:
   - exFAT のディスクへの書き出しは、0.1.4 と同じくできる。そのフォルダーに `.lock` が 1 つ残る（APFS・HFS+ では作らない）。
   - フォルダーのロックを取れないディスク（ロックに対応しないネットワーク共有など）では、新しいファイルを作らず、理由を表示する（0.1.4 は作っていた）。
   - ほかの FXtend が同じフォルダーのロックを持っていれば、最大 3 秒待つ。
2. 名前を確保したあと、移す前にほかのファイルがその名前を持った（差し替え・書き込み）ときは「その名前のファイルがある」と言う（0.1.4 は「保存できなかった」）。確保した名前が消されたときは、これまでどおり「保存できなかった」。何も書かないことは同じ。
3. 同じスレッドが同じフォルダーのロックをもう一度取ろうとしたとき、0.1.4 は 3 秒待ってから断った。いまはすぐ断る（文面は同じ）。
4. JSON の数値の検査に「`-` の後には数字」が加わった（Kit の LEGACY-029。JUCE 9 の解析器が `-` の次の文字を桁として積み、あふれうる）。正当な JSON の数値は `-` の後に必ず数字があるので、正当なプリセットや状態は拒否されない。
5. 一時ファイルの名前の 16 進の部分が 16 桁の固定長になった（形は同じ）。
6. テストの注入口（書き込みの失敗など）は、テストのプログラムだけに入る（`tests/SafeFileFaults.h`、Kit の `CHEEBOW_AUDIO_FILE_FAULTS`）。0.1.4 のプラグインには、何もしない注入口が入っていた。WAV の書き出しの読み返しの失敗の注入（`readBackFault`）だけは、製品のコードが見るので残る（既定では何もしない）。

変えていないもの: パラメーター（ID・順序・範囲・表示・丸め）、状態とプリセットの形式、Factory 音色、DSP、レイテンシー（0）、識別子、版（0.1.4）、ユーザーデータの場所。

## ビルドの約束

- 構成では自動コピーを OFF にする（`-DFXTEND_COPY_PLUGIN_AFTER_BUILD=OFF`、既定は ON。`CLAUDE.md`）。`-DFETCHCONTENT_FULLY_DISCONNECTED=ON` は使わない（SDK を取得できない）。
- 公開前の SDK は `-DFXTEND_KIT_SDK_REPOSITORY=file://<ローカルの SDK のリポジトリー>`。Kit と一緒に変えるときだけ `-DFETCHCONTENT_SOURCE_DIR_CHEEBOWAUDIOKIT=<手元の CheebowAudioKit>`。
- 配布用ビルド（`-DFXTEND_DISTRIBUTION_BUILD=ON`、`scripts/package-macos.sh`）は、手元の Kit（キャッシュに残ったものを含む）、FetchContent の切り離し、自動コピーを拒否し、固定した SDK だけを使う（`scripts/test_cmake_guards.sh` が確かめる）。
- CTest `fxtend_no_test_hooks`: プラグインのバイナリーに注入口がないこと（テストのプログラムには入っていることが対照）。
- CI: `.github/workflows/build.yml`（構成・自動コピーの確認・ビルド・CTest・構成の検査）。
- JUCE（9.0.5）、Rubber Band、Catch2 は、これまでどおりタグで取得している（Kit の LEGACY-015。段階 6H で扱う）。
