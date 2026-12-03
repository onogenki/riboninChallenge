#include "TitleScene.h"
#include "Camera.h"
#include "CameraManager.h"
#include "DirectXCommon.h"
#include "Object3dCommon.h"
#include "Sprite.h"
#include "SpriteCommon.h"
#include "SceneRenderPipeline.h"
#include "SkyBox.h"
#include "Object3dFactory.h"
#include "Object3dRenderContext.h"
#include "PostEffect.h"
#include "ImGuiManager.h"
#include "Input.h"
#include "SceneManager.h"
#include "Logger.h"
#include <dinput.h>
#include <algorithm>
#include <cmath>
using namespace MyMath;

namespace {
// 演出の秒数と終点はここだけを調整すれば変更できます。
constexpr float kFrameSeconds = 0.1f;
constexpr float kNoiseCoverSeconds = 0.1f;
// 少し後退した後、監視画面の周囲を見せてからゆっくり下降します。
constexpr float kPullBackSeconds = 2.2f;
constexpr float kMonitorHoldSeconds = 1.0f;
constexpr float kNoiseFadeSeconds = 0.4f;
constexpr float kMoveDownSeconds = 3.0f;
// タイトル名が透明から完全に見えるまでの時間です。
constexpr float kTitleLogoFadeSeconds = 0.8f;
// 案内が一度消えて再び現れるまでの周期です。
constexpr float kSpacePromptPeriod = 1.5f;
// 初回の12枚とノイズを見せた後は、Title再訪時に導入の周回を待ちません。
bool hasCompletedFirstIntro = false;
const Vector3 kCameraStart{ 0.0f, 0.0f, -10.0f };
// 後退距離と下降量はここで調整し、最後は監視カメラ全体を画面外に出します。
constexpr float kCameraRetreatZ = -26.0f;
constexpr float kCameraDropY = -15.0f;
const Vector3 kCameraPulledBack{ 0.0f, 0.0f, kCameraRetreatZ };
const Vector3 kCameraLowered{ 0.0f, kCameraDropY, kCameraRetreatZ };
}

// 各状態が演出の更新を選び、描画・入力側へ必要な条件だけを返します。
class TitleScene::PresentationState
{
public:
	virtual ~PresentationState() = default;
	virtual void Update(TitleScene& title, float deltaTime) const = 0;
	virtual bool ShowsLoadingSprites() const { return false; }
	virtual bool AllowsInput() const { return false; }
};

class TitleScene::FramesState final : public PresentationState
{
public:
	void Update(TitleScene& title, float deltaTime) const override
	{
		const PresentationResult result = title.UpdateTitleFrames(deltaTime);
		if (result == PresentationResult::kAdvance) {
			title.StartTitleNoise();
			title.presentationState_ = &Noise();
		} else if (result == PresentationResult::kFailed) {
			title.presentationState_ = &Failed();
		}
	}
	bool ShowsLoadingSprites() const override { return true; }
};
class TitleScene::NoiseState final : public PresentationState
{
public:
	void Update(TitleScene& title, float deltaTime) const override
	{
		const PresentationResult result = title.UpdateNoiseCover(deltaTime);
		if (result == PresentationResult::kAdvance) {
			title.presentationState_ = &PullBack();
		} else if (result == PresentationResult::kFailed) {
			title.presentationState_ = &Failed();
		}
	}
};
class TitleScene::PullBackState final : public PresentationState
{
public:
	void Update(TitleScene& title, float deltaTime) const override
	{
		title.UpdateMonitorFrames(deltaTime);
		if (title.UpdatePullBack(deltaTime)) {
			title.presentationState_ = &MonitorHold();
		}
	}
};
class TitleScene::MonitorHoldState final : public PresentationState
{
public:
	void Update(TitleScene& title, float deltaTime) const override
	{
		title.UpdateMonitorFrames(deltaTime);
		if (title.UpdateMonitorHold(deltaTime)) {
			title.presentationState_ = &MoveDown();
		}
	}
};
class TitleScene::MoveDownState final : public PresentationState
{
public:
	void Update(TitleScene& title, float deltaTime) const override
	{
		title.UpdateMonitorFrames(deltaTime);
		if (title.UpdateMoveDown(deltaTime)) {
			title.presentationState_ = &Ready();
		}
	}
};
class TitleScene::ReadyState final : public PresentationState
{
public:
	void Update(TitleScene& title, float deltaTime) const override { title.UpdateMonitorFrames(deltaTime); }
	bool AllowsInput() const override { return true; }
};
class TitleScene::FailedState final : public PresentationState
{
public:
	void Update(TitleScene&, float) const override {}
	bool ShowsLoadingSprites() const override { return true; }
};

const TitleScene::PresentationState& TitleScene::Frames() { static const FramesState state; return state; }
const TitleScene::PresentationState& TitleScene::Noise() { static const NoiseState state; return state; }
const TitleScene::PresentationState& TitleScene::PullBack() { static const PullBackState state; return state; }
const TitleScene::PresentationState& TitleScene::MonitorHold() { static const MonitorHoldState state; return state; }
const TitleScene::PresentationState& TitleScene::MoveDown() { static const MoveDownState state; return state; }
const TitleScene::PresentationState& TitleScene::Ready() { static const ReadyState state; return state; }
const TitleScene::PresentationState& TitleScene::Failed() { static const FailedState state; return state; }

// TitleSceneが所有する前方宣言型を、完全な型を読み込んだ場所で生成します。
TitleScene::TitleScene() = default;

// TitleSceneが所有する前方宣言型を、完全な型を読み込んだ場所で解放します。
TitleScene::~TitleScene() = default;

// 準備と演出がそろってから入力を許可し、自動確認にも同じ条件を渡します。
bool TitleScene::IsPresentationReady() const
{
	return isInitialized_ && presentationState_ && presentationState_->AllowsInput();
}

// 監視画面の停止状態を、演出を進めずに確認できるようにします。
bool TitleScene::IsMonitorHolding() const
{
	return isInitialized_ && presentationState_ == &MonitorHold();
}

// 2D導入中と3Dへの切替後を、状態を進めずに区別します。
bool TitleScene::IsShowingIntroSprites() const
{
	return presentationState_ && presentationState_->ShowsLoadingSprites();
}

// TitleEditorへManager所有の一覧を貸し、生成・削除操作も同じManagerへ渡します。
TitleEditor::Context TitleScene::MakeTitleEditorContext()
{
	TitleEditor::Context context{};
	context.camera = cameraManager_ ? cameraManager_->GetActiveCamera() : nullptr;
	context.normalObjects = &titleObjects_.EditNormalObjects();
	context.animationObjects = &titleObjects_.EditAnimationObjects();
	context.sprites = &titleObjects_.EditSprites();
	context.directionalLight = &directionalLight_;
	context.pointLight = &pointLight_;
	context.spotLight = &spotLight_;
	context.baseNormalObjectCount = titleObjects_.GetBaseNormalObjectCount();
	context.baseAnimationObjectCount = titleObjects_.GetBaseAnimationObjectCount();
	context.baseSpriteCount = titleObjects_.GetBaseSpriteCount();
	context.addModel = [this](const std::string& fileName)
	{
		return titleObjects_.AddModel(object3dCommon_, fileName);
	};
	context.addTexture = [this](const std::string& textureFilePath)
	{
		return titleObjects_.AddTexture(spriteCommon_, textureFilePath);
	};
	context.clearAdded = [this]()
	{
		titleObjects_.ClearAdded();
	};
	return context;
}

// 最初のSpriteだけを作り、3D準備はそのSpriteを描いた後のUpdateへ回します。
void TitleScene::Initialize()
{
	isInitialized_ = false;
	isSpriteReady_ = false;
	hasDrawnTitleSprite_ = false;
	hasDrawnCameraModel_ = false;
	presentationState_ = &Frames();
	preparationStep_ = PreparationStep::kRenderSystems;
	titleFrameTimer_ = 0.0f;//最初のアニメーションの時間
	titleFrameIndex_ = 0;//アニメーションspriteの1枚目
	presentationTimer_ = 0.0f;
	titleLogoFadeTime_ = 0.0f;
	spacePromptTime_ = 0.0f;
	isReturningVisit_ = hasCompletedFirstIntro;
	PostEffect::GetInstance()->SetRandomNoise(false);
	if (!InitializeTitleSprites()) {
		Logger::Log("Title initialization failed: a required sprite texture could not be loaded.");
		preparationStep_ = PreparationStep::kFailed;
		return;
	}
	isSpriteReady_ = true;
}

// DirectX・Camera・Object3d共通設定を、TitleScene用に初期化します。
void TitleScene::InitializeRenderSystems()
{
	Engine::DirectXCommon* dxCommon = Engine::DirectXCommon::GetInstance();
	PostEffect::GetInstance()->SetGrayscale(false);
	PostEffect::GetInstance()->SetSepia(false);

	// Title専用のCameraManagerを作り、ほかのSceneのCamera状態を持ち込まないようにします。
	InitializeMainCamera(cameraManager_, mainCamera_, kCameraStart);
	object3dCommon_ = Engine::Object3dCommon::GetInstance();
	object3dCommon_->Initialize(dxCommon);
	object3dCommon_->SetDefaultCamera(cameraManager_->GetActiveCamera());
}

// Title画面の背景モデルを照らす三種類のLightを、初期値へ設定します。
void TitleScene::InitializeDefaultLighting()
{
	directionalLight_.direction = { 1.0f, -1.0f, 1.0f };
	directionalLight_.intensity = 0.25f;
	directionalLight_.color = { 1.0f, 1.0f, 1.0f, 1.0f };
	// 監視画面の板と仮床を、光の向きで真っ黒にしないための環境光です。
	directionalLight_.ambientColor = { 1.0f, 1.0f, 1.0f };
	directionalLight_.ambientIntensity = 0.7f;

	pointLight_.position = { 0.0f, 2.0f, 0.0f };
	pointLight_.intensity = 1.0f;
	pointLight_.color = { 1.0f, 1.0f, 1.0f, 1.0f };
	pointLight_.radius = 10.0f;
	pointLight_.decay = 1.0f;

	spotLight_.position = { 2.0f, 1.25f, 0.0f };
	spotLight_.intensity = 4.0f;
	spotLight_.color = { 1.0f, 1.0f, 1.0f, 1.0f };
	spotLight_.distance = 7.0f;
	// SpotLightの方向は長さが1である前提なので、必ず正規化します。
	spotLight_.direction = Normalize({ -1.0f, -1.0f, 0.0f });
	spotLight_.decay = 2.0f;
	spotLight_.cosAngle = std::cos(0.45f);
	spotLight_.cosFalloffStart = 1.0f;
}

// TitleのSprite生成はManagerへ任せ、編集対象には上側の仮画像を選びます。
bool TitleScene::InitializeTitleSprites()
{
	spriteCommon_ = Engine::SpriteCommon::GetInstance();
	if (!titleObjects_.InitializeSprites(spriteCommon_, Engine::DirectXCommon::GetInstance())) {
		return false;
	}
	titleEditor_.SelectSprite(1);
	return true;
}

// 1フレームに一つの準備段階だけを進め、全部成功した時だけ3Dを有効にします。
void TitleScene::PrepareNextTitleStep()
{
	switch (preparationStep_) {
	case PreparationStep::kRenderSystems:
		InitializeRenderSystems();
		InitializeDefaultLighting();
		preparationStep_ = PreparationStep::kModel;
		break;
	case PreparationStep::kModel:
		if (!titleObjects_.InitializeModel(object3dCommon_) || !titleObjects_.InitializeFinalTitle(spriteCommon_)) {
			Logger::Log("Title preparation failed: the camera model, screen material, floor, title image or Space prompt could not be loaded.");
			preparationStep_ = PreparationStep::kFailed;
			presentationState_ = &Failed();
			break;
		}
		preparationStep_ = PreparationStep::kSkyBoxAndEditor;
		break;
	case PreparationStep::kSkyBoxAndEditor:
		if (!InitializeSkyBoxAndEditorResources()) {
			Logger::Log("Title preparation failed: the skybox texture could not be loaded.");
			preparationStep_ = PreparationStep::kFailed;
			presentationState_ = &Failed();
			break;
		}
		preparationStep_ = PreparationStep::kComplete;
		isInitialized_ = true;
		break;
	case PreparationStep::kComplete:
	case PreparationStep::kFailed:
		break;
	}
}

// 最後の画像を見せ終えた後、全画面ノイズで2Dから3Dへの切替を隠します。
void TitleScene::StartTitleNoise()
{
	hasCompletedFirstIntro = true;
	Logger::Log("Title presentation: 3D preparation complete; noise cover started.");
	presentationTimer_ = 0.0f;
	mainCamera_->SetTranslate(kCameraStart);
	mainCamera_->SetRotate({ 0.0f, 0.0f, 0.0f });
	// 他の画面効果が残るとRandomNoiseが選ばれないため、切替中はノイズを単独で使います。
	PostEffect* postEffect = PostEffect::GetInstance();
	postEffect->SetGrayscale(false);
	postEffect->SetSepia(false);
	postEffect->SetVignette(false);
	postEffect->SetSmoothing(false);
	postEffect->SetGaussianFilter(false);
	postEffect->SetRadialBlur(false);
	postEffect->SetDissolve(false);
	postEffect->SetLuminanceBasedOutline(false);
	postEffect->SetDepthBasedOutline(false);
	postEffect->SetRandomNoiseIntensity(1.0f);
	postEffect->SetRandomNoise(true);
}

// Titleを選んだ時だけ、DDSとGPU Bufferが完成したSkyBoxをFactoryから受け取ります。
bool TitleScene::InitializeSkyBoxAndEditorResources()
{
	Engine::DirectXCommon* dxCommon = Engine::DirectXCommon::GetInstance();
	skyBox_ = Engine::Object3dFactory::CreateSkyBox(
		dxCommon, cameraManager_->GetActiveCamera(), "Resources/backGround/skybox-night-cube.dds");
	if (!skyBox_) {
		return false;
	}
	// Releaseには編集UIがないため、素材棚の走査・サムネイル読込を行いません。
#ifdef USE_IMGUI
	titleEditor_.ScanResourceShelf();
#endif
	return true;
}

// Spriteを先に更新し、初回描画後に3D準備を進めます。
void TitleScene::Update()
{
	// Game Viewが操作対象かどうかと入力機器は、このフレームで一度だけ取得します。
	const bool isGameViewActive = ImGuiManager::GetInstance()->IsGameViewActive();
	skipInputThisFrame_ = false;
	if (!isSpriteReady_) {
		// 失敗時もImGuiのBegin・Endを揃え、未生成のSpriteには触れません。
		ImGuiManager::GetInstance()->Begin("Title");
		ImGuiManager::GetInstance()->End();
		return;
	}
	if (hasDrawnTitleSprite_ && !isInitialized_ && preparationStep_ != PreparationStep::kFailed) {
		PrepareNextTitleStep();
	}
	// 準備と初回導入が完了した後のSpaceだけで演出を飛ばし、同じ押下で画面を切り替えません。
	if (isGameViewActive && Engine::Input::GetInstance()->TriggerKey(DIK_SPACE)) {
		TrySkipCameraPresentation();
	}
	UpdateSceneContent();
	if (isInitialized_) {
		UpdateEditorUi(isGameViewActive);
	} else {
		// 3D準備中もGame Viewを描画できるよう、ImGuiの一組のFrameを作ります。
		ImGuiManager::GetInstance()->Begin("Title");
		ImGuiManager::GetInstance()->End();
	}
	UpdateSceneTransition(isGameViewActive);
}

// 導入演出を進め、Camera更新後に描画対象を準備します。
void TitleScene::UpdateSceneContent()
{
	const float deltaTime = Engine::DirectXCommon::GetInstance()->GetDeltaTime();
	UpdateTitlePresentation(deltaTime);
	if (isInitialized_) {
		// Cameraを先に更新し、RenderContextが完成済みの3D対象だけを準備します。
		cameraManager_->Update();
		Object3dRenderContext::NormalizeDirectionalLight(directionalLight_);
		Object3dRenderContext renderContext(
			cameraManager_->GetActiveCamera(),
			directionalLight_,
			pointLight_,
			spotLight_);
		renderContext.UpdateObjects(titleObjects_.GetNormalObjects());
		renderContext.UpdateObjects(titleObjects_.GetAnimationObjects());
		skyBox_->Update();
	}

	titleObjects_.ResizeTitleSprites();
	for (auto& sprite : titleObjects_.GetSprites()) {
		sprite->Update();
	}
	if (Engine::Sprite* titleLogo = titleObjects_.GetFinalTitle()) {
		// 通常停止とスキップ後は同じ時間で透明から表示し、再開時は最初から始めます。
		if (IsPresentationReady()) {
			titleLogoFadeTime_ = (std::min)(titleLogoFadeTime_ + (std::max)(deltaTime, 0.0f), kTitleLogoFadeSeconds);
		} else {
			titleLogoFadeTime_ = 0.0f;
		}
		const float alpha = std::clamp(titleLogoFadeTime_ / kTitleLogoFadeSeconds, 0.0f, 1.0f);
		titleLogo->SetColor({ 1.0f, 1.0f, 1.0f, alpha });
		titleLogo->Update();
	}
	if (Engine::Sprite* spacePrompt = titleObjects_.GetSpacePrompt()) {
		// タイトル名の表示が終わった後だけ、操作案内をゆっくり点滅させます。
		const bool showPrompt = IsPresentationReady() && titleLogoFadeTime_ >= kTitleLogoFadeSeconds;
		spacePromptTime_ = showPrompt ? std::fmod(spacePromptTime_ + (std::max)(deltaTime, 0.0f), kSpacePromptPeriod) : 0.0f;
		const float alpha = showPrompt ? 0.5f + 0.5f * std::cos(spacePromptTime_ * 6.283185307f / kSpacePromptPeriod) : 0.0f;
		spacePrompt->SetColor({ 1.0f, 1.0f, 1.0f, alpha });
		spacePrompt->Update();
	}
}

// 演出の現在段階だけを更新し、画像・ノイズ・Cameraの順番を維持します。
void TitleScene::UpdateTitlePresentation(float deltaTime)
{
	if (presentationState_) {
		presentationState_->Update(*this, deltaTime);
	}
}

// 初回は12枚と準備を待ち、再訪時は準備が完了したらノイズへ進みます。
TitleScene::PresentationResult TitleScene::UpdateTitleFrames(float deltaTime)
{
	if (isReturningVisit_ && isInitialized_) {
		return PresentationResult::kAdvance;
	}
	titleFrameTimer_ += deltaTime;
	if (titleFrameTimer_ < kFrameSeconds) {
		return PresentationResult::kContinue;
	}
	titleFrameTimer_ -= kFrameSeconds;
	if (titleFrameIndex_ == TitleObjectManager::kTitleFrameCount - 1 &&
		isInitialized_) {
		return PresentationResult::kAdvance;
	}
	titleFrameIndex_ = (titleFrameIndex_ + 1) % TitleObjectManager::kTitleFrameCount;
	if (!titleObjects_.SetTitleFrame(titleFrameIndex_)) {
		Logger::Log("Title frame texture could not be loaded.");
		return PresentationResult::kFailed;
	}
	return PresentationResult::kContinue;
}

// 最初は映像だけをノイズで覆い、2D Spriteから3Dの板への切替を隠します。
TitleScene::PresentationResult TitleScene::UpdateNoiseCover(float deltaTime)
{
	presentationTimer_ += deltaTime;
	if (presentationTimer_ >= kNoiseCoverSeconds) {
		presentationTimer_ = 0.0f;
		titleFrameTimer_ = 0.0f;
		titleFrameIndex_ = 0;
		if (!titleObjects_.SetTitleFrame(titleFrameIndex_)) {
			Logger::Log("Title presentation failed: the first monitor frame could not be loaded.");
			PostEffect::GetInstance()->SetRandomNoise(false);
			return PresentationResult::kFailed;
		}
		Logger::Log("Title presentation: camera pull-back started.");
		return PresentationResult::kAdvance;
	}
	return PresentationResult::kContinue;
}

// 3Dの監視画面も同じ12枚を繰り返し、停止した板に見えないようにします。
void TitleScene::UpdateMonitorFrames(float deltaTime)
{
	titleFrameTimer_ += deltaTime;
	if (titleFrameTimer_ >= kFrameSeconds) {
		titleFrameTimer_ -= kFrameSeconds;
		titleFrameIndex_ = (titleFrameIndex_ + 1) % TitleObjectManager::kTitleFrameCount;
		if (!titleObjects_.SetTitleFrame(titleFrameIndex_)) {
			Logger::Log("Title monitor frame texture could not be loaded.");
		}
	}
}

// 監視画面の周囲が少し見える位置まで後退し、ノイズを消します。
bool TitleScene::UpdatePullBack(float deltaTime)
{
	presentationTimer_ += deltaTime;
	const float t = std::clamp(presentationTimer_ / kPullBackSeconds, 0.0f, 1.0f);
	const float eased = 1.0f - (1.0f - t) * (1.0f - t);
	mainCamera_->SetTranslate(Lerp(kCameraStart, kCameraPulledBack, eased));
	const float noiseFade = std::clamp(
		(kNoiseFadeSeconds - presentationTimer_) / kNoiseFadeSeconds, 0.0f, 1.0f);
	PostEffect::GetInstance()->SetRandomNoiseIntensity(noiseFade);
	if (noiseFade <= 0.0f) {
		PostEffect::GetInstance()->SetRandomNoise(false);
	}
	if (t >= 1.0f) {
		presentationTimer_ = 0.0f;
		Logger::Log("Title presentation: monitor hold started.");
		return true;
	}
	return false;
}

// 監視画面を見せる時間を設け、その後の下降へ進みます。
bool TitleScene::UpdateMonitorHold(float deltaTime)
{
	presentationTimer_ += deltaTime;
	if (presentationTimer_ < kMonitorHoldSeconds) {
		return false;
	}
	presentationTimer_ = 0.0f;
	Logger::Log("Title presentation: downward camera movement started.");
	return true;
}

// カメラの向きを保ったまま下へ移動し、停止後だけSpaceを受け付けます。
bool TitleScene::UpdateMoveDown(float deltaTime)
{
	presentationTimer_ += deltaTime;
	const float t = std::clamp(presentationTimer_ / kMoveDownSeconds, 0.0f, 1.0f);
	const float eased = t * t * (3.0f - 2.0f * t);
	mainCamera_->SetTranslate(Lerp(kCameraPulledBack, kCameraLowered, eased));
	if (t >= 1.0f) {
		Logger::Log("Title presentation: camera stopped; Space is enabled.");
		return true;
	}
	return false;
}


// 3D準備後は2D・ノイズ中からも停止位置へ移し、ノイズを次の画面へ残しません。
bool TitleScene::TrySkipCameraPresentation()
{
	// 準備前と停止後はスキップせず、未完成の3Dや次Sceneに触れません。
	if (!isInitialized_ || !mainCamera_ || (presentationState_ == &Frames() && !isReturningVisit_) ||
		(presentationState_ != &Frames() && presentationState_ != &Noise() &&
			presentationState_ != &PullBack() && presentationState_ != &MonitorHold() && presentationState_ != &MoveDown())) {
		return false;
	}
	mainCamera_->SetTranslate(kCameraLowered);
	PostEffect::GetInstance()->SetRandomNoise(false);
	presentationTimer_ = 0.0f;
	presentationState_ = &Ready();
	skipInputThisFrame_ = true;
	Logger::Log("Title presentation: camera movement skipped; Space is enabled on the next press.");
	return true;
}

// 更新済みの描画対象をEditorへ貸し、最後にViewport操作を受け付けます。
void TitleScene::UpdateEditorUi(bool isGameViewActive)
{
	// Titleの編集UIは、3DモデルとSpriteを更新した後の状態を表示します。
	ImGuiManager::GetInstance()->Begin("Title");
	titleEditor_.Draw(MakeTitleEditorContext());
	if (isGameViewActive && presentationState_ && presentationState_->AllowsInput()) {
		SceneEditor::UpdateViewportCamera(cameraManager_ ? cameraManager_->GetActiveCamera() : nullptr);
	}
	ImGuiManager::GetInstance()->End();
}


// 入力先がGame Viewの時だけ、従来のキーで次のSceneを予約します。
void TitleScene::UpdateSceneTransition(bool isGameViewActive)
{
	// Game Viewが操作対象でない時は、Editor操作をScene切替入力として扱いません。
	if (!isGameViewActive || skipInputThisFrame_ || !IsPresentationReady()) {
		return;
	}

	Engine::Input* input = Engine::Input::GetInstance();
	// Debug用UIがある構成だけ、Padの1ボタンでDebug Sceneを開きます。
#ifdef USE_IMGUI
	if (input->IsPadButtonPressed(0, 1))
	{
		Engine::SceneManager::GetInstance()->ChangeScene("DEBUG");
	}
#endif

	// SpaceまたはPadの3ボタンで白くフェードし、Stage選択画面へ進みます。
	if (input->TriggerKey(DIK_SPACE) || input->IsPadButtonPressed(0, 3))
	{
		Engine::SceneManager::GetInstance()->ChangeSceneWithFade("STAGE_SELECT");
	}
}

// 白で描画先を消し、3Dが未完成の間もSpriteを毎フレーム表示します。
void TitleScene::Draw()
{
	// 共通PipelineがRenderTextureへの描画開始を行い、Titleは描画対象だけを並べます。
	const Vector4 whiteClearColor{ 1.0f, 1.0f, 1.0f, 1.0f };
	SceneRenderPipeline::Begin(Engine::DirectXCommon::GetInstance(), &whiteClearColor);
	if (!isSpriteReady_) {
		// 失敗はログへ記録済みです。未生成の描画物を使わず、このFrameを閉じます。
		SceneRenderPipeline::End(Engine::DirectXCommon::GetInstance(), nullptr, true);
		return;
	}

	// 資源準備中は2Dだけを描き、ノイズへ入ったフレームから監視カメラを描きます。
	const bool showLoadingSprites =
		presentationState_ && presentationState_->ShowsLoadingSprites();
	if (isInitialized_ && !showLoadingSprites) {
		SceneRenderPipeline::DrawObjects(object3dCommon_, titleObjects_.GetNormalObjects());
		SceneRenderPipeline::DrawObjects(object3dCommon_, titleObjects_.GetAnimationObjects());
		hasDrawnCameraModel_ = true;
		skyBox_->Draw();
	}

	// 切替後は全画面の導入Spriteだけを外し、Editorで追加したSpriteは残します。
	SceneRenderPipeline::DrawSprites(
		spriteCommon_,
		titleObjects_.GetSprites(),
		showLoadingSprites ? 0 : titleObjects_.GetBaseSpriteCount());

	// 通常停止とスキップが共通で到達する完了状態だけ、タイトル名を重ねます。
	if (IsPresentationReady() && titleObjects_.GetFinalTitle()) {
		spriteCommon_->SetCommonDrawSetting();
		titleObjects_.GetFinalTitle()->Draw();
	}
	// 演出完了後、タイトル名のフェードが終わってからSpace案内を重ねます。
	if (IsPresentationReady() && titleLogoFadeTime_ >= kTitleLogoFadeSeconds && titleObjects_.GetSpacePrompt()) {
		spriteCommon_->SetCommonDrawSetting();
		titleObjects_.GetSpacePrompt()->Draw();
	}
	// 準備中もUpdateでBegin/Endを終えたImGuiを描き、Game Viewの2D画像を表示します。
	SceneRenderPipeline::End(
		Engine::DirectXCommon::GetInstance(),
		cameraManager_ ? cameraManager_->GetActiveCamera() : nullptr,
		true);
	hasDrawnTitleSprite_ = true;
}

// 成功・途中失敗のどちらでも、Titleが所有した資源を同じ順番で解放します。
void TitleScene::Finalize()
{
	// Titleを途中で離れた場合も、次のSceneへノイズを持ち越しません。
	PostEffect::GetInstance()->SetRandomNoise(false);
	//GPUの完了待ち
	Engine::DirectXCommon::GetInstance()->WaitForGPU();
	titleObjects_.Finalize();
	skyBox_.reset();
	titleEditor_.Finalize();
	mainCamera_.reset();
	cameraManager_.reset();
	isInitialized_ = false;
	isSpriteReady_ = false;
	hasDrawnTitleSprite_ = false;
	hasDrawnCameraModel_ = false;
	presentationState_ = &Frames();
	presentationTimer_ = 0.0f;
	titleFrameTimer_ = 0.0f;
	titleFrameIndex_ = 0;
	preparationStep_ = PreparationStep::kRenderSystems;

}
