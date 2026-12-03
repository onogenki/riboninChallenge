#pragma once

#include "CameraManager.h"
#include "DirectXCommon.h"
#include "LevelLoader.h"
#include "Object3d.h"
#include "ParticleEmitter.h"
#include "SrvManager.h"
#include "WinApp.h"
#include "MyMath.h"

#include <functional>
#include <vector>
#include <string>

#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#include "externals/imgui/imgui_impl_dx12.h"
#include "externals/imgui/imgui_impl_win32.h"
#endif

namespace Engine { class Sprite; }
struct Transform;
class Mirror;
struct LaserSegment;

// シーン映像をゲームとして操作するか、編集画面として操作するかを表します。
enum class SceneViewMode
{
	Game,
	Edit,
};

// Stage Map Editorで押された操作と、編集中の変更をSceneへ返します。
struct LevelEditorResult
{
	bool reloadRequested = false;
	bool saveRequested = false;
	bool undoRequested = false;
	bool redoRequested = false;
	bool dataChanged = false;
	// 名前変更はRuntimeの名前対応を作り直すため、通常の値編集と区別します。
	bool renameRequested = false;
	std::string requestedName;
	bool addBoxColliderRequested = false;
	bool addSphereRequested = false;
	bool addEventPairRequested = false;
	bool addCameraAreaRequested = false;
	bool addPathBoxRequested = false;
	bool addStaticLightRequested = false;
	// 1〜4はピンク・黄・青・緑の動くLight追加要求です。
	int addMovingLightRequested = 0;
	bool addCheckpointOneMirrorRequested = false;
	bool addCheckpointTwoMirrorsRequested = false;
	bool addCarryMirrorRequested = false;
	bool removeCarryMirrorRequested = false;
	bool addCheckpointMirrorTwoRequested = false;
	bool removeCheckpointMirrorTwoRequested = false;
	bool removeSelectedRequested = false;
};

// Sceneの編集UIを集約し、ImGuiフレームの開始から描画までを管理します。
class ImGuiManager
{
public:
	static ImGuiManager* GetInstance()
	{
		static ImGuiManager instance;
		return &instance;
	}

	ImGuiManager(const ImGuiManager&) = delete;
	ImGuiManager& operator=(const ImGuiManager&) = delete;

	// ImGuiの初期化とフレーム制御
	void Initialize(Engine::WinApp* winApp, Engine::DirectXCommon* dxCommon, Engine::SrvManager* srvManager);
	void Begin(const char* sceneName = nullptr);
	// 共通のReload待機中は、全Sceneの編集操作を受け付けません。
	void SetReloadInteractionBlocked(bool blocked);
	void End();
	void Draw(Engine::DirectXCommon* dxCommon);
	void Finalize();
	// StageがBegin前に現在番号を渡し、Scene欄で選んだ番号をEnd後に一度だけ受け取ります。
	void SetStageSelection(int stageId);
	int TakeRequestedStageId();

	// 共通デバッグウィンドウ
	void DemoWindow();
	void FPSWindow();
	int SpriteWindow(const std::vector<std::unique_ptr<Engine::Sprite>>& sprites, bool embedded = false, int forcedSpriteIndex = -1);
	void ModelWindow(
		std::vector<std::unique_ptr<Engine::Object3d>>& normalObjects,
		std::vector<std::unique_ptr<Engine::Object3d>>& animationObjects,
		Engine::Object3d::DirectionalLight& light,
		Engine::Object3d::PointLight& pointLight,
		Engine::Object3d::SpotLight& spotLight,
		bool embedded = false,
		size_t protectedNormalObjectCount = 0,
		size_t protectedAnimationObjectCount = 0,
		int forcedNormalObjectIndex = -1,
		int forcedAnimationObjectIndex = -1,
		const std::function<void(bool animationObject, size_t index)>& onObjectRemoved = {});
	void CameraWindow(Engine::CameraManager* cameraManager, bool embedded = false);
	std::string ParticleWindow(Transform& emitterTransform, bool embedded = false);
	// レベルファイルの再読込と、マップ内オブジェクトの編集UIを表示します。
	LevelEditorResult LevelHotReloadWindow(
		bool& autoReload,
		const std::string& filePath,
		const std::string& status,
		LevelLoader::LevelData* levelData,
		int& selectedObjectIndex,
		bool playerSelected,
		bool canUndo,
		bool canRedo);
	// Stage1の環境光とキー・フィル・バックライトを、実行中に調整するUIです。
	// 値が変更されたフレームだけtrueを返し、保存処理は呼び出し側へ任せます。
	bool StageLightingWindow(LevelLoader::LightingData& lighting);
	// 鏡の中心・大きさ・回転を編集するデバッグ用ウィンドウを表示します。
	// 値が変更されたフレームだけ true を返します。
	bool MirrorDebugWindow(
		Mirror& mirror,
		float& mirrorYaw,
		const Engine::Camera& reflectionCamera,
		bool hasReflectionCapture);
	// Switchの位置とMirror角度、Switch・Doorの進行状態を表示します。
	// 編集可能な値が変更されたフレームだけtrueを返します。
	bool LightPuzzleDebugWindow(
		Vector3& chargeSwitchPosition,
		Vector3& doorSwitchPosition,
		float& largeMirrorTargetYawOffset,
		bool isMirrorCarried,
		bool isChargeSwitchReceivingLight,
		float mirrorCharge,
		bool isLargeMirrorCharged,
		float largeMirrorRotationAmount,
		bool isDoorSwitchReceivingLight,
		float doorOpenAmount);
	//OBBをゲーム画面へワイヤー表示し、衝突中は赤、非衝突時は青で描画する
	void DrawObbCollisionDebug(const MyMath::OBB& obb, const MyMath::Sphere& sphere, const Engine::Camera* camera, bool isColliding);
	// Playerの球Colliderを表示する。物体接触中は青、Laser接触中は優先して黄色にする。
	void DrawPlayerCollisionDebug(
		const MyMath::Sphere& sphere,
		const Engine::Camera* camera,
		bool isObjectColliding,
		bool isLaserHit);
	// 制御点をGame Viewへ線と番号で重ねて表示します。
	void DrawControlPointPathDebug(
		const Vector3& basePosition,
		const std::vector<Vector3>& controlPoints,
		const Engine::Camera* camera);
	// レーザー経路をGame Viewへ赤い線として重ねて表示します。
	void DrawLaserDebug(
		const std::vector<LaserSegment>& segments,
		const Engine::Camera* camera);
	bool IsSkeletonDebugDrawEnabled() const;
	bool IsMouseOverGameView(float mouseScreenX, float mouseScreenY) const;
	bool GetGameViewRect(float& x, float& y, float& width, float& height) const;
	bool GetGameViewScreenRect(int& x, int& y, int& width, int& height) const;
	// 起動確認で実際の選択結果を判定し、選択要求だけで成功としません。
	bool IsInspectorSelected() const;
	// 全SceneでInspectorの表示設定とBegin/Endの対応を共通化します。
	bool BeginInspectorWindow(bool forceDock);
	// Stage Playerの表示とBegin/Endを共通管理します。
	bool BeginStagePlayerWindow();
	// 現在表示中の中央ビューが編集用かを返します。
	bool IsEditViewActive() const;
	// 現在表示中の中央ビューがゲーム用かを返します。
	bool IsGameViewActive() const;
	unsigned int GetInspectorDockId() const;

	// Game View上へスケルトンを重ねて描画する
	void SkeletonDebugDraw(
		const Engine::Model::Skeleton& skeleton,
		const Matrix4x4& worldMatrix,
		const Matrix4x4& viewProjectionMatrix);

private:
	ImGuiManager() = default;
	~ImGuiManager() = default;

#ifdef USE_IMGUI
	void BeginDockSpace(const char* sceneName);
	// 共通メニューとTop ToolsをDock生成から分け、表示の責任を明確にします。
	void DrawMainMenuBar(const char* sceneName);
	void DrawTopToolsWindow();
	void DrawPostEffectControls();
	void ResetLayoutToDefault();
	void BuildDefaultDockLayout(ImGuiID dockspaceId);
	void SceneViewWindow(const char* windowName, SceneViewMode mode, bool& isOpen);
	void GameViewWindow();
	void EditViewWindow();
	void RuntimeMonitorWindow(const char* sceneName);
	void SceneWindow(const char* sceneName);

	bool showGameView_ = true;
	bool showEditView_ = true;
	bool showSceneWindow_ = true;
	bool showFpsWindow_ = true;
	bool showSpriteWindow_ = true;
	bool showModelWindow_ = true;
	// Inspectorとパズルは別々に開閉でき、片方を閉じてももう片方を隠しません。
	bool showLightPuzzleWindow_ = true;
	// Stage専用の編集画面も個別に閉じて、Windowsから再表示できます。
	bool showStagePlayerWindow_ = true;
	bool showStageLightingWindow_ = true;
	bool showParticleWindow_ = true;
	bool showCameraWindow_ = true;
	bool showDemoWindow_ = false;
	bool showSkeletonDebugDraw_ = false;
	bool resetDockLayout_ = false;
	std::string layoutSceneName_;

	Engine::WinApp* winApp_ = nullptr;
	Engine::DirectXCommon* dxCommon_ = nullptr;
	Engine::SrvManager* srvManager_ = nullptr;
	ImVec2 gameViewImageMin_{};
	ImVec2 gameViewImageSize_{};
	ImDrawList* gameViewDrawList_ = nullptr;
	SceneViewMode activeSceneViewMode_ = SceneViewMode::Game;
	SceneViewMode inspectorViewMode_ = SceneViewMode::Game;
	bool selectInspectorTab_ = true;
	// Scene内で初めて作られるパズルタブが、初期選択を上書きしないようにします。
	bool lightPuzzleSeenForScene_ = false;
	bool waitForInitialPuzzleDock_ = false;
	// 強制Reloadの受付結果をScene欄に表示し、完了まで重複実行を防ぎます。
	bool reloadInteractionBlocked_ = false;
	bool hasReloadRequest_ = false;
	bool reloadRequestRejected_ = false;
	bool requestGameViewFocus_ = false;
	ImGuiID inspectorDockId_ = 0;
	int stageSelectionId_ = 0;
	int requestedStageId_ = 0;
#endif
};
