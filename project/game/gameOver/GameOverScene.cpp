#include "GameOverScene.h"
#include "GameOverOverlay.h"
#include "../StageProgress.h"

#include "Camera.h"
#include "CameraManager.h"
#include "DirectXCommon.h"
#include "ImGuiManager.h"
#include "Input.h"
#include "Logger.h"
#include "Object3dCommon.h"
#include "Object3dFactory.h"
#include "PostEffect.h"
#include "SceneManager.h"
#include "SceneRenderPipeline.h"
#include "SkyBox.h"
#include "SpriteCommon.h"
#include <dinput.h>
#include <Windows.h>

GameOverScene::GameOverScene() = default;
GameOverScene::~GameOverScene() = default;

// 不正なIDで存在しないStageを作らないよう、既存Stageの範囲だけを記録します。
void GameOverScene::SetRetryStageId(int stageId)
{
	StageProgress::GetInstance().SetRetryStageId(stageId);
}

// 現在の再挑戦先を共通の進行管理から取得します。
int GameOverScene::GetRetryStageId()
{
	return StageProgress::GetInstance().GetRetryStageId();
}

// StageSelectと同じ夜空とGameOver専用の案内をそろえ、素材が欠けた場合は描画へ進めません。
void GameOverScene::Initialize()
{
	isReady_ = false;
	isLeaving_ = false;
	PostEffect::GetInstance()->SetGrayscale(false);
	PostEffect::GetInstance()->SetSepia(false);
	InitializeMainCamera(cameraManager_, mainCamera_, { 0.0f, 0.0f, 0.0f });
	Engine::Object3dCommon::GetInstance()->Initialize(Engine::DirectXCommon::GetInstance());
	Engine::Object3dCommon::GetInstance()->SetDefaultCamera(cameraManager_->GetActiveCamera());
	skyBox_ = Engine::Object3dFactory::CreateSkyBox(
		Engine::DirectXCommon::GetInstance(), cameraManager_->GetActiveCamera(),
		"Resources/backGround/skybox-night-cube.dds");
	if (!skyBox_) {
		Logger::Log("GameOver initialization failed: SkyBox DDS could not be prepared.");
		PostQuitMessage(1);
		return;
	}
	overlay_ = std::make_unique<GameOverOverlay>();
	if (!overlay_->Initialize(Engine::SpriteCommon::GetInstance(), Engine::DirectXCommon::GetInstance())) {
		Logger::Log("GameOver initialization failed: navigation Sprite could not be prepared.");
		PostQuitMessage(1);
		return;
	}
	isReady_ = true;
}

// 案内を画面サイズに合わせ、死亡時のStage IDを保持したままSceneを切り替えます。
void GameOverScene::Update()
{
	if (!isReady_) {
		return;
	}
	cameraManager_->Update();
	skyBox_->Update();
	overlay_->Update(
		static_cast<float>(Engine::DirectXCommon::GetInstance()->GetClientWidth()),
		static_cast<float>(Engine::DirectXCommon::GetInstance()->GetClientHeight()));
	ImGuiManager::GetInstance()->Begin("GameOver");
	ImGuiManager::GetInstance()->End();
	if (isLeaving_ || !ImGuiManager::GetInstance()->IsGameViewActive()) {
		return;
	}
	Engine::Input* input = Engine::Input::GetInstance();
	if (input->TriggerKey(DIK_RETURN)) {
		isLeaving_ = Engine::SceneManager::GetInstance()->ChangeSceneWithFade("STAGE_SELECT");
	} else if (input->TriggerKey(DIK_SPACE)) {
		isLeaving_ = Engine::SceneManager::GetInstance()->ChangeSceneWithFade("STAGE_RETRY");
	}
}

// 共通Pipelineで夜空の後に専用画像を重ね、フェードと画面提示を最後に行います。
void GameOverScene::Draw()
{
	if (!isReady_) {
		return;
	}
	SceneRenderPipeline::Begin(Engine::DirectXCommon::GetInstance());
	skyBox_->Draw();
	SceneRenderPipeline::DrawSprites(Engine::SpriteCommon::GetInstance(), overlay_->GetSprites());
	SceneRenderPipeline::End(Engine::DirectXCommon::GetInstance(), cameraManager_->GetActiveCamera());
}

// Scene終了時は共通資源を所有せず、専用Sprite・SkyBox・Cameraだけ解放します。
void GameOverScene::Finalize()
{
	isReady_ = false;
	if (overlay_) {
		overlay_->Finalize();
		overlay_.reset();
	}
	skyBox_.reset();
	mainCamera_.reset();
	cameraManager_.reset();
}
