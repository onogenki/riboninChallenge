# riboninChallenge クラス構成メモ

## 命名規則

クラス・構造体は`TitleScene`のようなPascalCase、関数は`InitializeRenderSystems()`のようなPascalCaseを使います。
クラスが所有・保持する`private`メンバは`cameraManager_`のようなcamelCaseと末尾`_`で表し、関数内の一時変数`dxCommon`と区別します。
固定の設定値には`kCameraStart`のような`k`接頭辞を使います。JSON・CSVの公開データ構造や外部APIの名前は、保存形式と利用側への影響を確認せず機械的に変更しません。

## Scene

`BaseScene`

Title、Debug、Stage1が共通で使うSceneの土台です。全Sceneは`Initialize`、`Update`、`Draw`、`Finalize`を必ず実装します。
`BaseScene`は共通の状態変数を持たず、Camera生成・登録を補助するだけです。
`Engine::CameraManager`と`MainCamera`はTitle・Debug・Stage1がそれぞれ`private`で所有します。ManagerはCameraを名前で登録しますが、Camera本体の所有権は受け取りません。
`Object3dCommon`と`Engine::SpriteCommon`は必要なSceneだけがManagerから借り、Scene終了時に共有本体を破棄しません。
`Object3dCommon::Initialize()`は同じDeviceでPipelineが完成済みなら再利用し、SceneごとのCameraは各Sceneが登録し直します。途中で生成に失敗した場合は再利用しません。
`Engine::Sprite`は各画面が画像ごとに所有し、位置・色を更新した後、`SceneRenderPipeline`が共通Pipelineを設定して描画します。
不要なDirectX、Object、Audioヘッダは含めず、各Sceneが必要なものだけを自分のヘッダで読み込みます。
各Sceneが前方宣言した`Engine::CameraManager`や`Camera`を`unique_ptr`で安全に破棄できるよう、Sceneのコンストラクタとデストラクタはそれぞれのcpp側に置きます。

ヘッダでは`using namespace`を使いません。たとえば衝突用の箱は`MyMath::OBB`と明記し、
そのヘッダを読み込む別のクラスへ名前空間の影響を漏らさないようにします。

### `#include` と前方宣言

ヘッダで値として持つ型は、実体の大きさが必要なので`#include`します。
たとえば`StageLightPuzzle lightPuzzle_`は、Stage1が実体を持つため`StageLightPuzzle.h`が必要です。

ポインタまたは参照だけで扱う型は、`class Player;`のように前方宣言できます。
たとえば`std::unique_ptr<Player> player_`は、Playerの実体を使わない`Stage.h`では前方宣言だけにし、
`player_->Update()`のように実体を使う`Stage.cpp`で`Player.h`を読み込みます。

前方宣言した型を`std::unique_ptr`で**所有**する場合は、コンストラクタとデストラクタもcpp側へ置きます。
`Enemy`は`std::unique_ptr<Object3d>`を持つため、`Enemy::Enemy()`と`Enemy::~Enemy()`を`Enemy.cpp`へ置き、
Object3dの完全な型を知る場所で生成・破棄します。

この区別により、Headerを読んだ時に「このSceneが直接持つ部品」と「必要な時だけ使う部品」が分かり、
無関係なファイルまで再コンパイルされにくくなります。

`SceneFactory`

`game/SceneFactory.cpp`は具体的なゲームSceneを生成し、`engine/base/scene/AbstractSceneFactory.h`はengineが必要とする生成窓口だけを定義します。
`TITLE`の`TitleScene`・`TitleObjectManager`・`TitleEditor`は`game/title`にまとめています。
`"TITLE"`、`"DEBUG"`、`"STAGE_SELECT"`、`"STAGE1"`という名前から、対応するSceneを一体生成します。
ゲームのScene追加は`game/GameSceneRegistration.cpp`の`RegisterGameScenes()`へ、名前と生成関数を登録します。
`game/Game.cpp`の`Game::Initialize()`が共通資源を準備した後に`RegisterGameScenes()`を呼び、`SceneFactory`へ明示的に登録します。Stage追加だけでengine側へStageのヘッダを増やす必要はありません。
現在の`"TITLE"`は12枚の画像から始まる`TitleScene`を生成し、準備後にノイズ・カメラ後退・停止・下降を順に表示します。
`"STAGE_SELECT"`は共通の夜空と案内を表示する`StageSelectScene`、`"STAGE1"`はタイトル表示なしの`Stage(1)`を生成します。

`Engine::SceneManager`

現在のSceneを所有し、切替時に`Finalize → Initialize`の順で呼びます。
型を`Engine`名前空間へ置きますが、Factoryの所有は`Framework`、Sceneの所有と切替順は`SceneManager`のままです。ゲーム側は`Engine::SceneManager::GetInstance()`から切替を予約します。
各Sceneは`SceneManager::ChangeScene()`で次のScene名を予約するだけで、古いSceneの解放を自分で行いません。
`ChangeSceneWithLoading()`はFactoryの登録一覧から行き先を先に確認します。未登録名や`LOADING`自身なら白画面への切替を予約しません。有効な行き先では、従来どおりLoadingを一度描画してから`LoadingScene::Update()`が目的Sceneを予約します。切替待機期間は白画面を更新し、待機が終わっても目的Sceneを生成できない場合はログを残して終了コード1で止めます。
`BaseScene::IsFinished()`は既存の照会APIですが、現在の`SceneManager`は読んでいません。従来の`TitleScene`もこの値で終了せず、入力時のScene切替予約を使います。

通常起動は`Game::Initialize()`が`LOADING`を予約し、白い`LoadingScene`が`TITLE`を予約します。未登録の開始Scene名が指定された場合、`SceneManager::ChangeScene()`の失敗を`Game`が受けて終了コード1で止めます。Sceneのない更新・描画ループには進みません。
その前に`Framework::Initialize()`がWindow、PostEffect・Model・Particleなどの共通資源を依存順に準備します。`WinApp::Initialize()`はCOM・Window Class・Handleがそろった時だけ成功を返し、失敗時はDirectXとInputへ進みません。`DirectXCommon::CompileShader()`はShader読込・コンパイル・結果取得の失敗を例外で伝えます。必須画像やShaderが欠けた場合、`Framework`は後続の初期化を止め、終了コード1を記録します。`Game`はSceneを予約せず、`Framework::Run()`はUpdate/Drawへ入らず、生成済みの共通資源を解放します。AudioとImGuiは初期化済みの場合だけ終了処理を呼びます。
現在の`TITLE`では、`Stage::Update()`がGame View内のEnterを検出すると、白フェード付きで`STAGE_SELECT`を予約します。セレクト画面のEnterは`STAGE1`へ、Stage1でTabのポーズ中にBackspaceを押すと`STAGE_SELECT`へ戻ります。
`SceneManager::ChangeSceneWithFade()`は現在の画面を徐々に白く覆い、共通Loadingで次のSceneの準備を待ち、行き先の最初の描画後に白を薄くします。白くなる時間は固定ですが、読込完了を時間で決めません。
`StartupRouteSmoke`はテスト時だけ`TITLE`→`STAGE_SELECT`→`STAGE1`のフェードを直接予約し、最初のLoadingと二回の遷移中Loading、各Sceneの描画回数を確認します。
そのため、このSmokeの成功は通常操作のEnter／Backspace判定や、白フェードの見た目の確認にはなりません。

### 入力を読む順番

`Framework::Update()`はScene更新より先に`Input::Update()`を呼びます。`Input`は前フレームの状態を保存した後、`UpdateKeyboard()`→`UpdateMouse()`→`UpdateGamepads()`→`UpdateCurrentDevice()`の順に更新します。`TriggerKey()`や`TriggerMouseButton()`は、保存した前フレームと現在値の差から「押した瞬間」を返します。
`TitleScene::UpdateSceneTransition()`のSpace判定、`StageSelectScene::Update()`のSpace／Backspace判定、`Stage::UpdatePauseState()`のTab・W・S・Space判定、`Stage::UpdateMirrorGameplay()`のEキー・マウス判定は、同じ`Input`から読みます。ReleaseでマウスのDirectInput取得に失敗した時だけWindows入力へ切り替えます。キーボードの取得失敗はログに残しますが、現在はWindows入力への切替処理を持ちません。

`Stage1`

ゲーム全体の順番を決めるクラスです。

- Player、鏡、Laserギミックを更新する。
- 通常Cameraと開始演出を更新する。
- Level、Camera、3D Object用クラスを呼び出す。

`Stage1`へ追加してよい処理は、「このStageだけの遊び」に関係するものです。
`Stage.h`は値として持つ部品だけを直接`#include`し、`unique_ptr`で所有するPlayerやMirrorなどは前方宣言します。
実体を使う`Stage.cpp`だけがそれらのヘッダを読み込むため、ほかのSceneへ不要な依存が広がりません。
Titleは`game/title/TitleScene.cpp`が担当し、Stage Selectの後に`Stage(1)`がPlayer登場演出・Camera追従・BGMを開始します。

Debug画面の素材選択・モデル/Textureプレビューは`engine/debug/preview`、画面操作と時間再生の自動確認は`engine/debug/smoke`に置きます。`DebugScene`がこれらを所有・呼出し、移動したファイル自身の実行順は変えません。

### Stage1を読む順番

`Stage1`を解析する時は、関数を上から全部追うのではなく、次の順番で読みます。

1. `Initialize()`：共通描画設定 → Level読込 → Player → 通常Camera → StageStart の順に作ります。
2. `Update()`：外部データ確認 → Player → 鏡・Puzzle・危険Light → Camera → Edit View → 描画準備の順に更新します。
3. `Draw()`：鏡用RenderTexture更新 → 通常Game View描画 → 共通Pipeline終了の順です。
4. `Finalize()`：Stage1が所有するPlayer・Mirror・Runtime Objectを解放します。

Sceneは「部品を所有し、呼ぶ順番を決める」場所です。個別の計算はPlayer、`Engine::CameraController`、StageLightPuzzle、StageSceneRendererのような部品へ置きます。
`Stage::InitializeStageGimmicks()`は床→鏡→Laser発射球→危険Light Renderer→SwitchとDoorの順番を決めます。床・発射球・Switch・Doorのモデル、初期位置・大きさ・画像は`StageGimmickFactory`が設定し、完成した通常Objectの寿命は`Object3dCollection`が持ちます。鏡は従来どおり`StageMirrorFactory`が生成し、Sceneが所有します。

### 初めて読む時の入口

迷った時は、次の順に一つずつ開きます。一度に全ファイルを読まないことが重要です。

1. `SceneFactory`：どの名前でどのSceneが作られるか。
2. `SceneManager::Update()`：いつSceneが切り替わり、`Initialize`と`Finalize`が呼ばれるか。
3. 対象Sceneの`Initialize`：何を所有して作るか。
4. 対象Sceneの`Update`：どの順番で部品を更新するか。
5. 対象Sceneの`Draw`：何を描くか。描画開始・終了は`SceneRenderPipeline`へ任せます。

「モデルを追加したい」と思った時は、Sceneの`Update`や`Draw`を直接増やす前に、
`Object3dFactory`で生成し、Sceneが所有するCollectionまたはManagerへ登録できるかを確認します。
「当たり判定を追加したい」と思った時は、PlayerやEnemyへ`CheckCollision()`を追加するのではなく、
まず既存の`SphereCollider`または`ObbCollider`を所有できるかを確認します。

### Colliderの判定方法

`Player`と`Enemy`は球の`SphereCollider`を所有し、`Player::CheckCollision()`などから相手の球や箱へ判定を依頼します。`SphereCollider::Check(const ObbCollider&)`のように、相手の型に応じたオーバーロードを選ぶ仕組みです。これはコンパイル時に呼び先が決まる仕組みで、基底`Collider`を介した仮想関数による判定ではありません。

`Collider`は有効・Triggerの状態を共通で保持し、基底経由でも安全に破棄できるvirtualデストラクタを持ちます。現在の`StageCollisionWorld`は形状不明の`Collider*`をまとめて判定せず、Player用などのOBB一覧を作ります。形状不明のColliderを同じ一覧で扱う必要が生じた場合は、球と箱の組み合わせごとに判定先を決める方法や、呼び出す側による法線の向きを含めて設計します。

### PlayerとPauseの状態

Sceneの切替では`SceneManager`が`BaseScene`の仮想関数を呼び、各Sceneが必要な遷移を要求します。Playerの移動は別の仕組みで、`Player::UpdateWithControl()`が入力、移動、ジャンプ、重力、Colliderによる押し戻しを順に行います。

`isGrounded_`は接地判定の結果で、`isMirrorGuardMode_`は鏡を構えているかを表します。接地中でも空中でも構えられるため、二つは同時に成立できます。現在は一つの排他的なStateにせず、それぞれの条件を共通の移動処理で使います。今後、攻撃や被弾などで更新処理や遷移が複雑になれば、独立した状態の組み合わせも含めてStateクラスを検討します。

携帯鏡を持つだけでは移動速度を変えず、構え操作中だけ同じ方向への通常移動の0.8倍にします。ジャンプ速度は鏡を持つ前と同じです。`Stage::UpdateStagePlayer()`が構え状態を`Player`へ渡し、`Player::MovementState::Update()`が速度倍率を適用します。構え中の向き固定と浮遊停止は別の状態として保ちます。

Pauseは`Stage::UpdatePauseState()`がプレイ中・停止中・遷移中の三状態を管理します。停止や解除のフレームでは本編更新を待ち、描画準備とImGuiのBegin/Endを行う順序を保ちます。

TabはPlayerを操作できる間に受け付け、開始・死亡・Goal演出中は受け付けません。復帰後の無敵時間や開始カメラの引き継ぎ中でもPlayerが動けるなら受け付けます。`StagePauseOverlay`のTab案内は操作可能になってからフェードインし、Playerが入力で移動したら消え、操作可能な状態で３秒停止すると再びフェードインします。案内の表示とTabの受付は独立しています。

### 関数・ファイルを分ける基準

「行数が多い」だけでは分けません。次のどちらかに当てはまる時に分けます。

1. 処理の開始条件や更新順が別で、同時に読む必要がない。
2. 必要な`#include`や扱うデータが明らかに別の責任になっている。

たとえば`StageEditorUi.cpp`はEdit View専用で、本編更新を読む時には不要なので分けます。
一方、`Player::UpdateWithControl()`の入力→移動→重力→Collider→見た目同期は、一回の移動処理として順番に読む意味があるため、細かく分けません。

分けた先の関数名またはファイル名だけで役割が分かることを目標にします。
`UpdateHelper1()`のような名前では分けず、`UpdateStageCamera()`や`StageMapLoading.cpp`のように担当を名前へ書きます。

### よく使う処理の早見表

| やりたいこと | 最初に呼ぶもの | 所有者 |
| --- | --- | --- |
| Sceneを切り替える | `SceneManager::ChangeScene("STAGE1")` | SceneManager |
| 新しい通常3Dモデルを作る | `Object3dFactory::Create()` または `Object3dCollection::Create()` | SceneまたはCollection |
| Playerのモデルを準備する | `Player::Initialize()` | Player |
| Playerと壁・Triggerを判定する | `player.CheckCollision(collider)` | Player |
| Enemyを一体生成する（現在はSmokeだけで使用） | `enemyManager.Spawn(spawnData)` | EnemyManager |
| モデル名と位置でEnemyを一体生成する（現在はSmokeだけで使用） | `enemyManager.Spawn("ghost.obj", position)` | EnemyManager |
| Enemyをまとめて生成する（現在はSmokeだけで使用） | `enemyManager.SpawnAll(spawnDataList)` | EnemyManager |
| Stageの全3DモデルへCamera・Lightを反映する | `StageRenderContext::Prepare()` | StageのUpdateから呼ぶ描画準備 |
| 3D一覧を描画する | `SceneRenderPipeline::DrawObjects()` | SceneのDraw |

この表の「所有者」が、解放と状態変更を行う場所です。ほかのクラスは所有せず、参照またはContextで借ります。

## 新しい機能を書く前の判断順

新しいコードを書く前に、最初に「誰がそのデータの寿命とルールを持つか」を決めます。
次の表で一つだけ所有者を選び、ほかのクラスは必要な時だけ参照またはContextで借ります。

| 追加したいもの | 最初に置く場所 | 例 |
| --- | --- | --- |
| 画面を切り替える、Scene全体の開始・終了 | Scene | Title → Stage1の切替 |
| JSON・CSVの読込と保存、配置データの所有 | Level | LevelLoader、StageMapRepository、StageMapRuntime |
| モデル一体のTransform、Animation、GPU描画準備 | 3D Object | Object3d、Object3dFactory |
| Playerだけの入力、重力、Jump、HP | Player | Player |
| 追従、壁回避、演出、Camera Area | Camera | CameraController、StageStart、StageCameraEvents |
| ボタン、Inspector、Shelf、編集画面 | UI | TitleEditor、DebugSceneEditor、StageEditor |
| StageだけのPuzzle、危険Light、死亡演出、鏡反射 | Stage Gameplay部品 | StageLightPuzzle、StageHazardLights、StageLightDeath |

たとえば「DoorをLaserで開く」はScene切替でもJSON読込でもないので、`StageLightPuzzle`が所有します。
`Stage1`はDoorモデルとPuzzle部品を所有して、Updateの順番だけを決めます。

`BaseScene::InitializeMainCamera()`は、Title・Debug・Stageが共通して行うMainCameraの生成・登録・有効化だけを担当します。
各Sceneは自分が所有するCameraの格納先と開始位置を渡し、補助CameraやPlayer追従などの固有処理はそれぞれのSceneへ残します。

## Level

`LevelLoader`

`stage1.json`を読み書きするクラスです。JSONを`ObjectData`へ変換します。

`MapChipField`

`stage1.csv`の`B0`、`P0`などを読むクラスです。モデルやPlayerは作りません。
Stage1は`B0`を`debug/block.obj`の1x1x1ブロック、`P0`をPlayer開始位置へ変換します。
CSVの1マスは`MapChipField::GetPosition()`で3D座標へ変換されるため、
MapChipFieldへモデル名や当たり判定の処理を混ぜません。

`MapChipRegistry`は「種類＋番号」と実行する処理を結びます。`StageMapChipFactory::BuildStageData()`が`P0`と`B0`を登録し、CSVで読んだ各マスを渡します。
未登録の番号は何も作りません。`StageMapChipFactory::CreateBlockData()`が`B0`を`debug/block.obj`と1×1×1のBOX Colliderへ変換します。

| CSVに書くもの | 現在の結果 | 処理を追加する場所 |
| --- | --- | --- |
| `P0` | Playerの開始位置。JSONのPlayerStartより優先 | `StageMapChipFactory::BuildStageData()`のP0登録 |
| `B0` | `debug/block.obj`とBOX Collider | 同関数のB0登録、外観・判定値は`CreateBlockData()` |
| `E0/G0/C0/L0` | 種類として認識するが、まだ生成しない | 各ゲーム機能を作った後、Factoryへ番号と処理を登録 |
| `B1`などの未登録番号 | 生成しない | Factoryへ別番号で登録 |
| `,`で区切った空欄 | 何も生成しない。列位置だけ一マス進む | 登録不要 |

CSVファイル自体は任意です。`resources/maps/stage1.csv`がなければJSONだけでStage1を開始できます。
番号別処理を追加する時は、`StageMapChipFactory::BuildStageData()`のP0/B0登録を見て、同じ場所に種類・番号・処理を一組登録します。
今はEnemyやGoalの実体がないため、対応表だけでそれらがゲームに出るわけではありません。

`StageMapRuntime`

JSON/CSVから渡された通常モデルを実行中の`Object3d`として管理します。

Stageが使う`Rebuild()`は`Object3dCommon`だけを借り、モデル読込・`Object3d`初期化を既存の`Object3dFactory`へ依頼します。
従来の生成関数を受ける`Rebuild()`も残し、両経路が同じ仮一覧の採用処理を使います。一件でも失敗すれば前の配置を保持します。`ModelManager`は直接呼びません。

- モデルの生成
- BOX Colliderの保持
- `control_points`による移動
- 所有する配置物へのCamera・Light・行列更新と通常描画

新しい普通の置物・床・壁を増やす時は、まずここで扱えるかを考えます。
Stageは`StageRenderContext::Prepare()`へ所有対象と現在のCamera・Lightを渡します。
`StageRenderContext`が`Object3dRenderContext`を一度作り、Scene所有Object、`StageMapRuntime`、鏡、Player、SkyBoxを従来と同じ順で準備します。
そのため、Stageが各3D Objectの描画準備を直接ループせず、JSON配置物の更新も`StageMapRuntime::UpdateRenderObjects()`へ任せます。
鏡反射時も、`StageReflectionRenderer`が反射Cameraと描画順を決め、
`StageMapRuntime::UpdateCameraForDraw()`と`Draw()`へ配置物だけの更新・描画を依頼します。

`StageMapRepository`と`StageMapLoading.cpp`

`StageMapRepository`は選択中のJSONデータ、CSVマップチップ、ファイル変更監視を一組で所有します。内部の`StageMapSelection`がStage ID 1〜5とファイルの対応・切替予約、`StageMapFileMonitor`が保存時刻を管理します。JSON・CSVを両方読んだ後、`Stage::ApplyStageMapData()`が床・鏡・Cameraなどへ反映できた時だけ新データを採用します。失敗時は選択番号と読込データを元に戻します。
Stage1〜5は別々のRendererを持つ構想ではなく、`game/stage`に置いた一つの`Stage` Sceneと`game/stage/render`に置いた`StageSceneRenderer`・`StageReflectionRenderer`・`StageRenderContext`を共用し、Stage IDごとのJSON/CSVで配置を変える設計です。現時点で実在するLevel JSONはstage1だけなので、stage2〜5を実際に描くには対応データを作る必要があります。
`StageMapLoading.cpp`はRepositoryを呼び、読込成功後のPlayer開始位置、Puzzle・危険Lightの初期化、監視開始の順番を決めます。JSON保存もRepositoryに依頼し、StageEditorには結果だけを伝えます。
JSONとCSVが同じフレームで保存された場合も、両方の更新時刻を確認してから再読込を一回だけ要求します。片方の変更を次フレームへ持ち越すと、同じStageを二回作り直すためです。
読込後に実行中のObjectへ反映する判断は引き続き`Stage::ApplyStageMapData()`が行います。
つまり、ファイルを読む責任と、読んだデータを本編の床・鏡・Cameraへ使う責任を、読み手が別々に追えます。
CSVの読込と座標変換は`MapChipField`、番号ごとの処理選択は`MapChipRegistry`、Stage1専用ブロックの見た目とCollider値は`StageMapChipFactory`が担当します。

`StageEditorUi.cpp`

Edit ViewのLevel編集UIと、鏡・Light Puzzle用のDebug UIを置く実装ファイルです。
Object、Player、Mirror、Light Puzzleの所有者は引き続き`Stage`で、UIはContextに借りたデータを表示・編集するだけです。
固定鏡の編集後は、StageがPuzzleの基準角度を確定してから`StageEditor::SynchronizeFirstMirror()`へJSONの同期を依頼します。入れ子の`Mirror`探索と保存待ちの通知はEditorが担当します。
本編の更新順を読みたい時は`Stage.cpp`、Edit Viewを直したい時はこのファイルを開きます。
`Reload Now`はStage所有のLevelDataを入れ替えるため、そのフレームのUIは古いContextを使わず終了し、次フレームに新しい参照を受け取ります。

`StageMirrorGameplay.cpp`

Playerの入力を携帯Mirrorへ渡す処理、固定Mirror・鏡床・携帯Mirrorを反射対象として集める処理、危険LightをMirrorで反射する処理を置く実装ファイルです。
DoorやSwitchの進行規則は`StageLightPuzzle`、いつMirror処理を呼ぶかは`Stage::Update()`が担当します。
持っている鏡の向きはCameraではなく`Player::GetFacingYaw()`から決めます。`Stage::UpdateMirrorGameplay()`がこの角度を渡し、`CarryableMirror::Update()`が位置・見た目・反射面・Colliderを同じ角度へ追従させます。
携帯鏡の反射仕様：
- 反射するのはモデルの水色の表面だけです。裏面に当たった光は反射せず停止します。横持ちの裏返し操作は、水色の表面を上下どちらに向けるかを切り替えます。
- 鏡面の範囲と向きはモデルの水色部分の寸法とTransformから決めます。枠や鏡面の外で反射しないことを確認します。
- 横持ちの鏡を置く時は、その時の向きと反射補助の送り先を保持します。置く前後で同じ光の反射方向が急に変わらず、複数の鏡も各自の送り先を持ちます。
- 鏡に当たっても反射しない場合は以前の弱いエフェクトを使い、反射した接触点だけに派手な火花を表示します。
- 水色のモデル・鏡面の大きさや、ステージ配置を確認なしに変更しません。死亡や初期化で置いた状態と反射補助をリセットします。

### 固定鏡の配置を変えたい時

`StageMirrorFactory`は、携帯鏡・鏡床の生成と、Levelの配置データを固定鏡へ変換するゲーム側の窓口です。
既存の`FixedMirror`へJSON依存を持ち込まず、汎用の`Object3dFactory`へ鏡専用の反射設定も混ぜません。

| 責任 | 担当 |
| --- | --- |
| JSONを読み、Mirrorタグを分類する | `LevelLoader` → `StageMapObjectIndex` |
| 未所持の携帯鏡を作る | `StageMirrorFactory::CreateCarryableMirror()` |
| 水平・両面反射の鏡床を作る | `StageMirrorFactory::CreateMirrorFloor()` |
| 生成と編集反映を選び、鏡一覧を所有する | `Stage::ApplyStageMapData()` |
| 配置データから鏡を生成する | `StageMirrorFactory::CreateFixedMirrors()` |
| 既存の鏡へ位置・Y回転・幅・高さ・BOX設定を反映する | `StageMirrorFactory::ApplyFixedMirrorEdits()` |
| モデル・反射Texture・Colliderを所有して同期する | `FixedMirror` |

初期化・再読込では、Sceneが仮一覧を用意してFactoryへ渡し、生成成功後に本番一覧へ移します。
失敗時は途中まで生成した仮一覧を採用しません。この保証は固定鏡一覧についてのもので、Stage全体の変更取消を保証するものではありません。
Editorの位置変更では既存の鏡を更新し、反射Textureを作り直しません。

配置の調整は`resources/levels/stage1.json`のMirrorタグを持つオブジェクト、またはEdit Viewの`StageMirror`で行います。
`plane.obj`の元サイズが幅・高さともに2なので、`scaling.x/y × 2`が鏡の幅・高さです。
BOXの`collider.size`はローカル全辺長で、Factoryが半辺長へ変換し、`FixedMirror`がモデルのTransformに合わせます。
表示・衝突の仕組みを変える時だけ`FixedMirror`を読み、配置調整のために描画基盤を書き換えないようにします。

携帯鏡と鏡床は、Factoryが作った`unique_ptr`をSceneが受け取って所有します。
Factoryは生成だけで、毎フレームの更新・描画やSceneの切替はしません。

```cpp
// Stage1の初期化例です。位置・幅・高さは直接数値で指定できます。
carryableMirror_ = StageMirrorFactory::CreateCarryableMirror(
	object3dCommon, "debug/plane.obj", { -2.5f, -0.8f, 4.5f }, 3.6f, 3.6f);
// 必須の携帯鏡を作れなかった場合、見えないままゲームを続行しません。
if (!carryableMirror_) {
	return false;
}
```

これは`Stage::InitializeStageGimmicks()`内の初期値です。その後のJSON読込で携帯鏡の位置を上書きするので、
実際の開始位置は`stage1.json`の`CarryableMirrorStart`を編集します。
現在はPlayerStartより前方の`(20, -0.8, 30)`に置いています。持った後の距離はJSONではなく`CarryableMirror.h`の`HoldSettings`で調整します。
鏡床の位置・幅・高さは`Stage.h`の`mirrorFloorPosition_`／`mirrorFloorWidth_`／`mirrorFloorHeight_`です。
鏡床の水平化・Collider同期・両面反射設定は`CreateMirrorFloor()`にそろえ、Stage側で個別に設定し忘れない形にしています。
Stage1では従来通り、携帯鏡の生成失敗は初期化中断、鏡床の失敗はその部品なしで続行します。

`StageLighting.cpp`

JSONの照明値とPuzzle Laser・危険Lightの線分を、壁や床を照らすSpotLight配列へ変換する実装ファイルです。
JSONで置いたキー・フィル・バックライトを先に残し、空いているSpotLight枠だけをLaser用に使います。

`CameraController::Update()`

通常の三人称Cameraは、次の順番だけを読みます。

1. `UpdateFocus()`：Playerの位置と進行方向へFocusと視線を追従させる。
2. `UpdateOrbit()`：距離・周回角度・操作していない時の自動背後戻しを更新する。
3. `UpdateCameraTransform()`：壁回避した位置と走行中のFOVをCameraへ反映する。

開始演出のCamera移動は`StageStart`、通常追従と壁回避は`CameraController`です。二つを混ぜず、Stage1はどちらを優先するかだけを決めます。

壁越し表示はCameraの壁回避とは別の機能です。`Object3d::DrawOccludedSilhouette()`を明示的に呼んだObjectだけ、壁の奥へ半透明の形を重ねます。Stage1のLaser発射装置には現在呼んでいないため、通常の深度判定で壁に隠れます。Cameraの位置を変えるだけで壁越し表示は有効になりません。

`StageCollisionWorld`

床・Door・固定Mirror・置いた携帯Mirror・JSON配置物を、用途別のOBB一覧へまとめます。
`GetSolidObbs()`はPlayerの押し戻し用、`GetCameraBoundaryObbs()`は`CameraBoundary`タグを持つ外壁だけを使うCamera用、`GetLightBlockingObbs()`はLaser遮蔽用です。
個別の`SphereCollider`や`ObbCollider`を置き換えるものではなく、Stageが持つColliderを集める場所です。
`StageMapRuntime::UpdatePaths()`で移動した配置物のColliderを同期し、`StageCollisionWorld::Rebuild()`で一覧を作ってから`Player::Update()`へ渡します。順序を逆にするとPlayerが前フレームの壁位置で判定してしまいます。
そのためStage1は、Player・Camera・Laserへ必要な一覧を渡すだけで、Colliderを作るループを書きません。

ただし現在の床とDoorは、ほかの物体とは所有の形が異なります。`Stage::InitializeStageGimmicks()`が作る床モデルは`Object3dCollection`が所有し、`StageCollisionWorld`が床のローカルBOX設定と現在のOBBを持ちます。`Stage::ApplyFloorData()`がJSONの床TransformとBOX設定をそれぞれへ渡し、`Rebuild()`がモデルのTransformからOBBを作り直します。Doorモデルも`Object3dCollection`が所有しますが、開閉状態とDoorのOBBは`StageLightPuzzle`が持ち、`UpdatePuzzleVisuals()`で同時に更新します。`StageCollisionWorld`はDoorのOBBを借りて一覧へ加えます。床・Doorがそれぞれ`ObbCollider`を直接所有する構成には、まだなっていません。

## Collider

`Collider`

当たり判定だけを表す共通の親クラスです。`Player`や`Enemy`はColliderを継承しません。
代わりに、それぞれが必要なColliderを**所有**します。

- `SphereCollider`：Playerや空中のEnemy向けの球形判定
- `ObbCollider`：床・壁・鏡・置物向けの回転できる箱形判定

例えば`Player`は`SphereCollider`を、`FixedMirror`と`StageMapRuntime`は`ObbCollider`を持ちます。
現在の`Enemy`は`SphereCollider`を所有する具象クラスです。別の判定形状が必要なゲーム物体は、その物体自身が適切なColliderを所有します。

現行の判定呼び出しは球・箱の組み合わせをコンパイル時に知っているため、`SphereCollider::Check()`と`ObbCollider::Check()`のオーバーロードで選びます。`Collider*`へ異なる形を混ぜて一括処理する経路はなく、ここに仮想`Check()`を足すと形の組み合わせを実行時に再判定する仕組みだけが増えます。
`EnemyManager`も`Enemy`を直接生成・所有するため、現時点で`Enemy::Update()`と`Draw()`の仮想呼び出しは必要ありません。派生した敵の振る舞いが必要になった時に、生成方法と共通インターフェースを一緒に設計します。

PlayerやEnemyを扱うSceneのコードでは、形状を取り出さずに`player.CheckCollision(wallCollider)`のように書きます。
球と箱はどちら側から呼んでも判定でき、返る法線は「呼び出した側を相手から離す向き」です。

Enemyのように球Colliderを持つ相手も、`player.CheckCollision(enemy.GetCollider())`と同じ形で判定できます。
Sceneが`Collision::SphereSphere()`を直接呼ぶ必要はありません。

動く球を床・壁の複数OBBから押し戻す時は、`Player`や`Enemy`が判定ループを書き直しません。
`Collision::ResolveSphereObbs()`へ球・位置・速度・箱一覧を渡すだけです。
入力・重力などのゲーム固有処理は`Player`、共通の判定計算は`Collision`という分担です。

`SphereCollider::ResolveSolidObbs()`は上の呼び出しを包む、ゲーム物体向けの短い窓口です。
Playerや将来の移動Enemyは、Colliderに速度と床・壁OBB一覧を渡すだけで押し戻しと接地判定を受け取れます。
生成時は`SetShape(中心, 半径)`で球の形を一度に設定し、移動中だけ`SetCenter()`で中心を同期します。
物体同士の判定は、形状を取り出さず`player.CheckCollision(mirror.GetCollider())`のように書きます。
Laserのように計算専用の形状が必要な時だけ、`GetSphere()`や`GetObb()`を使います。

`Player::Initialize()`はモデル・Colliderの準備が成功した時だけ`true`を返します。
Stageは失敗時にPlayerを使うCameraや開始演出へ進まないため、途中まで初期化されたPlayerを使いません。

`Player::MovementSettings`は移動速度・重力・ジャンプ・Mirror構え中の倍率をまとめるPlayer専用設定です。
Stage固有の処理を増やさず、`player.GetMovementSettings().gravity`のようにPlayerの動きだけを調整できます。

TriggerやCamera Areaのように「重なったか」だけを知りたい時は、`Collision`名前空間を直接呼ばずに次のように書けます。

```cpp
if (player.CheckCollision(cameraArea.collider).isCollision) {
	// PlayerがCamera Areaへ入った時の処理
}
```

`StageCameraEvents`のEvent TriggerとCamera Areaも`ObbCollider`を所有します。
JSONを読んだ時またはEditorで編集した時に`SyncTransform()`を一度行うため、
毎フレーム生の`OBB`を組み立て直しません。

PlayerとEnemyのように、両方が球Colliderを所有する場合も同じです。

```cpp
if (player.CheckCollision(enemy.GetCollider()).isCollision) {
	// PlayerとEnemyが接触した時の処理
}
```

`Check()`は重なり情報だけを返します。床や壁へ押し戻す時だけ`ResolveSolidObbs()`を使うため、判定の目的がコードから分かります。

Colliderをメンバーへ追加するだけでは、移動や判定は自動実行されません。
ゲーム物体のUpdateで「移動→Colliderへ位置を同期→必要な判定・押し戻し→モデルへ最終位置を反映」を行います。
具体例は`Player::UpdateWithControl()`です。Sceneへ同じ処理をもう一度書く必要はありません。

`SetTrigger(true)`は「通り抜ける判定」の目印です。`Check()`では重なりを検出します。
`SphereCollider::ResolveSolidObbs()`は自分がTriggerなら押し戻しませんが、引数は生のOBB一覧なので、相手のEnabled／Trigger情報は含まれません。
一覧を作る側で床・壁だけを選びます。`StageCollisionWorld::Rebuild()`はMirrorとJSON/CSV配置物について、有効で非TriggerのColliderだけをPlayer・Camera外壁・Light遮蔽用の一覧へ入れます。床とDoorは別のStage設定から作るOBBです。

Colliderを持つPlayer、Enemy、Mirror、JSON配置物は、同じ名前の規則を使います。

```cpp
// Player自身へ判定を依頼する。
player.CheckCollision(mirror.GetCollider());

// Laserや床・壁一覧へ渡す、計算用の形状データを受け取る。
const MyMath::Sphere& playerSphere = player.GetSphere();
const MyMath::OBB& mirrorObb = mirror.GetObb();
```

`CheckCollision()`はPlayer・Enemyを扱うScene用の短い窓口です。
`GetCollider()`は汎用Collider処理を直接使う時だけ、`GetSphere()`と`GetObb()`は形状データが必要な時だけ使います。

## Audio：読む・鳴らす・止める担当

| 部品 | 所有するもの | ゲーム側で使う入口 |
| --- | --- | --- |
| `Audio` | 読込済み音源、再生中Voice、XAudio2 | 共通基盤。通常は下の再生部品から使う |
| `BgmPlayer` | 一曲分のVoiceIdとフェード状態。Audioは借りる | `Initialize`、`Play`、`Update`、`Stop` |
| `StageBgmPlayback` | Stageの初回描画済み・再生開始済み状態と一曲分の`BgmPlayer` | `Initialize`、`MarkFrameDrawn`、`Update`、`Stop` |
| `SoundEffectPlayer` | 効果音名とファイルの対応表。Audioは借りる | `Register("Jump", パス)`、`Play("Jump")` |
| `AudioMixer` | BGM用とSE用の音量倍率 | `SetBgmVolume`、`SetSoundEffectVolume` |

`Framework::Initialize()`がAudioを初期化します。各Sceneはもう一度Audioを初期化せず、共有Audioを借ります。
毎フレームは`Framework::Update()`のAudio更新（終了済みVoiceの回収）→Scene更新→Scene描画の順です。
Sceneが持つBgmPlayerは、SceneのUpdateから一度だけ更新します。

```cpp
// Sceneのメンバーとして所有します。毎フレーム作り直しません。
BgmPlayer bgm_;
SoundEffectPlayer soundEffects_;

// Sceneの初期化で、Frameworkが準備したAudioを借ります。
bgm_.Initialize(Audio::GetInstance());
soundEffects_.Initialize(Audio::GetInstance());

// 登録は読込までで、まだ音は出ません。失敗した場合はゲーム側でログなどへ報告します。
if (!soundEffects_.Register("Notice", "resources/debug/Alarm01.wav")) {
	// 音源の配置・ファイル名を確認するためのエラー処理をここへ書きます。
}

// 必要なイベントが起きた時だけ鳴らします。Updateで無条件に呼ばないでください。
soundEffects_.Play("Notice");

// Sceneの終了時は即停止します。フェード停止には、その後もUpdateが必要です。
bgm_.Stop();
soundEffects_.Clear();
```

上は配置場所ごとの抜粋です。全行を一つの関数へ入れる例ではありません。
`BgmPlayer::Play()`は呼んだ時に再生開始します。画面表示まで待つ機能はBgmPlayer自身にはありません。
本編では`Stage::Draw()`の末尾が`StageBgmPlayback::MarkFrameDrawn()`を呼び、その次の本編Updateで`StageBgmPlayback::Update()`が一度だけPlayを試みます。Stageの描画と更新を通じて開始条件を判定します。
`Audio::LoadFile()`は再生せず事前読込だけを行えます。
読込中にMedia Foundationの形式設定・サンプル変換・バッファ取得が失敗した場合や、デコード結果が空の場合は`false`を返し、共有音源一覧へ登録しません。`SoundEffectPlayer::Register()`と`BgmPlayer::Play()`はこの結果を確認してから次へ進みます。

`IsPlaying()`は「未終了のVoiceを保持している」という意味で、一時停止中もtrueです。停止中かは`IsPaused()`と併せて判断します。
`SoundEffectPlayer::Clear()`は名前の登録だけを消し、再生済みSEを止めたり共有音源を解放したりしません。
`BgmPlayer`の破棄だけでは停止しないので、SceneのFinalizeで`Stop()`を呼びます。`Audio::Unload()`は全Sceneで共有する音源を消すため、通常はFrameworkの終了処理だけで使います。

### Mixerの現在の制限

現在のAudioMixerは音量の保存先であり、再生中のVoiceを管理するミキサーバスではありません。
SE音量は次に`SoundEffectPlayer::Play()`した音へ適用されます。
BGM音量はPlay・SetVolume・フェード更新時に適用されます。フェードが終わった後は、Mixerの値だけを変えても自動反映されません。
設定変更直後に`bgm_.SetVolume(曲自体の音量)`を呼ぶと合成音量を反映できますが、進行中のフェードを終える点に注意してください。
この制限の解消は動作変更になるため、構造整理とは分けて検証します。

## Camera

`CameraController`

通常の三人称CameraをPlayerへ追従させるクラスです。

`StageStart`

ゲーム開始時だけPlayerとCameraを動かす演出クラスです。

`StageCameraEvents`

JSONの`EVENT_TRIGGER`、`EVENT_CAMERA`、`CAMERA_AREA`を実行するクラスです。

- PlayerがTriggerへ入るとEvent Cameraを有効にする。
- Event中の手動Camera操作を行う。
- Camera Area内だけ通常Cameraの設定を変更する。

新しいCamera演出がJSONのTriggerやAreaを使うなら、`StageCameraEvents`へ追加します。

## Stage Gameplay

`StageHazardLights`

時間で動く4種類の危険Lightの軌道、反射後のLaser線分、Playerとの接触判定、専用Rendererによる描画を担当します。
Stage1は固定鏡・持てる鏡・床・壁の反射ルールをコールバックで渡し、
受け取った線分は`StageLighting`がSpotLightへ変換します。通常CameraとMirror反射Cameraへの描画は、`StageHazardLights::Draw()`へ任せます。

`StageLightDeath`

危険Light接触後の回数、接触位置、一秒間のPlayer上昇・透明化を所有します。`Stage::Update()`は接触時に`Begin()`し、次フレームから`Update()`で消失を進めます。完了後の復帰位置・Camera・Game OverへのScene切替は`Stage::UpdateLightDeath()`が決めるため、この部品はSceneManagerを持ちません。

`StageLightPuzzle`

Charge Laser、Door Laser、二つのSwitch、大型Mirrorの回転、Doorの開閉とDoor Collider、二本のLaserの描画用Rendererを担当します。
`Stage1`は鏡・Door・発射装置のモデルを所有し、毎フレーム必要な非所有ポインタと床・壁OBBを渡すだけです。
通常CameraとMirror反射Cameraへの描画も`StageLightPuzzle::Draw()`へ任せるため、
別Stageで同じPuzzleを使う時は、`StageLightPuzzle`へモデルと設定値を渡して更新できます。

`StageLighting`

Stage全体の平行光・点光源・SpotLight配列を所有します。JSONのLighting設定と、更新済みのPuzzle・危険Lightの線分を受け取り、`Object3dRenderContext`へ渡す値だけを作ります。
Sceneは初期化・マップ反映・ギミック更新後の合成を呼ぶ順番だけを決め、ライトの色や枠の優先順位を持ちません。

`StageReflectionRenderer`

固定鏡の反射Cameraで、通常Object・JSON配置物・Player・LaserをRenderTextureへ描画します。
一フレームに一枚だけ反射Textureを更新し、描画後はObjectのCamera行列を通常Game Cameraへ戻します。
`Stage1`は鏡・Objectを所有したままContextへ渡すだけなので、反射描画のループを本編更新や通常描画と混ぜません。

`StageSceneRenderer`

通常Game Viewへ、部屋、JSON配置物、鏡、Player、Puzzle Laser、危険Lightを決まった順番で描画します。
鏡面用Pipelineを使った後に通常Object用Pipelineへ戻す処理もここにあり、`Stage::Draw()`は
「反射Textureを更新する → Game Viewを描く → 共通Pipelineを閉じる」という順番だけを読めます。

新しい危険Lightの軌道を増やす時は、まず`StageHazardLights`へ追加します。
DoorやSwitchを開くStage固有のPuzzleルールはここへ混ぜず、`Stage1`のLight Puzzle側へ書きます。

`StageCollisionWorld`

Stage固有の床、Door、固定／携帯Mirror、JSON配置物から、PlayerとCameraが使う`solidObbs`を作ります。
Lightが遮られる床・Door・壁だけは`lightBlockingObbs`へ分け、Mirrorは反射計算を優先するため含めません。

`Stage::UpdateStagePlayer`

開始演出中、自動確認中、通常のGame View入力中のどれでPlayerを更新するかを決めます。
この関数の戻り値がtrueの間は開始演出中なので、Mirror操作と通常Camera更新を止めます。

`Stage::UpdateStageCamera`

開始演出後は通常の追従Cameraを更新し、必要なら開始演出Cameraをその位置へ補間します。
その後にEvent Cameraを更新し、Edit ViewではEvent Cameraを解除してMainCameraへ戻します。

## 3D Object

`Object3d`

一つのモデルを描画するためのクラスです。Sceneのルールを持ちません。
Transform・Animation・Model描画を担当します。

`Object3dGpuData`

`Object3d`一体がGPUへ渡す行列、Light、Camera、鏡反射用のConstant Bufferを担当します。
GPU Resourceを作る・値を更新する・Root Parameterへ結び付ける処理だけを持ち、
PlayerやStageのルールは持ちません。
初期化ではObjectごとの行列 → Camera位置 → 壁越し輪郭色の三つのBufferを順に作り、それぞれのMap結果を確認します。
一つでも失敗したら`Object3dGpuData::Initialize()`が途中の資源を外して`false`を返し、`Object3d::Initialize()`からFactoryへ伝わります。FactoryはそのObjectをSceneへ渡しません。
三種類のLightの初期値は三つのBufferが完成した後に設定します。正常時のLight値やDraw順は従来どおりです。
通常モデルとAnimationモデルの描画では、鏡CameraとGame Cameraが同じフレームで値を上書きしないよう、
`BindForObjectDraw()`が描画一回分の行列・Camera位置・三種類のLightをSwapChain枠ごとのBufferへ固定します。
Sceneが渡すLight値はまずObjectごとのCPU側に保持し、描画直前にGPU用Bufferへコピーします。
これは別フレームのGPU描画がまだ前の値を読んでいる間に、動くLightの値を上書きしないためです。
描画済みの枠が再利用できるかは`DirectXCommon::PostDraw()`のFence待ちで決まります。
鏡面そのものは`BindForMirrorDraw()`が別の描画用Bufferへ行列・反射Camera情報を固定します。
この鏡面専用Bufferも同じSwapChain枠のFence待ち後に再利用するため、前フレームの鏡面描画中に値を上書きしません。
鏡面のShaderや反射Cameraを計算する規則は`FixedMirror`と`StageReflectionRenderer`のままです。
壁越し表示の専用Bufferは別経路で、現行本編には呼び出し元がありません。

この分離により、モデルの動きやAnimationを追いたい時は`Object3d`、
DirectXのConstant Bufferを追いたい時は`Object3dGpuData`だけを読めばよくなります。

`Object3dFactory`

モデル読込、`Object3d`初期化、モデル設定、同名AnimationのLoop開始をまとめて行うクラスです。
SceneはFactoryでObject3dを作った後に、そのSceneだけのTransformを設定します。
Camera・Lightは生成時に個別設定せず、毎フレーム`Object3dRenderContext`が全Objectへ一括設定します。

`SceneFactory`とは名前が似ていますが役割が違います。

- `SceneFactory`：Title、Debug、Stage1などのSceneを作る
- `Object3dFactory`：Scene内に置く一個の3Dモデルを作る

`Object3dFactory::Create()`は`unique_ptr<Object3d>`を新規作成する時、
`Object3dFactory::InitializeObject()`はPlayerやMirrorのように値として所有済みの`Object3d`を準備する時に使います。
どちらもモデル読込、`Object3d::Initialize()`、`SetModel()`をFactory内で一度だけ実行します。
`Object3d`の上記三関数はFactory専用なので、Sceneが初期化やモデル設定の一部を忘れたObject3dを作れません。

## 継承と状態・生成パターンの実際の役割

エンジン層では、`Framework::Run()`が「Initialize → Update/Drawの反復 → Finalize」を固定し、ゲーム側の`Game`がScene登録・起動確認を含む`Initialize`と`Update`、Scene描画を行う`Draw`だけを上書きします。これはTemplate Methodです。`Game::Finalize()`は基底処理を呼ぶだけで独自の仕事がなかったため上書きせず、`Framework::Finalize()`を使います。どちらも基底クラスにvirtualデストラクタがあり、基底ポインタからの破棄に対応します。

Scene単位の状態管理では、`SceneManager`が`unique_ptr<BaseScene>`で現在Sceneを所有し、仮想`Update()`・`Draw()`を呼び出します。次Sceneの予約後はGPU完了を待ち、旧Sceneの`Finalize()`と破棄、新Sceneの`Initialize()`の順で切り替えます。これはSceneを状態クラスとするState Patternです。ゲーム側の`LoadingScene`・`Stage`・`TitleScene`と、エンジン側の`DebugScene`がそれぞれ必要な振る舞いだけを実装します。Titleは`TitleScene`、本編は共通の`Stage`が担当します。

生成では、`AbstractSceneFactory::CreateScene()`を`SceneFactory`が上書きし、登録名に対応するSceneを作ります。`SceneFactory::RegisterScene()`は空の名前・生成関数を拒否し、切替時に呼べない関数が残らないようにします。Factoryの生成時にTitleとDebugを登録し、`Game::Initialize()`が`RegisterGameScenes()`を呼んでLoading・Title・Stageなどを追加してから`SceneManager`へFactoryを渡します。これによりStageの型をエンジン側Factoryへ増やさず、静的初期化の実行順にも依存しません。これはFactory Methodと登録関数の組合せです。一体のモデルには別の`Object3dFactory`を使い、読込・GPU準備が終わったObjectだけをSceneへ渡します。後者は単純Factoryであり、前者と同じ名前のパターンとして混同しません。

`Collider`の派生型は球と箱に共通する有効・Trigger状態を再利用しますが、基底ポインタ経由の仮想`Check()`はありません。したがって「ポリモーフィズムを使った箇所」とは数えません。球対箱の判定は現在の型別オーバーロードが責任を明示しており、実在しない共通動作を基底へ追加しません。

アプリ層の`TitleScene`は`PresentationState`の仮想`Update()`を現在の状態へ委譲します。`FramesState`、`NoiseState`、`PullBackState`、`MonitorHoldState`、`MoveDownState`、`ReadyState`、`FailedState`が演出と遷移を分担し、状態オブジェクトは関数内の固定インスタンスとして用意し、Sceneは現在の状態を参照します。カメラ演出のスキップも同じ`ReadyState`へ移ります。

`Stage`の`StagePauseMode`は`StagePlayingMode`・`StagePausedMode`・`StageLeavingMode`に入力を委譲し、各状態が更新停止と次の状態を決めます。Scene切替予約に失敗したときはポーズを維持します。

`Player`は`MovementState`を通じて入力の移動・ジャンプ更新を行い、`GroundMovementState`・`AirMovementState`・`GroundGuardState`・`AirGuardState`が移動速度、方向転換、ジャンプ可否と倍率を上書きします。接地と鏡構えの組み合わせに応じて状態を選び、重力とColliderの解決は共通処理として後から行います。`isGrounded_`などは衝突結果や入力の事実であり、状態とは別に保持します。

ゴールの位置は、`StageMapRuntime::FindTransformByTag()`が所有中のモデルから読み取り専用で借り、`StageGoal::SetGoalTransform()`へ渡します。配置物を削除・再構築する間はこのポインタを保持しません。`StageCollisionWorld`はColliderを同期してから配置物の一覧を読み、`StageEditViewport`は一覧自体を変更せず、ギズモで操作するモデルをViewportへ渡します。Edit Viewの既存の編集経路があるため、`StageMapRuntime::GetObjects()`の変更可能な公開APIは残っており、完全に読み取り専用になったわけではありません。

SkeletalモデルをLoop再生したいSceneは、生成後に次の一行だけ書きます。

```cpp
Object3dFactory::LoadAndPlayAnimation(*object, "ghost.gltf");
```

Factoryが`resources`から同名Animationを読み、再生できた時だけ`true`を返します。
TitleとDebugは「再生するか」だけを決め、Animationファイルの読込やLoop設定を書き直しません。

生成経路の規則は次の二つです。

- 新しい`unique_ptr<Object3d>`：`Object3dFactory::Create()`
- 値として持つ`Object3d`：`Object3dFactory::InitializeObject()`

Sceneやゲーム物体が`std::make_unique<Object3d>()`、`Object3d::Initialize()`、`SetModel()`を直接呼ばないため、
モデル読込と初期化の手順は一か所だけになります。

### Modelの所有とAnimationの更新順

`Engine::ModelManager::LoadModel()`がファイル名ごとに一つの`Engine::Model`を所有し、`Object3d`はそのポインタを借ります。`Engine::ModelCommon`はManagerが所有し、各Modelへ共通DirectX操作窓口を貸します。三クラスを同じ`Engine`名前空間に置いても、所有と初期化・解放の順番は変えません。
`Model::Initialize()`はモデルファイル → Index Buffer → 頂点Buffer → 材質Buffer → 材質画像の順で準備します。三つのBuffer生成とMapをそれぞれ確認し、失敗した時はModel自身の途中GPU資源とCPU側のMap先を外して`false`を返します。`ModelManager::LoadModel()`は成功したModelだけを登録するため、描画側が未完成のBufferを受け取りません。成功時の材質初期値、画像、描画順は変えません。
骨ありモデルの`Model::CreateSkinCluster()`はPalette・頂点Influence・出力頂点・計算情報の資源と四つのDescriptorを順に準備し、失敗時は取得済みDescriptorを返して`false`を返します。`Object3d::InitializeAnimation()`と`Object3dFactory::InitializeObject()`はその結果を伝えるため、通常モデルは従来どおり通し、骨ありモデルだけ未完成のまま渡しません。
`Model::IsLoaded()`はGPU Buffer三つの有無だけを調べるため、画像を含めた読込成功は`Initialize()`の結果で判断します。

骨ありの場合、`Object3d`が`Skeleton`と`SkinCluster`を個体ごとに所有します。
毎フレームは`Model::ApplyAnimation()`で骨の姿勢を決め、`Update(Skeleton&)`で親子行列を作り、
`Update(SkinCluster&, const Skeleton&)`でGPU用Paletteへ書き込んでから描画します。
`Object3d::Draw()`が通常・骨ありのPipelineを選び、`Model::Draw()`が頂点と材質を渡します。
`Model::SetTexture()`と環境反射率の設定は共有Modelの材質を変えるため、個体専用の画像には`Object3d::SetTextureOverride()`を使います。

`ModelManager::ReloadModel()`は新しいモデルファイルを読んだ後、`Model::CopyRuntimeSettingsFrom()`で実行中の材質値と`SetTexture()`による明示画像だけを引き継ぎます。ファイル側で変えた頂点や、明示指定していない画像参照は新しい読込結果を使います。GPUが古いModelを読み終えてから同じ`Model`の中身を交換するため、`Object3d`が借りるModelポインタは変わりません。`TextureManager::CreateTextureData()`も画像転送とGPU完了待ちの後でSRVを差し替えます。再読込中にモデルが黒くなった時は、まずこの「ファイル由来の値」と「実行中に調整した値」の引継ぎ順を確認します。
画像の初回読込・再読込では、`TextureManager::CreateTextureData()`がTexture本体 → SRV番号 → 中間Upload Bufferと転送Command List → GPU待ち → SRV登録の順に進めます。`DirectXCommon::ExecuteTextureTransfer()`が中間Buffer・Map・Command Listの失敗を返した場合、初回のSRV番号だけを返却し、再読込では旧Textureと旧SRVを保持します。画像ファイル自体の欠損やGPU資源失敗を、確認用画像や空の登録で隠しません。

個体専用画像の変更は、`Object3d::SetTextureOverride()`が`TextureManager::LoadTexture()`の成功を確認し、その後でSRV番号を取得して適用します。失敗時は以前の画像設定を保ち、パスをログへ記録して`false`を返します。`CarryableMirror::Initialize()`・`FixedMirror::Initialize()`と`Stage1`はこの結果を確認し、必須の見た目が欠けた個体を生成成功扱いにしません。素材棚も`SceneEditor::ScanResourceShelf()`で読めた画像だけをSRV・寸法・サムネイルへ進めます。読めない画像を代替素材で表示成功に見せるのではなく、未登録として扱います。

`Object3dRenderContext`

Sceneが所有するCamera・DirectionalLight・PointLight・SpotLightを一つにまとめ、`Object3d`へ渡して更新します。
Title、Debug、Stage1、Enemyで同じ「描画準備」の書き方を使います。

Sceneが所有する`std::vector<std::unique_ptr<Object3d>>`は、
`Object3dRenderContext::UpdateObjects()`へ渡すと一覧をまとめて更新できます。
Scene側でCamera・Light設定のループを書き直しません。

`Object3dRenderContext::NormalizeDirectionalLight()`は、Sceneが持つDirectionalLightの方向を
単位ベクトルへそろえます。方向が0なら安全な下向きを設定するため、Title・DebugなどのSceneで
同じ正規化処理を書き直しません。

### Stage1のライトが画面に届くまで

`StageLighting::InitializeDefaults()`でJSON未設定時の初期値を作ります。
`LevelLoader::Load()`は`resources/levels/stage1.json`の開始演出・Lighting・配置物を順に読み、
Lightingの平行光・点光源・SpotLightの項目は`LevelLoader.cpp`内の`LoadLighting()`が変換します。
その結果を`StageLighting::ApplyLevel()`がStageの照明へ反映します。
編集結果を保存する時は`LevelLoader::Save()`が`SaveLighting()`へ照明のJSON組立を任せます。
Engine座標はそのまま、Blender座標は読込時と逆にY/Zを入れ替え、再読込後も同じ照明値にします。
保存では、完成した`stage1.json.tmp`を同じフォルダ内で`stage1.json`へ置き換えます。失敗したら`.tmp`を消さず、Editorに二つのファイルを確認するよう表示します。読込は常に`.json`だけで、`.tmp`を勝手に本編へ反映しません。
平行光と点光源は`StageLighting`が保持し、JSONのキー・フィル・バックライトは同じクラスの`stageSpotLights_`へ最大3灯だけ保持します。

毎フレームの`Stage::Update()`では、Mirror・Puzzle・危険Lightを更新した**後**に
`StageLighting::UpdateLaserSpotLights()`を呼びます。これにより、そのフレームの反射後の線分を照明に使えます。
`StageLighting`の`spotLights_`を一度空にしてからJSONのSpotLightを先に入れ、残った枠へPuzzleと危険Lightの線分を順番に変換します。
配列は最大16灯なので、線分が多い時は後から来た線分の照明を追加しません。Laser自体の線分描画とは別の処理です。

その後、`Object3dRenderContext::UpdateObject()`が平行光・点光源・SpotLight配列を
各`Object3d`の`Object3dGpuData`へコピーします。`Object3d::Draw()`では
`Object3dGpuData::BindForObjectDraw()`がConstant Bufferを結び付け、
`resources/shaders/Object3d.PS.hlsl`が各ピクセルで環境光・平行光・点光源・SpotLightを足します。
SpotLightの未使用枠は`intensity == 0`としてShader側で飛ばします。

```text
stage1.json → LevelLoader::Load / LoadLighting → StageLighting::ApplyLevel → directionalLight_ / pointLight_
                                                                     → stageSpotLights_
stageSpotLights_ + Puzzle・危険Lightの反射後線分 → StageLighting::UpdateLaserSpotLights → spotLights_
三種類のLight → Object3dRenderContext → Object3dGpuData → Object3d.PS.hlsl
```

調整場所は、部屋の基本照明が`stage1.json`の`lighting`、
Laser線分から作る色・強さ・距離・円錐角が`StageLighting.cpp`、
モデル表面での光の計算が`Object3d.PS.hlsl`です。
平行光の`direction`は「面から光源を見る方向」ですが、SpotLightの`direction`は「光源から照射先へ向かう方向」です。
二つを同じ意味として設定すると明暗が逆になるため、編集時に注意します。

`Object3dCollection`

一つのSceneが所有する通常3D Objectの生成・一覧・解放だけを担当します。
`Create("debug/floor.obj")`はFactory経由でObjectを作り、Collectionが所有します。
Sceneは返された非所有ポインタで位置・拡縮・Textureだけを設定するため、`unique_ptr`を作ってから`push_back`する重複を避けられます。

```cpp
floor_ = sceneObjects_.Create("debug/floor.obj");
if (!floor_) {
	return;
}
floor_->SetTranslate({ 0.0f, -3.5f, 5.0f });
```

`DebugSceneContent`のような追加用部品も、生成時にはCamera・Lightを設定しません。
生成後の全Objectを`Object3dRenderContext`へ渡すため、Camera・Lightの設定場所は一か所です。

`SceneRenderPipeline`

各SceneがモデルやSpriteをRenderTextureへ描画した後の、PostEffect、SwapChain切替、ImGui、Presentを共通の順番で実行します。
Title、Debug、Stage1は「何を描くか」をそれぞれの`Draw()`に残し、画面へ出す最後の処理を重複して書きません。

通常の3D一覧とSprite一覧は、次の共通関数で描きます。

```cpp
SceneRenderPipeline::DrawObjects(object3dCommon, normalObjects);
SceneRenderPipeline::DrawSprites(spriteCommon, sprites);
```

`DrawObjects()`は、Object3d用の共通Draw設定を行い、空の要素を飛ばしてから描画します。
Debugのように通常モデルとAnimationモデルが混在する一覧だけは、
`ObjectDrawFilter::kNonSkeletalOnly`または`kSkeletalOnly`を指定します。
鏡の反射Textureのように「Cameraを一体ずつ切り替えて描く」特殊な処理は共通化せず、
`StageReflectionRenderer`に残します。

Stage1では、`StageMapRuntime::Rebuild()`がJSON配置物の生成をFactoryへ依頼します。
Camera・Light・行列更新は、Stage1のUpdate内で一回作る`Object3dRenderContext`が全Objectへまとめて適用します。
「生成」と「毎フレームの描画準備」を混ぜないため、追加モデルも同じ経路で描画できます。

`FixedMirror`や`CarryableMirror`のように、内部に`Object3d`を値として持つ部品は例外です。
それらは自分の初期化中にモデルを設定しますが、Camera・Lightの更新は他のObjectと同じくRenderContextへ任せます。

`FixedMirror`、`CarryableMirror`、`Laser`

鏡とLaserの個別機能を担当します。パズル全体のルールは`Stage1`に書きます。

Laserが持つ反射後の全線分と球の接触は、`Laser::IsHitSphere()`で調べます。
Stage1やSmoke Testが線分を一つずつ回して`Collision::SegmentSphere()`を呼ばないため、
「LaserがPlayerまたはSwitchへ当たったか」が一行で分かります。

```cpp
if (laser.IsHitSphere(player.GetSphere(), laserRadius)) {
	// 反射後を含むLaserがPlayerに届いた。
}
```

`Enemy`、`EnemyManager`

`Enemy`は一体分のモデル・位置・Colliderを所有します。`EnemyManager`はEnemyの寿命を所有し、`Spawn()`で生成します。

```cpp
Enemy::SpawnData spawnData{};
spawnData.modelName = "ghost.obj";
spawnData.position = { 3.0f, 0.0f, 8.0f };
spawnData.colliderRadius = 0.8f;
enemyManager.Initialize(object3dCommon);
enemyManager.Spawn(spawnData);
```

モデル名・位置・Collider半径だけでよい時は、次の短い入口を使えます。

```cpp
enemyManager.Spawn("ghost.obj", { 3.0f, 0.0f, 8.0f }, 0.8f);
```

敵を追加するStageは、Enemyを`new`せず`EnemyManager`へ生成を依頼します。

Enemyの描画準備は、Stageが一度だけ作った`Object3dRenderContext`をManagerへ渡します。

```cpp
Object3dRenderContext renderContext(camera, directionalLight, pointLight, spotLight);
enemyManager.Update(renderContext);
enemyManager.Draw();
```

そのため、EnemyごとにCameraと三種類のLightを渡したり、Enemyごとに描画Contextを作り直したりしません。
個別Enemyを確認する時も、`GetCount()`と`GetEnemy(index)`を使い、Managerが所有する`unique_ptr`の配列は外へ出しません。

敵データが複数あるStageは、`Enemy::SpawnData`の一覧を`EnemyManager::SpawnAll()`へ渡せます。
Sceneは開始時に`Initialize(object3dCommon)`を一度だけ呼び、以後は出現位置などのデータだけを決めます。
Enemyの所有・モデル生成・生成失敗時の扱いはEnemyManagerに任せます。
`Stage1GameplaySmoke`は、Manager経由で二体を生成して`GetCount()`を確認し、`Clear()`後に0体へ戻ることも確認します。
そのため、Enemyがまだ本編Stageへ配置されていない段階でも、生成経路だけを検証できます。

## Debug

`DebugScene::Initialize()`

DebugSceneの開始処理は、次の順番だけを読みます。

1. `InitializeRenderSystems()`：3D・2D・Particleの共通描画状態を初期化する
2. `InitializeCameras()`：MainCameraと補助Cameraを作る
3. `InitializeSceneResources()`：Texture、SkyBox、Audio、Particle素材を読む
4. `InitializeInitialContent()`：Terrain、Animation確認モデル、JSON、初期Spriteを配置する
5. `InitializeLightsAndEmitters()`：LightとEmitterを作る
6. `InitializeDebugTools()`：ECS登録、Shelf、Capture、自動確認を開始する

この分割は、初期化だけのために新しいクラスを増やすものではありません。
DebugSceneが所有するCamera・Object・Spriteの責任は変えず、開始順と失敗する場所を読みやすくしています。

`DebugScene.cpp`は、開始・通常更新・UI・描画という本来の画面処理を読む場所です。
自動確認だけは`DebugSceneAutomation.cpp`へ分けています。環境変数の判定、UI Smoke、時間再生 Smoke、Debug Particleの確認更新を調べる時だけ、そのファイルを開きます。
Scene所有データを各Debug部品へ渡すContextの組み立ては`DebugSceneContexts.cpp`です。

`Engine::CaptureManager`

通常画面とDebug画面で使うスクリーンショット、動画録画、リプレイ保存を担当します。
`DebugScene`は保存形式やAVIハンドルを持たず、自動確認の一枚保存だけを共通Managerへ依頼します。

`DebugParticleEffects`

Particle確認用のTexture・Group・GPU Emitter設定、ImGui設定、キー操作、発生状態を担当します。
`DebugScene`はParticleの種類ごとの素材名や設定を持たず、初期化、発生位置の更新、表示を依頼します。
`UpdateFrame()`へ発生位置と経過時間を渡すと、継続発生とDebug Shortcut入力を同じ順番で更新します。

`DebugAnimationPreview`

Debug画面の歩行Animation、手ボーンへ付ける確認用Weapon、足跡GPU Particleをまとめて更新します。
人型・歩行モデルはDebugSceneのAnimation一覧へ追加して寿命を任せ、WeaponとAnimationデータはこの部品が所有します。
DebugSceneは個別の手ボーン名・歩行入力・Weapon生成を知らず、この部品を更新するだけです。
Skeleton Debug表示もこの部品が担当し、DebugSceneは有効状態とGame ViewのCameraだけを渡します。
そのため、本編のPlayerやEnemyの移動処理とは混ざりません。

`DebugEcsInspector`

Debug画面のECSタブだけを表示します。Entity一覧の選択と、3D Entityへ付ける簡易BOX Colliderの編集を担当します。
`DebugEntityRegistry`がECS本体と選択中Entityを所有し、`DebugEcsInspector`へ非所有ポインタで渡します。
このクラスは画面全体ではないため、`BaseScene`を継承しません。

`DebugCollisionOverlay`

Debug画面のモデルとECS BOX Colliderを、Game Viewへ線として重ねて表示します。
青は通常、赤は重なっているAABBです。ゲーム本編の衝突解決は行わず、確認用の表示だけを担当します。
モデル頂点からAABBを作る処理は`Object3d`と`Model`を知る必要があるため、純粋な数値計算だけを置く`MyMath`には入れません。

`DebugAssetPreview`

Debug画面でモデルまたはTextureを一件だけ大きく確認する時の、所有データ・Camera復帰位置・Mouse操作を担当します。
`DebugScene`はShelfから選んだモデルを生成し、中心と大きさを渡すだけです。
Textureプレビューでは`EnterTexture()`が画像を読み込めた時だけSpriteを作り、Camera復帰位置と現在のプレビューを更新します。失敗時は`false`を返し、それらの状態を変えません。
プレビューは画面全体ではないため、`BaseScene`を継承しません。

`SceneEditor::HandleShelfDropOnEditView()`

ShelfからEdit ViewへDropする共通処理です。Drop先の判定、枠線、結果メッセージ、プレビュー終了を一か所で扱います。
Sceneごとに置く座標が違う場合だけ、`addModelAtDropPosition`または`addTextureAtDropPosition`のコールバックを渡します。

`DebugTimePlaybackSmoke`

Transform、Animation、Particleの巻き戻しを自動確認し、結果をログへ出すDebug専用クラスです。
`DebugScene`は確認対象のObjectと、モデルを追加・削除する操作窓口だけを渡します。

`DebugUiSmoke`

モデル棚、3D/Textureプレビュー、Inspector選択、Game View保存を自動確認するDebug専用クラスです。
`DebugScene`はモデル一覧を所有したまま、プレビュー・追加・削除の操作窓口だけを渡します。
そのため、Smoke Testの段階・ログ・終了処理を通常のScene更新から分けられます。

`DebugInspectorTabs`

DebugSceneのInspector内にあるParticle、Effect、Camera、ECSのDebug専用タブを表示します。
DebugSceneはEmitter、CameraManager、ECS Worldを所有したまま渡し、この部品はUIによる編集だけを担当します。
TitleやStageで使う共通UIではないため、`SceneEditor`へ混ぜません。

`DebugModelShelf`

DebugSceneのresources一覧、棚の選択、追加・削除後のメッセージを所有します。
モデルやTextureの実際の生成、Drop先の座標変換、Preview Cameraの操作はDebugSceneが担当し、棚はContextの関数を呼ぶだけです。
Resourcesフォルダを開くボタンはShelf自身のUI操作なので、DebugSceneへ専用コールバックを増やさず、この部品が直接担当します。

`DebugSceneEditor`

Debug画面のInspector、Model Shelf、3D・2D Edit View、Collider表示を編集画面として順番に並べます。
Object・Sprite・Light・Preview・ECSの所有権は持たず、`DebugScene`が渡したContextのデータと操作だけを使います。
そのため`DebugScene`は「何を所有するか」と「追加・Preview時に何をするか」に集中できます。

`SceneEditor`は公開関数を変えず、Model Shelf、Viewport、Inspector、resources走査の実装を別cppへ分けます。
Title・Debug・Stageはこれまで通り`SceneEditor::DrawInspector()`を呼び、Inspectorだけを調べたい時は`SceneEditorInspector.cpp`を読みます。
Spriteの選択・移動・回転・拡縮は`SceneEditorSpriteViewport.cpp`へ置き、3Dモデル用ギズモとは分けて読みます。
編集Cameraの右・中ドラッグ・ホイール操作は`SceneEditorViewportCamera.cpp`だけが担当します。
Model ShelfからGame ViewへDropした時の追加処理は`SceneEditorShelfDrop.cpp`へ置き、棚の追加・Preview結果メッセージは共通の`SceneEditorShelfMessages.h`を使います。
resources配下のモデル・Texture走査とサムネイル形状の作成は`SceneEditorShelfScan.cpp`だけが担当します。
Model Shelfの表示件数は`CalculateShelfStatistics()`、選択中カードの取得は`FindSelectedShelfEntry()`へ分けています。
そのため`DrawModelShelf()`を読む時は、集計や検索の詳細を飛ばして、Refresh・追加・カード表示の順に追えます。

`DebugScene`はObject・Camera・Lightの所有者です。各Debug部品へ渡すContextの組み立ては`DebugSceneContexts.cpp`へ置き、`DebugScene.cpp`では開始・更新・描画の流れを優先して読みます。

`DebugEditViewport`

DebugSceneの3Dモデル用・Sprite用Edit Viewに、現在の一覧と選択状態を表示します。
選択が変わった時はContextの関数でDebugSceneへ返すため、ObjectとSpriteの寿命はSceneだけが所有します。

`DebugEditOverlay`

Edit View上へPreview操作とDrag & Dropの説明を重ねて表示します。
Previewを開始・終了する機能やモデルを追加する機能は持たず、DebugSceneから現在の表示状態だけを受け取ります。

`DebugSceneContent`

DebugSceneのModel Shelfや自動確認が使う、3Dモデル生成、Texture Sprite追加、一括削除を担当します。
Object・Sprite・ECSの所有者はDebugSceneのままです。追加後のECS登録と選択状態更新だけをContextの関数でSceneへ返します。
Texture追加は`AddTexture()`で`TextureManager::LoadTexture()`の成功を確認してからSpriteを作ります。読めなければ一覧追加・ECS登録・Inspector選択を行わず、`false`を返します。

`DebugSceneRenderer`

DebugSceneの通常モデル・Sprite・Particle描画と、モデル／Texture Preview描画の分岐を担当します。
PostEffectとSwapChainへの共通出力は`SceneRenderPipeline`へ任せ、DebugSceneは描画対象を渡した後で自動確認の保存処理だけを行います。

`DebugEntityRegistry`

DebugSceneのObject・SpriteをECS Entityとして登録し、Inspectorで選択中のEntityを管理します。
初期配置とLevel再読込は選択を変えずに登録し、Model Shelfからの追加だけは新しいEntityをInspector選択にします。

`DebugSceneSelection`

DebugSceneの「どの3DモデルまたはSpriteを選択しているか」と、追加直後にInspectorを選ぶ短い状態だけを担当します。
ObjectやSpriteの寿命、ECS Entityの登録は持ちません。
Entityとの対応付けは`DebugEntityRegistry`、選択番号は`DebugSceneSelection`という分担です。

`DebugLevelRuntime`

DebugSceneの`scene.json`読込、Hot Reload、JSON由来モデル範囲の差し替えを担当します。
Debugが最初から置いたモデルとEditorが追加したモデルは残し、JSON由来のモデルだけを入れ替えます。
Hot Reload後のECS再同期と3D選択解除もこの部品が行います。

`DebugGameViewCameraController`

DebugのGame Viewだけで使う、Mouse DragによるCamera移動・回転・Wheel拡縮を担当します。
Edit ViewのCamera操作やAsset PreviewのCamera操作と重ならないよう判定し、DebugSceneはCameraとPreviewを渡すだけです。

`DebugViewportPlacement`

DebugのGame View上でDropしたMouse座標を、3D用の仮想床座標またはSprite用の画面ピクセル座標へ変換します。
3DはCameraの逆ViewProjectionからMouse Rayを作り、Y=0の床との交点を配置位置にします。

`StagePuzzleDebugUi`

Stage1の固定鏡とLight Puzzleを調整するImGui表示を担当します。
Stage1は鏡・Laser・Door・JSONデータを所有し、鏡が編集された時のJSON同期だけを担当します。
このUI部品は本編のMirror反射やDoor開閉のルールを持ちません。
Stage1の床・鏡・追加Collider・Event Trigger・Event Cameraを線で確認する表示も担当します。
この表示は本編の当たり判定を変更せず、Edit Viewで確認するためだけに使います。

`Stage1GameplaySmoke`

環境変数で起動するStage1の自動確認について、毎フレームの結果収集・成功判定・ログ出力・終了処理を担当します。
Stage1本編はPlayer・Mirror・Door・Cameraを更新し、Smoke Testの記録処理を持ちません。

## Title UI

以下は通常起動の`TITLE`で使う`TitleScene`の説明です。

`TitleEditor`

Title画面のModel Shelf、Inspector、3D/2D Edit Viewの選択状態を担当します。
TitleSceneはCamera・Light・Scene切替を担当し、モデル・Spriteは`TitleObjectManager`が所有します。
`TitleEditor`へ一覧と「追加・削除する操作窓口」だけを渡します。
TitleのModel Shelfは初めてEdit Viewを開いた時に走査します。通常のTitle開始時は走査を待たず、Scene終了時に一覧と走査済み状態を破棄します。
初期モデル・初期画像・SkyBox DDSのどれかが読めない場合、`TitleScene::Initialize()`がログを残し、未生成物の更新・描画を止めます。Scene切替入力だけは受け付けます。

初期配置の通常モデル・Animationモデル・Spriteの数はそれぞれ保持します。
`Clear Title Added`は、この境界より後に追加したものだけを消すため、将来のTitle演出用Animationを消しません。

TitleEditorは`BaseScene`を継承しません。画面全体ではなく、TitleScene内で使うUI部品だからです。

### Titleの配置を変えたい時

`TitleObjectManager`は、Title用の通常モデル・Animationモデル・Spriteと、初期配置の件数をまとめて所有します。
汎用の`Object3dCollection`にはTitleだけの画像配置ルールを追加せず、3Dモデルの生成には既存の`Object3dFactory`を使います。
追加画像が読めない時は`AddTexture()`が`false`を返し、画像の寸法参照やSprite登録を行いません。`TitleEditor`はその失敗を受け取り、未作成の画像を選択しません。

| 変更したいこと | 読む関数 |
| --- | --- |
| 最初から置く背景モデル・画像 | `TitleObjectManager::Initialize()` |
| Shelfから追加するモデルの位置・Animation | `TitleObjectManager::AddModel()` |
| 追加画像の位置・サイズの直接指定 | `TitleObjectManager::AddTexture()`の4引数版。2引数版はShelf用の仮配置（180,160、長辺180以内） |
| 追加分だけを消し、初期配置を残す | `TitleObjectManager::ClearAdded()` |
| Camera・Lightの更新と描画準備 | `TitleScene::UpdateSceneContent()` → `Object3dRenderContext` |
| 描画する順番 | `TitleScene::Draw()` → `SceneRenderPipeline` |
| Enter／Spaceで切り替えるScene | `TitleScene::UpdateSceneTransition()` |

実行順は、Scene初期化 → Managerの初期配置 → 毎フレームのCamera更新 → 描画準備 → Editor操作 → 描画です。
Editorから追加した物は次フレームの描画準備でCamera・Lightを受け取ります。
終了時はSceneがGPU完了を待ってからManagerを解放します。Editorは一覧を借りるだけで、別の所有一覧を作りません。

## Stage Edit UI

`StageEditor`

Stage1のEdit View全体の窓口です。Collider確認、JSONの追加・削除・保存、Lighting編集、Viewport操作を順番に表示します。
自動再読込のON/OFF、選択中オブジェクト番号、結果メッセージも`StageEditor`が所有します。Sceneは更新時に`IsAutoMapReloadEnabled()`を読み、再読込後に`ClampSelectedObjectIndex()`、読込やCameraの通知時に`SetReloadStatus()`を呼びます。編集UI専用の状態をSceneへ戻さないためです。
発射装置モデルは`Stage1`の`sceneObjects_`が所有し、`StageSceneRenderer`ではほかの通常Objectと同じ一覧から描きます。Rendererへ発射装置を個別に渡す必要はありません。
`Stage Lighting`で照明を変えた時は`StageLighting::ApplyLevel()`だけを呼びます。床・鏡・PlayerStartなどの配置は再反映しないため、遊びながら明るさを調整しても、置いた携帯鏡の位置は戻しません。設定を次回も使うには`Stage Map Editor`の`Save Map`でJSONを保存します。
`Stage Lighting`と`Stage Player`はInspector内の別タブです。片方を開いても、もう片方の操作欄を覆いません。
Stage1はJSON・Player・鏡・実行中Objectを所有し続け、`StageEditor`には再構築・保存・再読込の操作だけを渡します。
このクラスは画面全体ではないため、`BaseScene`を継承しません。

`Stage Player`の`Player Position`は、今動いているPlayerだけを移動します。`PlayerStart Position`は次回開始位置として`stage1.json`の元データを編集します。現在地を開始位置にしたい時は`Copy Current Player to PlayerStart`を押し、Stage Map Editorの`Save Map`で保存してからStage1を再起動します。`stage1.csv`に`P0`がある時はCSVが優先されるため、JSONの開始位置編集は表示しません。

`Game Camera Yaw (deg)`は通常Cameraの目標角度を度数で指定します。例えば`-135`を入力してGame Viewへ戻ると、Playerの斜め後方へCameraが回ります。Edit View中はCamera更新が止まるため、表示には現在角度ではなく`CameraController::GetTargetOrbitYaw()`の目標角度を使います。この値は実行中だけで、JSONには保存しません。Releaseには編集UIがないため、この欄も表示されません。

同じ`Stage Player`の`Carried Mirror`は、鏡を持っている間の位置を実行中に調整します。`Vertical Distance`／`Horizontal Distance`はPlayerから前方への距離、`Vertical Side`は縦持ち時の左右、各`Height`は高さです。数値をダブルクリックして直接入力できます。値は再起動で戻るため、決まったら`Copy Mirror C++ Defaults`で設定文をコピーし、`CarryableMirror.h`の`HoldSettings`へ貼り付けます。反射方向と当たり判定は、`CarryableMirror::Update()`が同じ位置・角度から更新します。

`StageEditViewport`

Stage1のJSON由来の床・鏡・通常モデルを、Edit Viewで選択・移動・回転・拡縮するUI部品です。
Stage1はLevelDataと実行中のObjectを所有したまま、編集後に`ApplyStageMapData(false)`で見た目とColliderへ反映します。
CSVマップチップを編集する部品ではありません。

`StageLevelEditor`

Stage JSONへモデル、Sphere、Event TriggerとEvent Cameraの組、Camera Area、Path Sphereを追加・削除する編集コマンドとModel Shelfを担当します。
Stage1はJSON保存と、`ApplyStageMapData()`による実行中モデル・Colliderへの反映を担当します。

## 処理の順番

1. `Stage::Initialize`がJSONとCSVを読む。保存後の再読込と保存処理は`StageMapLoading.cpp`を読む。
2. `StageMapRuntime`が通常モデルを作る。
3. `StageCameraEvents`がEvent CameraとCamera Areaを作る。
4. `Stage::Update`がPlayer、ギミック、Cameraを更新する。
5. `Stage::Draw`が3DモデルとLaserを描画する。

## 自動確認

通常のゲーム起動では、次の環境変数は設定しません。自動確認する時だけ使います。

| 確認対象 | 環境変数 | 確認する内容 |
| --- | --- | --- |
| Debug UI | `RIBONIN_CHALLENGE_START_SCENE=DEBUG` と `RIBONIN_CHALLENGE_DEBUG_UI_SMOKE=1` | Model Shelf、追加、Inspector、Game View保存 |
| Debug粒子・時間再生 | `RIBONIN_CHALLENGE_START_SCENE=DEBUG` と `RIBONIN_CHALLENGE_TIME_PLAYBACK_SMOKE=1` | 存在しない画像の登録拒否、既存Group保持、Particleの発生・逆再生 |
| Stage1本編 | `RIBONIN_CHALLENGE_START_SCENE=STAGE1` と `RIBONIN_CHALLENGE_STAGE1_GAMEPLAY_SMOKE=1` | Collider、EnemyManager、Mirror、Laser、Door、Camera、落下 |
| Title再起動 | `RIBONIN_CHALLENGE_START_SCENE=TITLE`、`RIBONIN_CHALLENGE_SCENE_STRESS_SCENE=TITLE`、`RIBONIN_CHALLENGE_SCENE_STRESS_RESTARTS=2` | Titleの初期化、描画、破棄を二回繰り返す |

Stage1確認の成功ログには`SUCCESS`、`sphereColliderApi=1`、`enemyManager=1`、`hazardReflectionRoute=1`が出ます。
`hazardReflectionRoute`は携帯鏡の表側へテスト専用の短い線分を向け、`Stage::ReflectHazardLightSegments()`が本編の鏡一覧・遮蔽物を使って反射できるかを確認します。通常プレイの危険Lightや鏡の配置は変えません。
一方の`hazardReflection`は現行配置で動く危険Lightが実際に鏡へ当たったかを記録する観測値で、成功条件ではありません。`0`だけで反射処理の故障とは判断できず、鏡の反射像を画面で確認した証拠にもなりません。
Title再起動確認は終了コード0で成功です。どの確認もゲーム本編のデータを保存・変更しません。

## 新しい処理を置く判断

| やりたいこと | 書く場所 |
| --- | --- |
| JSON/CSVを読む | LevelLoader / MapChipField |
| Stage JSONの読込・保存入口 | LevelLoader::Load / LevelLoader::Save |
| Stageの外部ファイル監視・再読込・保存処理 | StageMapLoading |
| StageのEdit View・Puzzle Debug UI | StageEditorUi |
| Stageの携帯Mirror操作・反射対象一覧・危険Light反射 | StageMirrorGameplay |
| Stage全体の照明を所有し、Laser・危険LightをSpotLightへ変換 | StageLighting |
| JSON/CSVから通常モデルを作る | StageMapRuntime |
| 携帯鏡・鏡床を生成し、Levelの固定鏡データを生成・編集反映する | StageMirrorFactory |
| Playerを追従する通常Camera | CameraController |
| TriggerでCameraを変える | StageCameraEvents |
| 時間で動く危険Light | StageHazardLights |
| 一回のLaser描画用の頂点・Camera定数を保持する | LaserRenderer |
| Stage1だけの鏡パズルの規則 | StageLightPuzzle（呼び出す順番はStage1） |
| Stage全体のColliderを用途別一覧へまとめる | StageCollisionWorld |
| Stage1のEdit View全体 | StageEditor |
| 一つのモデルの描画 | Object3d |
| 一つのモデルのGPU Constant Buffer | Object3dGpuData |
| モデルを読んでObject3dを作る | Object3dFactory |
| SceneのCamera・LightをObject3dへ渡して更新する | Object3dRenderContext |
| Scene描画後のPostEffect・SwapChain・ImGui出力 | SceneRenderPipeline |
| DirectX起動、画面サイズ変更、描画先Resourceの管理 | DirectXCommon |
| DirectXの内部起動手順 | CreateDevice → CreateCommandObjects → CreateSwapChain → CreateDepthStencilResource |
| Game ViewのGPU読み戻しとCapture用Readback Slot | DirectXCommonCapture |
| Scene・PostEffect・SwapChainの描画先切替とPresent | DirectXCommonRenderPass |
| Shader・Descriptor・Texture/Buffer Resourceの作成と転送 | DirectXCommonResources |
| Particle Groupの生成、通常Emit、更新、GPU描画 | ParticleManager |
| 全画面PostEffectのPipeline・定数Buffer・効果設定 | PostEffect |
| 全Sprite共通のRoot Signature・Graphics Pipeline | SpriteCommon |
| 一枚のSpriteの頂点・定数Buffer、位置・色・画像の設定 | Sprite |
| Hit・Ring・Lightなど既成演出の粒子発生 | ParticleManagerEffects |
| Compute Shaderで動かす粒子のバッファ・Emitter・描画 | GPUParticle |
| 頂点・材質のGPU Resource作成と通常・Skinning描画 | Model |
| Skeleton構築、Animation読込、Keyframe補間と適用 | ModelAnimation |
| SkinClusterのGPU Resource、Compute Skinning、骨ありモデル描画 | ModelSkinning |
| 通常3DモデルのRootSignature・Graphics Pipeline | Object3dCommon |
| 鏡用・Skinning用・Skybox用の専用Pipeline | Object3dCommonMirror / Object3dCommonSkinning / Object3dCommonSkybox |
| 一つのSkyBoxの頂点・Index・行列・Material Buffer | SkyBox |
| 球・箱の当たり判定を持つ | SphereCollider / ObbCollider |
| Debug画面の自動確認用BMP・一枚AVI保存 | CaptureManager |
| スクリーンショット・動画・リプレイの保存 | CaptureManager |
| AVI・MP4の保存と動画エンコーダー | CaptureManagerVideo |
| 直近30秒のリプレイ圧縮・保存 | CaptureManagerReplay |
| CaptureManagerの自動確認と結果ログ | CaptureManagerSmoke |
| Game View上へCollider・Laser・移動経路を重ねて表示 | ImGuiManagerGameViewDebug |
| Stage1の照明・鏡・Light Puzzleの編集UI | ImGuiManagerStagePuzzle |
| Stage1のJSON配置・Event Camera・Camera Areaを編集するInspector UI | ImGuiManagerStageLevelEditor |
| Sprite・Model・Particle・Cameraの共通Inspector UI | ImGuiManagerInspector |
| Debug画面の歩行Animation・手持ちWeapon・足跡Particle | DebugAnimationPreview |
| Debug画面のUI自動確認 | DebugUiSmoke |
| Debug画面の自動確認開始・進行 | DebugSceneAutomation |
| Debug画面のECS Inspector | DebugEcsInspector |
| Debug画面のParticle・Effect・Camera・ECSタブ | DebugInspectorTabs |
| Debug画面のresources一覧・Model Shelf状態 | DebugModelShelf |
| Debug画面のInspector・Shelf・Edit View・Collider表示の組み立て | DebugSceneEditor |
| Debug画面の3D・2D Edit View | DebugEditViewport |
| Debug画面のPreview・Drop案内表示 | DebugEditOverlay |
| Debug画面のモデル・Texture生成と一括削除 | DebugSceneContent |
| Debug画面の通常描画・Preview描画・PostEffect出力 | DebugSceneRenderer |
| Debug画面のECS Entity登録・同期・Inspector選択 | DebugEntityRegistry |
| Debug画面の3Dモデル・Sprite選択番号とInspector自動選択 | DebugSceneSelection |
| Debug画面のscene.json読込・Hot Reload・JSONモデル差し替え | DebugLevelRuntime |
| Debug Game ViewのMouse Camera操作 | DebugGameViewCameraController |
| Debug画面のDrop座標から3D・2D配置座標への変換 | DebugViewportPlacement |
| Debug画面のCollider可視化 | DebugCollisionOverlay |
| Debug画面のモデル・Textureプレビュー | DebugAssetPreview |
| Stage1の鏡・Light Puzzle調整UI | StagePuzzleDebugUi |
| Stage1のCollider・Event・Camera確認表示 | StagePuzzleDebugUi |
| Stage1自動確認の結果収集・ログ出力 | Stage1GameplaySmoke |
| Title画面のModel Shelf・Inspector・Edit View | TitleEditor |
| Titleのモデル・Spriteの生成・配置・所有・追加分の解放 | TitleObjectManager |
| Stage JSONの3D選択・ギズモ編集 | StageEditViewport |
| Stage JSONのモデル・Event・Camera Area追加／削除 | StageLevelEditor |
| Enemyを生成・一覧管理する | EnemyManager |

## Particle Groupの画像と所有順

`DebugScene::InitializeSceneResources()`は`DebugParticleEffects::InitializeResources()`を呼び、Debug用の画像を先読みしてから各Particle Groupの生成を`ParticleManager`へ依頼します。
`ParticleManager::CreateParticleGroup()`、`CreateRingParticleGroup()`、`CreateCylinderParticleGroup()`は、`PrepareGroupResources()`で画像とSRVの空きを確認し、新しいBuffer・Map・SRVまで完成してからグループを登録します。失敗した画像名や未完成のGPU領域を描画一覧へ残さないため、後の`ParticleManager::Draw()`が未登録資源を取得しません。同じ名前を作り直す時も、準備失敗なら古いグループは残ります。
Debugの時間再生Smokeは、実素材を消さずに存在しない検証用パスを渡し、この失敗経路を確認します。成功ログの`missingParticleTexture=rejected+originalPreserved`は登録拒否と既存Group保持の結果であり、全画像欠損時の画面表示を保証するものではありません。
GPUで更新する足跡粒子は別の`GPUParticle`が担当します。`DebugParticleEffects::InitializeResources()`が従来の三番目の画像読込時点で`GPUParticle::PrepareTexture()`を呼び、`GPUParticle::Draw()`は成功時だけ固定画像のSRVを使います。TextureとSRVの実体は`TextureManager`が所有し、`GPUParticle`は画像の指定先と準備成否だけを保持します。
`GPUParticle::Initialize()`は五つの計算用Buffer → 七つのSRV/UAV → Compute用Pipeline → 描画用Pipeline → 描画・制御Buffer → GPU上の粒子初期化の順です。各生成・Mapの失敗を確認し、最初の失敗はFrameworkへ伝えてScene開始を止めます。途中で取得したSRV/UAVとBufferは`GPUParticle::Finalize()`が解放します。成功時のShader・頂点・描画設定と順番は変えていません。
`ParticleManager`側の順番は「画像準備 → グループ生成 → `Emit`で粒子追加 → `Update`でGPU用データ更新 → `Draw`で画像を使って描画」です。GPU足跡粒子は`GPUParticle::Update()`がCompute Shaderで更新し、その後に`Draw()`します。粒子の形や色は従来の各設定を調整し、画像の読込失敗を見た目の代替画像で隠しません。

`PostEffect`は自身のRoot Signature・効果別Pipeline・三つの定数Bufferをprivateで所有し、SceneやImGuiは公開された効果設定関数だけを呼びます。初期化は「Root Signature → Pipeline → BufferとMap → マスク画像二枚」の順で、失敗時はFrameworkがScene開始を止めます。`Framework::Finalize()`はSceneの終了後、TextureManagerの終了前に`PostEffect::Finalize()`を呼び、借りたSRV管理参照と自分のGPU資源を外します。マスク画像はTextureManagerが所有します。

2D描画の`SpriteCommon`は全Sprite共通のRoot SignatureとGraphics Pipelineを所有し、個々の頂点・定数Buffer、位置・色・画像は`Sprite`がprivateで所有します。Sceneは`SpriteCommon::Initialize()`の成功を確認してからSpriteを作ります。`Sprite::Initialize()`は自身の四つのBuffer生成とMapの成否を調べ、完成した時だけ`true`を返します。失敗時は途中まで作った自身のGPU資源を外し、SceneやManagerはそのSpriteを描画一覧へ登録しません。`Sprite::SetTexture()`は画像の読込・登録が失敗した時に`false`を返し、既存Spriteの画像設定を保ちます。Loading → Title → Stage1やDebugへ移る際も各Sceneの開始時に共通設定を作り直し、SceneManagerは切替前にGPUの完了を待ちます。`DirectXCommon::CreateBufferResource()`は生成失敗で空を返し、各所有者が使用前に確認します。GPUメモリ不足やMap失敗を実機で強制した確認はまだありません。
3D背景は`Object3dFactory::CreateSkyBox()`がDDSを読み込み、`Engine::SkyBox::Initialize()`に四つのBufferとMapを準備させてからSceneへ渡します。途中で失敗したSkyBoxはSceneへ登録しません。DDS画像の実体はTextureManager、頂点・Index・行列・MaterialのGPU Bufferは`Engine::SkyBox`自身が所有します。Titleの3D準備、Stage1、Debugは同じFactoryを使い、元のDDS・頂点・描画順は変えません。
共通の`ParticleManager::Initialize()`はRoot Signature → Graphics Pipeline → 標準の板頂点 → Material Bufferの順で準備します。各段階で失敗が分かったら例外を`Framework`へ伝え、次の資源とSceneを開始しません。`Framework::Finalize()`は`ParticleManager::Finalize()`を呼び、GroupのSRVを先に返してから、途中まで作成した共通GPU資源も解放します。GPUメモリ不足・Map失敗を実機で強制した確認はまだありません。
