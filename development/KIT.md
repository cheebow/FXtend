# FXtend と CheebowAudioKit SDK

2026-12-05（CheebowAudioKit 段階 6-4。Kit の決定 D-052、報告 `CheebowAudioKit/docs/COMMONIZATION_6_4_FXTEND_REPORT.md`）。FXtend には設計判断の記録の文書がないので、Kit を使う部分の判断と約束をここに書く。

## 現在の状態（2026-12-17）

- **公開している版: 0.1.7**（タグ `v0.1.7`、2026-12-17。不具合の修正: 再生中のサンプルの差し替え、All Sound Off の位置、長さ 0 のブロックの MIDI、ホストのリセット）。固定している Shared・JUCE・Rubber Band は 0.1.6 と同じ。その前は 0.1.6（2026-12-15。About の画面と、手動のアップデートの確認）、0.1.5（2026-12-08）。
- この節の残りの行は、0.1.6 の公開（2026-12-15）の時点の記録。
- 固定している Shared は **0.15.0**（`4e4811b`）で、**公開済み**（タグ `v0.15.0`）。公開のリポジトリーだけでビルドでき、CI も通る。下の文と「About」の節の「まだ公開されていない」「CI も通らない」は、2026-12-12 の時点の記録。
- アップデートの確認が読む公開情報（versions.json）は、2026-12-15 に公開された。
- 公開の後: ユーザーガイド・README・第三者ライセンスの文書を更新した。`licenses/ADDITIONAL_THIRD_PARTY_NOTICES.txt` は版に結び付いた文書で、次の版を出すときにその版のものに置き換える。

## 何を Kit から使うか

FXtend は、作者の共通部品 CheebowAudioKit の、公開用の部分（**CheebowAudioKit-Shared**、https://github.com/cheebow/CheebowAudioKit-Shared 、AGPL-3.0-or-later。2026-12-07 に CheebowAudioKit-SDK から改名した。履歴・タグ・コミットは同じで、前の URL は転送される。この文書の「SDK」は、これのこと）の Core を使う。`CMakeLists.txt` で SDK の完全なコミットを固定し、構成のときに `SDK-MANIFEST.json` と全ファイルの SHA-256 を確かめる（`<ビルド>/fxtend-kit-source.txt` の `kind=sdk`）。Kit のソースの写しは持たない。

固定している SDK: **0.15.0 の候補**（`4e4811b`、元の Kit `0b906c0`。About とアップデートの確認の部品を含む。2026-12-12、利用者の指示。**まだ公開されていない**ので、公開のリポジトリーからは取得できない: 下の「About」の節）。その前は 0.14.0（`b7641a0`、元の Kit `1563f91`。Kit の独立コードレビュー 2 への対応、2026-12-07。コードは 0.13.0 と同じ。**配布用ビルドは、手元の依存（`FETCHCONTENT_SOURCE_DIR_*`）と、作業ツリーの変更・未追跡のファイルで止まり、依存（JUCE、Rubber Band、Catch2）の中身のハッシュを照合する。依存はビルドフォルダーの中でビルドする**）。その前の 0.13.0（`e2b208d`、元の Kit `7da353c`。Kit の段階 6H の H-7、2026-12-07。コードは 0.12.0 と同じで、足されたのは CMake の 3 ファイルと Core の可視性の指定。**ビルドの検査の本体は、シリーズ共通の `cmake/CheebowProductBuild.cmake` になった**: 自動コピー（既定を OFF にした。`-DFXTEND_COPY_PLUGIN_AFTER_BUILD=ON` を明示したビルドだけがコピーし、配布用ビルド・CI・`-DCHEEBOW_FORBID_PLUGIN_COPY=ON` では構成が止まる。FXtend になかった厳密な `ON`／`OFF` とまとめた `-D` の検査も入った = LEGACY-014 の解消）、取得した共有ライブラリーの照合、JUCE・Rubber Band・Catch2 の取得と検証（`cheebow_product_fetch_dependency`。固定は同じ値）。共有ライブラリーを取得する前に要る処理は `CMakeLists.txt` に残した。**Rubber Band のシンボルを公開しない**（独立レビュー 1 の S-1。`cheebow_hide_symbols(rubberband)`、Kit の Core も hidden）: 公開シンボルは 712 個（うち `RubberBand::` 372 個と C の API）から 245 個（JUCE の C のシンボルとエントリーポイント）になった。音は変わらない。検証は `../CheebowAudioKit/docs/COMMONIZATION_6H_H7_REPORT.md`）。その前: 0.12.0（`a079e6b`、元の Kit `91c50cf`。ファイルの追加はない。変わったのは `SafeFile`（開いてから確かめる上限つきの読み取り）、`StateValidation`（範囲の処理）、`PresetRevision.h`（`readLimited`）、`HostNotifier`（渡した後の照合）、`juce_preset_rules` が Core をリンクすること）。Kit の段階 6H-R。下の「独立コードレビュー 1 への対応」）。その前: 0.10.0（`ea8f408`。Kit の段階 6F-8。0.9.0 からの差は `plugin/PresetRevision.h` と `CheebowAudioKit::juce_preset_rules` の追加だけ）。その前: 0.9.0（Kit の段階 6F-6。0.8.0 からの差は `plugin/CheckedParameter.h` と `CheebowAudioKit::juce_parameters` の追加だけ）。その前: 0.8.0（Kit の段階 6F-3。0.7.0 からの差は、厳密な数値の解析 `StrictNumberText` の追加だけ。0.4.0 からの Core の変更は、FXtend が使わない `NumberText`・`ValueText` と `StrictNumberText` の追加。0.5.0 以降の共通 UI `juce/` は、下の「共通 UI」のとおり使う）。

| 部品 | Kit から | FXtend に残すもの |
|---|---|---|
| ファイルの安全な保存（`src/SafeFile.*`） | 一時ファイルへの書き込み・fsync・名前の付け方（新規・確認済みの置き換え・上書き）、`moveFileAsNew`、`FolderLock`、`FileStamp`、書き込みの位置を戻す `seek` | juce::File / juce::Result の形、利用者に見える文面（0.1.4 と同じ）、鍵ファイル `.lock` と 3 秒の待ち、一時ファイルの名前 `.fxtend-<16 桁の 16 進>.tmp`、WAV とパッケージの書き出しのための 64 KB の書き込みの溜めとストリーム、保存ダイアログの「置き換える?」の判断（`needsExplicitReplaceQuestion`） |
| JSON の数値の検査（`jsonHasUnsafeNumber`） | Kit の関数（`src/NumberText.h` から同じ名前で使う。もとは FXtend のもの） | — |
| 数値の文字列（`parseDecimal`・`parseDecimalFloat`・`parseInteger`・`parseValueText`・`floatToText`） | 解析は Kit の厳密な数値の解析（`cheebow::audio::strict`、SDK 0.8.0、既定の方針。段階 6F-3）。`src/NumberText.cpp` の 4 つの関数は、同じ名前の `strict` の関数を呼ぶだけ（`parseValueText` は `parseValueTextFloat`）。規則は 0.1.4 と同じ（Kit の strict は FXtend・FMLUME・POLYBRISK の実装から作り、結果のビットが一致することを確かめてある） | 関数の名前と宣言（呼び出し側は変えない）、`floatToText`（表示と状態の数値の書き方）。Kit の寛容な `NumberText`・`ValueText` は使わない（前後の空白とアンダーフローを受け付け、`kHz`・`ms`／`s` を換算するので、FXtend の入力の仕様と違う） |
| ユーザープリセットの版と、版で決める規則（段階 6F-8） | Kit の `cheebow::audio::presets`（SDK 0.10.0）: 版の文字列（`<内容の SHA-256>:<ファイル名>`、読めないファイルは `unread:…`）、`decideReplace`（置き換えてよいのは呼び出し側が知っている版だけ。確認の直後に版が違えば断る）、`compareWithSeen`（改名・削除は見ていた版のままのときだけ） | 手順（ロック、読み直し、書き込み、読み直し）、名前の重なりの調べ方（`findCollision`）、形式（`.fxpreset`）、`PresetSaveResult`・`PresetSaveIntent`、文面、ごみ箱への移動。版の文字列の形と判断の結果は変えていない |
| 値でない文字列で今の値を返すパラメーターの型（`CheckedFloatParameter`・`CheckedIntParameter`。段階 6F-6） | Kit の同名の型（SDK 0.9.0）。値でなければ今の正規化値を返す | 文字列を値にする規則 `parseParameterText`（厳密な数値、単位、範囲の端、`snapToLegalValue`）。ID・順序・範囲・既定値・versionHint（Align を含む）は変えていない |
| パラメーター、状態、プリセット | 使わない | 全部（JUCE の `NormalisableRange` で直接作る。Kit の記述子の表に移すのは構造の書き換えなので、段階 6F で判断する） |

## 共通 UI（Kit の段階 6E-4）

エディターは、SDK の共通 UI（`CheebowAudioKit::juce_ui`。FXtend の JUCE でコンパイルする）の上にあり、CHEEBOW のシリーズ（FMLUME・POLYBRISK・SONOVEIL）と同じデザインで描く（2026-12-06 に利用者が試作を承認）。FX の種類ごとのアクセント、画面の構成と操作の流れ、操作の感触は変えていない。

| 部品 | Kit から | FXtend に残すもの |
|---|---|---|
| テーマと LookAndFeel（`src/ui/Theme.*`） | `kit::Theme::series`（シリーズの背景・パネル・枠・文字の色、書体、角の丸み、メーターの色）、`kit::LookAndFeel` の派生。ノブ、ミキサーのフェーダー、ボタン、スイッチ、選択欄、メニュー、ダイアログの描き方はシリーズのもの | FX の種類ごとのアクセントと、組になる 2 色目（`getAccentPartner`。`setAccent` が `setTheme` で変える）。種類のボタンの絵。設定の値の欄（下） |
| 設定の値の欄（LinearBar） | 描き方はシリーズの部品にそろえる（選択欄と同じ枠、Kit のスライダーと同じ溝・2 色のグラデーション・丸いつまみ。0 を中心に対称な範囲は中央から） | 欄そのもの（Kit に同じ部品はない。狭い行に多くの設定を並べ、数値を読みやすく打ち込めるため、ノブにしない） |
| ノブ・フェーダー・値の欄の操作 | `kit::ValueSlider` と `kit::Interaction`（juce::Slider と同じ操作: 250 px、細かい操作なし、右ボタンもドラッグ、メニューなし）、`kit::setBipolar` | ダブルクリックと Option+クリックで既定値（JUCE の動作をそのまま: `resetOnDoubleClickLikeJuce`）、厳密な数値の入力（`useCheckedTextEntry`。Kit の `ValueText` とは規則が違う） |
| ヘッダー | シリーズのヘッダーの帯、ロゴのタイル（`kit::drawLogoTile`）、アクセントのグラデーションの製品名 | FXtend のマークと字形（`LogoView`）。ヘッダーの部品と並び（ページ、プリセットの選択欄、Save・Random・Undo・File）。Kit の `Header`（< 名前 > と OUT）は、操作の流れが変わるので使わない |
| パネル | `kit::paintPanel` | 中の配置 |
| ページの切替 | `kit::SegmentedControl`（幅は名前に合わせた 72・58・58・84 px） | ページの中身、固定の 940 × 648 の配置 |
| キーボードフォーカス | `kit::KeyboardFocusGuard`（受け皿はエディター。キーは使わないのでホストへ渡る。入力欄は Return / Esc で手放す） | — |
| メニュー | `kit::showMenu`（エディターの見た目、閉じたエディターには結果を渡さない） | 項目と動作（SafePointer で守る） |
| 確認のダイアログ | `kit::DialogOwner`（エディターの見た目、エディターと一緒に閉じ、答えを捨てる。Return = 置き換える、Esc = 取り消し） | 文面と、置き換えの判断（`needsExplicitReplaceQuestion`、プリセットの版の確認） |
| メーター | `kit::MeterScale`（-60 dB、-9 / -1 dB、落ち方 0.86）、`kit::nextMeterLevel`、シリーズのメーターの色 | 角の丸い 2 本の棒、クリップの印 |
| 知らせの行 | 使わない（Kit の `StatusLine` は 1 行。FXtend の行は 2 行まで折り返し、TAIL の右の設定と入れ替わる） | 全部 |
| 波形、レイヤーの編集、プリセットブラウザー、サンプル、ミキサー、ステレオの表示、試聴、テンポと長さ | 色はシリーズのもの | 全部（製品固有） |

確かめ方: `tests/UiKitTests.cpp`（テーマ、種類ごとのアクセント、値の欄の描画、操作、ページ）、`[.snapshot]` の画像（見た目は移行前と画素では比べない。意図した変更と表示の不具合を見分ける）、Kit の検証用のプローブ（CheebowAudioKit の `docs/COMMONIZATION_6E_4_FXTEND_REPORT.md`）。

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

7. **見た目（段階 6E-4）**: シリーズのデザインになった（上の表）。色・書体・角の丸み・ノブ・フェーダー・スイッチ（チェックボックスはピル型のスイッチ）・選択欄・ボタン・ヘッダーの帯とロゴのタイル・製品名のグラデーション・値の欄の描き方が変わった。背景の、FX の種類の色の光はなくなった。サンプルのスロットのボタンは、スイッチの幅のぶん 12 px 狭い。
8. **確認のダイアログ**: エディターの見た目で描く。Return が「置き換える」、Esc が「取り消し」。0.1.4 にあった、ボタンの頭文字のキーで選ぶ操作はない。
9. **キーボードフォーカス**: エディターを開いた後や部品を押した後、フォーカスはどこにもない状態ではなくエディターに移る。エディターはキーを使わないので、キーはこれまでどおりホストに届く。ページの切替のボタンはフォーカスを取らない。
10. **メーター**: ピークの値が NaN のときは 0 として扱う（0.1.4 は描き方が定まらなかった）。

11. **数値の解析（段階 6F-3）**: 実装が Kit の `strict` になった。受け付ける文字列と値（float の丸めを含む）は 0.1.4 と同じなので、利用者に見える違いはない。

変えていないもの: パラメーター（ID・順序・範囲・表示・丸め）、状態とプリセットの形式、Factory 音色、DSP、レイテンシー（0）、識別子、版（0.1.4）、ユーザーデータの場所。

## ビルドの約束

- 構成では自動コピーを OFF にする（`-DFXTEND_COPY_PLUGIN_AFTER_BUILD=OFF`。既定も OFF（2026-12-07 から）。検証用のビルドには `-DCHEEBOW_FORBID_PLUGIN_COPY=ON` も付ける。`CLAUDE.md`）。`-DFETCHCONTENT_FULLY_DISCONNECTED=ON` は使わない（SDK を取得できない）。
- 公開前の SDK は `-DFXTEND_KIT_SDK_REPOSITORY=file://<ローカルの SDK のリポジトリー>`。Kit と一緒に変えるときだけ `-DFETCHCONTENT_SOURCE_DIR_CHEEBOWAUDIOKIT=<手元の CheebowAudioKit>`。
- 配布用ビルド（`-DFXTEND_DISTRIBUTION_BUILD=ON`、`scripts/package-macos.sh`）は、手元の Kit（キャッシュに残ったものを含む）、FetchContent の切り離し、自動コピーを拒否し、固定した SDK だけを使う（`scripts/test_cmake_guards.sh` が確かめる）。
- CTest `fxtend_no_test_hooks`: プラグインのバイナリーに注入口がないこと（テストのプログラムには入っていることが対照）。
- CI: `.github/workflows/build.yml`（構成・自動コピーの確認・ビルド・CTest・構成の検査）。
- JUCE は 9.0.6 の完全なコミット（`654bdbc7a9db0dae90849b44abe91f339e9f0768`。CheebowAudioKit とほかの 3 製品と同じ）のアーカイブを取得し、SHA-256 を照合する。手元の JUCE（`-DFETCHCONTENT_SOURCE_DIR_JUCE`）を使うときも、版（Git の作業ツリーならコミットも）が違えば構成が止まる。JUCE のソースは変えない。
- Rubber Band（4.0.0、コミット `1d95888bec3ae0a17c0c4af791810d5a63f6bc35`）と Catch2（3.16.1、コミット `08092139210881f01a34e60c5f2fd6afa0ea4024`）も、タグが指していた完全なコミットのアーカイブを取得し、SHA-256 を照合する（版は変えていない。Kit の段階 6H の H-6。LEGACY-015 は解消）。版を変えるときは、`CMakeLists.txt` の版・コミット・アーカイブの SHA-256 と、README の依存の表をいっしょに直す（手順は `CheebowAudioKit/docs/DEPENDENCY_UPDATE.md`）。

## 独立コードレビュー 1 への対応（Kit の段階 6H-R、2026-12-07）

レビューは `CheebowAudioKit/docs/COMMONIZATION_INDEPENDENT_REVIEW_1.md`（M-1、K-1、X-1、X-2）、結果は `CheebowAudioKit/docs/COMMONIZATION_6H_HR_REPORT.md`。

- **M-1（管理フォルダーの外のサンプル）**: 取り込むファイル（利用者が選んだもの）と、保存された状態・プリセットが指す元のファイル（`SampleManager::locate`）は、名前で確かめてから開いていた。その名前が FIFO・デバイスだと読み取りが終わらず、巨大なファイルは上限なしにハッシュを計算していた。Kit の `RegularFileReader`（開いてから確かめる）で読む（`OutsideFileStream`・`hashOutsideFile`）: 通常ファイルで、`maxFileBytes` 以下のものだけを読み、読んでいる間に変わったものは使わない。**通常ファイルへのリンクは今までどおり読める**。
- **プリセットの一覧（K-1）**: 一覧の読み取りを Kit の `readLimited` にした。フォルダーに FIFO・デバイスがあっても一覧が止まらない。
- **文面**: 取り込みで、大きすぎるファイルは「The sample "…" is too large.」、読めないものは「"…" could not be read.」。
- **X-1（既知の制限）**: サンプルだけを変えたとき、JUCE の AU のラッパー（9.0.5 でも 9.0.6 でも）は `nonParameterStateChanged` を見ないので、AU のホストへは変更が伝わらない。状態そのものは、ホストが求めたときに完全に返す。AU のホストが、そのプロジェクトの保存を促すかは、ホストで確かめていない。
- **X-2**: `stateLock` を持ったままパラメーターをホストへ報告する経路は、JUCE のラッパーが、ホストが始めた復元の間の報告を捨てることに依存している。JUCE を更新するときに確かめ直す（`src/PluginProcessor.h` の注記）。動作は変えていない。
- 変えていないもの: 状態とプリセットの形式、サンプルの ID（SHA-256）、パラメーター、DSP、UI、JUCE（9.0.5）、製品の版。

## JUCE 9.0.6 への更新（Kit の段階 6H の H-6、2026-12-07）

JUCE を 9.0.5（タグ）から 9.0.6（コミット `654bdbc7a9db0dae90849b44abe91f339e9f0768`）にした。CheebowAudioKit とほかの 3 製品と同じコミット。手順と確認事項は `CheebowAudioKit/docs/DEPENDENCY_UPDATE.md`、結果は `CheebowAudioKit/docs/COMMONIZATION_6H_H6_REPORT.md`。

- FXtend のソースは変えていない（コメントと文書だけ）。パラメーター、状態とプリセットの形式、音は、更新の前後で同じことを確かめた。
- **状態の復元の間の通知（X-2）**: `setStateInformation` が `stateLock` を持ったままパラメーターをホストへ報告しても安全なのは、JUCE のラッパーが、ホストが始めた復元の間の報告を捨てるから。9.0.6 でも、その経路は 9.0.5 と同じ: VST3 は `JuceVST3Component::setStateInformation` が復元の間 `inSetState` を立て、`paramChanged`・`beginGesture`・`endGesture` が何もせずに戻る。AU は `RestoreState` が `restoringState` を立て、`sendAUEvent` が戻る。**JUCE を更新するたびに、この経路を読み直す。**
- **X-1 は変わらない**: 9.0.6 の AU のラッパーも `nonParameterStateChanged` を見ない。既知の制限のまま。
- これで、CheebowAudioKit（開発リポジトリー）を手元で使う構成（`-DFETCHCONTENT_SOURCE_DIR_CHEEBOWAUDIOKIT`）ができるようになった（Kit は JUCE 9.0.6 を求める）。

## 製品のフォルダーからの開発・リリースの手順と、版 0.1.5（Kit D-083、2026-12-07）

- (1) **AI のセッションへの指示を `AGENTS.md` にまとめた**（Codex が読む。`CLAUDE.md` は `@AGENTS.md` で取り込むだけ）。製品と共通基盤の役割、日常の開発、検証の深さ、互換性、承認が要る操作、リリースの流れ、公開リポジトリーへの注意と、これまでの `CLAUDE.md` の製品の決まり（ビルドと検証の安全など）。
- (2) **保守者の入口 `scripts/kit.sh`**: 開発リポジトリー（`CHEEBOW_KIT_DIR`、なければ隣の `../CheebowAudioKit`）を見つけて、検証・PluginLab・リリースの道具へ渡すだけ。絶対パスを書かない。Kit がなければ理由を出して止まる（このリポジトリーのビルドとテストは Kit を必要としない）。
- (3) 版を 0.1.5 にした（`CMakeLists.txt`。README と製品ページの版の表記は公開の後）。音、パラメーター、状態、保存形式は変わらない。
- (4) **Align End のプロジェクトの往復のテスト**（`tests/SampleFileTests.cpp`「Align End: …」の節「A project keeps the setting」）: ホストの状態（`getStateInformation` → 別のインスタンスの `setStateInformation`）で End とサンプルが戻り、同じ長さの頭を切り、保存し直した状態が元とバイト単位で同じで、1 音の書き出しがサンプル単位で同じ。これまでは、Align End の DSP（`tests/SampleTests.cpp`）、プリセット（同じテストの前半）、古いプロジェクト（`tests/StateSafetyTests.cpp`）を確かめていた。PluginLab は、サンプルを読み込めない隔離の中で動くので、Align End の音は製品のテストで確かめ、PluginLab では、Align の 4 つのパラメーターの追加のほかに状態と音が変わらないこと（公開版 0.1.4 との比較）を確かめる。

## About の画面と、手動のアップデートの確認（シリーズ共通、2026-12-12。枝 `feature/about`）

シリーズ共通の About（共通基盤の `ui/About.h`・`ui/UpdateCheck.h`）を組み込む。FXtend の次の版の機能で、シンセ 3 製品の 0.2.0 とは別に進める。

- **開き方**: ヘッダーのロゴと製品名の上に共通の `AboutButton` を置く（FXtend は自分でヘッダーを組んでいるので、共通の Header の `setOnLogoClicked` ではなくこちら）。ポインターを乗せると薄く明るくなり、ツールチップ「About FXtend」が出る。About はエディターの中に重ねる（別のウィンドウもモーダルも使わない）。Escape、外側のクリック、Close で閉じる。
- **出すもの**: 版、ビルドの種別（Release / Trial / Dev）とコミット（Trial・Dev）、形式、アーキテクチャー、macOS の版、ライセンス、著作権、紹介ページとユーザーガイド（Web 版）へのリンク、第三者のライブラリー（`THIRD_PARTY_NOTICES.md` と同じ内容）、Check for Updates、Copy Version Info。ロゴの印は、ヘッダーと同じ描画（`LogoView::drawMark`）。
- **版と種別は CMake から**（共通基盤の `cheebow_product_build_info` が作る `CheebowBuildInfo.h`。ターゲット `fxtend_build_info`）。`project(VERSION)` の版を使い、手で二重に書かない。種別は `-DCHEEBOW_BUILD_KIND`（空なら、配布用ビルドは Release、ほかは Dev）。Release は配布用ビルドでしか名乗れない。`scripts/package-macos.sh` は `BUILD_KIND`（既定 Release。試用版は `BUILD_KIND=Trial`）を渡す。
- **アップデートの確認は、Check for Updates を押したときだけ**。起動時・画面を開いたときには通信しない。シリーズ共通の公開情報（https）を別スレッドで取得し、手元で版を比べる。製品の情報も利用者の情報も送らない。ダウンロードもインストールもしない。通信に失敗したときに「最新」と出さない。オフラインでも演奏・編集・保存・書き出しに影響しない。オーディオスレッドには関わらない。通信と JSON の処理は共通基盤のもので、製品の中には作らない。
- **試用版の印**: About に「Trial build」とコミットの記号が出る。ヘッダーには印を出さない（シリーズ共通の決まり: ヘッダーの印は開発版の DEV だけで、試用版と正式版は同じヘッダー。2026-12-12）。
- **テスト**: `tests/AboutTests.cpp`（版が CMake の版、開発ビルドは Release と名乗らない、ロゴのボタン、開いただけ・描いただけでは通信しない、確認中に Escape やエディターを閉じても安全、状態を変えない、公開情報の判定）。通信は差し替える（実際のネットワークは使わない）。`FXTEND_ABOUT_SNAPSHOT_DIR=<フォルダー>` を付けると、About の画面の PNG を書き出す。

### 固定と、残りの手順

この枝は、About の部品を含む Shared 0.15.0 の候補（`4e4811b`）に固定した（2026-12-12）。**この版はまだ公開されていない**ので、公開のリポジトリーからは取得できず、CI も通らない。手元では、公開前の SDK のリポジトリーを渡してビルドする（`-DFXTEND_KIT_SDK_REPOSITORY=file://<ローカルの SDK のリポジトリー>`。内容を決めるのは固定したコミットの SHA）。

1. Shared 0.15.0 が公開されたら、公開されたコミットが `4e4811b` と同じかを確かめる。違えば、`CMakeLists.txt` の 3 つの値を公開された版に固定し直す。
2. 固定した Shared でビルドし、全テストと CTest（`fxtend_no_test_hooks` を含む）を実行する。CI を通す。
3. `main` へ入れ、版を上げ、リリースの手順へ。公開が済んだら、シリーズの公開情報（`versions.json`）がその版になる（リリースの道具が行う）。

### 残り

- 実際の URL の取得は、公開情報が未公開なので確かめていない（自動テストは取得の関数を差し替える）。
- ユーザーガイドの Web 版（`docs/`）への反映は、公開のとき。

