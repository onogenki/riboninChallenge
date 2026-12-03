# ImGui 操作ガイド

## 画面の切り替え

- `Game View` はゲームの動作確認用です。`Edit View` は配置物の選択と移動などに使います。
- 右側の `Inspector` は、選択したものの情報や編集欄を表示します。閉じた場合は上部の `Windows` メニューから再表示できます。
- `Light Reflection Puzzle` はライトとスイッチの確認用です。Inspector とは別に開閉できます。
- `Stage Player` と `Stage Lighting` は Stage の `Edit View` に表示されます。閉じた場合は `Windows` メニューからそれぞれ開き直せます。
- 左側の `Scene` でシーンやステージを選べます。`Restart Current Scene` は現在のシーンを最初からやり直します。

## ステージの編集と保存

1. `Edit View` で配置物をクリックするか、Inspector の `Map Objects` で対象を選びます。
2. Inspector の `Object Details` や画面上の移動・回転・拡縮の操作で調整します。
3. 変更を残す場合は Inspector の `Map File` にある `Save Map` を押します。表示された JSON が保存先です。

編集しただけでは JSON に保存されません。保存前にシーン変更・終了・再読込をすると、未保存の編集は失われます。`Undo` / `Redo` で戻した内容も、残すには `Save Map` が必要です。 始点と終点が同じライトなど、反映できない値は直前の値に戻り、Status に理由が表示されます。

Player を `Edit View` で選択したときの移動は、現在のプレイ中の位置の調整です。開始位置を永続的に変更する操作とは別です。

## 固定の危険ライト

1. Stage の `Edit View` で Inspector の `New Hazard Light` を開き、`Add Static Hazard Light` を押します。プレイヤー付近に直線ライトを追加します。
2. `Map Objects` で追加した `StaticHazardLight` を選び、`Transform` の `Position` で始点、`Static Light` の `Light End` で終点を指定します。どちらもステージ上の座標です。
3. `Map File` の `Save Map` を押すと、表示中のステージの JSON に保存します。不要なライトは対象を選んで `Remove` を押します。

固定ライトは最大16本です。固定鏡がないステージでも光線の表示とプレイヤーへの接触判定を使えます。既存の鏡・スイッチのパズルがある場合は、鏡での反射とスイッチへの反応にも対応します。動くライトも同じ `New Hazard Light` の中にあります。`Add Pink: Sweeping` は先端が左右に振れる光、`Add Yellow: Moving` は前後に往復する光、`Add Blue: Pulsing` は点灯と予告を繰り返す光、`Add Green: Three Orbiting` は３本で回る光を追加します。各種類４個まで配置でき、`Map Objects` で選んで `Position` を変更し、`Save Map` で保存します。

元から動くライトがあるステージで、それらの位置調整や削除をしたい場合は、先に `Prepare Existing Moving Lights` を押してください。既存の配置と動きを引き継いだ編集用データを作ります。変換後も保存するには `Save Map` が必要です。ライトの色、長さ、速度、移動範囲、点灯周期は現在の設定で共通です。

## 手持ち鏡と中間ポイント

- `Start - Carry Mirror Setup` はステージ開始時の鏡を設定します。`Add Start Mirror B` で開始時の B を追加し、`Remove Start Mirror B` で開始時の B を取り除きます。中間ポイント側の復帰位置は別です。
- `New Checkpoint` は新しい中間ポイントを作ります。`Create Checkpoint: Mirror A` は A の復帰位置付き、`Create Checkpoint: Mirror A + B` は A と B の復帰位置付きです。A は必須です。
- `Existing Checkpoint - Mirror A / B` は既存の中間ポイントを変更します。先に `Map Objects` で対象の中間ポイント、またはその鏡の復帰位置を選びます。選択した地点の名前・順番・座標と A/B の状態が表示されます。
- `Change to Mirror A + B` / `Change to Mirror A only` は、選択中の中間ポイントだけの B を追加／削除します。`Edit Mirror A return position` / `Edit Mirror B return position` から復帰位置を選び、位置を調整できます。
- 作成・削除・位置変更も `Save Map` を押して保存してください。

## その他

上部の `Post Effect` は画面効果を選ぶ欄です。`Capture` は撮影の操作です。配置物やシーンの設定とは用途が異なります。

## 素材棚の読み込み

素材棚の `Show` は `All`（全素材）、`3D Models`（3Dモデル）、`2D Textures`（画像）を切り替えます。Stageでは配置できる3Dモデルを初期表示し、DebugとTitleは全素材を表示します。分類を切り替えた際、一覧から消えた選択は解除されます。画像一覧を表示すると、画像プレビューを1フレームに1枚ずつ準備します。準備中は Loading...、失敗した場合は Load failed と表示され、準備が終わった画像だけを追加できます。失敗した画像を直した後は、棚の Refresh で再確認できます。Stage では画像の直接追加に対応していません。

## モデル・テクスチャの再読み込み

Scene の `Reload Loaded Model / Texture` は読み込み済みのモデルとテクスチャを更新します。モデルを先に1フレームにつき1件、その後テクスチャを1枚ずつ処理し、進捗と失敗件数を表示します。別スレッドでの読み込みではありません。各素材の読み込みにかかる時間は残り、完了までの合計時間が短くなるとは限りません。失敗した素材は以前の表示を維持します。

Reload中は進捗ウィンドウを表示し、ゲームのキー・マウス・パッド操作とImGuiの編集操作を停止します。ゲームの更新・描画は続き、読み込み完了後もフレーム時間が約0.75秒安定してから操作を再開します。これは Reload Loaded Model / Texture の操作で、Stage JSONを読み直す Reload Now とは別です。
