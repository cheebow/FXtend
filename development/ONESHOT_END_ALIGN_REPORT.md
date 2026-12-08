# One-shot の終点揃え（Align）実装レポート

日付: 2026-12-06
仕様: `development/SPEC_ONESHOT_END_ALIGN.md`
状態: 実装・テスト・追加検証が完了し、`main` へ統合した（§8 ～ §11）。製品の版は 0.1.4 のまま。リリース・署名・公証・インストールはしていない。

## 1. 何ができるようになったか

サンプルレイヤーの One-shot に `Align: Start / End` を加えた。

- **Start**（既定）: これまでどおり、レイヤーの始点から原音の速さで鳴らす。
- **End**: 原音の速さと音程のまま、素材の最後のフレームがレイヤーの終点（既定では Body End）に来るように置く。

これにより、たとえばリバースしたシンバルを、長さを伸び縮みさせずに、ちょうど次の小節の頭で終わらせられる。素材の長さが中途半端（1小節や2小節にならない）でもよい。Note On は、これまでどおり格子の上に置ける。

| 場面 | 動作 |
|---|---|
| 素材がレイヤーより短い | 終点の直前まで無音で、そこから鳴り、終点でちょうど終わる |
| 素材がレイヤーより長い | 頭を切って途中から鳴らし、終点を守る。UI に `head cut 0.42 s` を警告色で出す |
| 鳴っている途中でテンポが変わる | 残りの素材を残りの時間で読むように速さを滑らかに変え、終点を守る |
| Pitch | 鳴り始めの位置（＝鳴る長さ）に効く。鳴っている間の変更は次のノートから効く |
| Fade In | 音が鳴り始めたところから数える |
| Stretch / Resample / Loop | Align は効かない（出力は完全に同じ。UI では薄く表示） |

## 2. 変更したファイル

### エンジン

- `src/engine/Patch.h`: `SampleLayerParams` に `align` と `isEndAligned()` を足した。
- `src/engine/LayerFields.cpp`: フィールドの表の最後に `align`（choice、`Start|End`）を足した。ホストのパラメーターは `p1_align` ～ `p4_align`。今あるパラメーターの ID・範囲・並びは変わらない。
- `src/engine/SampleLayer.h` / `.cpp`: One-shot と End のときの読み方を足した。
  - 鳴る前は、読む位置を `L − 残り × 元の速さ` にする（負の値は「まだ待つ」）。位置はサンプルごとに進むので、鳴り始めはサンプル単位で正確。
  - 鳴っている間は、速さを `(L − 読む位置) ÷ 残り` にする。
  - Fade In のために、実際に読んだサンプルの数（`samplesHeard`）を数える。
  - Start のときと、ほかのモードの計算は変えていない。

### プラグイン

- `src/PluginProcessor.h` / `.cpp`:
  - `SampleSlotInfo::headCutSeconds`: 頭が切れる長さ。`updateStretchRequests()`（タイマーで呼ばれる）の中で、スロットごとに計算する。1 ms 以上変わったら `sampleRevision` を進めて、UI を更新させる。
  - 状態の読み込み（`DecodedState::decode`）: パラメーターが欠けた状態は全体を拒むが、「あとの版で足したもの」は例外で既定値になる。この例外に4つの Align を加えた（`isAddedLater`）。これがないと、**今までに保存したプロジェクトがすべて開けなくなる**（テストで検出した。§4）。

### UI

- `src/ui/LayerEditor.cpp` / `.h`: Advanced > Sample に Align を置いた（最初は TIME の行。追加検証で、Align だけの行「ALIGN」に移した。§8）。Mode が One-shot 以外のときは薄く表示し、操作できない（`setRelevant`）。
- `src/ui/SamplePanel.cpp`: 状態の表示に `head cut 0.42 s` を警告色で出す。

### 文書

- `FXtend_SPEC.md` §5.2: One-shot の項に Align の説明を足した。
- `development/SPEC_ONESHOT_END_ALIGN.md`: 仕様。検討の段階の案を、実装に合わせて直した。
- `development/TEST_PLAN.md` D-8: 手で確かめる項目を足した（以降の番号を1つずらした）。追加検証のあと、自動で確かめたものを除き、Cubase での確認に絞った（§11）。
- `development/RELEASE_NOTES_DRAFT.md`: 利用者向けの説明の文案（日本語・英語）。

## 3. 検討の段階から変えたこと

1. **鳴っている間の速さの決め方。** 当初は、Stretch / Resample と同じく「目標との差を 2048 サンプルで詰める」補正を考えていた。しかし、終点からの残りで決める目標は、テンポが変わった瞬間に大きく動く（128 → 90 BPM の例で約 5,500 フレーム）。そのため、音が飛ぶか、速さが 0 に張り付く。そこで「残りの素材 ÷ 残りの時間」にした。テンポが一定なら元の速さと同じで、テンポが変わればその差が残り全体に均等に配られる。
2. **鳴り始めの細かさ。** 当初は、鳴り始めが 16 サンプル単位になると見ていた。実際には、読む位置を負の値から進めるので、鳴り始めはサンプル単位で正確になった。
3. **再生中の Pitch。** 上の 1 の結果、鳴っている間の Pitch の変更は速さに効かない（次のノートから効く）。終点を守るための割り切りで、仕様に書いた。
4. **プロジェクトの互換性。** 仕様の段階では、プリセットのことしか考えていなかった。プラグインの状態の読み込みには「パラメーターが欠けていれば拒む」検査があり、例外のリストに加える必要があった。

## 4. テスト

### 追加したテスト

- `tests/SampleTests.cpp`
  - 「One-shot, Align End: …」: 短い素材の待ちと終点、リバース、Pitch +12、レイヤーの End が目標になること、長い素材の頭が切れること、Fade In の起点。
  - 「Align End follows a tempo change …」: 鳴っている途中で 128 → 90 BPM にしても、終点が合い、不連続がないこと。
  - 「Align only changes One-shot」: Stretch / Resample / Loop で出力が完全に同じこと。
- `tests/SampleFileTests.cpp`
  - 頭が切れる長さが UI に知らされ、Body を伸ばすと 0 になること。ユーザープリセットが Align を保存すること。Align のないプリセットは Start で読むこと。
- `tests/StateSafetyTests.cpp`
  - Align のない古いプロジェクトを拒まず、Start にすること。
  - 0.1.0 の状態の照合から Align の行を除き、Align が Start であることを確かめる。

### 結果

最初の全体の実行で、次の2件が落ちた。どちらも、新しいパラメーターが古い状態にないことで、状態の読み込みが全体を拒んだのが原因。

- States saved by FXtend 0.1.0 restore to exactly what 0.1.0 made of them
- A project in which an old version saved a parameter as "nan" still opens

§2 の `isAddedLater` で直したあと:

```
FXtendTests: All tests passed (60548 assertions in 145 test cases)   ← この時点。境界条件のテストを足したあとの最終の結果は §8.6
ctest: 100% tests passed out of 2（FXtendTests、fxtend_no_test_hooks）
```

## 5. ビルドと安全の確認（CLAUDE.md の手順）

- ビルドのフォルダー: `build-qa/align-end`（Git の管理外）。追加検証のあとの整理で消した。ログ（`align-end.configure.log`、`align-end.build*.log`）、CMakeCache の確認、`fxtend-kit-source.txt` は `../CheebowAudioKit/evidence/FXtend/build-qa/align-end-evidence` に残した（§9）。
- CMake の引数は配列で渡した。`-DFXTEND_COPY_PLUGIN_AFTER_BUILD=OFF -DJUCE_COPY_PLUGIN_AFTER_BUILD=OFF -DCMAKE_BUILD_TYPE=Release`。JUCE と Rubber Band は `build-dist/_deps` を参照した。
- ビルドの前に `CMakeCache.txt` の2行を `grep -qx` で確かめた（どちらも `:BOOL=OFF`）。プラグインのターゲットのビルドの前にも、もう一度確かめた。
- CheebowAudioKit は SDK から取得した（`fxtend-kit-source.txt` に `kind=sdk`、`head=8bfd0c8…`）。
- インストール済みプラグインの確認: `/Library/Audio/Plug-Ins/{VST3/FXtend.vst3, Components/FXtend.component}` と `~/Library/Audio/Plug-Ins/{VST3, Components}` について、ビルドの前後でファイルの一覧・大きさ・更新時刻を比べた。**差はなかった。**
- プラグインのインストール、コピー、削除はしていない。

## 6. CheebowAudioKit への影響

ない。変更したのは FXtend の中のエンジン・プラグイン・UI だけで、SDK のコードと、SDK を固定しているコミットは変えていない。`SamplePanel.cpp` は Kit のポップアップを使っているが、今回の変更はそこに触れていない。

## 7. 残っていること

1. ~~**UI を目で確かめていない。**~~ 追加検証で、スクリーンショットを作って確かめた。TIME の行に置いた Align が範囲のグラフに重なっていたので、Align だけの行に移した（§8.7）。DAW での操作は §11。
2. **実際の音での確認。** リバースシンバルで、ピークが小節の頭に来るか、を耳で確かめる（D-8。§11）。Fade Out の既定値 10 ms は、ピークの最後を少し丸める。鋭く終えたいときは 0 にする、と説明書に書くとよい。
3. **製品のサイトと README。** `docs/index.html`、`docs/en/index.html`、`README.md` は公開中の版の説明なので、変えていない。この機能を公開するときに書き足す。
4. **古い版との互換性の告知。** 新しい版で Align を End にしたプリセットやプロジェクトを古い版で開くと、Align が無視されて Start で鳴る（エラーにはならない）。`development/RELEASE_NOTES_DRAFT.md` に書いた（古い版で保存し直しても Align は残ることも。§8.4）。
5. ~~**コミット。**~~ 済み（§10）。

## 8. 追加検証（2026-12-06）

承認のあとに求められた追加の確認。既存のテストと PluginLab の検証の仕組みを使い、同じ確認を繰り返さないようにした（たとえば、境界条件は単体テストに足し、CI でも毎回走る）。

### 8.0 対象と条件

| 項目 | 値 |
|---|---|
| 新しい版 | `oneshot-align` の 51aa4e7（ソースの写しを `git archive` で作り、差がないことを確かめた） |
| 基準 | `main` の 1fe93a0（Kit 段階 6F-3 の移行後の検証の対象と同じ） |
| 新しい版の実行ファイル | VST3 `678335b8f46e64f5…`、AU `d79be4e56c2b794e…`（SHA-256。全体は証跡の `binaries.sha256`） |
| 基準の実行ファイル | VST3 `6dc77f5e…`（6F-3 の `build/s6f3/runs/new` と同じもの） |
| 公開版 | 0.1.4 の署名・公証済み pkg（`35871409…`）を `pkgutil --expand-full` で展開した VST3（`21209bf8…`。インストール済みのものと同じ） |
| CheebowAudioKit | SDK 0.8.0、`8bfd0c8`（`kind=sdk`）。SDK とコアは変えていない |
| ビルドの条件 | CMake の引数は配列。`FXTEND_COPY_PLUGIN_AFTER_BUILD:BOOL=OFF`、`JUCE_COPY_PLUGIN_AFTER_BUILD:BOOL=OFF` を `grep -qx` で確かめてからビルド。生成された Makefile にプラグインのコピーの手順がないことも確かめた |
| 実行の隔離 | PluginLab・pluginval・UI のプローブは `sandbox-exec`（ネットワークと作業フォルダーの外への書き込みを禁止。HOME と TMPDIR は空のフォルダー）で実行 |
| 証跡 | `CheebowAudioKit/evidence/fxalign/evidence`（Git の外）。FXtend 側のビルドのログは `../CheebowAudioKit/evidence/FXtend/build-qa/align-end-evidence` |

### 8.1 ホストのパラメーター（PluginLab inspect）

新しい版と基準（6F-3 の `finspect-new`）の inspect を、位置ごとに全部の欄（ID、名前、正規化値、表示、既定値、ラベル、離散か、ステップ数、自動化できるか）で比べた（`compare_params_align.py`、`params-6f3new-alignnew.txt`）。

- 既存の 264 個（#0 ～ #263）: **全部の欄が同じ**。Bypass（最後）も同じ。
- 追加の 4 個（#264 ～ #267）: `P1 Align` ～ `P4 Align`。既定 Start（0.0）、離散、2 段階、自動化できる、名前は重複しない。
- 名前・版・レイテンシー・テール・バス・VST3 のクラス ID・MIDI CC の数（2080）: 同じ。
- 並び: VST3 の番号はレイアウトの順なので、既存のものは変わらず、Align は後ろに付く。AU の一覧（versionHint、ID のハッシュの順）を再現すると、既存の 264 個の並びと位置は変わらず、Align はその後ろに来る。参考: Align の versionHint を 1 にすると、既存の 191 個の AU の一覧での位置がずれる（§2 の配置の理由の裏付け）。
- 単体テスト「Parameters added after a release come after all the parameters that release had」が、0.1.0 の状態の並び + Notes While Stopped + Align という順と versionHint を毎回確かめる。

### 8.2 Factory プリセットの音（Align = Start）

全 63 の Factory プリセットと、4 つのモードのサンプルの状態を、基準と新しい版の同じプローブ（`harness/presethash.cpp`。オフラインで書き出し、SHA-256）で鳴らした。**64 / 64 が同じハッシュ**（`presethash-base.tsv`、`presethash-new.tsv`）。

### 8.3 PluginLab のシナリオ（基準との比較）

FXtend の 11 のシナリオ（smoke、audio、midi、timing、features、presets、broken-state、legacy、r6、compat-from-release、capture。118 ケース）を新しい版で実行し、6F-3 の基準の実行（`build/s6f3/runs/new`）と比べた（`compare_align.py`、`compare-6f3new-alignnew.txt`）。

- ケースの結果: すべて同じ（全部 passed）。
- 音声: **241 / 241 が同じ**（SHA-256）。
- 状態: 71 のうち、**71 が「Align の 4 つの PARAM だけが違う」**（新しい版の状態から 4 つの `<PARAM id="pN_align" …/>` を取り除き、長さを付け直すと、基準とバイト単位で同じ）。それ以外の差は 0。
  - Align の値: シナリオで新しく作った状態は `value="0.0"`（Start）。古い状態を復元してから保存し直したものは値のない `<PARAM id="p1_align"/>`。後者は JUCE の APVTS が、状態になかったパラメーターを書く形で、0.1.3 で Notes While Stopped を足したときと同じ。FXtend はこれを既定値として読む。
  - 比較の道具は、最初は値のない形を認識せず「それ以外の差」と出した。その 1 件の XML を開いて差が Align の 4 行だけであることを確かめ、道具を直して全部をやり直した。
- FXtend の解析（`verify_fxtend.py` の verify-rep、`analyze_fxtend.py compat`）は、パラメーターが 264 個であることを前提にしているので、そのままでは失敗する（`new-verify-rep.txt`、`new-compat.txt`）。結果の写しの状態から Align の 4 つだけを取り除いて（`filter_run.py`。包み直しが元とバイト単位で同じになることを毎回確かめる）掛け直すと、**どちらも全部合格**（`new-noalign-verify-rep.txt`、`new-noalign-compat.txt`）。0.1.3 の公開版の状態（`compat-from-release`）を読んだ結果も、Align を除けば同じ。
  - これらの道具の前提（264 個）は Kit の `pluginlab/scenarios/FXtend` にあり、Kit の追跡されたファイルなので変えていない。§9 を参照。
- 実行ごとの見張り: インストール先と設定のフォルダー 21 か所は変わらず、クラッシュの報告なし、作業フォルダーの外への書き込みなし。

### 8.4 古い版（公開版 0.1.4）が新しい状態を読んだとき

新しい版で Factory の音色（Impact 07 Double Hit）に Align を Start / End（4 つとも）にした状態を保存し、それを公開版 0.1.4 で開いた（`fxtend-align-capture`、`fxtend-align-to-old`、`compare_align_old.py`、`align-to-old.txt`）。

| 確認 | Start | End |
|---|---|---|
| 0.1.4 が開けるか | 開ける（ケース passed） | 開ける |
| ホストのパラメーターの数 | 新 269 / 0.1.4 265（Align の 4 つの差） | 同じ |
| 0.1.4 が保存し直した状態 | 新しい版の状態と**バイト単位で同じ** | 同じ（`value="1.0"` の 4 つの PARAM も残る） |
| 音声 | 新しい版と同じ（サンプルのない音色なので Align は音に効かない） | 同じ |

つまり、古い版は Align を使わずに Start で鳴らす（エラーにならない）。さらに、JUCE の APVTS は知らない PARAM を木に残したまま書き戻すので、古い版で保存し直しても Align の値は消えず、新しい版で開き直せば戻る。これを仕様（§3）と利用者向けの文案に足した。

- PluginLab の `captureParameters` はパラメーターの数だけを記録し、値は記録しない。値の一致は、状態のバイトの一致で代えた（古い版が何かを拒めば、既定値で書き直すので一致しない）。
- 最初のシナリオは `setParameter` の書き方の誤り（`value` → `normalized`）で、読み込みの前に止まった。直して、新しいフォルダーでやり直した。

### 8.5 Align End の安全（ゼロ除算・非有限・範囲外・RT での確保）

コードの上で: 速さの計算の割る数は `max(1, remaining)` と `max(1e-9, increment)`。読む位置が負の間は読まない（`position < 0` で無音）。読む位置は `L` で止まる（既存の One-shot と同じ判定）。新しいメモリーの確保はない（メンバーの `double` と `int64` を 2 つ足しただけ）。

テスト（どれも CI で毎回走る）:

- 「Align End with extreme settings stays finite and silent where it should」: Body の最後の瞬間に押し込んだレイヤー（Start 0.9999）、Pitch −24 / +24、鳴らせないほど短い素材（10 フレーム。無音になる）、幅 0 の Trim で、出力が有限で、終点を越えない。
- 「Align End: changing Trim or Pitch while it plays keeps the end, and nothing goes out of range」: 鳴っている途中の Trim と Pitch の変更。
- RT: 「The engine never allocates memory while processing」（Start と End を交互に）、「The engine never allocates or frees memory in blocks longer than announced…」（End の One-shot を含む重いパッチ）。どちらも合格。
- 変異の検査: 鳴っている間の速さを元の速さに固定する（`(L − 位置) ÷ 残り` をやめる）と、テンポのテスト 2 件が落ちることを確かめ、元に戻した。

### 8.6 境界条件

- **テンポが上がる・下がる**: 「Align End follows the tempo up and down, while waiting and while sounding」（鳴る前と鳴っている間、上げと下げ、なだらかな変化）、「Align End follows a tempo change during the sample…」（128 → 90 BPM）。終点が合い、不連続がない。
- **サンプルレート・ブロックの大きさ**: 「Align End lands on the bar line at every sample rate and block size」。ホスト 44.1 / 48 / 96 kHz、ファイル 44.1 / 96 kHz、ブロック 1 / 37 / 512 / 4096 の全組み合わせで、最後のフレームが小節の頭に来る。PluginLab の timing と r6 のシナリオ（ブロックの大きさを変える）も、基準と同じ音。
- **再生中の Trim の変更**: 8.5 の 2 つ目のテスト。

テストの結果: `All tests passed (61399 assertions in 150 test cases)`。

### 8.7 UI（スクリーンショット）

JUCE のエディターを画像に書き出すプローブ（`harness/alignshots.cpp`）で、One-shot / Stretch / Resample / Loop の Advanced > Sample と、メイン画面を作った（`evidence/ui/*.png`、`ui.txt`）。

- **見つけた問題**: 最初の配置（TIME の行の 7 列目）は、その行の範囲のグラフの場所だった。Align がグラフを隠し、Align を無効にすると（One-shot 以外）グラフが透けて重なった。
- **直したこと**（51aa4e7）: Align を Sample のタブの空いた行に移した。行のタイトルは「ALIGN」、欄の見出しは効くモードの名前「One-shot」。TIME の行は元の 6 つの設定とグラフに戻った。
- 直したあと: Align は One-shot のときだけ操作でき（不透明度 1.0）、ほかのモードでは無効（0.30）。グラフとは重ならない。
- `head cut`: 1 小節（2.00 s）の Body に 3.00 s の素材を End で置くと、サンプル欄に `3.00 s  head cut 1.00 s` が警告色（`ffffd23c`）で出る。2 小節にすると `3.00 s` だけになる。

### 8.8 pluginval

新しい版の VST3 を pluginval の strictness 10（`--validate-in-process`、隔離の中）で検証した。**SUCCESS**（`evidence/pluginval`）。6F-3 と同じ手順。AU は、検証にはシステムへの登録（インストール）が要るので、今回はしていない（§11）。AU のパラメーターの並びは 8.1 で、AU のビルドが通ることは CI で確かめた。

### 8.9 CI（公開の SDK）

CI は公開の CheebowAudioKit SDK を取得してビルドし、テストする。`oneshot-align` のすべての push で合格した。

| 実行 | コミット | 結果 |
|---|---|---|
| 47633278764 | c83f03f（機能） | success |
| 47633701290 | c4e4ad0（パラメーターの配置） | success |
| 47633725092 | 4f7921e（仕様） | success |
| 47635488578 | 51aa4e7（UI の行） | success |

### 8.10 作業の前後の確認

- インストール済みのプラグイン（`/Library/Audio/Plug-Ins/{VST3/FXtend.vst3, Components/FXtend.component}`、`~/Library/Audio/Plug-Ins/{VST3, Components}`）: 作業の前（`installed-before.txt`）と、各ビルドのあと・作業の終わりに比べた。**差なし**。プラグインのインストール・コピー・削除はしていない。
- ユーザーのデータ（`~/Library/Application Support/FXtend`、設定）: PluginLab の見張りで変化なし。プローブと pluginval は HOME を空のフォルダーにして実行した。
- ほかのリポジトリー: CheebowAudioKit（f2669b9、利用者の未コミットの 4 ファイルはそのまま）、FMLUME、POLYBRISK、SONOVEIL の HEAD と変更の数は、作業の始めと同じ。
- クラッシュの報告: 作業中に増えたのは `sonoveil_probe-2026-12-06-183514.ips` の 1 件だけ。この作業は sonoveil_probe を実行していない（SONOVEIL の別の作業のもの）。FXtend、PluginLab、pluginval の報告はない。

## 9. 共通化の比較の基準の更新

Align は FXtend 固有の機能として扱い、CheebowAudioKit のコアと SDK は変えていない。FXtend の比較の基準を次のように更新した。古い基準は消さず、上書きしていない。

| 基準 | 場所（Kit の `build/`、Git の外） | 対象 | 扱い |
|---|---|---|---|
| 6F-3（旧） | `s6f3/runs/new`、`s6f3/finspect-new` | 1fe93a0（Align の前）。VST3 `6dc77f5e…` | そのまま残す。Align の前の比較に使う |
| Align（新） | `fxalign/runs/new`（11 シナリオ）、`fxalign/runs/newalign`（Align の状態）、`fxalign/runs/pub2`（0.1.4 が読んだ結果）、`fxalign/finspect-new`、`fxalign/evidence/presethash-new.tsv` | 51aa4e7。VST3 `678335b8…`、AU `d79be4e5…` | これからの FXtend の比較の基準 |

新しい基準と古い基準の関係（§8.1 ～ §8.3 で確かめたこと）:

- 音声: 全部同じ。Factory の 64 の状態と、11 のシナリオの 241 の音声。
- 状態: 違いは、Align の 4 つの PARAM が付くことだけ。古い基準の状態は、新しい基準の状態から `<PARAM id="pN_align" …/>` を取り除いたものとバイト単位で同じ。
- パラメーター: 既存の 264 個は同じ。新しい基準は後ろに 4 つ多い（269 = 264 + 4 + Bypass）。

これからの共通化の作業で FXtend を比べるときは、新しい基準を使う。古い版の道具（`verify_fxtend.py`、`analyze_fxtend.py` の 264 個の前提）をそのまま使う場合は、`fxalign/filter_run.py` で Align を取り除いてから掛ける。道具そのものを 268 個に対応させるのは、Kit の追跡されたファイルの変更になるので、Kit の作業として残す（Kit の `docs/IMPLEMENTATION_STATUS.md` などは利用者の未コミットの変更があるので、この作業では触れていない）。

再現の材料として残したもの: シナリオ（`fxalign/fscen`。`fxtend-align-capture.json`、`fxtend-align-to-old.json` を含む）、比較の道具（`compare_align.py`、`compare_align_old.py`、`compare_params_align.py`、`filter_run.py`）、プローブのソース（`harness/`）、実行の手順（`plab.sh`、`plab2.sh`、`fenv.sh`、`fbuild.sh`、`sandboxed.sh`）、ビルドの引数と CMakeCache の確認、`report.json` と保存された状態。

整理したもの（Kit の `docs/VERIFICATION_EVIDENCE.md` の方針に従う）: 2 つのビルドフォルダー（約 390 MB）、ソースの写し、展開した公開版の pkg、PluginLab の WAV 316 本（`report.json` の SHA-256 で代える）、一時の HOME と TMPDIR、Align を取り除いた結果の写し（`filter_run.py` で作り直せる）、FXtend の `build-qa/align-end`（ログとキャッシュの確認は `../CheebowAudioKit/evidence/FXtend/build-qa/align-end-evidence` に残した）。

## 10. 統合

- `oneshot-align` のコミット（c83f03f、c4e4ad0、4f7921e、51aa4e7、b1512da）を push し、CI が合格した（b1512da: 47637070031 success）あと、`main` へマージコミット b8b3846 で統合した。`main` の CI（公開の SDK）: 47638127645 **success**。
- 統合のあとに、この報告に CI の結果を書いたコミット（1aa0b57、文書だけ）の CI は、結果を待たずに確認を止めた。コードは b8b3846 と同じ。
- `main` への統合で、製品のサイト（`docs/`）と README の差は 0（GitHub Pages の再構築は走るが、内容は変わらない）。
- 製品の版は 0.1.4 のまま。リリース、署名、公証、インストールはしていない。
- 製品のサイト（`docs/`）と README は変えていない。利用者向けの説明は `development/RELEASE_NOTES_DRAFT.md` にあり、リリースのときに移す。

## 11. リリースの前に確かめること

自動の検証では確かめられないもの。`development/TEST_PLAN.md` D-8 に書いた。

1. **Cubase での操作**: Advanced > Sample の ALIGN の行で One-shot / End を選べること。Mode を変えると薄くなること。プロジェクトに保存して開き直すと残ること。
2. **聴いての確認**: 実際のリバースシンバルを 1 小節の Body で鳴らし、ピークが次の小節の頭に聞こえること。Fade Out 10 ms と 0 ms の違い。テンポのオートメーションで、鳴っている途中にテンポを変えたときの聞こえ方（速さと音程が変わる）。
3. **書き出し**: Cubase のオフラインの書き出しでも、同じ位置で終わること。
4. **AU**: リリースの検証の手順（auval・pluginval の AU）で確かめる。インストールが要るので、今回はしていない。
