#include "Stage.h"

#include "Camera.h"
#include "CameraController.h"
#include "Audio.h"
#include "CarryableMirror.h"
#include "DirectXCommon.h"
#include "Collision.h"
#include "FixedMirror.h"
#include "Input.h"
#include "ImGuiManager.h"
#include "LevelLoader.h"
#include "Logger.h"
#include "Object3dCommon.h"
#include "Object3dFactory.h"
#include "ParticleManager.h"
#include "Player.h"
#include "PostEffect.h"
#include "SceneRenderPipeline.h"
#include "SceneManager.h"
#include "SkyBox.h"
#include "SpriteCommon.h"
#include "Sprite.h"
#include "SrvManager.h"
#include "StageMapObjectIndex.h"
#include "StageMapChipFactory.h"
#include "StageGimmickFactory.h"
#include "StageMirrorFactory.h"
#include "render/StageReflectionRenderer.h"
#include "render/StageContactShadowRenderer.h"
#include "render/StagePlayerGlow.h"
#include "render/StageRenderContext.h"
#include "render/StageSceneRenderer.h"
#include "StagePauseOverlay.h"
#include "../gameOver/GameOverScene.h"
#include "../StageProgress.h"
#include "debug/StagePuzzleDebugUi.h"
#include <algorithm>
#include <cmath>
#include <dinput.h>
#include <functional>
#include <numbers>
#include <Windows.h>

using namespace MyMath;

// 実入力とScene切替の予約を借り、状態ごとの判断を同じ条件で確認できるようにします。
struct StagePauseInput
{
	bool active = false;
	bool tabPressed = false;
	bool confirmPressed = false;
	int selection = 0;
	std::function<bool()> restart;
	std::function<bool()> requestStageSelect;
};

// Stageは現在の状態へ入力を委譲し、各状態が次の状態と更新停止を決めます。
class StagePauseMode
{
public:
	virtual ~StagePauseMode() = default;
	virtual const StagePauseMode& Update(const StagePauseInput& input, bool& stopGameplay) const = 0;
	virtual bool IsPlaying() const { return false; }
};

namespace
{
	const StagePauseMode& GetPlayingMode();
	const StagePauseMode& GetPausedMode();
	const StagePauseMode& GetLeavingMode();

	class StagePlayingMode final : public StagePauseMode
	{
	public:
		// Tabを押したフレームから本編更新を止めてPauseへ移ります。
		const StagePauseMode& Update(const StagePauseInput& input, bool& stopGameplay) const override
		{
			if (input.active && input.tabPressed) {
				stopGameplay = true;
				return GetPausedMode();
			}
			stopGameplay = false;
			return *this;
		}
		bool IsPlaying() const override { return true; }
	};

	class StagePausedMode final : public StagePauseMode
	{
	public:
		// Spaceで選択した操作だけを実行し、失敗した場合は停止を維持します。
		const StagePauseMode& Update(const StagePauseInput& input, bool& stopGameplay) const override
		{
			stopGameplay = true;
			if (!input.active) { return *this; }
			// Tabでも再開し、そのフレームは従来どおり本編更新を待ちます。
			if (input.tabPressed) { return GetPlayingMode(); }
			if (!input.confirmPressed) { return *this; }
			if (input.selection == 0) { return GetPlayingMode(); }
			if (input.selection == 1) {
				return input.restart && input.restart() ? GetPlayingMode() : *this;
			}
			return input.requestStageSelect && input.requestStageSelect()
				? GetLeavingMode() : *this;
		}
	};

	class StageLeavingMode final : public StagePauseMode
	{
	public:
		// フェードとScene切替が完了するまで本編を再開しません。
		const StagePauseMode& Update(const StagePauseInput&, bool& stopGameplay) const override
		{
			stopGameplay = true;
			return *this;
		}
	};

	const StagePauseMode& GetPlayingMode() { static const StagePlayingMode mode; return mode; }
	const StagePauseMode& GetPausedMode() { static const StagePausedMode mode; return mode; }
	const StagePauseMode& GetLeavingMode() { static const StageLeavingMode mode; return mode; }

	// 開始・死亡・Goal演出中はPauseを受け付けません。
	bool AllowsPause(int hp, bool deathPlaying, bool goalPlaying, bool startPlaying)
	{
		return hp > 0 && !deathPlaying && !goalPlaying && !startPlaying;
	}

	// Pauseの選択と遷移失敗時の停止を、Sceneを切り替えずに確認します。
	bool CheckPauseModeTransitions()
	{
		// 各演出の条件を個別に変え、禁止が漏れないことを確認します。
		if (!AllowsPause(1, false, false, false) ||
			AllowsPause(0, false, false, false) ||
			AllowsPause(1, true, false, false) ||
			AllowsPause(1, false, true, false) ||
			AllowsPause(1, false, false, true)) { return false; }
		const StagePauseMode* mode = &GetPlayingMode();
		bool stopped = false;
		StagePauseInput input{};
		input.active = true;
		input.tabPressed = true;
		mode = &mode->Update(input, stopped);
		if (mode != &GetPausedMode() || !stopped) { return false; }
		// ポーズ中のTabでも再開し、解除フレームは更新しないことを確認します。
		mode = &mode->Update(input, stopped);
		if (mode != &GetPlayingMode() || !stopped) { return false; }
		mode = &mode->Update(input, stopped);
		if (mode != &GetPausedMode() || !stopped) { return false; }
		input.tabPressed = false;
		input.confirmPressed = true;
		input.selection = 1;
		input.restart = []() { return false; };
		mode = &mode->Update(input, stopped);
		if (mode != &GetPausedMode() || !stopped) { return false; }
		input.restart = []() { return true; };
		mode = &mode->Update(input, stopped);
		if (mode != &GetPlayingMode() || !stopped) { return false; }
		input.confirmPressed = false;
		input.tabPressed = true;
		mode = &mode->Update(input, stopped);
		if (mode != &GetPausedMode() || !stopped) { return false; }
		input.tabPressed = false;
		input.selection = 2;
		input.confirmPressed = true;
		input.requestStageSelect = []() { return true; };
		mode = &mode->Update(input, stopped);
		return mode == &GetLeavingMode() && stopped;
	}

	constexpr const char* kCarryMirrorParticleGroup = "StageCarryMirrorSparkle";
	constexpr const char* kSecondMirrorParticleGroup = "StageSecondMirrorRing";
	constexpr const char* kCarryMirrorParticleTexture = "Resources/debug/circle2.png";
	constexpr const char* kSkyBoxTexturePath = "Resources/backGround/skybox-night-cube.dds";
	constexpr const char* kGoalTag = "Goal";
	// CSVの一マスを、ゲーム内でも1x1x1のブロックとして配置します。
	constexpr float kStageMapChipCellSize = 1.0f;
	// P0が従来と同じX=24、Z=35になるよう、CSV左上の座標を決めます。
	const Vector3 kStageMapChipOrigin{ 22.0f, 0.0f, 33.0f };
	// 高さ1.0のブロック上面をY=-2.0へ揃える中心高さです。
	constexpr float kStageMapChipFloorY = -2.5f;
	// 半径1.14のCollider中心をモデル原点より0.32上げ、Y=-2.0の床へ接地させます。
	constexpr float kStageMapChipPlayerY = -1.18f;
	// JSONに携帯鏡がないStageではFactoryと同じ開始位置を使います。
	const Vector3 kDefaultCarryableMirrorPosition{ -2.5f, -0.8f, 4.5f };
}

// Stage番号と本編のPause案内を準備します。
Stage::Stage(int initialStageId)
	: stageMapRepository_(initialStageId)
{
	stagePauseOverlay_ = std::make_unique<StagePauseOverlay>();
}

// 共通Stageが所有するPlayer・Mirror・Rendererを、完全な型を知る場所で破棄します。
Stage::~Stage() = default;

// 3Dの必須部品と使用する画面の案内を順にそろえ、欠けたStageを描画へ進めません。
// 読込に失敗した時も選択中のStage番号をログに残し、別Stageの失敗をStage1と取り違えないようにします。
void Stage::Initialize()
{
	const std::string stageLogPrefix = "Stage " + std::to_string(GetStageId()) + " initialization failed: ";
	isStageReady_ = false;
	// 新しいStageへ前回の注目・構え状態を持ち越しません。
	focusedHazardType_ = -1;
	wasFocusMirrorCarried_ = false;
	wasVerticalGuard_ = false;
	waitForVerticalGuardRelease_ = false;
	pauseState_ = &GetPlayingMode();
	mirrorWarpHoldSeconds_ = 0.0f;
	mirrorWarpHoldEligible_ = false;
	playerInvulnerabilityRemaining_ = 0.0f;
	isPlayerBlinkHidden_ = false;
	blinkDuringPlayerInvulnerability_ = false;
	lightDeath_.Reset();
	stageGoal_.ClearGoal();
	isLeavingForGameOver_ = false;
	isLeavingForClear_ = false;
	if (!InitializeRenderSystems()) {
		Logger::Log(stageLogPrefix + "light puzzle renderer could not be prepared.");
		PostQuitMessage(1);
		return;
	}
	// BGMの再生役だけを準備し、音声ファイルの読込はStage1画面の表示後まで遅らせます。
	stageBgm_.Initialize(Engine::Audio::GetInstance());
	stageLighting_.InitializeDefaults();
	if (!InitializeStageGimmicks()) {
		Logger::Log(stageLogPrefix + "required stage gimmick model, texture or light renderer could not be prepared.");
		PostQuitMessage(1);
		return;
	}
	// JSONが読めない時に予備座標の鏡を表示しないよう、Stage開始をここで止めます。
	if (!InitializeStageMap()) {
		Logger::Log(stageLogPrefix + "stage map could not be loaded.");
		PostQuitMessage(1);
		return;
	}
	//playerとCameraを作るのに失敗したら、壊れたstageを開始しない
	if (!InitializePlayerAndCamera()) {
		Logger::Log(stageLogPrefix + "player or camera could not be prepared.");
		PostQuitMessage(1);
		return;
	}
	// 完成したCameraを使う夜空を一度だけ生成します。
	skyBox_ = Engine::Object3dFactory::CreateSkyBox(
		Engine::DirectXCommon::GetInstance(), cameraManager_->GetActiveCamera(), kSkyBoxTexturePath);
	if (!skyBox_) {
		Logger::Log(stageLogPrefix + "SkyBox texture could not be loaded: " + kSkyBoxTexturePath);
		PostQuitMessage(1);
		return;
	}
	contactShadows_ = std::make_unique<StageContactShadowRenderer>();
	if (!contactShadows_->Initialize(object3dCommon_)) {
		Logger::Log(stageLogPrefix + "contact shadow plane or circle texture could not be prepared.");
		PostQuitMessage(1);
		return;
	}
	// Player周囲の光を作ります。
	playerGlow_ = std::make_unique<StagePlayerGlow>();
	if (!playerGlow_->Initialize(Engine::DirectXCommon::GetInstance())) {
		Logger::Log(stageLogPrefix + "player glow renderer could not be prepared.");
		PostQuitMessage(1);
		return;
	}

	if (!Engine::ParticleManager::GetInstance()->CreateParticleGroup(kCarryMirrorParticleGroup, kCarryMirrorParticleTexture) ||
		!Engine::ParticleManager::GetInstance()->CreateRingParticleGroup(kSecondMirrorParticleGroup, "Resources/debug/white.png")) {
		Logger::Log(stageLogPrefix + "carry mirror sparkle group could not be prepared.");
		PostQuitMessage(1);
		return;
	}
	// 二枚目の輪はCameraを向け、横から見ても形が分かるようにします。
	Engine::ParticleManager::GetInstance()->SetBillboardEnabled(kSecondMirrorParticleGroup, true);

	if (stagePauseOverlay_ &&
		!stagePauseOverlay_->Initialize(Engine::SpriteCommon::GetInstance(), Engine::DirectXCommon::GetInstance())) {
		Logger::Log(stageLogPrefix + "HP or pause Sprite pipeline or texture could not be prepared.");
		PostQuitMessage(1);
		return;
	}
	InitializeGameplaySmoke();
	isStageReady_ = true;
}

// Lightを先に準備し、描けない場合はCamera・Objectを作らず起動を止めます。
bool Stage::InitializeRenderSystems()
{
	Engine::DirectXCommon* dxCommon = Engine::DirectXCommon::GetInstance();
	if (!lightPuzzle_.Initialize(dxCommon)) {
		return false;
	}
	PostEffect::GetInstance()->SetGrayscale(false);
	PostEffect::GetInstance()->SetSepia(false);

	// Playerが部屋を見る通常Cameraを、まず作成します。
	InitializeMainCamera(cameraManager_, mainCamera_, { 0.0f, 1.0f, -12.0f });
	// Goal粒子が本編のCamera行列を使えるよう、Camera完成後に非所有ポインタだけ渡します。
	Engine::ParticleManager::GetInstance()->SetCameraManager(cameraManager_.get());
	object3dCommon_ = Engine::Object3dCommon::GetInstance();
	object3dCommon_->Initialize(dxCommon);
	object3dCommon_->SetDefaultCamera(cameraManager_->GetActiveCamera());
	sceneObjects_.Initialize(object3dCommon_);
	return true;
}

// Factoryへ従来の順番で生成を依頼し、描画に必要な部品がそろったか確認します。
bool Stage::InitializeStageGimmicks()
{
	const StageLightPuzzle::Settings& puzzleSettings = lightPuzzle_.GetSettings();
	Engine::DirectXCommon* dxCommon = Engine::DirectXCommon::GetInstance();

	// 床はJSON読込後に配置を上書きするため、ここでは読込失敗時用の初期値を置きます。
	floor_ = StageGimmickFactory::CreateFloor(sceneObjects_);
	if (!floor_) {
		return false;
	}

	// 実際の配置は後でstage1.jsonから反映します。Factoryは所持状態へ切り替えません。
	carryableMirror_ = StageMirrorFactory::CreateCarryableMirror(
		object3dCommon_,
		// 以前から携帯Mirrorに使っていた白い板Modelを使います。
		"debug/plane.obj",
		kDefaultCarryableMirrorPosition,
		3.6f,
		3.6f);
	if (!carryableMirror_) {
		// 持てるMirrorが作れないStageは、見えないまま続行させません。
		return false;
	}

	// 鏡床は従来通り任意の部品です。生成失敗ならnullptrのまま、ほかの部品を準備します。
	mirrorFloor_ = StageMirrorFactory::CreateMirrorFloor(
		object3dCommon_,
		"debug/plane.obj",
		mirrorFloorPosition_,
		mirrorFloorWidth_,
		mirrorFloorHeight_);

	// 危険Lightの色・太さ・描画用Rendererは、軌道と同じギミック部品が所有します。
	if (!hazardLights_.Initialize(dxCommon, object3dCommon_)) {
		return false;
	}
	// Goalの光柱と白画面は専用部品へ生成を任せ、初期化失敗を描画成功として扱いません。
	if (!stageGoal_.Initialize(dxCommon, Engine::SpriteCommon::GetInstance())) {
		return false;
	}

	// SwitchとDoorは危険LightのRenderer準備後に生成する順序を変えません。
	StageGimmickFactory::SwitchesAndDoor puzzleObjects;
	if (!StageGimmickFactory::CreateSwitchesAndDoor(sceneObjects_, puzzleSettings, puzzleObjects)) {
		return false;
	}
	chargeSwitch_ = puzzleObjects.chargeSwitch;
	doorSwitch_ = puzzleObjects.doorSwitch;
	lightDoor_ = puzzleObjects.lightDoor;
	return true;
}

// Stage1用JSONとCSVを読み、ColliderとHot Reload監視を開始します。
bool Stage::InitializeStageMap()
{
	if (!LoadStage(stageMapRepository_.GetStageId(), false)) {
		return false;
	}
	// 最初のPlayer更新より前に、閉じたDoorのColliderとLaser経路を作ります。
	UpdateLightPuzzle(0.0f);
	RebuildCollisionWorld();
	return true;
}

// 初期化時とPlayer更新前の両方で、同じ対象からColliderを再構築します。
void Stage::RebuildCollisionWorld()
{
	collisionWorld_.Rebuild({
		floor_,
		&fixedMirrors_,
		carryableMirror_.get(),
		fixedMirrors_.empty() ? nullptr : &lightPuzzle_,
		&stageMapRuntime_,
		!fixedMirrors_.empty() && lightDoor_ != nullptr,
		&additionalCarryableMirrors_,
	});
}

// CSV・JSONで開始位置が指定されなければ、従来の既定座標を全経路へ返します。
Vector3 Stage::GetStagePlayerStartPosition() const
{
	// JSONやCSVがない時も、新しいPlayerの球Colliderを床上面へ接地させます。
	return hasStagePlayerStart_
		? stagePlayerStartPosition_
		: Vector3{ 0.0f, -1.18f, 5.0f };
}

// Player、通常追従Camera、開始演出を、この順番で作成します。
bool Stage::InitializePlayerAndCamera()
{
	const Vector3 playerStartPosition = GetStagePlayerStartPosition();
	player_ = std::make_unique<Player>();
	// 右OBJを初期表示、左OBJをA入力用に読み込み、体の半径と浮遊量は維持します。
	if (!player_->Initialize(object3dCommon_, "player/riboninRight.obj", playerStartPosition, 1.14f, { 0.0f, 0.32f, 0.0f }, "player/riboninLeft.obj")) {
		// Playerモデルを作れない状態で、Cameraや開始演出がnullptrを参照しないよう中断します。
		player_.reset();
		return false;
	}
	// Camera本体とは別のControllerに、Playerを追従する規則を任せます。
	cameraController_ = std::make_unique<Engine::CameraController>();
	cameraController_->Initialize(mainCamera_.get(), player_->GetPosition());
	cameraController_->SetAutoRecenterEnabled(false);
	// 建物の外壁だけは越えないようにし、室内壁の向こうはシルエット表示を優先します。
	cameraController_->SetWallAvoidanceEnabled(true);

	// 本編Cameraの完成位置を保存し、登場演出を開始します。
	stageStart_ = std::make_unique<StageStart>();
	stageStartGameplayCameraPosition_ = mainCamera_->GetTranslate();
	stageStartGameplayCameraRotate_ = mainCamera_->GetRotate();
	BeginStageStart();

	stageEditor_.Initialize();
	return true;
}

// Stageの初期化時にPlayer登場演出を開始します。
void Stage::BeginStageStart()
{
	if (!stageStart_ || !player_ || !mainCamera_) {
		return;
	}
	const Vector3 playerStartPosition = GetStagePlayerStartPosition();
	stageStart_->Begin(
		*player_,
		*mainCamera_,
		playerStartPosition,
		stageStartGameplayCameraPosition_,
		stageStartGameplayCameraRotate_,
		stageStartSettings_);
}

// 設定値を変更せず自動動作確認へ渡し、テスト側で本編の反射経路を確認できるようにします。
void Stage::InitializeGameplaySmoke()
{
	const StageLightPuzzle::Settings& puzzleSettings = lightPuzzle_.GetSettings();
	gameplaySmoke_.Initialize({
		player_.get(),
		carryableMirror_.get(),
		&fixedMirrors_,
		mirrorFloor_.get(),
		puzzleSettings.largeMirrorBaseYaw,
		puzzleSettings.largeMirrorTargetYawOffset,
		object3dCommon_,
		[this](const std::vector<LaserSegment>& sourceSegments)
		{
			return ReflectHazardLightSegments(sourceSegments);
		},
		&hazardLights_,
		&lightPuzzle_,
		stagePauseOverlay_.get(),
		CheckPauseModeTransitions,
		[this]()
		{
			// テスト時だけ鏡を拾って置いた状態にし、開始地点と実際の床を使って確認します。
			if (!stagePauseOverlay_ || stagePauseOverlay_->GetPickupSprites().size() != 1) {
				return false;
			}
			const Vector3 playerPosition = player_->GetPosition();
			const Vector3 start = carryableMirror_->GetStartPosition();
			const bool unavailableBeforePickup = !carryableMirror_->HasBeenCarried() &&
				!carryableMirror_->CanReturnToStart(start);
			Engine::Camera promptCamera;
			promptCamera.SetTranslate({ start.x, start.y + 2.25f, start.z - 30.0f });
			promptCamera.Update();
			stagePauseOverlay_->UpdatePickupPrompt(&promptCamera, carryableMirror_.get(), start, true, 1280.0f, 720.0f);
			const bool pickupPrompt = stagePauseOverlay_->IsPickupPromptVisible() &&
				stagePauseOverlay_->GetPickupSprites().size() == 1;
			const Vector2 startPromptPosition = stagePauseOverlay_->GetPickupSprites().front()->GetPosition();
			const Vector3 farPosition{ start.x, start.y, start.z - 8.0f };
			player_->SetPosition(farPosition);
			UpdateMirrorInteraction(true, true, 1.1f);
			stagePauseOverlay_->UpdateNoWarpPrompt(&promptCamera, start, true, 1280.0f, 720.0f);
			// まだ拾っていない鏡もワープ不可を知らせ、実際の位置は変えません。
			const bool noWarpBeforePickup = Length(Subtract(player_->GetPosition(), farPosition)) < 0.001f &&
				stagePauseOverlay_->IsNoWarpPromptVisible();
			UpdateMirrorInteraction(false, false, 0.0f);
			stagePauseOverlay_->Update(1280.0f, 720.0f, 1.0f, false);
			carryableMirror_->SetCarried(true);
			stagePauseOverlay_->UpdatePickupPrompt(&promptCamera, carryableMirror_.get(), start, true, 1280.0f, 720.0f);
			const bool noPromptWhileCarried = !stagePauseOverlay_->IsPickupPromptVisible();
			carryableMirror_->SetCarried(false);
			const Vector3 droppedPosition{ start.x + 6.0f, start.y, start.z };
			carryableMirror_->SetDroppedPosition(droppedPosition);
			// 移動した鏡自身には粒子を出さず、対応する初期地点に一粒だけ出るか確認します。
			auto* particles = Engine::ParticleManager::GetInstance();
			particles->ClearParticles(kCarryMirrorParticleGroup);
			particles->ClearParticles(kSecondMirrorParticleGroup);
			UpdateCarryMirrorParticles(0.21f);
			// 出現前の鏡２は、接触・反射・パーティクルに参加しません。
			bool dormantMirrorExcluded = true;
			const auto reflectors = GetLaserReflectors();
			for (const auto& mirror : additionalCarryableMirrors_) {
				if (mirror && !mirror->IsActive()) {
					Engine::ParticlePlaybackSnapshot hiddenParticle{};
					const bool hasHiddenParticle = particles->GetPlaybackSnapshot(kSecondMirrorParticleGroup, hiddenParticle) && hiddenParticle.count != 0;
					dormantMirrorExcluded = dormantMirrorExcluded && !mirror->GetCollider().IsEnabled() &&
						!mirror->CanBePickedUp(mirror->GetStartPosition()) && !mirror->CanReturnToStart(mirror->GetStartPosition()) &&
						std::find(reflectors.begin(), reflectors.end(), &mirror->GetMirror()) == reflectors.end() && !hasHiddenParticle;
				}
			}
			StageMapObjectIndex particleIndex;
			if (const auto* level = stageMapRepository_.GetLevelData()) { particleIndex.Build(*level); }
			const auto& particleMirrors = particleIndex.GetCarryableMirrors();
			const bool isFirst = particleMirrors.empty() || particleMirrors.front()->name == carryableMirrorName_;
			Engine::ParticlePlaybackSnapshot particle{};
			const bool startParticleOnly = particles->GetPlaybackSnapshot(
				isFirst ? kCarryMirrorParticleGroup : kSecondMirrorParticleGroup, particle) &&
				particle.count == 1 && Length(Subtract(particle.transform.translate, start)) < 4.0f &&
				Length(Subtract(particle.transform.translate, droppedPosition)) > 4.0f;
			particles->ClearParticles(kCarryMirrorParticleGroup);
			particles->ClearParticles(kSecondMirrorParticleGroup);
			const bool canRecall = carryableMirror_->CanReturnToStart(start);
			// ワープ可能かどうかに関係なく、置いた鏡の呼び戻し先を案内します。
			stagePauseOverlay_->UpdatePickupPrompt(&promptCamera, carryableMirror_.get(), farPosition, true, 1280.0f, 720.0f);
			const bool startPromptWhenWarpAvailable = stagePauseOverlay_->IsPickupPromptVisible();
			stagePauseOverlay_->UpdatePickupPrompt(&promptCamera, carryableMirror_.get(), start, true, 1280.0f, 720.0f);
			const Vector2 recallPromptPosition = stagePauseOverlay_->GetPickupSprites().front()->GetPosition();
			const bool recallPrompt = stagePauseOverlay_->IsPickupPromptVisible() &&
				stagePauseOverlay_->GetPickupSprites().size() == 1 &&
				std::abs(recallPromptPosition.x - startPromptPosition.x) < 0.01f &&
				std::abs(recallPromptPosition.y - startPromptPosition.y) < 0.01f;
			// 初期地点と鏡の両方に届く時も、同じ一枚を拾える鏡の位置へ出します。
			const Vector3 overlapPosition{ start.x + 3.0f, start.y, start.z };
			stagePauseOverlay_->UpdatePickupPrompt(&promptCamera, carryableMirror_.get(), overlapPosition, true, 1280.0f, 720.0f);
			const Vector2 overlapPromptPosition = stagePauseOverlay_->GetPickupSprites().front()->GetPosition();
			const bool pickupPreferred = stagePauseOverlay_->IsPickupPromptVisible() &&
				carryableMirror_->CanBePickedUp(overlapPosition) &&
				!carryableMirror_->CanReturnToStart(overlapPosition) &&
				overlapPromptPosition.x > startPromptPosition.x + 1.0f;
			stagePauseOverlay_->UpdatePickupPrompt(&promptCamera, carryableMirror_.get(), droppedPosition, true, 1280.0f, 720.0f);
			const Vector2 droppedPromptPosition = stagePauseOverlay_->GetPickupSprites().front()->GetPosition();
			const bool droppedPrompt = stagePauseOverlay_->IsPickupPromptVisible() &&
				std::abs(droppedPromptPosition.x - overlapPromptPosition.x) < 0.01f;
			// 横向きで置いた鏡を呼び戻しても、初期位置では通常の縦向きに戻します。
			carryableMirror_->SetCarried(true);
			carryableMirror_->Update(0.05f, droppedPosition, 0.0f, false, false, 0.0f, true);
			carryableMirror_->Update(0.05f, droppedPosition, 0.0f, false, false, 0.0f, false);
			carryableMirror_->Update(0.01f, droppedPosition, 0.0f, true);
			carryableMirror_->SetDroppedPosition(droppedPosition);
			const bool wasHorizontalBeforeRecall = carryableMirror_->IsPlacedHorizontally();
			player_->SetPosition(start);
			const bool recallConsumed = !UpdateMirrorInteraction(true, true, 0.016f);
			UpdateMirrorInteraction(false, false, 0.0f);
			const bool restored = wasHorizontalBeforeRecall &&
				Length(Subtract(carryableMirror_->GetObject().GetTranslate(), start)) < 0.001f &&
				!carryableMirror_->IsPlacedHorizontally() &&
				!carryableMirror_->CanReturnToStart(start);
			player_->SetPosition(farPosition);
			UpdateMirrorInteraction(true, true, 0.4f);
			UpdateMirrorInteraction(false, true, 0.5f);
			const bool waitsForHold = Length(Subtract(player_->GetPosition(), farPosition)) < 0.001f;
			UpdateMirrorInteraction(false, true, 0.2f);
			const bool warped = Length(Subtract(player_->GetPosition(), farPosition)) > 0.001f;
			const bool nearMirror = carryableMirror_->CanBePickedUp(player_->GetPosition());
			const Vector3 warpedPosition = player_->GetPosition();
			UpdateMirrorInteraction(false, true, 1.1f);
			const bool onlyOnce = Length(Subtract(player_->GetPosition(), warpedPosition)) < 0.001f;
			UpdateMirrorInteraction(false, false, 0.0f);
			// 正面が壁の時は別方向を選び、全面が塞がれた時は移動先を返しません。
			const Vector3 normal = carryableMirror_->GetMirror().GetNormal();
			const Vector3 offset = Subtract(player_->GetSphere().center, player_->GetPosition());
			const float baseY = start.y + GetStagePlayerStartPosition().y - carryableMirror_->GetStartPosition().y;
			const float floorY = baseY + offset.y - player_->GetSphere().radius - 0.5f;
			const MyMath::OBB floor = Collision::MakeOBB(
				{ { 1.0f, 1.0f, 1.0f }, {}, { start.x, floorY, start.z } }, { 10.0f, 0.5f, 10.0f });
			const MyMath::OBB wall = Collision::MakeOBB(
				{ { 1.0f, 1.0f, 1.0f }, {}, { start.x + normal.x * 2.5f, baseY + offset.y,
					start.z + normal.z * 2.5f } }, { 1.3f, 2.0f, 1.3f });
			Vector3 safePosition{};
			const bool avoidedWall = FindMirrorWarpPosition({ floor, wall }, safePosition) &&
				!Collision::SphereOBB({ Add(safePosition, offset), player_->GetSphere().radius }, wall).isCollision;
			// 移動先が壁の外でも、鏡と移動先の間を薄い壁が遮る場合は選びません。
			const MyMath::OBB thinWall = Collision::MakeOBB(
				{ { 1.0f, 1.0f, 1.0f }, {}, { start.x + normal.x, baseY + offset.y,
					start.z + normal.z } }, { 0.3f, 2.0f, 0.3f });
			Vector3 cornerPosition{};
			const bool foundSameSide = FindMirrorWarpPosition(
				{ floor, carryableMirror_->GetObb(), thinWall }, cornerPosition) &&
				!Collision::SegmentOBB({ start.x, cornerPosition.y + offset.y, start.z },
					Add(cornerPosition, offset), thinWall).isHit;
			const MyMath::OBB enclosure = Collision::MakeOBB(
				{ { 1.0f, 1.0f, 1.0f }, {}, { start.x, baseY, start.z } }, { 10.0f, 10.0f, 10.0f });
			const bool rejectsBlocked = !FindMirrorWarpPosition({ floor, enclosure }, safePosition);
			// NoEは操作時に出て、振動後に静止し、一定時間で消えることを確認します。
			stagePauseOverlay_->ShowNoWarpPrompt();
			stagePauseOverlay_->UpdateNoWarpPrompt(&promptCamera, start, true, 1280.0f, 720.0f);
			const bool noWarpShown = stagePauseOverlay_->IsNoWarpPromptVisible();
			stagePauseOverlay_->Update(1280.0f, 720.0f, 0.5f, false);
			stagePauseOverlay_->UpdateNoWarpPrompt(&promptCamera, start, true, 1280.0f, 720.0f);
			const Vector2 stoppedPosition = stagePauseOverlay_->GetNoWarpSprites().front()->GetPosition();
			stagePauseOverlay_->Update(1280.0f, 720.0f, 0.1f, false);
			stagePauseOverlay_->UpdateNoWarpPrompt(&promptCamera, start, true, 1280.0f, 720.0f);
			const Vector2 stillPosition = stagePauseOverlay_->GetNoWarpSprites().front()->GetPosition();
			const bool noWarpStopped = stagePauseOverlay_->IsNoWarpPromptVisible() &&
				std::abs(stoppedPosition.x - stillPosition.x) < 0.01f;
			stagePauseOverlay_->Update(1280.0f, 720.0f, 0.4f, false);
			stagePauseOverlay_->UpdateNoWarpPrompt(&promptCamera, start, true, 1280.0f, 720.0f);
			const bool noWarpHidden = !stagePauseOverlay_->IsNoWarpPromptVisible();
			// 中間地点では現在の鏡を動かさず、死亡・E操作の復帰先だけ更新します。
			bool checkpointOk = true;
			if (hasCheckpoint_) {
				checkpointReached_ = false;
				carryableMirror_->SetCarried(false);
				carryableMirror_->SetDroppedPosition(droppedPosition);
				player_->SetPosition(checkpointPosition_);
				UpdateCheckpoint();
				const Vector3 expectedPosition = droppedPosition;

				const bool movedDropped = checkpointReached_ &&
					Length(Subtract(carryableMirror_->GetObject().GetTranslate(), expectedPosition)) < 0.001f;
				// 死亡演出完了後の実際の復帰処理で、Playerと鏡が中間地点へ戻ることを確認します。
				lightDeath_.Reset();
				lightDeath_.Begin(*player_, stageLightWarning_);
				UpdateLightDeath(1.1f);
				const bool respawnedAtCheckpoint = !lightDeath_.IsPlaying() && playerInvulnerabilityRemaining_ == 0.8f && blinkDuringPlayerInvulnerability_ &&
					Length(Subtract(player_->GetPosition(), checkpointPosition_)) < 0.001f &&
					Length(Subtract(carryableMirror_->GetObject().GetTranslate(), checkpointMirrorPosition_)) < 0.001f &&
					!carryableMirror_->HasBeenCarried() && !lastDroppedMirror_;
				// 中間地点からやり直してもHPは2のまま、所持状態は初期化されます。
				carryableMirror_->SetCarried(true);
				const bool restarted = RestartFromCheckpoint() && lightDeath_.GetRemainingHp() == 2 &&
					playerInvulnerabilityRemaining_ == 0.8f && !blinkDuringPlayerInvulnerability_ &&
					(!stageStart_ || (!stageStart_->IsPlaying() && !stageStart_->IsCameraHandoffPlaying())) &&
					checkpointReached_ && !carryableMirror_->HasBeenCarried() &&
					Length(Subtract(player_->GetPosition(), checkpointPosition_)) < 0.001f;
				lightDeath_.Reset();
				stageLightWarning_.Reset(*player_);
				carryableMirror_->SetDroppedPosition(droppedPosition);
				UpdateCheckpoint();
				const bool onlyOnce = Length(Subtract(carryableMirror_->GetObject().GetTranslate(), droppedPosition)) < 0.001f;
				checkpointReached_ = false;
				carryableMirror_->SetCarried(true);
				const Vector3 carriedBefore = carryableMirror_->GetMirror().GetCenter();
				UpdateCheckpoint();
				const bool keptCarried = checkpointReached_ && carryableMirror_->IsCarried() &&
					Length(Subtract(carryableMirror_->GetMirror().GetCenter(), carriedBefore)) < 0.001f &&
					Length(Subtract(carryableMirror_->GetStartPosition(), checkpointMirrorPosition_)) < 0.001f;
				checkpointOk = movedDropped && respawnedAtCheckpoint && restarted && onlyOnce && keptCarried;
				checkpointReached_ = false;
				carryableMirror_->SetCarried(false);
				carryableMirror_->SetStartPosition(start);
				carryableMirror_->ResetForRespawn();
			}
			// 二つ以上の地点では、先へ進んだ後に戻っても復帰先が巻き戻らないことを確認します。
			bool multipleCheckpointsOk = true;
			if (checkpoints_.size() >= 2) {
				const Vector3 savedPrimary = carryableMirror_->GetStartPosition();
				std::vector<Vector3> savedOthers;
				std::vector<bool> savedOtherActive;
				for (const auto& mirror : additionalCarryableMirrors_) {
					savedOthers.push_back(mirror ? mirror->GetStartPosition() : Vector3{});
					savedOtherActive.push_back(mirror && mirror->IsActive());
				}
				checkpointReached_ = false;
				player_->SetPosition(checkpoints_[0].position);
				UpdateCheckpoint();
				const bool firstReached = activeCheckpointIndex_ == 0 &&
					(savedOtherActive.empty() || !additionalCarryableMirrors_[0] || additionalCarryableMirrors_[0]->IsActive() == savedOtherActive[0]);
				// 二つ目に到達しても、すでに置かれている鏡はその場に残ります。
				const Vector3 droppedBeforeSecond = carryableMirror_->GetMirror().GetCenter();
				player_->SetPosition(checkpoints_[1].position);
				UpdateCheckpoint();
				multipleCheckpointsOk = firstReached && activeCheckpointIndex_ == 1 &&
					Length(Subtract(carryableMirror_->GetMirror().GetCenter(), droppedBeforeSecond)) < 0.001f;
				for (size_t slot = 0; slot < checkpoints_[1].mirrorNames.size(); ++slot) {
					const std::string& name = checkpoints_[1].mirrorNames[slot];
					const Vector3& expected = checkpoints_[1].mirrorPositions[slot];
					if (name == carryableMirrorName_) {
						multipleCheckpointsOk = multipleCheckpointsOk &&
							Length(Subtract(carryableMirror_->GetStartPosition(), expected)) < 0.001f;
					}
					for (size_t other = 0; other < additionalCarryableMirrorNames_.size(); ++other) {
						if (name == additionalCarryableMirrorNames_[other] && additionalCarryableMirrors_[other]) {
							multipleCheckpointsOk = multipleCheckpointsOk &&
								Length(Subtract(additionalCarryableMirrors_[other]->GetStartPosition(), expected)) < 0.001f;
						}
					}
				}
				// 二つ目の地点で死亡しても、HPを減らしたまま両方の鏡が各復帰先へ戻ります。
				if (additionalCarryableMirrors_.size() == 1 && additionalCarryableMirrors_[0]) {
					CarryableMirror* other = additionalCarryableMirrors_[0].get();
					const Vector3 primaryStart = carryableMirror_->GetStartPosition();
					const Vector3 otherStart = other->GetStartPosition();
					const Vector3 secondRespawn = checkpointPosition_;
					other->SetCarried(true);
					lastDroppedMirror_ = other;
					lightDeath_.Reset();
					lightDeath_.Begin(*player_, stageLightWarning_);
					UpdateLightDeath(1.1f);
					const bool secondRespawnOk = other->IsActive() && lightDeath_.GetRemainingHp() == 2 && !lightDeath_.IsPlaying() &&
						playerInvulnerabilityRemaining_ == 0.8f && blinkDuringPlayerInvulnerability_ &&
						!lastDroppedMirror_ && !carryableMirror_->HasBeenCarried() && !other->HasBeenCarried() &&
						Length(Subtract(player_->GetPosition(), secondRespawn)) < 0.001f &&
						Length(Subtract(carryableMirror_->GetObject().GetTranslate(), primaryStart)) < 0.001f &&
						Length(Subtract(other->GetObject().GetTranslate(), otherStart)) < 0.001f;
					// 死亡後の長押しは、二枚のうち最後に使った鏡へも移動せずNoEを表示します。
					player_->SetPosition(farPosition);
					UpdateMirrorInteraction(true, true, 1.1f);
					stagePauseOverlay_->UpdateNoWarpPrompt(&promptCamera, start, true, 1280.0f, 720.0f);
					const bool secondWarpBlocked = Length(Subtract(player_->GetPosition(), farPosition)) < 0.001f &&
						stagePauseOverlay_->IsNoWarpPromptVisible();
					UpdateMirrorInteraction(false, false, 0.0f);
					stagePauseOverlay_->Update(1280.0f, 720.0f, 1.0f, false);
					const bool secondRestartOk = RestartFromCheckpoint() && lightDeath_.GetRemainingHp() == 2 &&
						playerInvulnerabilityRemaining_ == 0.8f && !blinkDuringPlayerInvulnerability_ &&
						activeCheckpointIndex_ == 1 && Length(Subtract(player_->GetPosition(), secondRespawn)) < 0.001f &&
						Length(Subtract(carryableMirror_->GetStartPosition(), primaryStart)) < 0.001f &&
						additionalCarryableMirrors_.size() == 1 && additionalCarryableMirrors_[0] && additionalCarryableMirrors_[0]->IsActive() &&
						Length(Subtract(additionalCarryableMirrors_[0]->GetStartPosition(), otherStart)) < 0.001f;
					multipleCheckpointsOk = multipleCheckpointsOk && secondRespawnOk && secondWarpBlocked && secondRestartOk;
					lightDeath_.Reset();
					stageLightWarning_.Reset(*player_);
				}
				player_->SetPosition(checkpoints_[0].position);
				UpdateCheckpoint();
				multipleCheckpointsOk = multipleCheckpointsOk && activeCheckpointIndex_ == 1;
				checkpointReached_ = false;
				activeCheckpointIndex_ = -1;
				checkpointPosition_ = Add(checkpoints_[0].position, Vector3{ 0.0f, 0.72f, 0.0f });
				carryableMirror_->SetStartPosition(savedPrimary);
				checkpointMirrorPosition_ = savedPrimary;
				for (size_t other = 0; other < savedOthers.size(); ++other) {
					if (additionalCarryableMirrors_[other]) {
						additionalCarryableMirrors_[other]->SetStartPosition(savedOthers[other]);
						additionalCarryableMirrors_[other]->SetActive(savedOtherActive[other]);
						additionalCheckpointMirrorPositions_[other] = savedOthers[other];
					}
				}
			}
			// 無敵は0.8秒で、最後のFrameまで接触を防ぎます。
			playerInvulnerabilityRemaining_ = 0.8f;
			const bool lockFirst = AdvancePlayerInvulnerability(0.4f);
			const bool lockFinal = AdvancePlayerInvulnerability(0.5f);
			const bool lockExpired = !AdvancePlayerInvulnerability(0.0f);
			const bool lockDurationOk = lockFirst && lockFinal && lockExpired;
			// JSONの並びが違っても、鏡名とevent_idで中間地点が対応し、重複は拒否します。
			LevelLoader::LevelData mappingData{};
			mappingData.objects.resize(5);
			mappingData.objects[0].objectType = "CHECKPOINT";
			mappingData.objects[1].objectType = "CARRYABLE_MIRROR";
			mappingData.objects[1].name = "FirstMirror";
			mappingData.objects[2].objectType = "CARRYABLE_MIRROR";
			mappingData.objects[2].name = "SecondMirror";
			mappingData.objects[3].objectType = "CHECKPOINT_MIRROR";
			mappingData.objects[3].eventId = "SecondMirror";
			mappingData.objects[4].objectType = "CHECKPOINT_MIRROR";
			mappingData.objects[4].eventId = "FirstMirror";
			StageMapObjectIndex mappingIndex;
			mappingIndex.Build(mappingData);
			std::vector<size_t> checkpointIndices;
			const bool mappingOrdered = mappingIndex.GetCheckpointMirrorIndices(checkpointIndices) &&
				checkpointIndices.size() == 2 && checkpointIndices[0] == 1 && checkpointIndices[1] == 0;
			mappingData.objects[4].eventId = "SecondMirror";
			const bool duplicateMappingRejected = !mappingIndex.GetCheckpointMirrorIndices(checkpointIndices);
			// 二枚目を検証用に作り、最後に置いた鏡を選んで横向きならワープを拒否します。
			bool multipleMirrorsOk = false;
			const Vector3 secondStart{ start.x + 6.0f, start.y, start.z };
			auto secondMirror = StageMirrorFactory::CreateCarryableMirror(
				object3dCommon_, "debug/plane.obj", secondStart, 3.6f, 3.6f);
			if (secondMirror) {
				secondMirror->SetCarried(true);
				secondMirror->SetCarried(false);
				lastDroppedMirror_ = secondMirror.get();
				player_->SetPosition(farPosition);
				const bool warpedToSecond = TryWarpToMirror() &&
					secondMirror->CanBePickedUp(player_->GetPosition()) && playerInvulnerabilityRemaining_ == 0.8f && blinkDuringPlayerInvulnerability_;
				secondMirror->SetCarried(true);
				secondMirror->Update(0.05f, secondStart, 0.0f, false, false, 0.0f, true);
				secondMirror->Update(0.05f, secondStart, 0.0f, false, false, 0.0f, false);
				secondMirror->Update(0.01f, secondStart, 0.0f, true);
				player_->SetPosition(farPosition);
				const bool horizontalRejected = secondMirror->IsPlacedHorizontally() && !TryWarpToMirror() &&
					Length(Subtract(player_->GetPosition(), farPosition)) < 0.001f;
				UpdateMirrorInteraction(true, true, 1.1f);
				stagePauseOverlay_->UpdateNoWarpPrompt(&promptCamera, start, true, 1280.0f, 720.0f);
				const bool horizontalShowsNoE = stagePauseOverlay_->IsNoWarpPromptVisible();
				UpdateMirrorInteraction(false, false, 0.0f);
				stagePauseOverlay_->Update(1280.0f, 720.0f, 1.0f, false);
				multipleMirrorsOk = warpedToSecond && horizontalRejected && horizontalShowsNoE;
				// 二枚を中間地点へ移した後、選択しても各鏡固有の位置と向きが混ざらないことを確認します。
				if (hasCheckpoint_ && additionalCarryableMirrors_.empty()) {
					const Vector3 firstCheckpoint = checkpointMirrorPosition_;
					const Vector3 secondCheckpoint{ firstCheckpoint.x + 6.0f, firstCheckpoint.y, firstCheckpoint.z };
					CarryableMirror* second = secondMirror.get();
					additionalCarryableMirrors_.push_back(std::move(secondMirror));
					additionalCarryableMirrorNames_.push_back("SmokeSecondMirror");
					additionalCheckpointMirrorPositions_.push_back(secondCheckpoint);
					checkpoints_[0].mirrorNames.push_back("SmokeSecondMirror");
					checkpoints_[0].mirrorPositions.push_back(secondCheckpoint);
					checkpointReached_ = false;
					player_->SetPosition(checkpointPosition_);
					UpdateCheckpoint();
					const bool distinctStarts =
						Length(Subtract(carryableMirror_->GetStartPosition(), firstCheckpoint)) < 0.001f &&
						Length(Subtract(second->GetStartPosition(), secondCheckpoint)) < 0.001f && !second->IsPlacedHorizontally();
					player_->SetPosition(secondCheckpoint);
					SelectCarryableMirrorForInteraction();
					const bool selectedSecond = carryableMirror_.get() == second &&
						Length(Subtract(checkpointMirrorPosition_, secondCheckpoint)) < 0.001f;
					player_->SetPosition(firstCheckpoint);
					SelectCarryableMirrorForInteraction();
					const bool restoredFirst = carryableMirror_.get() != second &&
						Length(Subtract(checkpointMirrorPosition_, firstCheckpoint)) < 0.001f;
					// 二枚を別々に置き、それぞれの初期地点のEが対応する一枚だけを戻すか確認します。
					CarryableMirror* first = carryableMirror_.get();
					first->SetCarried(true);
					first->SetCarried(false);
					first->SetDroppedPosition({ firstCheckpoint.x, firstCheckpoint.y, firstCheckpoint.z + 8.0f });
					second->SetCarried(true);
					second->SetCarried(false);
					const Vector3 secondDropped{ secondCheckpoint.x, secondCheckpoint.y, secondCheckpoint.z + 8.0f };
					second->SetDroppedPosition(secondDropped);
					lastDroppedMirror_ = second;
					player_->SetPosition(firstCheckpoint);
					SelectCarryableMirrorForInteraction();
					const bool firstRecallConsumed = !UpdateMirrorInteraction(true, true, 0.016f);
					UpdateMirrorInteraction(false, false, 0.0f);
					const bool firstRecalled = firstRecallConsumed &&
						Length(Subtract(first->GetObject().GetTranslate(), firstCheckpoint)) < 0.001f &&
						Length(Subtract(second->GetObject().GetTranslate(), secondDropped)) < 0.001f && lastDroppedMirror_ == second;
					player_->SetPosition(secondCheckpoint);
					SelectCarryableMirrorForInteraction();
					const bool secondRecallConsumed = !UpdateMirrorInteraction(true, true, 0.016f);
					UpdateMirrorInteraction(false, false, 0.0f);
					const bool secondRecalled = secondRecallConsumed &&
						Length(Subtract(second->GetObject().GetTranslate(), secondCheckpoint)) < 0.001f &&
						Length(Subtract(first->GetObject().GetTranslate(), firstCheckpoint)) < 0.001f && lastDroppedMirror_ == second;
					// 二枚→一枚→二枚の順で、所持する鏡と各復帰先が重複しないことを確認します。
					const size_t originalCheckpointCount = checkpoints_.size();
					CheckpointPlacement one = checkpoints_[0];
					one.position.x += 100.0f;
					one.mirrorNames.pop_back();
					one.mirrorPositions.pop_back();
					one.mirrorPositions[0].x += 100.0f;
					CheckpointPlacement two = checkpoints_[0];
					two.position.x += 200.0f;
					for (auto& position : two.mirrorPositions) { position.x += 200.0f; }
					checkpoints_.push_back(one);
					checkpoints_.push_back(two);
					activeCheckpointIndex_ = static_cast<int>(originalCheckpointCount) - 1;
					checkpointReached_ = true;
					second->SetCarried(true);
					player_->SetPosition(one.position);
					UpdateCheckpoint();
					const bool switchedToFirst = carryableMirror_.get() == first && first->IsCarried() &&
						!second->IsCarried() && Length(Subtract(second->GetObject().GetTranslate(), secondCheckpoint)) < 0.001f &&
						Length(Subtract(first->GetStartPosition(), one.mirrorPositions[0])) < 0.001f;
					player_->SetPosition(two.position);
					UpdateCheckpoint();
					const bool bothRelocated = carryableMirror_.get() == first && first->IsCarried() &&
						Length(Subtract(first->GetStartPosition(), two.mirrorPositions[0])) < 0.001f &&
						Length(Subtract(second->GetStartPosition(), two.mirrorPositions[1])) < 0.001f &&
						Length(Subtract(second->GetObject().GetTranslate(), secondCheckpoint)) < 0.001f;
					checkpoints_.resize(originalCheckpointCount);
					first->SetCarried(false);
					multipleMirrorsOk = multipleMirrorsOk && distinctStarts && selectedSecond && restoredFirst &&
						firstRecalled && secondRecalled && switchedToFirst && bothRelocated;
					// 失敗時も検証用の鏡だけを破棄できるよう、本来の所有を復元します。
					if (carryableMirror_.get() == second) {
						std::swap(carryableMirror_, additionalCarryableMirrors_.back());
						std::swap(carryableMirrorName_, additionalCarryableMirrorNames_.back());
						std::swap(checkpointMirrorPosition_, additionalCheckpointMirrorPositions_.back());
					}
					checkpointReached_ = false;
					carryableMirror_->SetStartPosition(start);
					lastDroppedMirror_ = nullptr;
					checkpoints_[0].mirrorNames.pop_back();
					checkpoints_[0].mirrorPositions.pop_back();
					additionalCarryableMirrors_.pop_back();
					additionalCarryableMirrorNames_.pop_back();
					additionalCheckpointMirrorPositions_.pop_back();
				}
			}
			// 実JSONに複数ある場合も、追加の鏡を選んで元の所有順へ戻せることを確認します。
			bool loadedMirrorSelectionOk = true;
			if (!additionalCarryableMirrors_.empty() && additionalCarryableMirrors_[0]) {
				CarryableMirror* first = carryableMirror_.get();
				CarryableMirror* other = additionalCarryableMirrors_[0].get();
				const Vector3 otherPosition = other->GetMirror().GetCenter();
				if (other->IsActive() && !first->CanBePickedUp(otherPosition)) {
					player_->SetPosition(otherPosition);
					SelectCarryableMirrorForInteraction();
					loadedMirrorSelectionOk = carryableMirror_.get() == other;
					if (carryableMirror_.get() == other) {
						std::swap(carryableMirror_, additionalCarryableMirrors_[0]);
						std::swap(carryableMirrorName_, additionalCarryableMirrorNames_[0]);
						if (!additionalCheckpointMirrorPositions_.empty()) {
							std::swap(checkpointMirrorPosition_, additionalCheckpointMirrorPositions_[0]);
						}
					}
				}
			}
			// 中間地点より前のやり直しは、HPと鏡を初期状態へ戻します。
			checkpointReached_ = false;
			activeCheckpointIndex_ = -1;
			lightDeath_.Reset();
			lightDeath_.Begin(*player_, stageLightWarning_);
			carryableMirror_->SetCarried(true);
			const bool restartFromBeginning = RestartFromCheckpoint() &&
				lightDeath_.GetRemainingHp() == StageLightDeath::kMaximumHp && lightDeath_.GetDisplayedHp() == StageLightDeath::kMaximumHp && !lightDeath_.IsPlaying() && !checkpointReached_ &&
				stageStart_ && !stageStart_->IsPlaying() && !stageStart_->IsCameraHandoffPlaying() && playerInvulnerabilityRemaining_ == 0.8f && !blinkDuringPlayerInvulnerability_ &&
				Length(Subtract(carryableMirror_->GetObject().GetTranslate(), start)) < 0.001f &&
				!carryableMirror_->HasBeenCarried() && !lastDroppedMirror_;
			lightDeath_.Reset();
			stageLightWarning_.Reset(*player_);
			// 実StageのJSONを一時編集し、追加・連動削除と鏡の同一性を確認して元へ戻します。
			bool editorGroupsOk = true;
			LevelLoader::LevelData* editData = stageMapRepository_.EditLevelData();
			if (editData && additionalCarryableMirrors_.empty() && hasCheckpoint_) {
				const auto originalObjects = editData->objects;
				CarryableMirror* originalMirror = carryableMirror_.get();
				originalMirror->SetCarried(true);
				int selectedObject = 0;
				std::string editStatus;
				StageLevelEditor editor;
				StageLevelEditor::Context editContext{};
				editContext.levelData = editData;
				editContext.playerPosition = GetStagePlayerStartPosition();
				editContext.selectedObjectIndex = &selectedObject;
				editContext.applyLevelData = [this](bool rebuild) { return ApplyStageMapData(rebuild); };
				editContext.setStatus = [&editStatus](const std::string& status) { editStatus = status; };
				// 固定Lightの追加・Runtime反映・削除を、元の配置を戻せる一時データで確認します。
				const size_t staticLightCount = hazardLights_.GetStaticLightSources().size();
				const bool addedStaticLight = editor.AddStaticLight(editContext) && selectedObject >= 0 &&
					editData->objects[selectedObject].objectType == "STATIC_LIGHT" &&
					editData->objects[selectedObject].controlPoints.size() == 1 &&
					hazardLights_.GetStaticLightSources().size() == staticLightCount + 1;
				const bool removedStaticLight = addedStaticLight && editor.RemoveSelectedObject(editContext) &&
					selectedObject == -1 && hazardLights_.GetStaticLightSources().size() == staticLightCount;
				// 四種類を旧JSONから追加し、適用後の削除と元の設定への復元まで確認します。
				bool movingLightEditorOk = true;
				const char* movingTypes[] = { "CEILING_SWEEP_LIGHT", "HORIZONTAL_MOVE_LIGHT", "BOTTOM_PULSE_LIGHT", "ORBIT_LIGHT" };
				for (int kind = 1; kind <= 4 && movingLightEditorOk; ++kind) {
					movingLightEditorOk = editor.AddMovingLight(editContext, kind) && selectedObject >= 0 &&
						editData->objects[selectedObject].objectType == movingTypes[kind - 1];
				}
				movingLightEditorOk = movingLightEditorOk && editor.RemoveSelectedObject(editContext);
				editData->objects = originalObjects;
				selectedObject = -1;
				movingLightEditorOk = ApplyStageMapData(true) && movingLightEditorOk;
				const bool addedMirror = editor.AddCarryMirrorTwo(editContext) &&
					carryableMirror_.get() == originalMirror && originalMirror->IsCarried() &&
					additionalCarryableMirrors_.size() == 1;
				const std::string secondName = addedMirror ? additionalCarryableMirrorNames_.front() : std::string{};
				const bool addedCheckpoint = addedMirror && editor.AddCheckpoint(editContext, 2);
				// 二枚用の後にも一枚用の中間地点を追加できます。
				const bool addedOneAfterTwo = addedCheckpoint && editor.AddCheckpoint(editContext, 1);
				// 各地点のBだけを変更し、前後の地点と必須のAを消さないことを確認します。
				std::vector<std::string> checkpointNames;
				for (const auto& object : editData->objects) {
					if (object.objectType == "CHECKPOINT") { checkpointNames.push_back(object.name); }
				}
				// 新しい地点にはAが必ず近くに作られ、地点移動時は所属する位置だけ同じ距離を移します。
				bool createdPositionsCorrect = checkpointNames.size() == 3;
				bool groupMoveCorrect = checkpointNames.size() == 3;
				if (checkpointNames.size() == 3) {
					for (size_t point = 1; point <= 2; ++point) {
						const LevelLoader::ObjectData* checkpoint = nullptr;
						for (const auto& object : editData->objects) {
							if (object.objectType == "CHECKPOINT" && object.name == checkpointNames[point]) { checkpoint = &object; break; }
						}
						bool foundA = false;
						if (checkpoint) {
							for (const auto& object : editData->objects) {
								if (object.objectType == "CHECKPOINT_MIRROR" && object.checkpointId == checkpoint->name && object.eventId == carryableMirrorName_) {
									const Vector3 expected = Add(checkpoint->translation, Vector3{ -2.5f, 1.1f, 0.0f });
									foundA = Length(Subtract(object.translation, expected)) < 0.001f;
								}
							}
						}
						createdPositionsCorrect = createdPositionsCorrect && foundA;
					}
					LevelLoader::LevelData moved = *editData;
					const Vector3 delta{ 4.0f, 0.5f, -3.0f };
					StageLevelEditor::MoveCheckpointMirrorPositions(moved, checkpointNames[1], delta);
					int movedCount = 0;
					for (size_t index = 0; index < moved.objects.size(); ++index) {
						const auto& before = editData->objects[index];
						const bool shouldMove = before.objectType == "CHECKPOINT_MIRROR" && before.checkpointId == checkpointNames[1];
						const Vector3 expected = shouldMove ? Add(before.translation, delta) : before.translation;
						if (shouldMove) { ++movedCount; }
						groupMoveCorrect = groupMoveCorrect && Length(Subtract(moved.objects[index].translation, expected)) < 0.001f;
					}
					groupMoveCorrect = groupMoveCorrect && movedCount == 2;
				}
				const auto findCheckpoint = [&](size_t order) {
					if (order >= checkpointNames.size()) { return -1; }
					for (size_t index = 0; index < editData->objects.size(); ++index) {
						if (editData->objects[index].objectType == "CHECKPOINT" && editData->objects[index].name == checkpointNames[order]) { return static_cast<int>(index); }
					}
					return -1;
				};
				const auto hasMirrorAt = [&](size_t order, const std::string& mirrorName) {
					if (order >= checkpointNames.size()) { return false; }
					return std::any_of(editData->objects.begin(), editData->objects.end(), [&](const auto& object) {
						return object.objectType == "CHECKPOINT_MIRROR" && object.checkpointId == checkpointNames[order] && object.eventId == mirrorName;
					});
				};
				const auto changePoint = [&](size_t order, bool enabled) {
					selectedObject = findCheckpoint(order);
					return selectedObject >= 0 && editor.SetCheckpointMirrorTwo(editContext, enabled);
				};
				const std::string firstName = originalMirror ? carryableMirrorName_ : std::string{};
				const bool addedEarlier = addedOneAfterTwo && checkpointNames.size() == 3 && changePoint(0, true) && changePoint(2, true);
				const bool removedFirstOnly = addedEarlier && changePoint(0, false) && !hasMirrorAt(0, secondName) && hasMirrorAt(1, secondName) && hasMirrorAt(2, secondName);
				const bool removedMiddleOnly = removedFirstOnly && changePoint(0, true) && changePoint(1, false) && hasMirrorAt(0, secondName) && !hasMirrorAt(1, secondName) && hasMirrorAt(2, secondName);
				// 二枚→一枚→二枚の間が空いた構成でも、前後のBを個別に変更できます。
				const bool removedFirstWithGap = removedMiddleOnly && changePoint(0, false) && !hasMirrorAt(0, secondName) && !hasMirrorAt(1, secondName) && hasMirrorAt(2, secondName);
				const bool removedLastWithGap = removedFirstWithGap && changePoint(0, true) && changePoint(2, false) && hasMirrorAt(0, secondName) && !hasMirrorAt(1, secondName) && !hasMirrorAt(2, secondName);
				const bool removedLastOnly = removedLastWithGap && changePoint(2, true) && changePoint(1, true) && changePoint(2, false) && hasMirrorAt(0, secondName) && hasMirrorAt(1, secondName) && !hasMirrorAt(2, secondName);
				const bool firstMirrorsKept = hasMirrorAt(0, firstName) && hasMirrorAt(1, firstName) && hasMirrorAt(2, firstName);
				const bool removedEarlier = removedLastOnly && firstMirrorsKept && changePoint(0, false);
				int mirrorIndex = -1;
				for (size_t index = 0; index < editData->objects.size(); ++index) {
					if (editData->objects[index].objectType == "CARRYABLE_MIRROR" &&
						editData->objects[index].name == secondName) { mirrorIndex = static_cast<int>(index); }
				}
				// ボタンの操作は選択中オブジェクトに依存せず、鏡２の開始配置だけを外します。
				selectedObject = 0;
				const bool removedMirror = removedEarlier && mirrorIndex >= 0 &&
					editor.RemoveCarryMirrorTwo(editContext) && carryableMirror_.get() == originalMirror &&
					originalMirror->IsCarried() && additionalCarryableMirrors_.size() == 1 &&
					!additionalCarryableMirrors_[0]->IsActive() &&
					!additionalCarryableMirrors_[0]->GetCollider().IsEnabled() && selectedObject == -1;
				bool keptMirrorPositions = false;
				for (const auto& object : editData->objects) {
					if (object.objectType == "CHECKPOINT_MIRROR" && object.eventId == secondName) {
						keptMirrorPositions = true;
					}
				}
				// 鏡の削除で添字が変わるため、二つ目の地点を名前で探し直します。
				int checkpointIndex = -1;
				int checkpointCount = 0;
				for (size_t index = 0; index < editData->objects.size(); ++index) {
					if (editData->objects[index].objectType == "CHECKPOINT" && ++checkpointCount == 2) {
						checkpointIndex = static_cast<int>(index);
					}
				}
				selectedObject = checkpointIndex;
				const bool removedCheckpoint = removedMirror && keptMirrorPositions && checkpointIndex >= 0 &&
					editor.RemoveSelectedObject(editContext) && selectedObject == -1;
				// 鏡２が操作対象でも、削除後は残る鏡１へ安全に切り替えます。
				bool removedActiveMirror = false;
				if (removedCheckpoint && editor.AddCarryMirrorTwo(editContext) && additionalCarryableMirrors_.size() == 1) {
					originalMirror->SetCarried(false);
					std::swap(carryableMirror_, additionalCarryableMirrors_[0]);
					std::swap(carryableMirrorName_, additionalCarryableMirrorNames_[0]);
					if (!additionalCheckpointMirrorPositions_.empty()) {
						std::swap(checkpointMirrorPosition_, additionalCheckpointMirrorPositions_[0]);
					}
					lastDroppedMirror_ = carryableMirror_.get();
					const std::string activeName = carryableMirrorName_;
					int activeIndex = -1;
					for (size_t index = 0; index < editData->objects.size(); ++index) {
						if (editData->objects[index].objectType == "CARRYABLE_MIRROR" &&
							editData->objects[index].name == activeName) { activeIndex = static_cast<int>(index); }
					}
					selectedObject = activeIndex;
					removedActiveMirror = activeIndex >= 0 && editor.RemoveSelectedObject(editContext) &&
						carryableMirror_.get() == originalMirror && additionalCarryableMirrors_.empty() &&
						lastDroppedMirror_ == nullptr;
				}
				// 通常モデルの削除でも選択が解除されることを確認します。
				const bool removedOrdinaryModel = editor.AddSphere(editContext) &&
					selectedObject >= 0 && editor.RemoveSelectedObject(editContext) && selectedObject == -1;
				editorGroupsOk = removedStaticLight && movingLightEditorOk && removedOrdinaryModel && createdPositionsCorrect && groupMoveCorrect && addedMirror && addedCheckpoint && addedOneAfterTwo && addedEarlier &&
					removedEarlier && removedMirror && keptMirrorPositions && removedCheckpoint && removedActiveMirror;
				editData->objects = originalObjects;
				editorGroupsOk = ApplyStageMapData(true) && editorGroupsOk;
				// 鏡２がない状態から二枚用の地点を増やしても、鏡と復帰先を一緒に作ります。
				const bool autoAddedCheckpoint = editor.AddCheckpoint(editContext, 2) &&
					additionalCarryableMirrors_.size() == 1;
				editData->objects = originalObjects;
				const bool restoredAfterAdd = ApplyStageMapData(true);
				selectedObject = 0;
				// 既存地点を二枚用に変える場合も、必要な鏡２を同時に作ります。
				const bool autoChangedExisting = restoredAfterAdd && editor.SetCheckpointMirrorTwo(editContext, true) &&
					additionalCarryableMirrors_.size() == 1;
				const bool changedBack = autoChangedExisting && editor.SetCheckpointMirrorTwo(editContext, false);
				editData->objects = originalObjects;
				editorGroupsOk = ApplyStageMapData(true) && editorGroupsOk && autoAddedCheckpoint && changedBack;
				if (carryableMirror_) { carryableMirror_->SetCarried(false); }
				if (!editorGroupsOk) { Logger::Log("Checkpoint editor group smoke failed: " + editStatus); }
			}
			// 未保存で増やした中間地点が再読込で消えても、保存済みの直前の地点へ戻します。
			bool unsavedCheckpointOk = true;
			if (checkpoints_.size() <= 1 && additionalCarryableMirrors_.empty()) {
				const bool hasSavedCheckpoint = !checkpoints_.empty();
				checkpointReached_ = false;
				activeCheckpointIndex_ = -1;
				if (hasSavedCheckpoint) {
					player_->SetPosition(checkpoints_[0].position);
					UpdateCheckpoint();
				}
				const Vector3 savedCheckpoint = hasSavedCheckpoint ? checkpointPosition_ : GetStagePlayerStartPosition();
				const Vector3 savedMirrorStart = carryableMirror_->GetStartPosition();
				LevelLoader::LevelData* data = stageMapRepository_.EditLevelData();
				StageLevelEditor editor;
				StageLevelEditor::Context context{};
				int selected = 0;
				context.levelData = data;
				context.playerPosition = Add(savedCheckpoint, Vector3{ 100.0f, 0.0f, 0.0f });
				context.selectedObjectIndex = &selected;
				context.applyLevelData = [this](bool rebuild) { return ApplyStageMapData(rebuild); };
				const size_t unsavedIndex = hasSavedCheckpoint ? 1 : 0;
				const bool added = editor.AddCheckpoint(context, 1) && checkpoints_.size() == unsavedIndex + 1;
				if (added) {
					player_->SetPosition(checkpoints_[unsavedIndex].position);
					UpdateCheckpoint();
					unsavedCheckpointOk = activeCheckpointIndex_ == static_cast<int>(unsavedIndex) && RestartFromCheckpoint() &&
						checkpointReached_ == hasSavedCheckpoint && activeCheckpointIndex_ == (hasSavedCheckpoint ? 0 : -1) &&
						checkpoints_.size() == unsavedIndex &&
						Length(Subtract(player_->GetPosition(), savedCheckpoint)) < 0.001f &&
						Length(Subtract(carryableMirror_->GetStartPosition(), savedMirrorStart)) < 0.001f;
				} else { unsavedCheckpointOk = false; }
				if (!unsavedCheckpointOk) { Logger::Log("Unsaved checkpoint restart smoke failed."); }
			}
			// 未取得・現在・通過済みの選択と、３地点目への飛び越しを実際の描画対象で確認します。
			bool checkpointVisualsOk = true;
			if (checkpoints_.size() >= 2) {
				std::vector<std::string> names{ checkpoints_[0].name, checkpoints_[1].name, "SmokeLaterCheckpoint" };
				StageMapObjectIndex visualIndex;
				if (const auto* level = stageMapRepository_.GetLevelData()) { visualIndex.Build(*level); }
				const auto matchesState = [&](const std::string& name, int state) {
					for (const auto& object : stageMapRuntime_.GetObjects()) {
						if (object.sourceName == name) {
							const auto* expected = object.checkpointVisuals[state] ? object.checkpointVisuals[state].get() : object.visual.get();
							for (const auto* data : visualIndex.GetCheckpoints()) {
								if (data && data->name == name) {
									const std::string& modelName = data->checkpointModels[state].empty() ? data->fileName : data->checkpointModels[state];
									return object.checkpointVisualState == state && expected && object.GetDisplayVisual() == expected &&
										expected->GetModelName() == modelName;
								}
							}
							return false;
						}
					}
					return false;
				};
				stageMapRuntime_.SetCheckpointProgress(names, -1);
				checkpointVisualsOk = matchesState(names[0], 0) && matchesState(names[1], 0);
				stageMapRuntime_.SetCheckpointProgress(names, 0);
				checkpointVisualsOk = checkpointVisualsOk && matchesState(names[0], 1) && matchesState(names[1], 0);
				stageMapRuntime_.SetCheckpointProgress(names, 2);
				checkpointVisualsOk = checkpointVisualsOk && matchesState(names[0], 2) && matchesState(names[1], 2);
				if (checkpoints_.size() >= 3) {
					// 実際に３番へ先に触れた後、２番へ戻っても現在地と表示を巻き戻しません。
					const bool wasReached = checkpointReached_;
					const int previousIndex = activeCheckpointIndex_;
					const Vector3 previousPosition = checkpointPosition_;
					const Vector3 previousMirror = checkpointMirrorPosition_;
					const Vector3 previousPrimaryStart = carryableMirror_->GetStartPosition();
					std::vector<Vector3> previousStarts;
					std::vector<bool> previousActive;
					for (const auto& mirror : additionalCarryableMirrors_) {
						previousStarts.push_back(mirror ? mirror->GetStartPosition() : Vector3{});
						previousActive.push_back(mirror && mirror->IsActive());
					}
					checkpointReached_ = false;
					activeCheckpointIndex_ = -1;
					player_->SetPosition(checkpoints_[2].position);
					UpdateCheckpoint();
					const bool skippedToThird = activeCheckpointIndex_ == 2;
					names[2] = checkpoints_[2].name;
					stageMapRuntime_.SetCheckpointProgress(names, activeCheckpointIndex_);
					const bool secondPassed = matchesState(names[1], 2) && matchesState(names[2], 1);
					player_->SetPosition(checkpoints_[1].position);
					UpdateCheckpoint();
					checkpointVisualsOk = checkpointVisualsOk && skippedToThird && secondPassed && activeCheckpointIndex_ == 2;
					checkpointReached_ = wasReached;
					activeCheckpointIndex_ = previousIndex;
					checkpointPosition_ = previousPosition;
					checkpointMirrorPosition_ = previousMirror;
					carryableMirror_->SetStartPosition(previousPrimaryStart);
					for (size_t index = 0; index < additionalCarryableMirrors_.size() && index < previousStarts.size(); ++index) {
						if (additionalCarryableMirrors_[index]) {
							additionalCarryableMirrors_[index]->SetStartPosition(previousStarts[index]);
							additionalCarryableMirrors_[index]->SetActive(previousActive[index]);
							if (index < additionalCheckpointMirrorPositions_.size()) { additionalCheckpointMirrorPositions_[index] = previousStarts[index]; }
						}
					}
				}
				stageMapRuntime_.SetCheckpointProgress(names, checkpointReached_ ? activeCheckpointIndex_ : -1);
			}
			lastDroppedMirror_ = nullptr;
			player_->SetPosition(playerPosition);
			playerInvulnerabilityRemaining_ = 0.0f;
			if (!unsavedCheckpointOk || !startParticleOnly || !editorGroupsOk || !restartFromBeginning || !multipleCheckpointsOk || !loadedMirrorSelectionOk || !multipleMirrorsOk || !checkpointOk) {
				Logger::Log("Mirror recovery smoke detail: unsaved=" + std::to_string(unsavedCheckpointOk) +
					" particle=" + std::to_string(startParticleOnly) + " editor=" + std::to_string(editorGroupsOk) +
					" restart=" + std::to_string(restartFromBeginning) + " checkpoints=" + std::to_string(multipleCheckpointsOk) +
					" selection=" + std::to_string(loadedMirrorSelectionOk) + " mirrors=" + std::to_string(multipleMirrorsOk) +
					" checkpoint=" + std::to_string(checkpointOk));
			}
			return checkpointVisualsOk && dormantMirrorExcluded && unsavedCheckpointOk && startParticleOnly && editorGroupsOk && restartFromBeginning && multipleCheckpointsOk && loadedMirrorSelectionOk && lockDurationOk && mappingOrdered && duplicateMappingRejected && multipleMirrorsOk && checkpointOk && noWarpShown && noWarpStopped && noWarpHidden && startPromptWhenWarpAvailable && unavailableBeforePickup && pickupPrompt && noPromptWhileCarried && recallPrompt && pickupPreferred && droppedPrompt &&
				noWarpBeforePickup && canRecall && recallConsumed && restored &&
				waitsForHold && warped && nearMirror && onlyOnce && avoidedWall && foundSameSide && rejectsBlocked;
		},
		[this]()
		{
			// 自動確認中だけ仮のLightを用い、消えた反射線から元の線へ戻る実処理を検証します。
			const std::vector<LaserSegment> savedSources = hazardLights_.GetStaticLightSources();
			const Vector3 position = player_->GetPosition();
			const Vector3 start = Add(position, Vector3{ 0.0f, 0.0f, 4.0f });
			const Vector3 end = Add(position, Vector3{ 4.0f, 0.0f, 4.0f });
			hazardLights_.SetStaticLights({ { start, end, false, 0 } });
			hazardLights_.UpdateStaticOnly(nullptr, {});
			focusedHazardType_ = 4;
			focusedHazardSource_ = 0;
			focusedHazardPart_ = 1;
			focusedHazardLastPosition_ = Add(position, Vector3{ 2.0f, 0.0f, 6.0f });
			wasFocusMirrorCarried_ = false;
			wasVerticalGuard_ = false;
			Vector3 actual{};
			const bool restored = UpdateHazardFocus(actual, false) && focusedHazardPart_ == 0 &&
				Length(Subtract(actual, start)) < 0.001f;
			// 元のLight自体がなくなった場合は、別のLightへ切り替わらず注目を解除します。
			hazardLights_.SetStaticLights({});
			hazardLights_.UpdateStaticOnly(nullptr, {});
			const bool vanished = !UpdateHazardFocus(actual, false) && focusedHazardType_ < 0;
			// 点滅するLightだけは、消灯中も直前の位置へ注目し続けます。
			focusedHazardType_ = 2;
			focusedHazardLastPosition_ = start;
			const bool waitsForPulse = UpdateHazardFocus(actual, false) && focusedHazardType_ == 2 && Length(Subtract(actual, start)) < 0.001f;
			focusedHazardType_ = -1;
			// 二本目を注目した状態で両Lightを動かし、別の一本目へ切り替わらないことを確認します。
			const LaserSegment firstLight{ Add(position, Vector3{ -4.0f, 0.0f, 4.0f }), start, false, 0 };
			const LaserSegment secondLight{ Add(position, Vector3{ 4.0f, 0.0f, 5.0f }),
				Add(position, Vector3{ 8.0f, 0.0f, 5.0f }), false, 0 };
			hazardLights_.SetStaticLights({ firstLight, secondLight });
			hazardLights_.UpdateStaticOnly(nullptr, {});
			focusedHazardType_ = 4;
			focusedHazardSource_ = 1;
			focusedHazardPart_ = 0;
			focusedHazardT_ = 0.5f;
			const bool secondSelected = UpdateHazardFocus(actual, false) &&
				Length(Subtract(actual, secondLight.start)) < 0.001f;
			// 構えを解いても注目先を維持し、再度のClickを必要としないことを確認します。
			wasVerticalGuard_ = true;
			const bool focusSurvivesGuardRelease = UpdateHazardFocus(actual, false) && focusedHazardType_ == 4 && focusedHazardSource_ == 1;
			const Vector3 movement{ 1.0f, 0.0f, 2.0f };
			const LaserSegment movedLight{ Add(secondLight.start, movement), Add(secondLight.end, movement), false, 0 };
			hazardLights_.SetStaticLights({ firstLight, movedLight });
			hazardLights_.UpdateStaticOnly(nullptr, {});
			const bool followedSameLight = UpdateHazardFocus(actual, false) && focusedHazardSource_ == 1 &&
				Length(Subtract(actual, movedLight.start)) < 0.001f;
			// 対象だけが遠くへ離れた場合も、近くの別Lightへ移らず注目を解除します。
			const Vector3 farShift{ 60.0f, 0.0f, 0.0f };
			const LaserSegment farLight{ Add(movedLight.start, farShift), Add(movedLight.end, farShift), false, 0 };
			hazardLights_.SetStaticLights({ firstLight, farLight });
			hazardLights_.UpdateStaticOnly(nullptr, {});
			const bool farCancelled = !UpdateHazardFocus(actual, false) && focusedHazardType_ < 0;
			// 画面上の二本のLightのうち、Mouseに近い方だけが選ばれることを確認します。
			const LaserSegment upper{ Add(position, Vector3{ -0.6f, 0.4f, 0.5f }),
				Add(position, Vector3{ 0.6f, 0.4f, 0.5f }), false, 0 };
			const LaserSegment lower{ Add(position, Vector3{ -0.6f, -0.2f, 0.5f }),
				Add(position, Vector3{ 0.6f, -0.2f, 0.5f }), false, 0 };
			hazardLights_.SetStaticLights({ upper, lower });
			hazardLights_.UpdateStaticOnly(nullptr, {});
			Matrix4x4 testView = MakeIdentity4x4();
			testView.m[3][0] = -position.x; testView.m[3][1] = -position.y; testView.m[3][2] = -position.z;
			const bool selectedNearest = SelectHazardForFocus(testView, {}, { 200.0f, 200.0f }, { 100.0f, 120.0f }) &&
				focusedHazardType_ == 4 && focusedHazardSource_ == 1;
			focusedHazardType_ = -1;
			const bool selectedDistantCursor = SelectHazardForFocus(testView, {}, { 200.0f, 200.0f }, { 100.0f, 190.0f }) &&
				focusedHazardType_ == 4 && focusedHazardSource_ == 1;
			// 光源から離れた線上でも、クリックした光線の光源を選びます。
			const LaserSegment longBeam{ Add(position, Vector3{ -0.9f, 0.0f, 0.5f }),
				Add(position, Vector3{ 0.8f, 0.0f, 0.5f }), false, 0 };
			const LaserSegment otherBeam{ Add(position, Vector3{ 0.7f, 0.3f, 0.5f }),
				Add(position, Vector3{ 0.9f, 0.3f, 0.5f }), false, 0 };
			hazardLights_.SetStaticLights({ longBeam, otherBeam });
			hazardLights_.UpdateStaticOnly(nullptr, {});
			focusedHazardType_ = -1;
			const bool selectedBeamEnd = SelectHazardForFocus(testView, {}, { 200.0f, 200.0f }, { 180.0f, 100.0f }) &&
				focusedHazardType_ == 4 && focusedHazardSource_ == 0 && focusedHazardPart_ == 0;
			// 手前で切れた線と遠近法の線を、画面上の位置から正しい3D位置へ戻せるか確認します。
			const Matrix4x4 identity = MakeIdentity4x4();
			const LaserSegment nearCrossing{ { -0.6f, 0.0f, -0.5f }, { 0.6f, 0.0f, 0.5f }, false, 0 };
			float distanceSquared = 0.0f, worldT = 0.0f;
			const bool nearProjection = ProjectHazardForFocus(nearCrossing, identity, {}, { 200.0f, 200.0f },
				{ 130.0f, 100.0f }, distanceSquared, worldT) && distanceSquared < 0.001f && std::abs(worldT - 0.75f) < 0.001f;
			Matrix4x4 perspective{};
			perspective.m[0][0] = perspective.m[1][1] = perspective.m[2][2] = perspective.m[2][3] = 1.0f;
			perspective.m[3][2] = -1.0f;
			const LaserSegment depthSegment{ { 0.0f, 0.0f, 2.0f }, { 2.0f, 0.0f, 4.0f }, false, 0 };
			const bool perspectiveProjection = ProjectHazardForFocus(depthSegment, perspective, {}, { 200.0f, 200.0f },
				{ 125.0f, 100.0f }, distanceSquared, worldT) && distanceSquared < 0.001f && std::abs(worldT - 1.0f / 3.0f) < 0.001f;
			const LaserSegment behind{ { 0.0f, 0.0f, -2.0f }, { 1.0f, 0.0f, -1.0f }, false, 0 };
			const bool hiddenRejected = !ProjectHazardForFocus(behind, identity, {}, { 200.0f, 200.0f },
				{ 100.0f, 100.0f }, distanceSquared, worldT);
			// 画面上端の光源でも目印が切れず、画面外・注目解除時には表示されないことを確認します。
			Engine::Camera markerCamera;
			markerCamera.Update();
			const float markerDepth = 5.0f;
			const float sourceY = (1.0f - 20.0f / 720.0f) * markerDepth / markerCamera.GetProjectionMatrix().m[1][1];
			stagePauseOverlay_->UpdateFocusMarker(&markerCamera, { 0.0f, sourceY, markerDepth }, true, 1280.0f, 720.0f);
			const auto& markerSprites = stagePauseOverlay_->GetFocusSprites();
			const bool markerAtEdge = stagePauseOverlay_->IsFocusMarkerVisible() && !markerSprites.empty() &&
				std::abs(markerSprites.front()->GetPosition().y - 26.0f) < 0.01f;
			stagePauseOverlay_->UpdateFocusMarker(&markerCamera, { 0.0f, sourceY, markerDepth }, false, 1280.0f, 720.0f);
			const bool markerHiddenWhenDisabled = !stagePauseOverlay_->IsFocusMarkerVisible();
			stagePauseOverlay_->UpdateFocusMarker(&markerCamera, { 0.0f, sourceY + 3.0f, markerDepth }, true, 1280.0f, 720.0f);
			const bool markerHiddenOutside = !stagePauseOverlay_->IsFocusMarkerVisible();
			// 仮のLightと注目状態を残さず、通常のStage初期状態へ戻します。
			hazardLights_.SetStaticLights(savedSources);
			hazardLights_.Reset();
			focusedHazardType_ = -1;
			wasFocusMirrorCarried_ = false;
			wasVerticalGuard_ = false;
			return restored && vanished && waitsForPulse && secondSelected && focusSurvivesGuardRelease && followedSameLight && farCancelled && selectedNearest && selectedDistantCursor && selectedBeamEnd &&
				nearProjection && perspectiveProjection && hiddenRejected && markerAtEdge && markerHiddenWhenDisabled && markerHiddenOutside;
		},
	});
}

// 初期化途中でも床影とPause案内を含む生成済みの所有物だけを安全に解放します。
void Stage::Finalize()
{
	isStageReady_ = false;
	// unique_ptr がオブジェクトを自動的に解放します。
	// SceneManager がこの関数の前に GPU の処理完了を待機します。
	if (stagePauseOverlay_) {
		stagePauseOverlay_->Finalize();
	}
	playerGlow_.reset();
	contactShadows_.reset();
	stageGoal_.ClearGoal();
	// 他Sceneへ鏡の目印を持ち越さず、このStageの粒子だけを消します。
	Engine::ParticleManager::GetInstance()->ClearParticles(kCarryMirrorParticleGroup);
	Engine::ParticleManager::GetInstance()->ClearParticles(kSecondMirrorParticleGroup);

	// StageがCameraを破棄する前に、粒子Managerが借りている参照を外します。
	Engine::ParticleManager::GetInstance()->SetCameraManager(nullptr);
	skyBox_.reset();
	stageCameraEvents_.Clear(cameraManager_.get());
	stageEditor_.Finalize();
	sceneObjects_.Clear();
	stageMapRuntime_.Clear();
	collisionWorld_.Clear();
	stageMapRepository_.Clear();
	floor_ = nullptr;
	chargeSwitch_ = nullptr;
	doorSwitch_ = nullptr;
	lightDoor_ = nullptr;
	fixedMirrors_.clear();
	mirrorFloor_.reset();
	lastDroppedMirror_ = nullptr;
	additionalCarryableMirrors_.clear();
	additionalCarryableMirrorNames_.clear();
	carryableMirrorName_.clear();
	carryableMirror_.reset();
	stageStart_.reset();
	stageBgm_.Stop();
	cameraController_.reset();
	player_.reset();
}

// 停止へ入ったフレームと解除したフレームも、従来どおり本編更新を次フレームまで待ちます。
bool Stage::UpdatePauseState()
{
	// HPが0になった後はPauseやStage Selectへ抜けず、死亡演出からGame Overへ進めます。
	if (lightDeath_.GetRemainingHp() == 0 || (IsPausePlaying() && !CanEnterPause())) {
		return false;
	}
	Engine::Input* input = Engine::Input::GetInstance();
	StagePauseInput pauseInput{};
	// シーン遷移中は停止状態を保ち、PやTabによる割り込みを受け付けません。
	pauseInput.active = ImGuiManager::GetInstance()->IsGameViewActive() &&
		!Engine::SceneManager::GetInstance()->IsTransitionInProgress();
	// ルール表示中と開閉したフレームは、裏側のポーズ操作を受け付けません。
	const bool wasRuleVisible = stagePauseOverlay_ && stagePauseOverlay_->IsRuleVisible();
	if (stagePauseOverlay_ && pauseInput.active && !IsPausePlaying() && input->TriggerKey(DIK_P)) {
		stagePauseOverlay_->ToggleRule();
	}
	const bool blockPauseControls = wasRuleVisible || (stagePauseOverlay_ && stagePauseOverlay_->IsRuleVisible());
	pauseInput.tabPressed = !blockPauseControls && input->TriggerKey(DIK_TAB);
	if (pauseInput.active && !IsPausePlaying() && !blockPauseControls) {
		if (input->TriggerKey(DIK_W)) { pauseSelection_ = (pauseSelection_ + 2) % 3; }
		if (input->TriggerKey(DIK_S)) { pauseSelection_ = (pauseSelection_ + 1) % 3; }
	}
	if (IsPausePlaying() && pauseInput.tabPressed) { pauseSelection_ = 0; }
	if (stagePauseOverlay_) { stagePauseOverlay_->SetPauseSelection(pauseSelection_); }
	pauseInput.selection = pauseSelection_;
	pauseInput.confirmPressed = !blockPauseControls && input->TriggerKey(DIK_SPACE);
	pauseInput.restart = [this]() { return RestartFromCheckpoint(); };
	pauseInput.requestStageSelect = []()
	{
		return Engine::SceneManager::GetInstance()->ChangeSceneWithFade("STAGE_SELECT");
	};
	bool stopGameplay = false;
	pauseState_ = &pauseState_->Update(pauseInput, stopGameplay);
	if (stagePauseOverlay_ && IsPausePlaying()) { stagePauseOverlay_->HideRule(); }
	if (!stopGameplay) {
		return false;
	}
	// 停止中にもBegin/Endしたフレームだけ描画し、既存のImGui順を保ちます。
	ImGuiManager::GetInstance()->Begin("Stage1");
	ImGuiManager::GetInstance()->End();
	PrepareStageRenderObjects();
	return true;
}

// 無敵時間はGame ViewのFrameだけ進め、最後のFrameも接触判定を止めます。
bool Stage::AdvancePlayerInvulnerability(float deltaTime)
{
	const bool invulnerable = playerInvulnerabilityRemaining_ > 0.0f;
	if (invulnerable) {
		playerInvulnerabilityRemaining_ = (std::max)(0.0f, playerInvulnerabilityRemaining_ - (std::max)(0.0f, deltaTime));
	}
	return invulnerable;
}

// 操作できない演出中はPauseを受け付けず、完了まで処理を進めます。
bool Stage::CanEnterPause() const
{
	return AllowsPause(lightDeath_.GetRemainingHp(), lightDeath_.IsPlaying(), stageGoal_.IsPlaying(),
		stageStart_ && stageStart_->IsPlaying());
}

// 初期化前は通常プレイ扱いとし、描画と入力案内から状態の内部型を隠します。
bool Stage::IsPausePlaying() const
{
	return !pauseState_ || pauseState_->IsPlaying();
}

// PauseとEdit Viewではゲーム進行を止め、編集表示と描画準備の順番を保ちます。
void Stage::Update()
{
	if (!isStageReady_) {
		return;
	}
	if (stagePauseOverlay_) {
		// 消失中は接触前の数字を保ち、復帰後に残りHPを表示します。
		if (!stagePauseOverlay_->SetRemainingHp(lightDeath_.GetDisplayedHp())) {
			Logger::Log("Stage HP display failed: the number texture could not be updated.");
			isStageReady_ = false;
			PostQuitMessage(1);
			return;
		}
		// 現在の復帰地点と表示を揃え、画像の切替失敗を見逃しません。
		if (!stagePauseOverlay_->SetCheckpointReached(checkpointReached_)) {
			Logger::Log("Stage pause display failed: retry texture could not be updated.");
			isStageReady_ = false;
			PostQuitMessage(1);
			return;
		}
		// Tabを受け付ける時だけ案内を表示し、操作可能な状態と一致させます。
		const bool hintEnabled = ImGuiManager::GetInstance()->IsGameViewActive() &&
			IsPausePlaying() && CanEnterPause() && !Engine::SceneManager::GetInstance()->IsTransitionInProgress();
		stagePauseOverlay_->Update(
			static_cast<float>(Engine::DirectXCommon::GetInstance()->GetClientWidth()),
			static_cast<float>(Engine::DirectXCommon::GetInstance()->GetClientHeight()),
			Engine::DirectXCommon::GetInstance()->GetDeltaTime(),
			hintEnabled);
	}
	if (UpdatePauseState()) {
		return;
	}
	// ---------- Stage1マップのホットリロード ----------
	ApplyRequestedStageChange();
	UpdateStageMapHotReload();
	const bool isGameViewActive = ImGuiManager::GetInstance()->IsGameViewActive();
	if (isGameViewActive) {
		stageMapRuntime_.UpdatePaths(Engine::DirectXCommon::GetInstance()->GetDeltaTime());
	}
	// モデル移動後の位置に光と歩ける台座を合わせ、Edit Viewの配置変更にも追従させます。
	if (const Transform* goalTransform = stageMapRuntime_.FindTransformByTag(kGoalTag)) {
		stageGoal_.SetGoalTransform(*goalTransform);
	} else {
		stageGoal_.ClearGoal();
	}
	const Engine::Object3d::SpotLight goalLight = stageGoal_.GetSpotLight();

	// ---------- Game Viewだけでプレイヤー・ライト・ギミックの時間を進める ----------
	const float deltaTime = Engine::DirectXCommon::GetInstance()->GetDeltaTime();
	bool isStageStartPlaying = false;
	if (isGameViewActive) {
		// 無敵中も移動を進め、終了するフレームまでは危険物との接触を抑えます。
		const bool wasInvulnerable = AdvancePlayerInvulnerability(deltaTime);
		const bool wasLightDeathPlaying = lightDeath_.IsPlaying();
		const bool wasGoalPlaying = stageGoal_.IsPlaying();
		if (wasLightDeathPlaying) {
			UpdateLightDeath(deltaTime);
		}
		if (wasGoalPlaying && player_ && cameraManager_) {
			if (Engine::Camera* camera = cameraManager_->GetActiveCamera()) {
				if (stageGoal_.Update(*player_, *camera, deltaTime) && !isLeavingForClear_) {
					// クリア済みと次Stageの解放を保存し、失敗時に記録できたことにはしません。
					if (!StageProgress::GetInstance().RecordClear(stageMapRepository_.GetStageId())) {
						Logger::Log("Stage clear progress could not be saved; the existing progress file was kept.");
						// このフレームも描画されるため、ImGuiのBegin/Endを対にして終了します。
						ImGuiManager::GetInstance()->Begin("Stage1");
						ImGuiManager::GetInstance()->End();
						PostQuitMessage(1);
						return;
					}
					// 白画面が完成した直後の次フレームへ直接予約し、共通FadeのLoadingを挟みません。
					isLeavingForClear_ = Engine::SceneManager::GetInstance()->ChangeScene("STAGE_CLEAR");
				}
			}
		}
		const Vector3 positionBeforeInput = player_ ? player_->GetPosition() : Vector3{};
		isStageStartPlaying = wasLightDeathPlaying || wasGoalPlaying ? false : UpdateStagePlayer(deltaTime);
		// 入力で実際に動いたフレームだけ案内を消し、浮遊では消しません。
		if (player_ && stagePauseOverlay_ && !isStageStartPlaying && !wasLightDeathPlaying && !wasGoalPlaying &&
			CanEnterPause() && Length(Subtract(player_->GetPosition(), positionBeforeInput)) > 0.0001f &&
			(Length(player_->GetMoveDirection()) > 0.01f || Engine::Input::GetInstance()->TriggerKey(DIK_SPACE))) {
			stagePauseOverlay_->DismissTabHint();
		}
		// 本編移動後に落下を判定し、開始演出・死亡・Goal・ワープ中の接触を避けます。
		if (player_ && !isStageStartPlaying && !wasLightDeathPlaying && !wasGoalPlaying && !wasInvulnerable &&
			!lightDeath_.IsPlaying() && !stageGoal_.IsPlaying()) {
			lightDeath_.BeginIfFallen(*player_, stageLightWarning_);
		}
		// Goalと危険Lightが同じフレームに重なる時はGoalを先に確定し、以後のPlayer接触を止めます。
		if (!isStageStartPlaying && !wasLightDeathPlaying && !wasGoalPlaying && !wasInvulnerable && !lightDeath_.IsPlaying()) {
			UpdateCheckpoint();
			UpdateGoal();
		}
		bool checkPlayerCollision =
			!wasInvulnerable && !wasLightDeathPlaying && !lightDeath_.IsPlaying() && !stageGoal_.IsPlaying();
		stageBgm_.Update(deltaTime);
		// 本編のDoor・危険Lightの結果だけを、自動確認部品へ渡します。
		if (checkPlayerCollision) {
			gameplaySmoke_.Update(
				{
					&hazardLights_,
					&collisionWorld_.GetSolidObbs(),
					lightPuzzle_.IsDoorSwitchReceivingLight(),
					lightPuzzle_.GetDoorOpenAmount(),
					&lightPuzzle_,
				},
				deltaTime);
		}
		if (!isStageStartPlaying && !wasLightDeathPlaying && !wasGoalPlaying &&
			!lightDeath_.IsPlaying() && !stageGoal_.IsPlaying() && carryableMirror_) {
			UpdateMirrorGameplay();
		}
		// ワープしたフレームからLightへの接触を無効にします。
		checkPlayerCollision = checkPlayerCollision && playerInvulnerabilityRemaining_ <= 0.0f;

		// 置かれた携帯鏡だけに目印を出し、通常の鏡操作が終わった位置から発生させます。
		if (!isStageStartPlaying && !lightDeath_.IsPlaying() && !stageGoal_.IsPlaying()) {
			UpdateCarryMirrorParticles(deltaTime);
		}
		// 無敵中もPlayerの実位置を使い、遠ざかった光源の減速を解除します。
		if (player_) { hazardLights_.SetSlowPlayerPosition(player_->GetPosition()); }
		else { hazardLights_.ClearSlowPlayerPosition(); }
		if (!fixedMirrors_.empty() || hasExplicitMovingLights_) {
			// Lightの反射結果を同じフレームでSwitchへ渡せるよう、この順番で更新します。
			StageGimmickContext gimmickContext{};
			gimmickContext.deltaTime = deltaTime;
			gimmickContext.playerSphere = player_ && checkPlayerCollision ? &player_->GetSphere() : nullptr;
			gimmickContext.reflectSegments = [this](const std::vector<LaserSegment>& sourceSegments)
			{
				return ReflectHazardLightSegments(sourceSegments);
			};
			gimmickContext.hazardLights = &hazardLights_;
			gimmickContext.puzzleMirror = GetPuzzleMirror();
			gimmickContext.chargeSwitch = chargeSwitch_;
			gimmickContext.doorSwitch = doorSwitch_;
			gimmickContext.lightDoor = lightDoor_;
			for (StageGimmick* gimmick : { static_cast<StageGimmick*>(&hazardLights_),
				static_cast<StageGimmick*>(&lightPuzzle_) }) {
				gimmick->UpdateGimmick(gimmickContext);
			}
			// 見た目だけの線ではなく、反射後の経路も周囲を照らすSpotLightへ反映します。
			stageLighting_.UpdateLaserSpotLights(hazardLights_, &goalLight);
			// 接触判定より先に警告の方向と範囲を更新し、死亡演出へそのまま引き継ぎます。
			if (player_ && checkPlayerCollision) {
				stageLightWarning_.Update(*player_, hazardLights_, deltaTime);
			}
			if (checkPlayerCollision && !isStageStartPlaying &&
				IsPlayerHitByHazard()) {
				if (player_) {
					lightDeath_.Begin(*player_, stageLightWarning_);
				}
			}
		} else {
			// 固定鏡がなくてもJSONの固定Lightを更新し、旧Stageの動くLightは表示しません。
			hazardLights_.UpdateStaticOnly(player_ && checkPlayerCollision ? &player_->GetSphere() : nullptr,
				[this](const std::vector<LaserSegment>& sourceSegments)
				{
					return ReflectHazardLightSegments(sourceSegments);
				}, deltaTime);
			stageLighting_.UpdateLaserSpotLights(hazardLights_, &goalLight);
			if (player_ && checkPlayerCollision) {
				stageLightWarning_.Update(*player_, hazardLights_, deltaTime);
				if (!isStageStartPlaying && IsPlayerHitByHazard()) {
					lightDeath_.Begin(*player_, stageLightWarning_);
				}
			}
		}
		// 横持ち鏡の接触点へ、ゴールと同じ丸い粒子を少量だけ静かに出します。
		const std::vector<LaserSegment>* impactGroups[] = { &hazardLights_.GetCeilingSweepSegments(),
			&hazardLights_.GetHorizontalMoveSegments(), &hazardLights_.GetBottomPulseSegments(),
			&hazardLights_.GetOrbitSegments(), &hazardLights_.GetStaticSegments() };
		const LaserSegment* mirrorImpact = nullptr;
		if (carryableMirror_ && carryableMirror_->IsHorizontalHeld()) {
			for (const auto* group : impactGroups) {
				for (const LaserSegment& segment : *group) {
					if (segment.horizontalMirrorImpact && segment.impactMirrorSlot == 0) { mirrorImpact = &segment; break; }
				}
				if (mirrorImpact) { break; }
			}
		}
		if (mirrorImpact) {
			mirrorImpactParticleTimer_ += deltaTime;
			if (mirrorImpactParticleTimer_ >= 1.2f) {
				mirrorImpactParticleTimer_ = 0.0f;
				Engine::ParticleManager::GetInstance()->EmitPillarSparkle(
					kCarryMirrorParticleGroup, 1, mirrorImpact->end, 0.7f, 0.08f, true);
			}
		} else { mirrorImpactParticleTimer_ = 0.0f; }
		// 無敵中だけ点滅させ、死亡・クリア・開始演出の透明度には触れません。
		if (player_ && !lightDeath_.IsPlaying() && !stageGoal_.IsPlaying() &&
			(!stageStart_ || !stageStart_->IsPlaying())) {
			isPlayerBlinkHidden_ = blinkDuringPlayerInvulnerability_ && playerInvulnerabilityRemaining_ > 0.0f &&
				std::fmod(playerInvulnerabilityRemaining_, 0.2f) < 0.1f;
			if (playerInvulnerabilityRemaining_ > 0.0f || wasInvulnerable) {
				player_->SetVisualOpacity(isPlayerBlinkHidden_ ? 0.0f : 1.0f);
			}
		}
	} else {
		// Edit Viewでは時間や接触判定を進めず、配置変更後の光と反射を表示へ反映します。
		UpdateStagePlayer(0.0f);
		if (!fixedMirrors_.empty() || hasExplicitMovingLights_) {
			hazardLights_.Update(0.0f, nullptr, [this](const std::vector<LaserSegment>& sourceSegments)
			{
				return ReflectHazardLightSegments(sourceSegments);
			});
			stageLighting_.UpdateLaserSpotLights(hazardLights_, &goalLight);
		} else {
			// 鏡がない編集Stageでも、追加した固定Lightの位置をその場で確認できます。
			hazardLights_.UpdateStaticOnly(nullptr, [this](const std::vector<LaserSegment>& sourceSegments)
			{
				return ReflectHazardLightSegments(sourceSegments);
			});
			stageLighting_.UpdateLaserSpotLights(hazardLights_, &goalLight);
		}
	}

	// ---------- カメラとデバッグ UI の更新 ----------
	if (lightDeath_.IsPlaying() || stageGoal_.IsPlaying()) {
		// 演出後に古いLightへ注目したままにならないよう解除します。
		focusedHazardType_ = -1;
		wasVerticalGuard_ = false;
		wasFocusMirrorCarried_ = false;
		if (cameraController_) { cameraController_->SetGuardViewEnabled(false); }
		// 死亡時はCameraを固定し、Goal中は演出部品が動かしたCameraの行列を更新します。
		cameraManager_->Update();
	} else {
		UpdateStageCamera(deltaTime, isStageStartPlaying);
	}
	UpdateReflectionCameras();
	// 左のScene欄へ現在番号だけを渡し、切替要求はImGui描画後に予約します。
	ImGuiManager::GetInstance()->SetStageSelection(GetStageId());
	ImGuiManager::GetInstance()->Begin("Stage1");
	// Gameplay中もPlayerの球Colliderを表示し、Laser接触を黄色で確認できるようにする
	if (player_ && !lightDeath_.IsPlaying() && !stageGoal_.IsPlaying()) {
		ImGuiManager::GetInstance()->DrawPlayerCollisionDebug(
			player_->GetSphere(),
			cameraManager_->GetActiveCamera(),
			player_->IsColliding(),
			IsPlayerHitByHazard());
	}
	DrawStagePuzzleDebugUi();
	DrawStageEditorUi();
	ImGuiManager::GetInstance()->End();
	const int nextStageId = ImGuiManager::GetInstance()->TakeRequestedStageId();
	if (nextStageId >= 1 && nextStageId != GetStageId()) {
		// 明示保存していない編集は現在Stageのメモリだけに残し、切替成功時に破棄します。
		RequestStage(nextStageId);
	}

	PrepareStageRenderObjects();
}

// Sceneは表示条件と所有対象だけを渡し、鏡のE案内を含む描画準備はStageRenderContextへ任せます。
void Stage::PrepareStageRenderObjects()
{
	// 最後に到達した地点を基準にし、飛ばした地点も通過済みの見た目へ切り替えます。
	std::vector<std::string> checkpointNames;
	checkpointNames.reserve(checkpoints_.size());
	for (const auto& checkpoint : checkpoints_) { checkpointNames.push_back(checkpoint.name); }
	stageMapRuntime_.SetCheckpointProgress(checkpointNames, checkpointReached_ ? activeCheckpointIndex_ : -1);
	// 鏡の現在地を優先し、近くにない場合は呼び戻せる初期地点を一つだけ案内します。
	CarryableMirror* promptMirror = carryableMirror_.get();
	if (player_ && carryableMirror_ && !carryableMirror_->IsCarried() &&
		!carryableMirror_->CanBePickedUp(player_->GetPosition())) {
		promptMirror = nullptr;
		for (const auto& mirror : additionalCarryableMirrors_) {
			if (mirror && mirror->CanBePickedUp(player_->GetPosition())) {
				promptMirror = mirror.get();
				break;
			}
		}
		if (!promptMirror && carryableMirror_->CanReturnToStart(player_->GetPosition())) {
			promptMirror = carryableMirror_.get();
		}
		if (!promptMirror) {
			for (const auto& mirror : additionalCarryableMirrors_) {
				if (mirror && mirror->CanReturnToStart(player_->GetPosition())) {
					promptMirror = mirror.get();
					break;
				}
			}
		}
		if (!promptMirror) { promptMirror = lastDroppedMirror_ ? lastDroppedMirror_ : carryableMirror_.get(); }
	}
	StageRenderContext::Context renderContext{
		cameraManager_ ? cameraManager_->GetActiveCamera() : nullptr,
		stageLighting_,
		sceneObjects_.GetObjects(),
		stageMapRuntime_,
		fixedMirrors_,
		mirrorFloor_.get(),
		carryableMirror_.get(),
		player_.get(),
		*skyBox_,
		stagePauseOverlay_.get(),
		IsPausePlaying() &&
		!lightDeath_.IsPlaying() && (!stageStart_ || !stageStart_->IsPlaying()) &&
		ImGuiManager::GetInstance()->IsGameViewActive(),
		IsPausePlaying() && stageGoal_.IsPlaying() &&
		ImGuiManager::GetInstance()->IsGameViewActive() };
	// 発射元の見た目は同じStage照明とEditorの設定で描画前に準備します。
	renderContext.hazardLights = &hazardLights_;
	if (const auto* level = stageMapRepository_.GetLevelData()) {
		renderContext.moveLightScale = level->lighting.moveLightScale;
	}
	renderContext.additionalCarryableMirrors = &additionalCarryableMirrors_;
	renderContext.promptMirror = promptMirror;
	renderContext.focusPosition = focusedHazardType_ >= 0 ? &focusedHazardLastPosition_ : nullptr;
	renderContext.updateMirrorParticles = IsPausePlaying() &&
		ImGuiManager::GetInstance()->IsGameViewActive();
	StageRenderContext::Prepare(renderContext);
}

// 床影を3D描画に含めた後でTab・E・Pause案内を重ね、反射と画面提示の順番を保ちます。
void Stage::Draw()
{
	if (!isStageReady_) {
		return;
	}
	// ---------- 固定鏡の反射Textureを先に作成 ----------
	Engine::SrvManager::GetInstance()->PreDraw();
	StageReflectionRenderer::Context reflectionContext{};
	reflectionContext.directXCommon = Engine::DirectXCommon::GetInstance();
	reflectionContext.object3dCommon = object3dCommon_;
	reflectionContext.activeCamera = cameraManager_ ? cameraManager_->GetActiveCamera() : nullptr;
	reflectionContext.skyBox = skyBox_.get();
	reflectionContext.sceneObjects = &sceneObjects_.GetObjects();
	reflectionContext.stageMapRuntime = &stageMapRuntime_;
	reflectionContext.fixedMirrors = &fixedMirrors_;
	reflectionContext.mirrorFloor = fixedMirrors_.empty() ? nullptr : mirrorFloor_.get();
	reflectionContext.carryableMirror = carryableMirror_.get();
	reflectionContext.additionalCarryableMirrors = &additionalCarryableMirrors_;
	reflectionContext.player = player_.get();
	reflectionContext.lightPuzzle = &lightPuzzle_;
	reflectionContext.hazardLights = &hazardLights_;
	StageReflectionRenderer::DrawOne(reflectionContext, reflectionUpdateCursor_);

	// ---------- ゲーム画面への描画 ----------
	Engine::DirectXCommon::GetInstance()->PreDraw();
	StageSceneRenderer::Context sceneRendererContext{};
	sceneRendererContext.object3dCommon = object3dCommon_;
	sceneRendererContext.activeCamera = cameraManager_ ? cameraManager_->GetActiveCamera() : nullptr;
	sceneRendererContext.skyBox = skyBox_.get();
	sceneRendererContext.sceneObjects = &sceneObjects_.GetObjects();
	sceneRendererContext.floor = floor_;
	sceneRendererContext.drawStagePuzzle = !fixedMirrors_.empty();
	sceneRendererContext.stageMapRuntime = &stageMapRuntime_;
	sceneRendererContext.fixedMirrors = &fixedMirrors_;
	sceneRendererContext.mirrorFloor = fixedMirrors_.empty() ? nullptr : mirrorFloor_.get();
	sceneRendererContext.carryableMirror = carryableMirror_.get();
	sceneRendererContext.additionalCarryableMirrors = &additionalCarryableMirrors_;
	sceneRendererContext.player = player_.get();
	// Playerの接地位置に床影を描きます。
	sceneRendererContext.contactShadows = contactShadows_.get();
	// Player周囲の光は描画時の現在位置だけを読み、死亡・Goal中には表示しません。
	sceneRendererContext.playerGlow =
		ImGuiManager::GetInstance()->IsGameViewActive() &&
		!lightDeath_.IsPlaying() && !stageGoal_.IsPlaying() && !isPlayerBlinkHidden_
		? playerGlow_.get() : nullptr;
	sceneRendererContext.groundObbs = &collisionWorld_.GetSolidObbs();
	sceneRendererContext.playerShadowVisibility =
		(isPlayerBlinkHidden_ ? 0.0f : 1.0f) *
		lightDeath_.GetShadowVisibility() * stageGoal_.GetShadowVisibility();
	sceneRendererContext.warningLightDirection = stageLightWarning_.GetDirection();
	sceneRendererContext.warningLightStrength = stageLightWarning_.GetStrength();
	// 通常Lightは照明の所有者から現在のPlayer位置で評価し、危険Lightの予兆とは分けて渡します。
	if (player_) {
		const StageLighting::ShadowInfluence shadowLight =
			stageLighting_.GetShadowInfluence(player_->GetSphere().center);
		sceneRendererContext.ordinaryLightDirection = shadowLight.direction;
		sceneRendererContext.ordinaryLightStrength = shadowLight.strength;
	}
	sceneRendererContext.lighting = &stageLighting_;
	sceneRendererContext.lightPuzzle = &lightPuzzle_;
	sceneRendererContext.hazardLights = &hazardLights_;
	sceneRendererContext.goal = &stageGoal_;
	sceneRendererContext.drawParticles = true;
	StageSceneRenderer::Draw(sceneRendererContext);
	if (stagePauseOverlay_) {
		// HPはScene切替まで表示し、操作可能な時だけTab案内を右上へ重ねます。
		SceneRenderPipeline::DrawSprites(
			Engine::SpriteCommon::GetInstance(), stagePauseOverlay_->GetHpSprites());
		// 描画直前にも演出状態を確認し、死亡・Goal開始フレームに案内を残しません。
		if (IsPausePlaying() && CanEnterPause() && !Engine::SceneManager::GetInstance()->IsTransitionInProgress()) {
			SceneRenderPipeline::DrawSprites(
				Engine::SpriteCommon::GetInstance(), stagePauseOverlay_->GetTabSprites());
		}
		if (stagePauseOverlay_->IsFocusMarkerVisible()) {
			SceneRenderPipeline::DrawSprites(Engine::SpriteCommon::GetInstance(), stagePauseOverlay_->GetFocusSprites());
		}
		if (stagePauseOverlay_->IsPickupPromptVisible()) {
			// 鏡を拾える時だけ、3D描画後にE案内を鏡の上へ重ねます。
			SceneRenderPipeline::DrawSprites(
				Engine::SpriteCommon::GetInstance(), stagePauseOverlay_->GetPickupSprites());
		}
		if (stagePauseOverlay_->IsNoWarpPromptVisible() && IsPausePlaying()) {
			// 失敗案内は3Dの後に重ね、振動が終わったら自動で消します。
			SceneRenderPipeline::DrawSprites(
				Engine::SpriteCommon::GetInstance(), stagePauseOverlay_->GetNoWarpSprites());
		}
		if (!IsPausePlaying()) {
			SceneRenderPipeline::DrawSprites(
				Engine::SpriteCommon::GetInstance(), stagePauseOverlay_->GetPauseSprites());
			// P案内はルールを開く前に表示します。
			SceneRenderPipeline::DrawSprites(
				Engine::SpriteCommon::GetInstance(), stagePauseOverlay_->GetRuleGuideSprites());
		}
	}
	if (stageGoal_.IsOverlayVisible()) {
		// Cameraが光へ近づいた後だけ、3Dと案内の上から白いSpriteを重ねます。
		SceneRenderPipeline::DrawSprites(
			Engine::SpriteCommon::GetInstance(), stageGoal_.GetOverlaySprites());
	}

	// 操作方法はPで閉じるまで、ゲーム内の案内や演出より手前に重ねます。
	if (stagePauseOverlay_ && !IsPausePlaying() && stagePauseOverlay_->IsRuleVisible()) {
		SceneRenderPipeline::DrawSprites(
			Engine::SpriteCommon::GetInstance(), stagePauseOverlay_->GetRuleSprites());
	}

	// PostEffect・SwapChain・ImGui・Presentは、全Scene共通のPipelineへ任せます。
	SceneRenderPipeline::End(
		Engine::DirectXCommon::GetInstance(),
		cameraManager_ ? cameraManager_->GetActiveCamera() : nullptr);
	// 次のUpdateからBGMを読み込めるよう、最初の本編画面が出たことを記録します。
	stageBgm_.MarkFrameDrawn();
}

// Colliderを先に同期し、Game Viewでだけ開始演出・自動確認・Player入力を進めます。
bool Stage::UpdateStagePlayer(float deltaTime)
{
	if (!player_ || !floor_) {
		return false;
	}
	//衝突用
	RebuildCollisionWorld();
	const bool isGameViewActive = ImGuiManager::GetInstance()->IsGameViewActive();
	const bool isStageStartPlaying =
		isGameViewActive &&
		stageStart_ &&
		stageStart_->Update(deltaTime, *player_, *mainCamera_);
	if (isStageStartPlaying) {
		// 開始演出中はPlayer入力・Jump・Mirror操作を受け付けません。
		return true;
	}

	if (!isGameViewActive) {
		return false;
	}

	// 本編と自動検証の両方で、移動更新より前に鏡の所持状態を渡します。
	player_->SetMirrorCarried(carryableMirror_ && carryableMirror_->IsCarried());
	if (gameplaySmoke_.IsEnabled()) {
		// 自動検証ではCameraに影響されない世界+X方向へ歩かせます。
		Player::ControlInput smokeControl{};
		smokeControl.right = 1.0f;
		player_->UpdateWithControl(
			deltaTime,
			collisionWorld_.GetSolidObbs(),
			{ 0.0f, 0.0f, 1.0f },
			smokeControl);
		if (deltaTime > 0.0f) {
			stageGoal_.ApplyWalkableSurface(*player_);
		}
		return false;
	}

	// Game View内の構え操作だけを向き固定へ渡し、Inspector操作では構えません。
	const Vector2 mouse = Engine::Input::GetInstance()->GetMouseScreen();
	const bool isMirrorGuarding =
		carryableMirror_ &&
		carryableMirror_->IsCarried() &&
		ImGuiManager::GetInstance()->IsMouseOverGameView(mouse.x, mouse.y) &&
		((Engine::Input::GetInstance()->IsMouseButtonPressed(0) &&
			!carryableMirror_->IsHorizontalHeld() && !waitForVerticalGuardRelease_) ||
			Engine::Input::GetInstance()->IsMouseButtonPressed(1));
	player_->SetMirrorGuardMode(isMirrorGuarding);
	// 現在画面に映しているCameraの正面を渡し、WASDを画面基準の移動へ変換します。
	Vector3 cameraForward{ 0.0f, 0.0f, 1.0f };
	if (cameraManager_) {
		if (Engine::Camera* activeCamera = cameraManager_->GetActiveCamera()) {
			cameraForward = GetCameraForward(*activeCamera);
		}
	}
	player_->Update(deltaTime, collisionWorld_.GetSolidObbs(), cameraForward);
	if (deltaTime > 0.0f) {
		stageGoal_.ApplyWalkableSurface(*player_);
	}
	return false;
}

// 各鏡の現在の初期地点だけを少ない粒子で知らせ、鏡２は輪で区別します。
void Stage::UpdateCarryMirrorParticles(float deltaTime)
{
	constexpr float kInterval = 0.20f;
	constexpr unsigned int kWidthSteps = 7;
	mirrorParticleTimer_ += (std::max)(deltaTime, 0.0f);
	if (mirrorParticleTimer_ < kInterval) { return; }
	mirrorParticleTimer_ = std::fmod(mirrorParticleTimer_, kInterval);
	const float widthPhase = static_cast<float>(mirrorParticleStep_) / static_cast<float>(kWidthSteps - 1) * 2.0f - 1.0f;
	mirrorParticleStep_ = (mirrorParticleStep_ + 1) % kWidthSteps;
	const auto* camera = cameraManager_ ? cameraManager_->GetActiveCamera() : nullptr;
	StageMapObjectIndex index;
	if (const auto* level = stageMapRepository_.GetLevelData()) { index.Build(*level); }
	const auto& mirrorData = index.GetCarryableMirrors();
	const std::string firstName = !mirrorData.empty() && mirrorData.front() ? mirrorData.front()->name : carryableMirrorName_;
	const auto emit = [camera, widthPhase, &firstName](const CarryableMirror* mirror, const std::string& name) {
		if (!mirror || !mirror->IsActive()) { return; }
		const bool second = name != firstName;
		const char* group = second ? kSecondMirrorParticleGroup : kCarryMirrorParticleGroup;
		const float scale = second ? 3.5f : 1.5f;
		const auto emitAt = [&](const Vector3& center, const Vector3& normal) {
			// 鏡面に隠れないようCamera側へ寄せ、鏡の横幅を少しずつ巡回します。
			const float side = camera && Dot(Subtract(camera->GetTranslate(), center), normal) < 0.0f ? -1.0f : 1.0f;
			Vector3 across{ normal.z, 0.0f, -normal.x };
			across = Length(across) > 0.001f ? Normalize(across) : Vector3{ 1.0f, 0.0f, 0.0f };
			const float widthOffset = widthPhase * (std::max)(0.0f, mirror->GetMirror().GetWidth() * 0.5f - 0.45f);
			const Vector3 position{
				center.x + normal.x * side * 0.4f + across.x * widthOffset,
				center.y - mirror->GetMirror().GetHeight() * 0.5f + normal.y * side * 0.4f,
				center.z + normal.z * side * 0.4f + across.z * widthOffset };
			Engine::ParticleManager::GetInstance()->EmitPillarSparkle(group, 1, position, scale);
		};
		// 鏡を運んだ後も追いかけず、呼び戻し先の初期地点だけを知らせます。
		emitAt(mirror->GetStartPosition(), Vector3{ 0.0f, 0.0f, -1.0f });
	};
	emit(carryableMirror_.get(), carryableMirrorName_);
	for (size_t i = 0; i < additionalCarryableMirrors_.size() && i < additionalCarryableMirrorNames_.size(); ++i) {
		emit(additionalCarryableMirrors_[i].get(), additionalCarryableMirrorNames_[i]);
	}
}
// 到達した地点より先の目印に触れた時だけ、Playerと各鏡の復帰先を更新します。
void Stage::UpdateCheckpoint()
{
	if (!hasCheckpoint_ || !player_) { return; }
	if (!checkpointReached_) { activeCheckpointIndex_ = -1; }
	for (size_t index = static_cast<size_t>(activeCheckpointIndex_ + 1); index < checkpoints_.size(); ++index) {
		const auto& checkpoint = checkpoints_[index];
		if (Length(Subtract(player_->GetPosition(), checkpoint.position)) > checkpointRadius_) { continue; }
		activeCheckpointIndex_ = static_cast<int>(index);
		checkpointReached_ = true;
		// 到達前の初期地点の粒子を残さず、新しい地点へ案内を切り替えます。
		Engine::ParticleManager::GetInstance()->ClearParticles(kCarryMirrorParticleGroup);
		Engine::ParticleManager::GetInstance()->ClearParticles(kSecondMirrorParticleGroup);
		// 目印は床上、Playerの復帰位置は体の中心に合わせて少し上へ置きます。
		checkpointPosition_ = Add(checkpoint.position, Vector3{ 0.0f, 0.72f, 0.0f });
		// 一枚用の地点では、持っている鏡が２でも鏡１に持ち替え、鏡２は元の復帰先へ戻します。
		if (checkpoint.mirrorNames.size() == 1 && carryableMirror_ && carryableMirror_->IsCarried() &&
			carryableMirrorName_ != checkpoint.mirrorNames.front()) {
			for (size_t other = 0; other < additionalCarryableMirrors_.size() && other < additionalCarryableMirrorNames_.size(); ++other) {
				if (!additionalCarryableMirrors_[other] || additionalCarryableMirrorNames_[other] != checkpoint.mirrorNames.front()) { continue; }
				carryableMirror_->ResetForStage();
				additionalCarryableMirrors_[other]->SetCarried(true);
				std::swap(carryableMirror_, additionalCarryableMirrors_[other]);
				std::swap(carryableMirrorName_, additionalCarryableMirrorNames_[other]);
				if (other < additionalCheckpointMirrorPositions_.size()) {
					std::swap(checkpointMirrorPosition_, additionalCheckpointMirrorPositions_[other]);
				}
				lastDroppedMirror_ = nullptr;
				mirrorWarpHoldSeconds_ = 0.0f;
				mirrorWarpHoldEligible_ = false;
				break;
			}
		}
		checkpointMirrorPosition_ = carryableMirror_ ? carryableMirror_->GetStartPosition() : Vector3{};
		for (size_t slot = 0; slot < checkpoint.mirrorNames.size(); ++slot) {
			if (carryableMirror_ && checkpoint.mirrorNames[slot] == carryableMirrorName_) {
				checkpointMirrorPosition_ = checkpoint.mirrorPositions[slot];
				const bool wasActive = carryableMirror_->IsActive();
				carryableMirror_->SetActive(true);
				// 既に出現している鏡はその場に残し、未出現の鏡だけ新しい地点に出します。
				carryableMirror_->SetRespawnPosition(checkpointMirrorPosition_);
				if (!wasActive) { carryableMirror_->ResetForRespawn(); }
			}
			for (size_t other = 0; other < additionalCarryableMirrors_.size(); ++other) {
				if (additionalCarryableMirrors_[other] && other < additionalCarryableMirrorNames_.size() &&
					checkpoint.mirrorNames[slot] == additionalCarryableMirrorNames_[other]) {
					const bool wasActive = additionalCarryableMirrors_[other]->IsActive();
					additionalCarryableMirrors_[other]->SetActive(true);
					additionalCarryableMirrors_[other]->SetRespawnPosition(checkpoint.mirrorPositions[slot]);
					if (!wasActive) { additionalCarryableMirrors_[other]->ResetForRespawn(); }
					if (other < additionalCheckpointMirrorPositions_.size()) {
						additionalCheckpointMirrorPositions_[other] = checkpoint.mirrorPositions[slot];
					}
				}
			}
		}
		break;
	}
}
// 部品が一秒の消失を終えた後だけ、Stageが復帰位置と次Sceneを決めます。
void Stage::UpdateLightDeath(float deltaTime)
{
	if (!player_ || isLeavingForGameOver_) {
		return;
	}
	if (!lightDeath_.Update(*player_, stageLightWarning_, deltaTime)) {
		return;
	}

	const Vector3 respawnPosition = checkpointReached_ ? checkpointPosition_ : GetStagePlayerStartPosition();
	player_->ResetForRespawn(respawnPosition);
	// 復帰後は鏡を拾い直すまでワープできないよう、所持履歴と長押し状態を消します。
	lastDroppedMirror_ = nullptr;
	mirrorWarpHoldSeconds_ = 0.0f;
	mirrorWarpHoldEligible_ = false;
	playerInvulnerabilityRemaining_ = 0.0f;
	if (carryableMirror_) { carryableMirror_->ResetForStage(); }
	for (const auto& mirror : additionalCarryableMirrors_) {
		if (mirror) { mirror->ResetForStage(); }
	}
	if (lightDeath_.GetRemainingHp() == 0) {
		// 切替フェード中にも初期位置のPlayerが一瞬映らないよう、透明のまま待機します。
		player_->SetVisualOpacity(0.0f);
		stageLightWarning_.UpdateDeath(*player_, 1.0f);
		GameOverScene::SetRetryStageId(stageMapRepository_.GetStageId());
		isLeavingForGameOver_ = Engine::SceneManager::GetInstance()->ChangeSceneWithFade("GAME_OVER");
		return;
	}
	stageLightWarning_.Reset(*player_);
	if (cameraManager_ && mainCamera_) {
		stageCameraEvents_.ResetForRespawn(*cameraManager_);
		if (cameraController_) {
			// 距離・周回角度も含めて本編Cameraの初期視点へ戻します。
			cameraController_->ResetToInitialState(respawnPosition);
		}
	}
	lightDeath_.CompleteRespawn();
	// 復活直後の再接触を0.8秒防ぎ、その間だけPlayerを点滅させます。
	playerInvulnerabilityRemaining_ = 0.8f;
	blinkDuringPlayerInvulnerability_ = true;
	// 復帰したフレームから数字を減らし、消失演出中の表示を維持します。
	if (stagePauseOverlay_ && !stagePauseOverlay_->SetRemainingHp(lightDeath_.GetDisplayedHp())) {
		Logger::Log("Stage HP display failed: the number texture could not be updated.");
		isStageReady_ = false;
		PostQuitMessage(1);
	}
}

// 仕掛けを初期化し、中間地点へ戻る時だけHPと到達状態を引き継ぎます。
bool Stage::RestartFromCheckpoint()
{
	if (!player_) { return false; }
	const StageLightDeath savedHp = lightDeath_;
	const bool reached = checkpointReached_;
	const int reachedIndex = activeCheckpointIndex_;
	const Vector3 previousRespawn = checkpointPosition_;
	// 未保存の地点が消えた場合に備え、到達した地点までの名前を順番に控えます。
	std::vector<std::string> reachedNames;
	if (reached && reachedIndex >= 0) {
		for (size_t index = 0; index < checkpoints_.size() && index <= static_cast<size_t>(reachedIndex); ++index) {
			reachedNames.push_back(checkpoints_[index].name);
		}
	}
	// 再読込で鏡の数や操作対象が変わっても、別の鏡へ復帰位置を渡さないよう名前で記録します。
	struct MirrorStart { std::string name; Vector3 position; bool active; };
	std::vector<MirrorStart> mirrorStarts;
	if (carryableMirror_) { mirrorStarts.push_back({ carryableMirrorName_, carryableMirror_->GetStartPosition(), carryableMirror_->IsActive() }); }
	for (size_t index = 0; index < additionalCarryableMirrors_.size() && index < additionalCarryableMirrorNames_.size(); ++index) {
		if (additionalCarryableMirrors_[index]) {
			mirrorStarts.push_back({ additionalCarryableMirrorNames_[index], additionalCarryableMirrors_[index]->GetStartPosition(), additionalCarryableMirrors_[index]->IsActive() });
		}
	}
	if (!LoadStage(stageMapRepository_.GetStageId(), false)) { return false; }
	// 同じ地点が消えた時は、保存済みの中で最後に通過した地点を探します。
	activeCheckpointIndex_ = -1;
	for (auto name = reachedNames.rbegin(); name != reachedNames.rend() && activeCheckpointIndex_ < 0; ++name) {
		for (size_t index = 0; index < checkpoints_.size(); ++index) {
			if (checkpoints_[index].name == *name) { activeCheckpointIndex_ = static_cast<int>(index); break; }
		}
	}
	checkpointReached_ = activeCheckpointIndex_ >= 0;
	// 中間地点が残る場合だけHPを引き継ぎ、開始地点へのやり直しは初期HPを使います。
	if (checkpointReached_) {
		lightDeath_ = savedHp;
		lightDeath_.CompleteRespawn();
	}
	if (stagePauseOverlay_ && !stagePauseOverlay_->SetRemainingHp(lightDeath_.GetDisplayedHp())) {
		Logger::Log("Stage HP display failed: the number texture could not be updated.");
		isStageReady_ = false;
		PostQuitMessage(1);
		return false;
	}
	const bool sameCheckpoint = checkpointReached_ && !reachedNames.empty() &&
		checkpoints_[activeCheckpointIndex_].name == reachedNames.back();
	Vector3 respawn = GetStagePlayerStartPosition();
	if (sameCheckpoint) {
		respawn = previousRespawn;
	} else {
		// 戻り先が変わった場合は、その地点の鏡位置を使い、別の地点の値を引き継ぎません。
		mirrorStarts.clear();
		if (checkpointReached_) {
			const auto& checkpoint = checkpoints_[activeCheckpointIndex_];
			respawn = Add(checkpoint.position, Vector3{ 0.0f, 0.72f, 0.0f });
			// 選び直した地点までに有効化された鏡は、途中の一枚用地点でも残します。
			for (int point = 0; point <= activeCheckpointIndex_; ++point) {
				const auto& passed = checkpoints_[point];
				for (size_t slot = 0; slot < passed.mirrorNames.size() && slot < passed.mirrorPositions.size(); ++slot) {
					auto saved = std::find_if(mirrorStarts.begin(), mirrorStarts.end(), [&](const MirrorStart& entry) { return entry.name == passed.mirrorNames[slot]; });
					if (saved == mirrorStarts.end()) { mirrorStarts.push_back({ passed.mirrorNames[slot], passed.mirrorPositions[slot], true }); }
					else { saved->position = passed.mirrorPositions[slot]; saved->active = true; }
				}
			}
		}
	}
	if (checkpointReached_) { checkpointPosition_ = respawn; }
	const auto restoreMirrorStart = [&mirrorStarts](CarryableMirror* mirror, const std::string& name) {
		if (!mirror) { return; }
		const auto saved = std::find_if(mirrorStarts.begin(), mirrorStarts.end(),
			[&name](const MirrorStart& start) { return start.name == name; });
		if (saved != mirrorStarts.end()) {
			mirror->SetStartPosition(saved->position);
			mirror->SetActive(saved->active);
		}
		mirror->ResetForStage();
	};
	// 同じ名前の鏡だけを元の復帰先に戻し、未保存の鏡が消えた場合は読み直した配置を使います。
	restoreMirrorStart(carryableMirror_.get(), carryableMirrorName_);
	if (carryableMirror_) { checkpointMirrorPosition_ = carryableMirror_->GetStartPosition(); }
	for (size_t index = 0; index < additionalCarryableMirrors_.size() && index < additionalCarryableMirrorNames_.size(); ++index) {
		auto* mirror = additionalCarryableMirrors_[index].get();
		restoreMirrorStart(mirror, additionalCarryableMirrorNames_[index]);
		if (mirror && index < additionalCheckpointMirrorPositions_.size()) {
			additionalCheckpointMirrorPositions_[index] = mirror->GetStartPosition();
		}
	}
	// 開始演出やCameraの補間を残すと、復帰直後に元の着地点へ戻されます。
	if (stageStart_) { stageStart_->Cancel(); }
	player_->ResetForRespawn(respawn);
	stageLightWarning_.Reset(*player_);
	stageGoal_.ClearGoal();
	if (cameraManager_ && cameraController_) {
		stageCameraEvents_.ResetForRespawn(*cameraManager_);
		cameraController_->ResetToInitialState(respawn);
	}
	// やり直しは開始演出と点滅を省き、再接触だけを0.8秒防ぎます。
	playerInvulnerabilityRemaining_ = 0.8f;
	blinkDuringPlayerInvulnerability_ = false;
	isPlayerBlinkHidden_ = false;
	return true;
}

// 台座全体ではなく中央の光へ入った時に、PlayerとCameraのクリア演出を始めます。
void Stage::UpdateGoal()
{
	if (!player_ || isLeavingForClear_ || isLeavingForGameOver_ ||
		lightDeath_.IsPlaying() ||
		!stageGoal_.IsPlayerInLight(*player_) || !cameraManager_) {
		return;
	}
	if (Engine::Camera* camera = cameraManager_->GetActiveCamera()) {
		stageGoal_.Begin(*player_, *camera);
	}
}

// 固定鏡の位置・向きから、各鏡面用Cameraの反射行列を更新します。
void Stage::UpdateReflectionCameras()
{
	Engine::Camera* sourceCamera = cameraManager_ ? cameraManager_->GetActiveCamera() : nullptr;
	if (!sourceCamera) {
		return;
	}

	const Vector3 sourceForward = GetCameraForward(*sourceCamera);
	for (const auto& fixedMirror : fixedMirrors_) {
		if (fixedMirror) {
			fixedMirror->UpdateReflectionCamera(*sourceCamera, sourceForward);
		}
	}
	if (mirrorFloor_) {
		mirrorFloor_->UpdateReflectionCamera(*sourceCamera, sourceForward);
	}
}

// 固定鏡の配列外や無効な鏡をPuzzleへ渡さず、指定された一枚だけを返します。
FixedMirror* Stage::GetPuzzleMirror() const
{
	return puzzleMirrorIndex_ < fixedMirrors_.size() ? fixedMirrors_[puzzleMirrorIndex_].get() : nullptr;
}

// 鏡の状態を受け取り、Laser・Switch・DoorのPuzzle規則を専用部品へ任せます。
void Stage::UpdateLightPuzzle(float deltaTime)
{
	if (!chargeSwitch_ || !doorSwitch_ || !lightDoor_ ||
		!GetPuzzleMirror()) {
		return;
	}
	lightPuzzle_.Update(
		deltaTime,
		hazardLights_,
		GetPuzzleMirror(),
		chargeSwitch_,
		doorSwitch_,
		lightDoor_);
}

// 開始演出・通常追従・Event Cameraの優先順位で、Stage1のCameraを更新します。
void Stage::UpdateStageCamera(float deltaTime, bool isStageStartPlaying)
{
	if (!cameraManager_) {
		return;
	}

	if (ImGuiManager::GetInstance()->IsGameViewActive() && !isStageStartPlaying) {
		UpdateMainCamera();
		if (stageStart_ && mainCamera_ && stageStart_->IsCameraHandoffPlaying()) {
			// 通常Cameraの壁回避・追従結果へ、開始演出Cameraを滑らかに近づけます。
			stageStart_->UpdateCameraHandoff(deltaTime, *mainCamera_);
		}
		if (player_) {
			// Event Cameraを通常の構え・注目より優先し、従来の切替条件を保ちます。
			stageCameraEvents_.UpdateEventCamera(
				*player_, *cameraManager_, collisionWorld_.GetCameraBoundaryObbs(), deltaTime);
			if (const std::string status = stageCameraEvents_.ConsumeStatus(); !status.empty()) {
				stageEditor_.SetReloadStatus(status);
			}
		}
	} else if (!stageCameraEvents_.GetActiveEventCameraName().empty()) {
		// Edit Viewではイベントカメラへ自動切替せず、編集用のMainCameraを維持します。
		stageCameraEvents_.RestoreMainCamera(*cameraManager_);
	}
	cameraManager_->Update();
}

// Player位置・向き・壁回避の結果から、通常追従Cameraを更新します。
void Stage::UpdateMainCamera()
{
	if (!player_ || !cameraController_) {
		return;
	}
	stageCameraEvents_.UpdateCameraArea(*player_, *cameraController_);
	// 携帯Mirrorを持っている間は、構え操作でCameraの通常距離が近付かないようにします。
	// 壁がCameraとPlayerの間にある時だけは、CameraControllerの壁回避が優先されます。
	cameraController_->SetDistanceLock(carryableMirror_ && carryableMirror_->IsCarried());
	if (const std::string status = stageCameraEvents_.ConsumeStatus(); !status.empty()) {
		stageEditor_.SetReloadStatus(status);
	}

	// 通常時のCameraは、矢印キー一回につき一段階だけ位置を変更する
	Engine::Input* input = Engine::Input::GetInstance();
	const Vector2 mouse = input->GetMouseScreen();
	const bool verticalGuard = carryableMirror_ && carryableMirror_->IsCarried() && !carryableMirror_->IsHorizontalHeld() &&
		!waitForVerticalGuardRelease_ &&
		ImGuiManager::GetInstance()->IsMouseOverGameView(mouse.x, mouse.y) && input->IsMouseButtonPressed(0);
	const bool wasFocused = focusedHazardType_ >= 0;
	const bool wasGuarding = wasVerticalGuard_;
	// 鏡を置いた時・横にした時は、その時のCamera方向を残します。
	const bool releasedMirror = wasFocusMirrorCarried_ &&
		(!carryableMirror_ || !carryableMirror_->IsCarried() || carryableMirror_->IsHorizontalHeld());
	Vector3 focusedPosition{};
	const bool focused = UpdateHazardFocus(focusedPosition, verticalGuard);
	// 注目開始時の向きを基準にし、移動中のPlayer回転がCamera目標へ連鎖しないようにします。
	if (focused && !wasFocused) { focusCameraAnchorYaw_ = player_->GetFacingYaw(); hasPreviousFocusRelativeYaw_ = false; }
	// 構え始めは移動後のPlayerの後方を基準にし、鏡の正面へ回り込みません。
	if (focused && verticalGuard && !wasGuarding) { focusCameraAnchorYaw_ = player_->GetFacingYaw(); hasPreviousFocusRelativeYaw_ = false; }
	// 注目と構えを終えたら現在の位置から初期の目標角度・距離へ戻します。
	if (!verticalGuard && !focused && (wasFocused || wasGuarding)) {
		if (releasedMirror) {
			// 補間中の目標角度も現在値へ止め、解除後にLightを追わないようにします。
			cameraController_->SetOrbitYaw(cameraController_->GetOrbitYaw());
		} else {
			// 構え・注目だけを解除した時は、開始時の通常視点へ滑らかに戻します。
			cameraController_->ReturnToInitialView();
		}
	}
	// 鏡を離す・横にする時は現在の視線を保持し、新しい構えでは通常の追従へ戻します。
	if (releasedMirror && wasFocused) {
		cameraController_->KeepFocusViewYaw(true);
	} else if (verticalGuard && !wasGuarding) {
		cameraController_->KeepFocusViewYaw(false);
	}
	cameraController_->SetGuardViewEnabled(verticalGuard);
	cameraController_->SetFocusViewEnabled(focused);
	if (focused) { cameraController_->SetFocusViewTarget(focusedPosition); }
	bool isCameraStepInput = false;
	if (focused) {
		// 注目先の高さは使わず、PlayerとLightの水平方向だけをCameraの後方角度にします。
		const Vector3 delta = Subtract(focusedPosition, player_->GetPosition());
		if (delta.x * delta.x + delta.z * delta.z > 0.0001f) {
			// 鏡を正面側から見る向きへ急反転しないよう、Player後方の範囲で注目します。
			const float desiredYaw = std::atan2(delta.x, delta.z);
			const float relativeYaw = std::remainder(desiredYaw - focusCameraAnchorYaw_, 6.283185307f);
			// 構え中も注目先を横へ追えるよう、反転を避ける後方範囲まで使います。
			const float focusYawLimit = 1.35f;
			const float safeYaw = focusCameraAnchorYaw_ + std::clamp(relativeYaw, -focusYawLimit, focusYawLimit);
			// 注目中は構えの有無にかかわらず、壁から離れられる角度を一度だけ選びます。
			cameraController_->SetGuardBehindYaw(safeYaw, collisionWorld_.GetCameraBoundaryObbs());
			// 壁回避候補も注目開始方向の裏側まで回らないようにします。
			const float wallYaw = std::remainder(cameraController_->GetTargetOrbitYaw() - focusCameraAnchorYaw_, 6.283185307f);
			const float finalYaw = focusCameraAnchorYaw_ + std::clamp(wallYaw, -focusYawLimit, focusYawLimit);
			// 注目先が背後の境界を越えた時は、中央を横切らず安全な反対側へ切り替えます。
			const bool crossesBehind = hasPreviousFocusRelativeYaw_ &&
				std::abs(relativeYaw - previousFocusRelativeYaw_) > 3.141592654f;
			// 壁で切替先が正面寄りになる時は、光源が画面下へ外れない位置まで待ちます。
			const float wallTurn = std::abs(std::remainder(finalYaw - safeYaw, 6.283185307f));
			const float cutThreshold = wallTurn > 1.0f ? 2.55f : 3.021592654f;
			if (!crossesBehind || (std::abs(relativeYaw) < cutThreshold && cameraController_->TryCutFocusOrbit(finalYaw, collisionWorld_.GetCameraBoundaryObbs()))) {
				cameraController_->SetOrbitYaw(finalYaw);
				previousFocusRelativeYaw_ = relativeYaw;
				hasPreviousFocusRelativeYaw_ = true;
			} else {
				// 切替先が壁なら、通り抜けず元の角度で安全な位置を待ちます。
				cameraController_->SetOrbitYaw(cameraController_->GetOrbitYaw());
			}
		}
	} else if (verticalGuard) {
		// 縦構え中はPlayerの後方を保ち、手動Camera入力を受け付けません。
		cameraController_->SetGuardBehindYaw(player_->GetFacingYaw(), collisionWorld_.GetCameraBoundaryObbs());
	} else {
		// 手動Camera操作を始めたら、鏡を離した時の視線保持を滑らかに解除します。
		if (input->TriggerKey(DIK_LEFT) || input->TriggerKey(DIK_RIGHT) || input->TriggerKey(DIK_UP) ||
			input->TriggerKey(DIK_DOWN) || input->TriggerKey(DIK_R)) {
			cameraController_->KeepFocusViewYaw(false);
		}
		// 構え・注目がない時だけ、従来のCamera操作を使います。
		if (input->TriggerKey(DIK_LEFT)) {
			isCameraStepInput |= cameraController_->TryStepOrbit(1, collisionWorld_.GetCameraBoundaryObbs());
		} else if (input->TriggerKey(DIK_RIGHT)) {
			isCameraStepInput |= cameraController_->TryStepOrbit(-1, collisionWorld_.GetCameraBoundaryObbs());
		}
		if (input->TriggerKey(DIK_UP)) {
			isCameraStepInput |= cameraController_->TryStepDistance(1, collisionWorld_.GetCameraBoundaryObbs());
		} else if (input->TriggerKey(DIK_DOWN)) {
			isCameraStepInput |= cameraController_->TryStepDistance(-1, collisionWorld_.GetCameraBoundaryObbs());
		}
		if (input->TriggerKey(DIK_R)) { cameraController_->ResetBehindTarget(player_->GetFacingYaw()); }
	}

	// Playerの進行方向だけを渡し、先読みと自動リセンターに使用する
	cameraController_->Update(
		Engine::DirectXCommon::GetInstance()->GetDeltaTime(),
		player_->GetPosition(),
		player_->GetMoveDirection(),
		isCameraStepInput,
		collisionWorld_.GetCameraBoundaryObbs());
}

// Cameraのワールド行列から、Player移動に使う正面方向を返します。
Vector3 Stage::GetCameraForward(const Engine::Camera& camera) const
{
	// このプロジェクトでは、カメラのローカル座標 +Z が正面です。
	const Matrix4x4& worldMatrix = camera.GetWorldMatrix();
	return Normalize({ worldMatrix.m[2][0], worldMatrix.m[2][1], worldMatrix.m[2][2] });
}

// Player開始位置、持てるMirror位置、StageStart演出設定を読込済みLevelDataから反映します。
void Stage::ApplyStageStartSettings(
	const LevelLoader::ObjectData* playerStartData,
	const LevelLoader::ObjectData* carryableMirrorData,
	const MapChipField::Chip* csvPlayerStartChip)
{
	// P0がCSVにあればJSONのPlayerStartより優先します。
	// Hot Reload時にはPlayerを移動させないため、実際の配置はInitializeで一度だけ行います。
	hasStagePlayerStart_ = csvPlayerStartChip != nullptr || playerStartData != nullptr;
	if (csvPlayerStartChip) {
		stagePlayerStartPosition_ = stageMapRepository_.GetMapChipField().GetPosition(
			*csvPlayerStartChip,
			kStageMapChipOrigin,
			kStageMapChipCellSize);
		stagePlayerStartPosition_.y = kStageMapChipPlayerY;
	} else if (playerStartData) {
		stagePlayerStartPosition_ = playerStartData->translation;
	}

	if (carryableMirror_ && !checkpointReached_) {
		// 開始位置が変わった時だけ更新し、無関係な再読込で置いた鏡を移動しません。
		const Vector3 desired = carryableMirrorData ? carryableMirrorData->translation : kDefaultCarryableMirrorPosition;
		if (Length(Subtract(carryableMirror_->GetStartPosition(), desired)) > 0.001f) {
			carryableMirror_->SetStartPosition(desired);
		}
	}
	// Stage間で未指定の開始演出値を引き継がないよう、各読込の既定値へ戻します。
	stageStartSettings_ = {};
	const LevelLoader::LevelData* levelData = stageMapRepository_.GetLevelData();
	if (levelData && levelData->hasStageStart) {
		stageStartSettings_.duration = levelData->stageStart.duration;
		stageStartSettings_.playerAirHeight = levelData->stageStart.playerAirHeight;
		stageStartSettings_.cameraFrontDistance = levelData->stageStart.cameraFrontDistance;
		stageStartSettings_.cameraFrontHeight = levelData->stageStart.cameraFrontHeight;
		stageStartSettings_.cameraOrbitAngle = levelData->stageStart.cameraOrbitAngle;
		stageStartSettings_.cameraHandoffDuration = levelData->stageStart.cameraHandoffDuration;
	}
}

// Editorで変更した通常3D配置物とCamera Eventを、再生成せず反映します。
void Stage::ApplyStageRuntimeEdits(
	const std::vector<const LevelLoader::ObjectData*>& additionalObjects,
	const std::vector<const LevelLoader::ObjectData*>& eventTriggerDataList,
	const std::vector<const LevelLoader::ObjectData*>& eventCameraDataList,
	const std::vector<const LevelLoader::ObjectData*>& cameraAreaDataList)
{
	stageMapRuntime_.ApplyEdits(additionalObjects);
	stageCameraEvents_.ApplyEdits(
		eventTriggerDataList,
		eventCameraDataList,
		cameraAreaDataList);
}

// JSONの床TransformとBOX Colliderを、Stage1が所有する床へ反映します。
void Stage::ApplyFloorData(const LevelLoader::ObjectData& floorData)
{
	if (!floor_) {
		return;
	}

	floor_->SetTranslate(floorData.translation);
	floor_->SetRotate(floorData.rotation);
	floor_->SetScale(floorData.scaling);
	if (floorData.hasCollider && floorData.collider.type == "BOX") {
		collisionWorld_.SetFloorLocalShape(
			floorData.collider.center,
			{
				std::abs(floorData.collider.size.x) * 0.5f,
				std::abs(floorData.collider.size.y) * 0.5f,
				std::abs(floorData.collider.size.z) * 0.5f,
			});
	}
}

// 読込済みJSON/CSVの必要なモデルを先に仮生成し、成功後に床・鏡・Cameraへ反映します。
bool Stage::ApplyStageMapData(bool rebuildRuntimeObjects)
{
	// JSONのObjectDataを分類し、既存の床・鏡・Camera・追加モデルへ反映する中心処理です。
	const LevelLoader::LevelData* levelData = stageMapRepository_.GetLevelData();
	if (!levelData || !floor_) {
		return false;
	}

	// JSONのタグとobject_typeの分類は、SceneではなくLevel用のIndexへ任せます。
	StageMapObjectIndex objectIndex;
	objectIndex.Build(*levelData);
	const LevelLoader::ObjectData* floorData = objectIndex.GetFloor();
	const LevelLoader::ObjectData* playerStartData = objectIndex.GetPlayerStart();
	const auto& checkpointDataList = objectIndex.GetCheckpoints();
	const LevelLoader::ObjectData* carryableMirrorData = objectIndex.GetCarryableMirror();
	const auto& carryableMirrorDataList = objectIndex.GetCarryableMirrors();
	const auto& checkpointMirrorDataList = objectIndex.GetCheckpointMirrors();
	const LevelLoader::ObjectData* chargeSwitchData = objectIndex.GetChargeSwitch();
	const LevelLoader::ObjectData* mirrorFloorData = objectIndex.GetMirrorFloor();
	const LevelLoader::ObjectData* orbitLightData = objectIndex.GetOrbitLight();
	const auto& staticLightData = objectIndex.GetStaticLights();
	const auto& movingLightData = objectIndex.GetMovingLights();
	const std::vector<const LevelLoader::ObjectData*>& mirrorDataList = objectIndex.GetFixedMirrors();
	std::vector<const LevelLoader::ObjectData*> additionalObjects = objectIndex.GetRuntimeObjects();
	const std::vector<const LevelLoader::ObjectData*>& eventTriggerDataList = objectIndex.GetEventTriggers();
	const std::vector<const LevelLoader::ObjectData*>& eventCameraDataList = objectIndex.GetEventCameras();
	const std::vector<const LevelLoader::ObjectData*>& cameraAreaDataList = objectIndex.GetCameraAreas();
	// Chipの対応表とObjectData生成はFactoryへ任せ、Sceneは採用順だけを決めます。
	StageMapChipFactory::StageChipData mapChipData = StageMapChipFactory::BuildStageData(
		stageMapRepository_.GetMapChipField(), kStageMapChipOrigin, kStageMapChipCellSize, kStageMapChipFloorY);
	for (const LevelLoader::ObjectData& blockData : mapChipData.blockData) {
		additionalObjects.push_back(&blockData);
	}

	// 床はPlayerの足場として必須です。固定鏡は設計を始めたばかりのStageでは空も許します。
	if (!floorData) {
		return false;
	}
	// 不正なLight設定は採用前に拒否し、描けない光だけの判定を作りません。
	if (staticLightData.size() > 16) {
		return false;
	}
	std::vector<LaserSegment> staticLights;
	staticLights.reserve(staticLightData.size());
	const auto isFinitePosition = [](const Vector3& position)
	{
		return std::isfinite(position.x) && std::isfinite(position.y) && std::isfinite(position.z);
	};
	StageHazardLights::MovingLightPositions movingPositions{};
	if (objectIndex.HasMovingLightSetup()) {
		for (const LevelLoader::ObjectData* light : movingLightData) {
			if (!light || !isFinitePosition(light->translation)) { return false; }
			// 旧マップで固定鏡がなく非表示だった回転Lightは、値を残したまま有効化しません。
			const auto* setup = objectIndex.GetMovingLightSetup();
			if (!setup->eventId.empty() && light->name == setup->eventId) { continue; }
			// 種類と格納先の対応はLight側へ任せ、同じ処理でJSONの位置を追加します。
			movingPositions.Add(light->objectType, light->translation);
		}
	} else {
		// 明示設定がない旧JSONでは、現在のStage1と同じ位置と時間変化を維持します。
		movingPositions = StageHazardLights::MakeLegacyMovingLightPositions();
		if (orbitLightData) { movingPositions.orbit = { orbitLightData->translation }; }
	}
	const size_t maximumMovingLights = StageHazardLights::kMaximumMovingLightsPerType;
	if (movingPositions.ceilingSweep.size() > maximumMovingLights || movingPositions.horizontalMove.size() > maximumMovingLights ||
		movingPositions.bottomPulse.size() > maximumMovingLights || movingPositions.orbit.size() > maximumMovingLights) {
		return false;
	}
	for (const LevelLoader::ObjectData* light : staticLightData) {
		if (!light || light->controlPoints.size() != 1 ||
			!isFinitePosition(light->translation) || !isFinitePosition(light->controlPoints.front()) ||
			Length(Subtract(light->controlPoints.front(), light->translation)) <= 0.0001f) {
			return false;
		}
		staticLights.push_back({ light->translation, light->controlPoints.front(), false, 0 });
	}
	if ((orbitLightData && !isFinitePosition(orbitLightData->translation)) ||
		(chargeSwitchData && (!isFinitePosition(chargeSwitchData->translation) ||
		!std::isfinite(chargeSwitchData->scaling.x) || chargeSwitchData->scaling.x <= 0.0f)) ||
		(mirrorFloorData && (!isFinitePosition(mirrorFloorData->translation) ||
			!std::isfinite(mirrorFloorData->scaling.x) || !std::isfinite(mirrorFloorData->scaling.y) ||
			mirrorFloorData->scaling.x <= 0.0f || mirrorFloorData->scaling.y <= 0.0f))) {
		return false;
	}

	// 鏡は最大二枚で、各中間地点には必ず鏡１の位置が必要です。
	if (carryableMirrorDataList.size() > 2) { return false; }
	std::vector<CheckpointPlacement> newCheckpoints;
	for (const auto* checkpoint : checkpointDataList) {
		if (!checkpoint || !isFinitePosition(checkpoint->translation) ||
			!std::isfinite(checkpoint->scaling.x) || checkpoint->scaling.x <= 0.0f ||
			(checkpointDataList.size() > 1 && checkpoint->name.empty())) { return false; }
		for (const auto& existing : newCheckpoints) {
			if (existing.name == checkpoint->name) { return false; }
		}
		CheckpointPlacement placement{};
		placement.name = checkpoint->name;
		placement.position = checkpoint->translation;
		for (const auto* mirrorPosition : checkpointMirrorDataList) {
			if (!mirrorPosition || !isFinitePosition(mirrorPosition->translation)) { return false; }
			const bool belongs = mirrorPosition->checkpointId == checkpoint->name ||
				(checkpointDataList.size() == 1 && mirrorPosition->checkpointId.empty());
			if (!belongs) { continue; }
			std::string mirrorName = mirrorPosition->eventId;
			if (mirrorName.empty() && carryableMirrorDataList.size() == 1) {
				mirrorName = carryableMirrorDataList.front()->name;
			}
			bool exists = false;
			for (const auto* mirror : carryableMirrorDataList) {
				if (mirror && mirror->name == mirrorName) { exists = true; break; }
			}
			if (!exists || std::find(placement.mirrorNames.begin(), placement.mirrorNames.end(), mirrorName)
				!= placement.mirrorNames.end()) { return false; }
			placement.mirrorNames.push_back(mirrorName);
			placement.mirrorPositions.push_back(mirrorPosition->translation);
		}
		if (!carryableMirrorDataList.empty() &&
			std::find(placement.mirrorNames.begin(), placement.mirrorNames.end(), carryableMirrorDataList[0]->name)
			== placement.mirrorNames.end()) { return false; }

		newCheckpoints.push_back(std::move(placement));
	}
	// 対応する中間地点がない座標を見落として成功扱いしません。
	for (const auto* mirrorPosition : checkpointMirrorDataList) {
		if (!mirrorPosition) { return false; }
		bool found = checkpointDataList.size() == 1 && mirrorPosition->checkpointId.empty();
		for (const auto& checkpoint : newCheckpoints) {
			if (!mirrorPosition->checkpointId.empty() && checkpoint.name == mirrorPosition->checkpointId) { found = true; }
		}
		if (!found) { return false; }
	}
	// 複数枚では名前を識別子にし、持ち替え後も各JSONと復帰位置を対応させます。
	for (size_t index = 0; index < carryableMirrorDataList.size(); ++index) {
		const auto* data = carryableMirrorDataList[index];
		if (!data || !isFinitePosition(data->translation) ||
			(carryableMirrorDataList.size() > 1 && data->name.empty())) {
			return false;
		}
		for (size_t other = 0; other < index; ++other) {
			if (carryableMirrorDataList[other]->name == data->name) { return false; }
		}
	}
	const auto findMirrorIndex = [&carryableMirrorDataList](const std::string& name) {
		for (size_t index = 0; index < carryableMirrorDataList.size(); ++index) {
			if (carryableMirrorDataList[index]->name == name) { return index; }
		}
		return carryableMirrorDataList.size();
	};
	bool keepMirrors = !carryableMirrorName_.empty() &&
		additionalCarryableMirrors_.size() + 1 == carryableMirrorDataList.size() &&
		additionalCarryableMirrorNames_.size() == additionalCarryableMirrors_.size() &&
		findMirrorIndex(carryableMirrorName_) < carryableMirrorDataList.size();
	for (const auto& name : additionalCarryableMirrorNames_) {
		keepMirrors = keepMirrors && findMirrorIndex(name) < carryableMirrorDataList.size();
	}
	std::vector<std::unique_ptr<CarryableMirror>> rebuiltAdditionalMirrors;
	std::vector<std::string> rebuiltAdditionalNames;
	std::unique_ptr<CarryableMirror> rebuiltPrimaryMirror;
	std::string rebuiltPrimaryName;
	if (!keepMirrors && !carryableMirrorDataList.empty()) {
		// 今操作している鏡が残るならそのまま使い、追加・削除で別の鏡と入れ替えません。
		rebuiltPrimaryName = findMirrorIndex(carryableMirrorName_) < carryableMirrorDataList.size()
			? carryableMirrorName_ : carryableMirrorDataList.front()->name;
		const auto hasExisting = [this](const std::string& name) {
			if (carryableMirror_ && carryableMirrorName_ == name) { return true; }
			for (size_t index = 0; index < additionalCarryableMirrorNames_.size(); ++index) {
				if (additionalCarryableMirrorNames_[index] == name && additionalCarryableMirrors_[index]) { return true; }
			}
			return false;
		};
		for (const auto* data : carryableMirrorDataList) {
			std::unique_ptr<CarryableMirror> created;
			if (!hasExisting(data->name)) {
				created = StageMirrorFactory::CreateCarryableMirror(
					object3dCommon_, data->fileName.empty() ? "debug/plane.obj" : data->fileName,
					data->translation, 3.6f, 3.6f);
				if (!created) { return false; }
			}
			if (data->name == rebuiltPrimaryName) {
				rebuiltPrimaryMirror = std::move(created);
			} else {
				rebuiltAdditionalNames.push_back(data->name);
				rebuiltAdditionalMirrors.push_back(std::move(created));
			}
		}
	}
	// Mirrorタグの数だけ固定鏡を作るため、JSONへMirrorを追加すれば複数配置できます。
	const bool rebuildFixedMirrors =
		rebuildRuntimeObjects || fixedMirrors_.size() != mirrorDataList.size();
	std::vector<std::unique_ptr<FixedMirror>> rebuiltFixedMirrors;
	if (rebuildFixedMirrors) {
		if (!StageMirrorFactory::CreateFixedMirrors(object3dCommon_, mirrorDataList, rebuiltFixedMirrors)) {
			return false;
		}
	} else {
		// 編集反映の途中でnullptrに当たり、床などだけ新しくならないよう先に確認します。
		for (size_t index = 0; index < fixedMirrors_.size(); ++index) {
			if (!fixedMirrors_[index] || !mirrorDataList[index]) {
				return false;
			}
		}
	}

	StageMapRuntime rebuiltMapRuntime;
	// Runtime自身がFactoryで仮生成し、成功した一覧だけを後で採用します。
	if (rebuildRuntimeObjects && !rebuiltMapRuntime.Rebuild(additionalObjects, object3dCommon_)) {
		return false;
	}

	// 名前が一致する再読込では所持・位置・最後に置いた鏡を維持します。
	if (!keepMirrors && !carryableMirrorDataList.empty()) {
		// 名前で既存の鏡を移し替え、生成に失敗する可能性がなくなってから所有を更新します。
		const auto takeExisting = [this](const std::string& name) -> std::unique_ptr<CarryableMirror> {
			if (carryableMirror_ && carryableMirrorName_ == name) { return std::move(carryableMirror_); }
			for (size_t index = 0; index < additionalCarryableMirrorNames_.size(); ++index) {
				if (additionalCarryableMirrorNames_[index] == name) {
					return std::move(additionalCarryableMirrors_[index]);
				}
			}
			return nullptr;
		};
		auto primary = takeExisting(rebuiltPrimaryName);
		if (!primary) { primary = std::move(rebuiltPrimaryMirror); }
		for (size_t index = 0; index < rebuiltAdditionalNames.size(); ++index) {
			auto existing = takeExisting(rebuiltAdditionalNames[index]);
			if (existing) { rebuiltAdditionalMirrors[index] = std::move(existing); }
		}
		bool lastStillExists = primary.get() == lastDroppedMirror_;
		for (const auto& mirror : rebuiltAdditionalMirrors) {
			lastStillExists = lastStillExists || mirror.get() == lastDroppedMirror_;
		}
		if (!lastStillExists) { lastDroppedMirror_ = nullptr; }
		carryableMirror_ = std::move(primary);
		carryableMirrorName_ = rebuiltPrimaryName;
		additionalCarryableMirrors_ = std::move(rebuiltAdditionalMirrors);
		additionalCarryableMirrorNames_ = std::move(rebuiltAdditionalNames);
		carryableMirrorData = carryableMirrorDataList[findMirrorIndex(carryableMirrorName_)];
	} else if (keepMirrors) {
		carryableMirrorData = carryableMirrorDataList[findMirrorIndex(carryableMirrorName_)];
	}
	// 到達前の初期配置はJSONに従い、途中からの鏡は非表示・判定なしで待機させます。
	if (!checkpointReached_) {
		const auto applyStartVisibility = [&](CarryableMirror* mirror, const std::string& name) {
			const size_t index = findMirrorIndex(name);
			if (mirror && index < carryableMirrorDataList.size()) { mirror->SetActive(!carryableMirrorDataList[index]->spawnOnCheckpoint); }
		};
		applyStartVisibility(carryableMirror_.get(), carryableMirrorName_);
		for (size_t index = 0; index < additionalCarryableMirrors_.size() && index < additionalCarryableMirrorNames_.size(); ++index) {
			applyStartVisibility(additionalCarryableMirrors_[index].get(), additionalCarryableMirrorNames_[index]);
		}
		if (lastDroppedMirror_ && !lastDroppedMirror_->IsActive()) { lastDroppedMirror_ = nullptr; }
	}
	// 鏡ごとの位置は現在の初期地点を基準にし、対象地点に指定された鏡だけ移動します。
	additionalCheckpointMirrorPositions_.clear();
	for (const auto& mirror : additionalCarryableMirrors_) {
		additionalCheckpointMirrorPositions_.push_back(mirror ? mirror->GetStartPosition() : Vector3{});
	}
	// 失敗し得る生成が終わってから、Sceneが所有する状態をまとめて更新します。
	ApplyStageStartSettings(playerStartData, carryableMirrorData, mapChipData.playerStartChip);
	// 追加の鏡も自分のJSON座標だけを反映し、別の鏡を動かしません。
	if (!checkpointReached_) {
		for (size_t index = 0; index < additionalCarryableMirrors_.size(); ++index) {
			const size_t dataIndex = findMirrorIndex(additionalCarryableMirrorNames_[index]);
			if (dataIndex < carryableMirrorDataList.size() && additionalCarryableMirrors_[index] &&
				Length(Subtract(additionalCarryableMirrors_[index]->GetStartPosition(), carryableMirrorDataList[dataIndex]->translation)) > 0.001f) {
				additionalCarryableMirrors_[index]->SetStartPosition(carryableMirrorDataList[dataIndex]->translation);
			}
		}
	}
	// 以前到達した名前が残る場合は、新しいJSON上の同じ地点を復帰先にします。
	std::string reachedName;
	if (checkpointReached_ && activeCheckpointIndex_ >= 0 &&
		static_cast<size_t>(activeCheckpointIndex_) < checkpoints_.size()) {
		reachedName = checkpoints_[activeCheckpointIndex_].name;
	}
	checkpoints_ = std::move(newCheckpoints);
	activeCheckpointIndex_ = -1;
	if (checkpointReached_) {
		for (size_t index = 0; index < checkpoints_.size(); ++index) {
			if (checkpoints_[index].name == reachedName) { activeCheckpointIndex_ = static_cast<int>(index); break; }
		}
		if (activeCheckpointIndex_ < 0) { checkpointReached_ = false; }
	}
	hasCheckpoint_ = !checkpoints_.empty();
	if (hasCheckpoint_) {
		const auto& checkpoint = checkpoints_[checkpointReached_ ? activeCheckpointIndex_ : 0];
		// JSONの座標は床上の目印を表し、Playerはそこから体の高さ分だけ上へ戻します。
		checkpointPosition_ = Add(checkpoint.position, Vector3{ 0.0f, 0.72f, 0.0f });
		checkpointRadius_ = 2.0f;
		checkpointMirrorPosition_ = carryableMirror_ ? carryableMirror_->GetStartPosition() : Vector3{};
		for (size_t index = 0; index < checkpoint.mirrorNames.size(); ++index) {
			if (checkpoint.mirrorNames[index] == carryableMirrorName_) {
				checkpointMirrorPosition_ = checkpoint.mirrorPositions[index];
			}
			for (size_t other = 0; other < additionalCarryableMirrorNames_.size(); ++other) {
				if (checkpoint.mirrorNames[index] == additionalCarryableMirrorNames_[other]) {
					additionalCheckpointMirrorPositions_[other] = checkpoint.mirrorPositions[index];
				}
			}
		}
		if (checkpointReached_) {
			if (carryableMirror_) { carryableMirror_->SetStartPosition(checkpointMirrorPosition_); }
			for (size_t index = 0; index < additionalCarryableMirrors_.size(); ++index) {
				if (additionalCarryableMirrors_[index]) {
					additionalCarryableMirrors_[index]->SetStartPosition(additionalCheckpointMirrorPositions_[index]);
				}
			}
		}
	} else {
		checkpointReached_ = false;
	}
	// Lighting未指定のStageへ、直前Stageの色や明るさを持ち越しません。
	stageLighting_.InitializeDefaults();
	stageLighting_.ApplyLevel(levelData->hasLighting ? &levelData->lighting : nullptr);
	ApplyFloorData(*floorData);
	// JSONがないStageへ前の配置を持ち越さず、固定LightをStage単位で入れ替えます。
	hazardLights_.SetStaticLights(std::move(staticLights));
	// Lightの上限と座標を事前確認してから全配置を確定し、Stage間で持ち越しません。
	hasExplicitMovingLights_ = objectIndex.HasMovingLightSetup();
	hazardLights_.SetMovingLightPositions(std::move(movingPositions));
	if (!hasExplicitMovingLights_) {
		// 旧JSONでは回転中心のYを使わない従来動作を維持します。
		hazardLights_.SetOrbitCenter(orbitLightData ? orbitLightData->translation : StageHazardLights::GetLegacyLightDefinitions().back().position);
	}
	StageLightPuzzle::Settings puzzleSettings = lightPuzzle_.GetSettings();
	if (chargeSwitchData) {
		puzzleSettings.chargeSwitchPosition = chargeSwitchData->translation;
		puzzleSettings.chargeSwitchRadius = chargeSwitchData->scaling.x;
	} else if (rebuildRuntimeObjects) {
		const StageLightPuzzle::Settings defaults{};
		puzzleSettings.chargeSwitchPosition = defaults.chargeSwitchPosition;
		puzzleSettings.chargeSwitchRadius = defaults.chargeSwitchRadius;
	}
	lightPuzzle_.SetSettings(puzzleSettings);
	if (mirrorFloor_ && mirrorFloorData) {
		mirrorFloor_->SetSurface(mirrorFloorData->translation, 0.0f,
			mirrorFloorData->scaling.x * 2.0f, mirrorFloorData->scaling.y * 2.0f);
	} else if (mirrorFloor_ && rebuildRuntimeObjects) {
		mirrorFloor_->SetSurface(mirrorFloorPosition_, 0.0f, mirrorFloorWidth_, mirrorFloorHeight_);
	}

	// ---------- 鏡データの反映 ----------
	if (rebuildFixedMirrors) {
		fixedMirrors_ = std::move(rebuiltFixedMirrors);
	} else if (!StageMirrorFactory::ApplyFixedMirrorEdits(mirrorDataList, fixedMirrors_)) {
		return false;
	}
	// Inspector・JSONで変えた基準角度をPuzzleにも渡し、次の更新で元へ戻るのを防ぎます。
	// プレイ中の充電による回転量は保持し、Levelデータとは分けて扱います。
	puzzleMirrorIndex_ = objectIndex.GetPuzzleMirrorIndex();
	if (FixedMirror* puzzleMirror = GetPuzzleMirror()) {
		StageLightPuzzle::Settings puzzleSettings = lightPuzzle_.GetSettings();
		puzzleSettings.largeMirrorBaseYaw = mirrorDataList[puzzleMirrorIndex_]->rotation.y;
		lightPuzzle_.SetSettings(puzzleSettings);
		puzzleMirror->SetOrientation(
			puzzleMirror->GetPitch(),
			puzzleSettings.largeMirrorBaseYaw +
			puzzleSettings.largeMirrorTargetYawOffset * lightPuzzle_.GetLargeMirrorRotationAmount());
	}

	if (rebuildRuntimeObjects) {
		stageMapRuntime_ = std::move(rebuiltMapRuntime);
		stageCameraEvents_.Rebuild(
			eventTriggerDataList,
			eventCameraDataList,
			cameraAreaDataList,
			cameraManager_.get(),
			cameraController_.get());
	} else {
		ApplyStageRuntimeEdits(
			additionalObjects,
			eventTriggerDataList,
			eventCameraDataList,
			cameraAreaDataList);
	}

	return true;
}
