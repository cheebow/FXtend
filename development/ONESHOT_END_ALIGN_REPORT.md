# One-shot の終点揃え（Align）実装レポート

日付: 2026-12-06
仕様: `development/SPEC_ONESHOT_END_ALIGN.md`
状態: 実装とテストは完了。コミットは、まだしていない。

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
- `development/TEST_PLAN.md` D-8: 手で確かめる項目を足した（以降の番号を1つずらした）。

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
FXtendTests: All tests passed (60548 assertions in 145 test cases)
ctest: 100% tests passed out of 2（FXtendTests、fxtend_no_test_hooks）
```

## 5. ビルドと安全の確認（CLAUDE.md の手順）

- ビルドのフォルダー: `build-qa/align-end`（Git の管理外）。ログ: `build-qa/align-end.configure.log`、`build-qa/align-end.build.log`、`build-qa/align-end.build2.log`、`build-qa/align-end.build-all.log`
- CMake の引数は配列で渡した。`-DFXTEND_COPY_PLUGIN_AFTER_BUILD=OFF -DJUCE_COPY_PLUGIN_AFTER_BUILD=OFF -DCMAKE_BUILD_TYPE=Release`。JUCE と Rubber Band は `build-dist/_deps` を参照した。
- ビルドの前に `CMakeCache.txt` の2行を `grep -qx` で確かめた（どちらも `:BOOL=OFF`）。プラグインのターゲットのビルドの前にも、もう一度確かめた。
- CheebowAudioKit は SDK から取得した（`fxtend-kit-source.txt` に `kind=sdk`、`head=8bfd0c8…`）。
- インストール済みプラグインの確認: `/Library/Audio/Plug-Ins/{VST3/FXtend.vst3, Components/FXtend.component}` と `~/Library/Audio/Plug-Ins/{VST3, Components}` について、ビルドの前後でファイルの一覧・大きさ・更新時刻を比べた。**差はなかった。**
- プラグインのインストール、コピー、削除はしていない。

## 6. CheebowAudioKit への影響

ない。変更したのは FXtend の中のエンジン・プラグイン・UI だけで、SDK のコードと、SDK を固定しているコミットは変えていない。`SamplePanel.cpp` は Kit のポップアップを使っているが、今回の変更はそこに触れていない。

## 7. 残っていること

1. **UI を目で確かめていない。** コンパイルとテストは通ったが、プラグインを DAW で開いてはいない。TIME の行に7つの設定が収まるか、Align が薄く表示されるか、`head cut` の表示が見えるか、を `development/TEST_PLAN.md` D-8 で確かめる必要がある。
2. **実際の音での確認。** リバースシンバルで、ピークが小節の頭に来るか、を耳で確かめる（D-8）。Fade Out の既定値 10 ms は、ピークの最後を少し丸める。鋭く終えたいときは 0 にする、と説明書に書くとよい。
3. **製品のサイトと README。** `docs/index.html`、`docs/en/index.html`、`README.md` は公開中の版の説明なので、変えていない。この機能を公開するときに書き足す。
4. **古い版との互換性の告知。** 新しい版で Align を End にしたプリセットやプロジェクトを古い版で開くと、Align が無視されて Start で鳴る（エラーにはならない）。更新の説明に書く。
5. **コミット。** まだしていない。
