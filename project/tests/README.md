# 検証用プログラム

`AudioApiSmoke.vcxproj`はゲームとは別のコンソール用プロジェクトです。ゲーム本体へmainを追加するものではありません。

- Debug / Development x64で、Audioの無効VoiceId、読込キャッシュ、停止、一時停止・再開、BgmPlayer、SoundEffectPlayerのAPIを確認する目的です。
- 引数へ音声ファイルのパスを一つ渡します。音量0で実行するので、実際の音質・音量・BGMの開始タイミングは別途ゲームで確認が必要です。
- 2026-09-28：承認チェックの利用制限解消後、Debug / Development x64の両方でビルド・実行成功（`SUCCESS: failures=0`）。`ReadSample`の符号変換警告を明示的なDWORD指定で解消した後も、両構成で再実行して成功しました。
- 2026-10-07：音声でない実行ファイルを二度読み込み、どちらも拒否されることを追加確認しました。Debug / Development x64で32項目PASS、`SUCCESS: failures=0`。有効な音源の再生・停止・再初期化も従来どおり通過しました。

リポジトリ直下から、Visual StudioのDeveloper PowerShellで実行する例です。DevelopmentはConfigurationと実行ファイルのDebug部分をDevelopmentへ置き換えます。

```powershell
# ゲーム本体とは別にテストをビルドします。
MSBuild project/tests/AudioApiSmoke.vcxproj /m /p:Configuration=Debug /p:Platform=x64
# リポジトリ内の音源を使い、無音でAPIの戻り値と状態を確認します。
./generated/tests/Debug/AudioApiSmoke.exe project/resources/debug/Alarm01.wav
```

合格範囲はAPIの戻り値・保持状態です。Mixer変更後の再生中Voiceの実音量、欠損音源、Media Foundation内部の各失敗分岐、音声デバイス切断、全コーデック、BGMと画面表示の同期を保証するテストではありません。

## 通常起動のScene順

`RIBONIN_CHALLENGE_STARTUP_ROUTE_SMOKE=1`はTitleの2D導入・監視画面・最終停止画面を撮影し、最初の`Loading → TITLE`に続き、テスト自身がフェード付きで`STAGE_SELECT → STAGE1`へのScene切替を予約して各SceneのDrawを確認します。予約前には未登録名と`LOADING`自身を行き先に指定して拒否され、白画面への切替も予約されないことを確認します。`RIBONIN_CHALLENGE_START_SCENE`は指定しません。Development / DebugではStage1に入ってから6秒以上進め、開始演出後にInspectorが実際に選択されていることも確認します。`RIBONIN_CHALLENGE_TITLE_SKIP_SMOKE=1`を併用すると、Development / DebugではSpaceとBackspaceの入力状態をテスト用に1フレーム注入し、Title → Stage Select → TitleのスキップとStage1への遷移を通常の入力判定を通して確認します。物理キーボードやポーズ中の入力は確認しません。Releaseではスキップ関数とScene切替を直接呼びます。

```powershell
# projectフォルダを作業ディレクトリとして、Release版のScene描画順を確認します。
$env:RIBONIN_CHALLENGE_STARTUP_ROUTE_SMOKE = '1'
../generated/outputs/Release/riboninChallenge.exe
Remove-Item Env:RIBONIN_CHALLENGE_STARTUP_ROUTE_SMOKE
Get-Content logs/startup_route_smoke.log
```

ログの`SUCCESS`と、3回のLoading・Title・StageSelect・Stage1のDraw回数が1以上であることを確認します。`titleIntroCapture`・`titleHoldCapture`・`titleStopCapture`に出力された画像を開き、2D導入、監視画面の停止中、下降後の見た目を確認します。これはSceneManagerの切替順のテストで、白フェードの見た目、Space入力、同じScene内の登場演出、マウス操作は保証しません。

## 撮影Smokeの対応構成

`RIBONIN_CHALLENGE_CAPTURE_SMOKE=1`による写真・録画テストは`USE_IMGUI`付きのDebug／Development構成だけに対応します。Releaseで指定した場合は待ち続けず、`logs/capture_manager_smoke.log`へ非対応の`FAILURE`を残して終了します。Releaseの画面確認にはこのSmokeを成功の根拠に使わないでください。

## 素材棚の読み込み失敗と優先順位

`RIBONIN_CHALLENGE_START_SCENE=DEBUG` と `RIBONIN_CHALLENGE_DEBUG_UI_SMOKE=1` の自動確認では、存在しない検証用画像を2件使い、選択した画像が先に準備されること、失敗した画像が読み込み成功やTexture登録として扱われないことを調べます。その後、実際に読める画像とモデルのプレビュー・追加も確認します。検証用のファイルは作成しません。破損画像をテストする時は、実際のプロジェクト素材を変更せず、別の作業ディレクトリに置いたコピーを使ってください。
## 通常モデルとAnimationモデルの描画確認

既存のゲーム内テスト`RIBONIN_CHALLENGE_DEBUG_UI_SMOKE=walk-scene`は、Debug Sceneへwalk.gltfを棚と同じ経路で追加し、30回・90回更新後のGame ViewをBMPへ保存して終了します。起動Sceneには`RIBONIN_CHALLENGE_START_SCENE=DEBUG`を指定します。環境変数は検証用プロセスだけに指定し、検証後は元に戻してください。

- ログ：`project/logs/gameplay_ui_smoke_<日時>.log`
- 画像：`project/resources/Captures/Screenshots/ribonin_challenge_walk_scene_frame<回数>_<日時>.bmp`
- 2026-09-28：Development x64で実行成功。画像を開いてwalkの人物、Animationモデル直後に描く通常の球体武器、地形の表示を確認。
- `SUCCESS`は追加・更新・画像保存の成功です。モデルの可視性は必ず画像を開いて確認してください。静止画2枚だけでは全Animation、鏡の反射、ユーザーのF5起動経路を保証できません。

再読込も確認する時は、同じDebug Sceneで`RIBONIN_CHALLENGE_DEBUG_UI_SMOKE=walk-scene-reload`を指定します。frame30を保存した後、frame60で読込済みModelとTextureを再読込し、frame90を保存します。再読込前後のModelアドレス・環境反射率・手持ち球の画像パスを比較します。

```powershell
# projectフォルダから、DebugまたはDevelopmentの検証用実行ファイルを起動します。
$env:RIBONIN_CHALLENGE_START_SCENE = 'DEBUG'
$env:RIBONIN_CHALLENGE_DEBUG_UI_SMOKE = 'walk-scene-reload'
$process = Start-Process -FilePath '../generated/outputs/Debug/riboninChallenge.exe' -WorkingDirectory . -WindowStyle Hidden -PassThru -Wait
$process.ExitCode
Remove-Item Env:RIBONIN_CHALLENGE_START_SCENE,Env:RIBONIN_CHALLENGE_DEBUG_UI_SMOKE
```

終了コード0と今回の`gameplay_ui_smoke_<日時>.log`の`RELOAD`・`SUCCESS`を確認し、二枚のBMPを開いて人物・通常モデル・照明の表示を見ます。ファイルの中身を実際に書き換えた時のHot Reloadや、全フレームでちらつかないことまでは、このテストだけで保証しません。

## CSVの番号別処理

`LevelApiSmoke.vcxproj`は、`MapChipField`・`MapChipRegistry`・`StageMapChipFactory`と`LevelLoader`を確認する独立プロジェクトです。JSONの型検査と照明のEngine／Blender座標での保存・再読込には専用の一時フォルダを使い、ゲーム本体のSceneや保存中のstage1.jsonは変更しません。

```powershell
# リポジトリ直下からビルドします。DebugはDevelopmentにも変更できます。
MSBuild project/tests/LevelApiSmoke.vcxproj /m /p:Configuration=Debug /p:Platform=x64
# resources/levels と resources/maps を持つコピー用フォルダへ移動して実行します。
# 実際のステージデータを変更しないため、project/resources のコピーを使ってください。
$copyDirectory = 'C:\path\to\test-copy' # resourcesフォルダをコピーした場所に変更
$repositoryDirectory = (Get-Location).Path
Set-Location $copyDirectory
& (Join-Path $repositoryDirectory 'generated/tests/Debug/LevelApiSmoke.exe')
```

空欄の列番号、P/E/B/G/C/Lの登録別実行、B0とB1の区別、未登録番号の無視、B0の1×1×1 Colliderと座標を確認します。 4種類の動く危険ライトの種類・名前・座標と設定情報がJSON保存後の再読込で保たれることも確認します。さらに、Editorが変更する入れ子のPlayerStartとStageが読むPlayerStartが同じ元データであること、Stage ID 1〜5のJSON/CSV対応、無効IDでの選択保持と切替予約の一度だけの消費を確認します。これは対応表と配置データのテストです。Stage1でE0などの敵・ギミックが表示される証拠ではありません。

## Stage1 のゲーム処理と編集の自動確認

`RIBONIN_CHALLENGE_START_SCENE=STAGE1` と `RIBONIN_CHALLENGE_STAGE1_GAMEPLAY_SMOKE=1` を指定すると、Stage1 のゲーム処理と編集操作を自動確認し、`logs/stage1_gameplay_smoke.log` に結果を記録して終了します。鏡の操作・復帰、ライトの反射、ポーズ、編集対象やマップ編集の一部を検証します。ギズモの処理は、模擬した反映失敗時に中間地点と鏡の復帰位置が戻ること、および正常時に両方が同じ分だけ移動することを確認します。 危険ライトは4種類それぞれの実際の光線とPlayerの接触、複数配置、種類ごとの上限超過時の保護も検証します。

検証は一時的にゲーム状態や編集データを操作するため、ゲーム本体の `resources/levels` を使わず、マップのコピーと独立したログ・撮影先を用意して実行してください。ログの `SUCCESS` と終了コード0を確認します。これは自動処理の検証であり、F5からのキー操作や各画面の見た目の確認を代替しません。