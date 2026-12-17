# FXtend

効果音専用のプラグイン音源です。Impact、Riser、Downlifter、Sweep、Clap、Sub Drop といった、曲の展開をつなぐ音を鳴らします。

長さを「4 小節」のように決めて MIDI ノートを 1 個置けば、曲のテンポに合わせて、狙った位置でぴたりと鳴り終わります。

- **長さは小節と拍で決めます。** ノートを置いた位置から、決めた長さできっちり鳴り終わります。ノートの長さは関係ありません。
- **サンプルがなくても鳴ります。** 音はすべて内蔵のシンセ（Noise / Sub / FM / Transient / Clap）で作っていて、62 種類の Factory プリセット（ほかに、何も鳴らない Init (Empty)）がすぐに使えます。
- **手持ちのサンプルも重ねられます。** WAV / AIFF を 4 つまで読み込み、Stretch、Resample、Loop、One-shot から鳴らし方を選べます。One-shot は、サンプルの終わり（Align End）や、サンプルの中の 1 点（Anchor。Peak ボタンで一番大きいところに合わせられます）を小節の頭に合わせられます。

![FXtend のメイン画面](docs/images/editor.png)

音を聞きたい方、画面をもっと見たい方は [紹介ページ](https://cheebow.info/AudioPlugins/fxtend/)（[English](https://cheebow.info/AudioPlugins/fxtend/en/)）をどうぞ。使い方は [ユーザーガイド](USER_GUIDE.md)（[Web 版](https://cheebow.info/AudioPlugins/fxtend/guide.html)）にあります。

## インストール

[最新のリリース](https://github.com/cheebow/FXtend/releases/latest) からインストーラ（`.pkg`）をダウンロードして開き、画面の案内に沿って進めてください。VST3、Audio Unit、スタンドアロンアプリの中から、入れたいものを選べます。

最新版は 0.1.7（2026-12-17。再生中のサンプルの差し替え、All Sound Off のタイミング、音声のない処理で届いた MIDI の扱いを直した、不具合の修正）です。変更点と確認した範囲は [リリースノート](https://github.com/cheebow/FXtend/releases/tag/v0.1.7) にあります。前の版の上からそのままインストールできます。0.1.6 から保存の形式とパラメーターの仕様は変わっていないので、0.1.6 までに保存したプロジェクトとプリセットは、そのまま開けます。

- macOS 12 以降
- Apple Silicon。Intel Mac でも動くように作っています（Apple Silicon の Rosetta 2 で自動テストしています）が、実機ではまだ試せていません。
- Apple の公証済みです

リリースページには、次のファイルがあります。

| ファイル | 内容 |
|---|---|
| `FXtend-0.1.7-macOS.pkg` | インストーラー（Developer ID で署名し、Apple の公証を受けています） |
| `FXtend-0.1.7-source-with-dependencies.tar.gz` | 依存するソフトウェアを含むソース一式 |
| `FXtend-0.1.7-LICENSES.txt` | ライセンスと、第三者のソフトウェアの表記とライセンスの全文（インストーラーに表示されるものと同じ） |
| `FXtend-0.1.7-SHA256SUMS.txt` | 上の 3 つのファイルの SHA-256 |

ダウンロードしたファイルが元のままであることは、`FXtend-0.1.7-SHA256SUMS.txt` を同じフォルダーに置いて、ターミナルで確かめられます（ダウンロードしていないファイルは飛ばします）。

```sh
shasum -a 256 --ignore-missing -c FXtend-0.1.7-SHA256SUMS.txt
```

### アンインストール

次のものを削除します。自分で保存したプリセットと読み込んだサンプル、設定も消すなら、最後の 2 つも削除してください（`FXtend.settings` は、スタンドアロンアプリを使ったときだけあります）。

```text
/Library/Audio/Plug-Ins/VST3/FXtend.vst3
/Library/Audio/Plug-Ins/Components/FXtend.component
/Applications/FXtend.app
~/Library/Application Support/FXtend
~/Library/Application Support/FXtend.settings
```

## 使い方

1. インストゥルメントトラックに FXtend を立ち上げて、プリセットか FX タイプを選びます。
2. `LENGTH` で長さを決めます（たとえば 4 Bars）。それが何拍ぶんで何秒になるかは、すぐ横に表示されます。
3. 鳴らしたい位置に MIDI ノートを 1 個置きます。ノートの高さや長さは音に関係ありません。音量はベロシティで変わります。
4. `TAIL` で終わり方を選びます。`Strict` ならすぱっと無音に、`Natural` ならリバーブやディレイの余韻だけが残ります。
5. リバースシンバルのような、ある点に向かって盛り上がるサンプルは、One-shot で `Peak` を押すと、そのピークが小節の頭（ノートの位置から `LENGTH` の後）に来ます。サンプル欄の波形の縦線をドラッグすれば、合わせる点を動かせます（ダブルクリックでファイルの終わりに戻ります）。ピークの後は、サンプルの終わりまで鳴ります。
6. もっと作り込みたくなったら `Advanced` を開くと、レイヤーごとの設定と Master を編集できます。`Export WAV` を押せば、いまのテンポと長さのままファイルに書き出せます。

DAW を止めたままピアノロールでノートを動かすと、そのたびに試聴の音が鳴ります。これが最後まで鳴り続けないように、停止中の鳴らし方を `STOPPED` で選べます。

| `STOPPED` | DAW が止まっているあいだのノート |
|---|---|
| `Gate`（初期値） | 鍵盤を押しているあいだだけ鳴ります。離すとすぐ止まります |
| `Full` | 再生中と同じように、決めた長さを最後まで鳴らします |
| `Off` | 鳴らしません |

再生中の鳴り方は、どれを選んでも変わりません。

スタンドアロンアプリのように DAW からテンポが届かないときは、`MANUAL BPM` の値で鳴らします。そのあいだ、テンポの表示は `MANUAL` になります。

画面の左上のロゴか製品名をクリックすると、About の画面が開きます。版、動作中の形式（VST3 / AU / Standalone）、ライセンスを確かめられ、**Check for Updates** で新しい版があるかを確かめられます。FXtend がインターネットに接続するのは、このボタンを押したときだけです（自動でダウンロードやインストールはしません）。

## データの保存場所

| 内容 | 場所 |
|---|---|
| 自分で保存したプリセット（`.fxpreset`、中身は JSON） | `~/Library/Application Support/FXtend/Presets` |
| 読み込んだサンプルのコピー | `~/Library/Application Support/FXtend/Samples` |

サンプルは、読み込んだときに上のフォルダへコピーされます。プロジェクトやプリセットにはそのコピーへの参照だけが保存されるので、元のファイルを動かしても、同じ Mac なら変わらず鳴ります。

別の Mac に持っていくときは、`File > Export Preset Package...` でプリセットとサンプルをひとつのファイル（`.fxtendpack`）にまとめてください。

読み込むサンプルは、利用条件を確かめたうえでお使いください。

## まだできないこと・知っておいてほしいこと

- **確認した範囲**: 0.1.7 は、自動検証（製品のテスト、pluginval の strictness 10、PluginLab での 0.1.6 との比較、auval。製品のテストと pluginval は、Apple Silicon と、Rosetta 2 で動かした Intel 向けのコードの両方）と、署名・公証したインストーラーをインストールした後の確認（インストールされたファイルの照合、Audio Unit の auval と pluginval の strictness 10）で確かめました。DAW では、Cubase（VST3）で、0.1.6 で保存したプロジェクトが同じ音で開けることを確認しました。再生中のサンプルの差し替えや、停止・Panic の動作は、自動テストで確かめています。Logic Pro などの Audio Unit のホストと Intel Mac の実機では、まだ試せていません。前の版では、0.1.3 までを Logic Pro と Fender Studio でも確認しています（0.1.7 では試していません）。
- **Windows** にはまだ対応していません。作れる見込みはあり、足りないものは下の「[Windows 版について](#windows-版について)」にまとめています。
- **ノートの高さ**で音程やプリセットを変えることはできません。
- **DAW へ WAV を直接ドラッグ**することはできません。`Export WAV` でファイルに書き出してください。
- **再生中にテンポが変わったときの Stretch**: テンポが一定のあいだは、音程を保ったまま伸縮した音を鳴らします。途中でテンポが変わると、終わる位置を合わせることを優先して再生速度を変えるので、そのあいだは音程もテンポの変化ぶんだけずれます。
- **Overlap と Strict を一緒に使うとき**: リバーブとディレイは全体で 1 つなので、最後に鳴っている音が終わる位置でまとめて無音になります。
- **Custom 4-point カーブ**は、エンジンとプリセットは対応していますが、編集する画面がまだありません。

---

ここから下は、ソースコードを触る方向けです。

## ソースからビルドする

公開されているリポジトリーだけでビルドできます。作者の非公開のリポジトリーや、手元の環境は要りません。

**必要なもの**: macOS と Xcode（Command Line Tools を含む。できるプラグインは macOS 12 以降が対象です）、CMake 3.25 以降、Git、ネットワーク接続（最初の構成で依存を取得します）。確かめた環境は、macOS 26.7.3・Xcode 27.2・CMake 4.4.5（Apple Silicon）と、GitHub Actions の `macos-latest` です。

```sh
git clone https://github.com/cheebow/FXtend.git
cd FXtend
cmake -S . -B build/out -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release -DFXTEND_COPY_PLUGIN_AFTER_BUILD=OFF
cmake --build build/out --parallel
ctest --test-dir build/out --output-on-failure
```

- `-DFXTEND_COPY_PLUGIN_AFTER_BUILD=OFF` は、ビルドしたプラグインを `~/Library/Audio/Plug-Ins` へ自動でコピーしないための指定です（付けなくてもコピーしません。既定は OFF です。明示しておくと、前の構成が残ったビルドフォルダーでも OFF になります）。オプションは 1 つずつ別の引数で渡してください。
- できるもの（`build/out/FXtend_artefacts/Release/` の下）: `VST3/FXtend.vst3`、`AU/FXtend.component`、`Standalone/FXtend.app`。DAW で使うときは、VST3 と AU を自分で `~/Library/Audio/Plug-Ins/VST3`・`~/Library/Audio/Plug-Ins/Components` へコピーします。

**依存**（構成のときに自動で取得します。このリポジトリーには入っていません）

| 依存 | 固定している版 | ライセンス |
|---|---|---|
| [JUCE](https://github.com/juce-framework/JUCE) | 9.0.6（コミット `654bdbc7a9db0dae90849b44abe91f339e9f0768` のアーカイブ。SHA-256 を照合します） | AGPLv3（JUCE のデュアルライセンスのうち） |
| [Rubber Band Library](https://github.com/breakfastquay/rubberband) | 4.0.0（タグ `v4.0.0` が指すコミット `1d95888bec3ae0a17c0c4af791810d5a63f6bc35` のアーカイブ。SHA-256 を照合します） | GPL v2 以降 |
| [CheebowAudioKit-Shared](https://github.com/cheebow/CheebowAudioKit-Shared) | `CMakeLists.txt` の `FXTEND_KIT_SDK_COMMIT` の完全なコミット SHA（版は `FXTEND_KIT_SDK_VERSION`）。取得した中身を、同梱の `SDK-MANIFEST.json` と照合します | AGPL-3.0-or-later |
| [Catch2](https://github.com/catchorg/Catch2) | 3.16.1（タグ `v3.16.1` が指すコミット `08092139210881f01a34e60c5f2fd6afa0ea4024` のアーカイブ。SHA-256 を照合します）。テストだけに使い、プラグインには入りません | Boost Software License 1.0 |

CheebowAudioKit-Shared は、CHEEBOW のプラグインシリーズの共有ライブラリーです（旧名 CheebowAudioKit-SDK。前の URL は新しい URL へ転送されます）。ライセンスは [`LICENSE`](LICENSE)、使っているソフトウェアの表記は [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md) にあります。

## 開発用のビルド（Xcode）

下の手順は、Xcode でビルドします。既定では、ビルドしたプラグインをどこへもコピーしません。

Xcode と CMake 3.25 以降が必要です。JUCE 9、Rubber Band、Catch2、[CheebowAudioKit-Shared](https://github.com/cheebow/CheebowAudioKit-Shared)（CHEEBOW のプラグインシリーズの共有ライブラリー）は、最初の `cmake` のときに自動でダウンロードされます。CheebowAudioKit-Shared は `CMakeLists.txt` で固定したコミットを取得し、中身を確かめます。

```sh
cmake -B build -G Xcode
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

プラグインは `build/FXtend_artefacts/Release/` の `VST3`・`AU` にできます。ビルドの後に `~/Library/Audio/Plug-Ins` の `VST3` と `Components` へコピーしたいときだけ、最初の `cmake` に `-DFXTEND_COPY_PLUGIN_AFTER_BUILD=ON` を付けてください（インストーラーで入れた FXtend とは別の場所に、同じ名前・同じ識別子のプラグインが入ります）。スタンドアロンアプリは `build/FXtend_artefacts/Release/Standalone/` にできます。

## インストーラを作る

```sh
scripts/package-macos.sh
```

Apple Silicon と Intel の両方で動く形でビルドし、VST3、AU、スタンドアロンアプリを入れるインストーラを `build-dist/package/` に作ります。インストール先は `/Library/Audio/Plug-Ins/VST3`、`/Library/Audio/Plug-Ins/Components`、`/Applications` です。

ほかの Mac で開けるようにするには、署名と Apple の公証が必要です。次の環境変数で指定します。指定しなければ、署名なしのインストーラができます。

| 環境変数 | 内容 |
|---|---|
| `SIGN_APP` | `Developer ID Application: 名前 (チームID)`。プラグインとアプリの署名に使います |
| `SIGN_PKG` | `Developer ID Installer: 名前 (チームID)`。インストーラの署名に使います |
| `NOTARY_PROFILE` | `xcrun notarytool store-credentials` で作ったプロファイルの名前。指定すると Apple の公証に出し、通ったらチケットを付けます |

## Windows 版について

まだありません。コードはほとんどそのまま Windows でも通る作りですが、実際にビルドして試したことはありません。

そのまま使えるはずのもの:

- JUCE と Rubber Band は Windows に対応しています。VST3 とスタンドアロンアプリは、同じ `CMakeLists.txt` から作れます。AU は Mac だけの形式なので、Windows では自動的に外れます。
- `src` の中で Mac にしかないコードは、データの保存場所を決める `src/Storage.h` の 1 か所だけで、すでに `#if JUCE_MAC` で分けてあります。

手を入れる必要があるもの:

- **テスト**: `tests/PluginTests.cpp` が CoreFoundation を直接読み込んでいます。ここを分けないと、Windows ではテストがビルドできません。
- **ビルド**: MSVC で通したことがないので、エラーや警告が出たら直す必要があります。Rubber Band は Mac では Accelerate を使っていますが、Windows では内蔵の FFT に切り替わります。Stretch の音と速さは確かめ直してください。
- **インストーラ**: `scripts/package-macos.sh` に当たるものがありません。Inno Setup などで作ることになります。
- **署名**: コード署名の証明書がないと、ダウンロードしたときに SmartScreen の警告が出ます。
- **DAW での確認**: Windows の実機か仮想マシンで、[`development/TEST_PLAN.md`](development/TEST_PLAN.md) の手順をやり直す必要があります。

Windows 機が手元になくても、ビルドと自動テストまでなら GitHub Actions の Windows ランナーで回せます。

## ソースコードの構成

```text
src/engine/   音を鳴らすエンジン。DAW や画面には依存しません
                TransportClock  DAW から届く位置（PPQ）・BPM・拍子を、処理ブロックごとの時間軸にします
                FxVoice         1 回ぶんの発音。進み具合 = (PPQ - 開始PPQ) / 長さ。終わる位置のサンプルで止まります
                SynthLayer / SampleLayer / MasterFx / FxTemplates（FX タイプとノブ）
                OfflineRenderer / WavExport
src/dsp/      ノイズ、フィルター、オシレーター、カーブ、タイムストレッチ（Rubber Band）
src/sample/   サンプルの読み込みと、コピーの管理
src/preset/   プリセットの JSON 形式、Factory プリセット、自分で保存したプリセット、パッケージ
src/ui/       画面の部品
src/          プラグインとしての外側（AudioProcessor / Editor / DAW に見せるパラメータ）
tests/        DAW の代わりをする仕組みで、エンジンとプラグインを動かす自動テスト
docs/         前の紹介ページ（GitHub Pages）から今の紹介ページへ転送するページと、画像（docs/images/。README が使います）・音源（docs/audio/）
development/  開発の文書（テストの計画、CheebowAudioKit の導入の記録、品質改善の報告）。Pages には載せません
```

レイヤーと Master の設定項目は、`src/engine/LayerFields.cpp` にある表 1 か所で決めています。DAW に見せるパラメータも、プリセットも、編集画面も、この表から作られます。

**表の id と選択肢の並び順は、保存済みのデータと結びついています。項目を足すときは必ず末尾に足し、すでにあるものは変えないでください。**

仕様は [`FXtend_SPEC.md`](FXtend_SPEC.md)、テストの計画と DAW での確認手順は [`development/TEST_PLAN.md`](development/TEST_PLAN.md) にあります。仕様と実装が違うところは、上の「まだできないこと・知っておいてほしいこと」にまとめています。

## ロゴとアイコン

`assets/logo/` に入っています。

- **マーク**: 消えていく音と立ち上がる音が向かい合って、X の形になる絵です。
- **ロゴ**: 暗い背景用と明るい背景用があります。
- **アプリのアイコン**

元のデータは SVG で、PNG はそこから書き出したものです。ロゴの文字は [Outfit](https://github.com/Outfitio/Outfit-Fonts)（SIL Open Font License 1.1）を図形に変えてあるので、フォントが入っていない環境でも同じ形で表示されます。プラグインの画面左上のロゴも、同じ図形を描いています。

## ライセンス

Copyright © 2026 CHEEBOW

FXtend は、GNU Affero General Public License v3.0（[`LICENSE`](LICENSE)）で公開しているフリーソフトウェアです。

- [JUCE](https://juce.com) 9 を、AGPLv3 の条件で使っています。
- [Rubber Band Library](https://breakfastquay.com/rubberband/) を、GPL（v2 以降）の条件で使っています。
- [CheebowAudioKit-Shared](https://github.com/cheebow/CheebowAudioKit-Shared)（CHEEBOW のプラグインシリーズの共有ライブラリー。旧名 CheebowAudioKit-SDK）を、AGPLv3 以降の条件で使っています。

どれもビルドのときにダウンロードされるもので、このリポジトリには入っていません。インストーラに入れている表記は [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md) にあります。

0.1.7 のインストーラーに対応するソースコードは、このリポジトリーのタグ `v0.1.7` のコミットです。0.1.7 のリリースのページには、依存するソフトウェアを含むソース一式（`FXtend-0.1.7-source-with-dependencies.tar.gz`）と、ライセンスと第三者のソフトウェアの表記・ライセンスの全文（`FXtend-0.1.7-LICENSES.txt`。インストーラーに表示されるものと同じ）も置いています。JUCE に含まれる第三者のソフトウェアの一覧と、Rubber Band Library の使い方の説明は [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md)、そのライセンスの全文は [`licenses/ADDITIONAL_THIRD_PARTY_NOTICES.txt`](licenses/ADDITIONAL_THIRD_PARTY_NOTICES.txt) にあります。

「FXtend」という名前について、正式な商標調査はしていません。ウェブ検索で、同じ名前の音楽ソフトが見つからないことを確かめただけです。
