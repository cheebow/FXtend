# 次のリリースの利用者向けの説明（文案）

公開の前の機能なので、製品のサイト（`docs/`。`main` から GitHub Pages で公開される）と README には、まだ載せていない。リリースのときに、この文案を README・サイト・リリースノートへ移す。

## 日本語

### One-shot に Align（Start / End）を追加

One-shot のサンプルを、どこに合わせて鳴らすかを選べます（Advanced > Sample の ALIGN の行。見出しは「One-shot」）。

- **Start**（これまでの動作）: レイヤーの始めから、サンプルの速さのまま鳴らします。
- **End**: サンプルの速さのまま、サンプルの終わりがレイヤーの終わり（ふつうは FX の終わり＝次の小節の頭）にぴったり来るように鳴らします。リバースしたシンバルなど、最後の瞬間が大事な音に向いています。サンプルの長さが1小節や2小節にそろっていなくてもかまいません。

End のときの注意:

- **テンポが一定なら**、Pitch で指定した速さ（音程）のまま鳴ります。
- **鳴っている途中でテンポが変わると**、終わりを小節の頭に合わせることを優先します。そのため、残りの部分の速さと音程が変わります（テンポが遅くなれば遅く低く、速くなれば速く高く）。
- 鳴っている途中で Pitch を変えると、次のノートから効きます。
- サンプルがレイヤーより長いときは、サンプルの頭を切って、終わりを合わせます。切れる長さは、サンプル欄に「head cut 0.42 s」のように表示されます。
- Fade Out（初期値 10 ms）は、終わりの直前を少しだけ絞ります。ピークで鋭く終えたいときは 0 にしてください。
- Stretch・Resample・Loop では効きません（表示が薄くなります）。
- 以前の版の FXtend でこの設定を使ったプロジェクトを開くと、Align は無視され、Start で鳴ります（エラーにはなりません）。以前の版で保存し直しても Align の設定は消えずに残るので、新しい版で開けば End に戻ります。プリセットも、以前の版では Start で鳴ります。

### One-shot に Anchor と「Peak」ボタンを追加

Align を End にした One-shot で、サンプルの中の 1 点（ピーク）を、レイヤーの終わり（ふつうは次の小節の頭）に合わせられます。その後の部分（シンバルの減衰など）は、小節の頭の後も鳴り続けます。

- **Peak** ボタン（サンプル欄の Clear の右）: 使っている範囲（Trim）の中で一番大きいところを探して Anchor にし、そのスロットを One-shot・Align End にします。
- **マーカー**: サンプル欄の右端の波形の縦線をドラッグして動かせます。Shift を押しながらドラッグすると細かく動きます。ダブルクリックで、ファイルの終わり（Anchor なし）に戻ります。Advanced > Sample の ALIGN の行に数値の欄もあります。
- Anchor より前は、Align End と同じく、テンポに合わせて小節の頭に来ます。Anchor より後は、サンプルの速さ（Pitch を含む）のまま、最後まで鳴ります。
- Reverse のときも、マーカーは波形で見たままの位置です（そのフレームが小節の頭に来ます）。
- TAIL が Strict でも、Anchor の後の部分は最後まで鳴ります。次のノート（Retrigger が Restart のとき）、停止中に鍵盤を離したとき（Gate）、再生位置の移動で止まります。Overlap では鳴り続けます。Export WAV では TAIL の部分に入ります。
- Anchor を動かさなければ（初期値）、これまでの Align End と同じ音です。
- 以前の版の FXtend では、Anchor は無視され、Anchor なしの Align End で鳴ります（エラーにはなりません）。

### FX の種類を切り替える前に確認

サンプルを読み込んでいるときに FX の種類のタブ（Impact、Riser など）を押すと、サンプルが外れることを知らせる確認が出ます。「Cancel」で、そのままにできます。切り替えた後も、Undo でサンプルごと戻せます。

## English

### Align (Start / End) for One-shot

Choose where a One-shot sample is placed (Advanced > Sample, the ALIGN row; the field is labelled "One-shot").

- **Start** (as before): plays from the start of the layer, at the sample's own speed.
- **End**: plays at the sample's own speed, timed so that it finishes exactly at the end of the layer (normally the end of the FX, which is the next bar line). Made for sounds whose last moment matters, such as a reversed cymbal. The sample does not need to be a whole number of bars long.

With End:

- **At a steady tempo** the sample plays at the speed (and pitch) set by Pitch.
- **If the tempo changes while it plays**, landing on the bar line comes first: the rest of the sample speeds up or slows down, and its pitch changes with it.
- A change to Pitch while it plays takes effect from the next note.
- A sample longer than the layer loses its start, so that its end still lands. The sample panel shows how much, for example "head cut 0.42 s".
- Fade Out (10 ms by default) softens the very end a little. Set it to 0 for a hard stop on the peak.
- It has no effect in Stretch, Resample and Loop (it is dimmed).
- Earlier versions of FXtend ignore Align in projects and presets that use it, and play them as Start (without an error). A project saved again by an earlier version keeps the Align setting, so it plays as End again in this version. Presets also play as Start in earlier versions.

### Anchor and the Peak button for One-shot

With a One-shot set to Align End, you can put one point of the sample (its peak) on the end of the layer, normally the next bar line. What follows it (a cymbal's decay, say) plays on after the bar line.

- **Peak** (next to Clear in the sample panel): finds the loudest point in the part of the sample in use (Trim), sets the Anchor there, and switches the slot to One-shot with Align End.
- **The marker**: drag the line on the waveform at the right of the sample panel. Hold Shift for fine moves; double-click to go back to the end of the file (no anchor). There is also a number field in the ALIGN row of Advanced > Sample.
- Up to the Anchor, the sample follows the tempo onto the bar line, as with Align End. After the Anchor, it plays to its end at its own speed (with Pitch).
- With Reverse, the marker stays where you see it on the waveform; that frame lands on the bar line.
- The part after the Anchor plays to its end even with TAIL set to Strict. It stops on the next note (Retrigger: Restart), when a key is let go while stopped (Gate), and when the playhead jumps. With Overlap it plays on. Export WAV puts it in the tail.
- Left at its default, the Anchor changes nothing: Align End sounds as before.
- Earlier versions of FXtend ignore the Anchor and play Align End without one (without an error).

### A question before the FX type changes

With samples loaded, pressing an FX type tab (Impact, Riser and so on) now asks first, since the new sound removes them. Cancel keeps everything as it is; after the change, Undo still brings the samples back.
