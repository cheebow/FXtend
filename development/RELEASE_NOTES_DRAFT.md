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
