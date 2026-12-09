#pragma once

#include "Laser.h"
#include "MyMath.h"
#include <functional>
#include <memory>
#include <vector>

class CarryableMirror;
class FixedMirror;
namespace Engine { class Object3dCommon; }
namespace Engine { class Camera; }
class Player;
class StageHazardLights;
class StageLightPuzzle;
class StagePauseOverlay;

// Stage1の鏡・Laser・Cameraを、環境変数指定時だけ自動確認するDebug用部品です。
class Stage1GameplaySmoke
{
public:
	// 自動確認の開始時に必要な、本編が所有するオブジェクトと固定設定です。
	struct InitializeContext
	{
		Player* player = nullptr;
		CarryableMirror* carryableMirror = nullptr;
		const std::vector<std::unique_ptr<FixedMirror>>* fixedMirrors = nullptr;
		FixedMirror* mirrorFloor = nullptr;
		float largeMirrorBaseYaw = 0.0f;
		float largeMirrorTargetYawOffset = 0.0f;
		// EnemyManagerがEnemyを生成する時に使う共通3D描画設定です。所有しません。
		Engine::Object3dCommon* object3dCommon = nullptr;
		// 本編と同じ鏡・遮蔽物を使う、危険Lightの反射経路です。
		std::function<std::vector<LaserSegment>(const std::vector<LaserSegment>&)> reflectHazardSegments;
		const StageHazardLights* hazardLights = nullptr;
		const StageLightPuzzle* lightPuzzle = nullptr;
		StagePauseOverlay* pauseOverlay = nullptr;
		// 実Sceneを切り替えず、Pause状態の遷移と更新順を確認します。
		std::function<bool()> verifyPauseTransitions;
		// 実際のStage床と壁を使った携帯鏡の救済操作です。
		std::function<bool()> verifyMirrorRecovery;
		// 反射線が消えた後も同じ危険Lightを注目する本編処理を確認します。
		std::function<bool()> verifyHazardFocusFallback;
	};

	// 毎フレーム変わる本編の値だけを、自動確認へ渡します。
	struct UpdateContext
	{
		const StageHazardLights* hazardLights = nullptr;
		// Stage1がPlayerへ渡す障害物一覧です。持てるMirrorが床にある時だけ含まれます。
		const std::vector<MyMath::OBB>* solidObbs = nullptr;
		bool isDoorSwitchReceivingLight = false;
		float doorOpenAmount = 0.0f;
		const StageLightPuzzle* lightPuzzle = nullptr;
	};

	// 環境変数が有効な時だけ、鏡・Laser・Cameraの確認を準備します。
	void Initialize(const InitializeContext& context);
	// 一フレーム分の本編結果を記録し、終了時にログへ出力します。
	void Update(const UpdateContext& context, float deltaTime);
	// 自動確認が有効ならtrueを返し、Stage1の操作入力を切り替えるために使います。
	bool IsEnabled() const;

private:
	// 本編に影響しない契約確認を、Collider・生成管理・鏡・Cameraの順に実行します。
	void VerifyColliderAndEditorContracts(Engine::Object3dCommon* object3dCommon);
	void VerifyEnemyManagerOwnership(Engine::Object3dCommon* object3dCommon);
	Vector3 VerifyCarryMirrorControls(const InitializeContext& context);
	void VerifyFixedMirrorAndDoor(const std::vector<std::unique_ptr<FixedMirror>>& fixedMirrors);
	void VerifyLaserBlockingAndDrop(const Vector3& mirrorPosition);
	// 同名登録・別名共有・解除時の選択を、Camera操作とは別に確認します。
	void VerifyCameraRegistration(Engine::Camera& testCamera);
	void VerifyCameraControls();
	// 毎フレームの描画・接地・Light Puzzle結果を、後続の操作検証より先に記録します。
	void ObserveFrame(const UpdateContext& context, float deltaTime);
	// 置いた鏡の衝突登録と、Playerの向きへの追従を順に確認します。
	void VerifyDroppedMirrorAndFacing(const UpdateContext& context);
	// 接地後にPlayerを床外へ一度だけ移し、落下したかを確認します。
	void VerifyFallProbe();
	// 成功または時間切れになった時だけ、判定結果をログに残して終了します。
	void FinishWhenReady();

	// 自動確認が使う本編オブジェクトへの非所有ポインタです。
	Player* player_ = nullptr;
	CarryableMirror* carryableMirror_ = nullptr;
	const std::vector<std::unique_ptr<FixedMirror>>* fixedMirrors_ = nullptr;
	FixedMirror* mirrorFloor_ = nullptr;
	// 独立した反射試験に使う仮の光線で、Stage内の専用ライトは生成しません。
	Vector3 laserOrigin_{ 0.0f, 2.0f, 7.5f };
	Vector3 laserDirection_{ 0.0f, -0.85f, -1.2f };
	float laserCollisionRadius_ = 0.06f;
	float largeMirrorBaseYaw_ = 0.0f;
	float largeMirrorTargetYawOffset_ = 0.0f;

	// ---------- 自動確認用テストの途中結果 ----------

	// trueの時だけ、環境変数で指定した自動確認を実行します。
	bool gameplaySmokeEnabled_ = false;
	// 球Collider同士を一行で判定する共通APIの結果を記録します。
	bool gameplaySmokeSphereColliderApi_ = false;
	// 通常・鏡構えの移動とジャンプ、および空中での再ジャンプを確認します。
	bool gameplaySmokePlayerMovementStates_ = false;
	// StageのOBB一覧が無効・Trigger Colliderを壁として収集しないか記録します。
	bool gameplaySmokeStageMapColliderFlags_ = false;
	// タグ検索がモデルのTransformだけを返し、存在しない場合を区別できるか記録します。
	bool gameplaySmokeStageMapTransformLookup_ = false;
	// 独立Playerで、接触回数・一秒の上昇・復帰後の状態がそろうか記録します。
	bool gameplaySmokeLightDeathState_ = false;
	bool gameplaySmokeHpAndHint_ = false;
	// クリア記録の保存・再読込・破損保護を検証します。
	bool gameplaySmokeStageProgress_ = false;
	bool gameplaySmokePauseTransitions_ = false;
	bool gameplaySmokeMirrorRecovery_ = false;
	bool gameplaySmokeHazardFocusFallback_ = false;
	// 横Lightの往復と下Lightの点灯・予告が所定の時刻に切り替わるか記録します。
	bool gameplaySmokeHazardTiming_ = false;
	// 各Lightが両SwitchとPlayerへ届き、予告だけではSwitchを動かさないか記録します。
	bool gameplaySmokeAllLightSwitches_ = false;
	// JSONの二本の固定Lightが、Stage本編で指定した始点から更新されたかを記録します。
	bool gameplaySmokeStaticLightsLoaded_ = false;
	// 最奥の固定Lightが鏡に当たり、反射線分を作ったか記録します。
	bool gameplaySmokeStaticMirrorReflection_ = false;
	// 手持ち鏡でのみ最奥のSwitchへ光を導けるか記録します。
	bool gameplaySmokeHandheldSwitchPath_ = false;
	bool gameplaySmokeSwitchInitiallyUnlit_ = false;
	bool gameplaySmokeOrbitCenterApplied_ = false;
	// 不正な鏡編集データで既存Mirrorが途中まで変更されないか記録します。
	bool gameplaySmokeMirrorEditAtomicity_ = false;
	// Editorの再構築失敗でJSONデータと選択が元へ戻るか記録します。
	bool gameplaySmokeStageEditorRollback_ = false;
	// 追加モデルの改名・BOX判定反映・不正対象の拒否を記録します。
	bool gameplaySmokeStageEditorModelMetadata_ = false;
	// 追加した回転BOXで独立Playerが着地・壁停止し、離れた時は衝突しないか記録します。
	bool gameplaySmokeStageEditorPlayerCollision_ = false;
	// 入れ子の固定鏡だけを編集用JSONへ同期し、二枚目を変えないか記録します。
	bool gameplaySmokeStageEditorMirrorSync_ = false;
	// Stageの読込・反映失敗で現在のマップデータと監視先を保つか記録します。
	bool gameplaySmokeStageMapRepositoryRollback_ = false;
	// EnemyManagerが複数Enemyを生成し、所有・解放できるかを記録します。
	bool gameplaySmokeEnemyManagerSpawn_ = false;
	// Playerが一度でも床へ着地したかを記録します。
	bool gameplaySmokeSawGrounded_ = false;
	// Playerが床の外へ出たかを記録します。
	bool gameplaySmokeLeftFloor_ = false;
	// Playerが床から落下できたかを記録します。
	bool gameplaySmokeFell_ = false;
	// 携帯MirrorをEキー操作で拾えたかを記録します。
	bool gameplaySmokePickedUpMirror_ = false;
	// 携帯MirrorをEキー操作で置けたかを記録します。
	bool gameplaySmokeDroppedMirror_ = false;
	// 横持ちからEで置いても縦向きになり、同じ場所から拾えるか記録します。
	bool gameplaySmokeDroppedHorizontalMirrorPreserved_ = false;
	// 死亡復帰で携帯鏡の所持状態・反射面・ColliderがJSON開始位置へ戻るか記録します。
	bool gameplaySmokeMirrorRespawn_ = false;
	// 床へ置いた携帯Mirrorが、Stage1のPlayer用障害物一覧に含まれたかを記録します。
	bool gameplaySmokeDroppedMirrorIsSolid_ = false;
	// 携帯MirrorがLaserを反射したかを記録します。
	bool gameplaySmokeCarryMirrorReflectedLaser_ = false;
	// 携帯Mirrorの裏面がLaserを反射しないかを記録します。
	bool gameplaySmokeCarryMirrorBackfaceIgnored_ = false;
	// Playerが横を向いた時、携帯Mirrorの位置と反射面も同じ向きへ追従するかを記録します。
	bool gameplaySmokeCarryMirrorFollowsPlayerFacing_ = false;
	bool gameplaySmokeVerticalGuardMirror_ = false;
	// Stage1からPlayerの向きを渡した後も、携帯Mirrorが横向きへ追従するかを記録します。
	bool gameplaySmokeStageMirrorFollowsPlayerFacing_ = false;
	// Stage1経由の追従確認で、鏡を一時的に持ち上げたかを記録します。
	bool gameplaySmokeStageMirrorProbeStarted_ = false;
	// Stage1経由の追従確認を終え、鏡を元の床位置へ戻したかを記録します。
	bool gameplaySmokeStageMirrorProbeFinished_ = false;
	// Stage1経由の追従確認後に戻す、床に置いた鏡の位置です。
	Vector3 gameplaySmokeStageMirrorDropPosition_{};
	// 水平に持つMirrorの操作が正しく切り替わるかを記録します。
	bool gameplaySmokeCarryMirrorHorizontalControl_ = false;
	// 傾けた水平MirrorがLaserの進行方向を変えるかを記録します。
	bool gameplaySmokeCarryMirrorTiltRedirectsLaser_ = false;
	// 持っているMirrorがPlayerへ届くLaserを遮るかを記録します。
	bool gameplaySmokeCarriedMirrorBlocksPlayer_ = false;
	// LaserがPlayerに当たる判定を記録します。
	bool gameplaySmokeLaserHitsPlayer_ = false;
	// 固定MirrorがPlayerの移動を止めるかを記録します。
	bool gameplaySmokeMirrorBlocksPlayer_ = false;
	// 固定Mirrorが反射Textureを更新できたかを記録します。
	bool gameplaySmokeFixedMirrorReflection_ = false;
	// 鏡床がLaserを反射できたかを記録します。
	bool gameplaySmokeMirrorFloorReflectsLaser_ = false;
	// 本編の床・壁を含む遮蔽経路でも、床上の鏡で実際に反射するか記録します。
	bool gameplaySmokeMirrorFloorActualBlocking_ = false;
	// 鏡床が反射Textureを更新できたかを記録します。
	bool gameplaySmokeMirrorFloorReflection_ = false;
	// 危険LightがMirrorで反射したかを記録します。
	bool gameplaySmokeHazardLightReflection_ = false;
	// 鏡へ向けた検証用線分が、本編の危険Light反射経路で反射するかを記録します。
	bool gameplaySmokeHazardReflectionRoute_ = false;
	// Doorが初期状態で閉じているかを記録します。
	bool gameplaySmokeDoorStartsClosed_ = false;
	// Door用Laserが斜めに反射できたかを記録します。
	bool gameplaySmokeDoorDiagonalReflection_ = false;
	// 同名Cameraの再登録と解除後に、Managerが古いポインタを保持しないか記録します。
	bool gameplaySmokeCameraRegistrationReplacement_ = false;
	// 矢印キーによるCamera段階操作を記録します。
	bool gameplaySmokeCameraSteps_ = false;
	// 死亡復帰でCameraの距離・周回角度・追従中心が初期値へ戻るか記録します。
	bool gameplaySmokeCameraRespawn_ = false;
	// 壁側へCameraを回せないことを記録します。
	bool gameplaySmokeCameraWallBlock_ = false;
	// 縦構え中は後方の壁を避け、解除後にCamera距離が戻ることを記録します。
	bool gameplaySmokeGuardCamera_ = false;
	// 壁越しシルエットを使う設定では、壁があってもCamera距離を維持することを記録します。
	bool gameplaySmokeCameraKeepsDistanceBehindWall_ = false;
	// Cameraの回転が一瞬で移動せず補間されるかを記録します。
	bool gameplaySmokeCameraSmooth_ = false;
	// PlayerがCamera側へ動いた時に追従できるかを記録します。
	bool gameplaySmokeCameraBacktracks_ = false;
	// 外壁際で上からPlayerを見られ、壁を離れると元の角度へ戻るかを記録します。
	bool gameplaySmokeCameraRisesNearWall_ = false;
	// 自動確認を開始してからの経過時間です。
	float gameplaySmokeElapsedTime_ = 0.0f;
	// 自動確認開始時のPlayerの高さです。
	float gameplaySmokeStartY_ = 0.0f;
	// ステージ形状に依存しない落下確認へ使う、開始位置です。
	Vector3 gameplaySmokeStartPosition_{};
	// 床の外に置く落下確認を一度だけ実行したかを記録します。
	bool gameplaySmokeStartedFallProbe_ = false;
	// 自動確認でUpdateしたフレーム数です。
	int gameplaySmokeFrame_ = 0;
};
