# State Pattern 再提出用メモ

## エンジン層：Scene管理

- `engine/base/scene/BaseScene.h`：Scene共通の `Initialize`、`Update`、`Draw`、`Finalize` を仮想関数として定義しています。
- `engine/base/scene/SceneManager.cpp`：現在の `BaseScene` を通して `Update` と `Draw` を呼びます。実際には `TitleScene` や `Stage` の処理が実行されます。

## アプリ層：タイトル演出

- `game/title/TitleScene.cpp`：`PresentationState` を基底とし、画像再生、ノイズ、カメラ後退、停止、下降、演出完了、失敗をそれぞれ状態として表します。
- `TitleScene::UpdateTitlePresentation()` は現在の状態に更新を委譲します。例えば `FramesState` は画像再生と準備が終わると `NoiseState` へ移り、`MoveDownState` は下降が終わると `ReadyState` へ移ります。
- 状態オブジェクトは関数内の固定インスタンスで、`TitleScene` は現在の状態を参照します。カメラ演出をスキップした場合も同じ `ReadyState` へ進みます。

## アプリ層：Stageのポーズ

- `game/stage/Stage.cpp`：`StagePauseMode` を基底として `StagePlayingMode`、`StagePausedMode`、`StageLeavingMode` を用意しています。
- `Stage::UpdatePauseState()` は現在の状態へ入力を渡し、各状態がプレイ更新を止めるかと次の状態を決めます。画面遷移の予約に失敗した場合はポーズを維持します。

## Playerの移動状態

- `engine/3d/actor/Player.cpp`：`Player::MovementState` と地上・空中それぞれの通常・鏡構えの4状態を定義しています。Playerの実装ファイルはエンジン層のフォルダ内です。
- `Player::UpdateWithControl()` は前フレームの接地結果と現在の鏡構えから状態を選び、水平移動・向き・ジャンプの更新を委譲します。
- 共通の `MovementState::Update()` は、各状態がオーバーライドした `MoveSpeed()`、`CanTurn()`、`CanJump()`、`JumpRate()` を呼びます。重力とColliderによる衝突解決はその後にPlayerの共通処理として行います。
- `isGrounded_` は衝突の結果、`isMirrorGuardMode_` は現在の構えを表す情報です。4状態を選ぶためにも必要なので残しています。

## 確認したこと

- Debug x64 と Development x64 のビルドが成功しました。
- 両構成のStage1自動確認で、地上・空中の通常移動と鏡構え、ジャンプ・二段ジャンプ防止、ポーズ遷移を確認しました。
- Development x64の自動起動でタイトルの通常進行・スキップからStage Select・Stage1までの画面遷移を確認しました。
- 今回はVisual StudioのF5と実際のキー入力による確認は行っていません。自動テストはそれらの代わりにはなりません。