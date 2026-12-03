#pragma once
#include "Object3d.h"
#include "BaseScene.h"
#include "TitleEditor.h"
#include "TitleObjectManager.h"
#include <memory>

namespace Engine { class SkyBox; }
namespace Engine { class CameraManager; }
namespace Engine { class Object3dCommon; }
namespace Engine { class SpriteCommon; }

// TitleのSprite表示、段階的な3D準備、演出とScene切替を順に進めます。
// モデルとSpriteの生成・所有はTitleObjectManagerへ任せます。
class TitleScene : public BaseScene
{
public:
	// 前方宣言した所有型を安全に扱うため、実装はTitleScene.cppに置きます。
	TitleScene();
	// unique_ptrが前方宣言したTitle用型を安全に解放できるよう、実装はTitleScene.cppに置きます。
	~TitleScene() override;
	// Title画面へ入った時はSpriteだけを準備し、3Dは表示後に作ります。
	void Initialize() override;
	// Title画面を抜ける時に、TitleSceneが所有するデータを解放します。
	void Finalize() override;
	// 毎フレーム、Titleの入力・Camera・編集UIを更新します。
	void Update() override;
	// 毎フレーム、Titleの3Dモデル・Sprite・ImGuiを描画します。
	void Draw() override;
	// 準備と演出が完了し、Titleの入力を受け付けられるか返します。
	bool IsPresentationReady() const;
	// 監視画面を停止表示している間だけtrueを返します。
	bool IsMonitorHolding() const;
	// 導入映像だけを表示中かと、監視カメラを描いたかを確認できます。
	bool IsShowingIntroSprites() const;
	bool HasDrawnCameraModel() const { return hasDrawnCameraModel_; }
	// 3D準備後は導入中も含め、最終位置へのスキップを受け付けます。
	bool TrySkipCameraPresentation();

private:
	class PresentationState;
	class FramesState;
	class NoiseState;
	class PullBackState;
	class MonitorHoldState;
	class MoveDownState;
	class ReadyState;
	class FailedState;
	static const PresentationState& Frames();
	static const PresentationState& Noise();
	static const PresentationState& PullBack();
	static const PresentationState& MonitorHold();
	static const PresentationState& MoveDown();
	static const PresentationState& Ready();
	static const PresentationState& Failed();
	enum class PresentationResult { kContinue, kAdvance, kFailed };
	// TitleScene専用のCameraを所有し、描画共通設定はManagerから借ります。
	std::unique_ptr<Engine::CameraManager> cameraManager_;
	std::unique_ptr<Engine::Camera> mainCamera_;
	Engine::Object3dCommon* object3dCommon_ = nullptr;
	Engine::SpriteCommon* spriteCommon_ = nullptr;

	// ---------- 初期化の補助関数 ----------

	// DirectX・Camera・Object3dを、TitleSceneが使える初期状態へそろえます。
	void InitializeRenderSystems();
	// JSONを使わないTitle画面用の標準照明を設定します。
	void InitializeDefaultLighting();
	// 白背景と仮画像Spriteだけを先に作ります。
	bool InitializeTitleSprites();
	// Spriteを描いた後、3Dの準備を一段階ずつ進めます。
	void PrepareNextTitleStep();
	// 初回は12コマと3D準備、再訪時は3D準備を終えてからノイズを開始します。
	void StartTitleNoise();
	// ノイズでの切替、後退、停止、下方向への移動を順番に進めます。
	void UpdateTitlePresentation(float deltaTime);
	// 初回は12枚と準備を待ち、再訪時は準備が整い次第次へ進みます。
	PresentationResult UpdateTitleFrames(float deltaTime);
	// ノイズを表示し終えたら、監視画面とCamera後退へ移ります。
	PresentationResult UpdateNoiseCover(float deltaTime);
	// 3Dの監視画面でも同じ12枚の映像を更新します。
	void UpdateMonitorFrames(float deltaTime);
	// 監視画面からCameraを後退させ、ノイズを消します。
	bool UpdatePullBack(float deltaTime);
	// 後退後の監視画面を一定時間表示してから下降へ進みます。
	bool UpdateMonitorHold(float deltaTime);
	// 後退後にCameraを下へ移動し、停止後に入力できる状態へ移ります。
	bool UpdateMoveDown(float deltaTime);
	// SkyBox Textureが読めた時だけ、SkyBoxとEditor用Resource一覧を準備します。
	bool InitializeSkyBoxAndEditorResources();
	// Camera・Light・3Dモデル・Sprite・SkyBoxを、このフレームの状態へ更新します。
	void UpdateSceneContent();
	// Title専用の編集UIを更新します。
	void UpdateEditorUi(bool isGameViewActive);
	// TitleからDebugまたはStage Selectへ移る入力を確認します。
	void UpdateSceneTransition(bool isGameViewActive);

	// TitleEditorへManager所有の一覧を貸し、追加・削除操作を結び付けます。
	TitleEditor::Context MakeTitleEditorContext();

	// ---------- 空・3Dモデル・Sprite ----------

	// Titleの背景として描画するSkyBoxです。
	std::unique_ptr<Engine::SkyBox> skyBox_;
	// モデル・Spriteの生成と寿命はManagerが所有し、Sceneは更新・描画の順番を決めます。
	TitleObjectManager titleObjects_{};
	// TitleのModel Shelf・Inspector・Edit Viewを担当するUI部品です。
	TitleEditor titleEditor_{};

	// ---------- Title全体のライト ----------

	// 太陽光のように、Title全体へ同じ方向から当てる光です。
	Engine::Object3d::DirectionalLight directionalLight_{};
	// 指定した一点から周囲へ広がる光です。
	Engine::Object3d::PointLight pointLight_{};
	// 円すい状の範囲だけを照らす光です。
	Engine::Object3d::SpotLight spotLight_{};

	// ---------- Titleの進行状態 ----------
	enum class PreparationStep
	{
		kRenderSystems,
		kModel,
		kSkyBoxAndEditor,
		kComplete,
		kFailed,
	};
	PreparationStep preparationStep_ = PreparationStep::kRenderSystems;
	// 先にSpriteを描き、その後で3Dの準備を開始します。
	bool isSpriteReady_ = false;
	bool hasDrawnTitleSprite_ = false;
	bool hasDrawnCameraModel_ = false;
	// スキップと画面切替に同じSpace押下を二重使用しません。
	bool skipInputThisFrame_ = false;
	// 初回演出後の再訪では、準備完了を待って導入を短縮します。
	bool isReturningVisit_ = false;
	// 各段階の処理を共有状態へ委譲し、状態オブジェクトは固定インスタンスを参照します。
	const PresentationState* presentationState_ = nullptr;
	// 必須モデル・画像・SkyBoxがそろわない時は、未生成の描画物を更新しません。
	bool isInitialized_ = false;
	// ノイズ・Camera移動の各段階での経過時間です。
	float presentationTimer_ = 0.0f;
	// タイトル名のフェードイン時間はCamera移動時間と別に持ちます。
	float titleLogoFadeTime_ = 0.0f;
	// タイトル表示後のSpace案内を点滅させる時間です。
	float spacePromptTime_ = 0.0f;

	// 仮画像を0.1秒ごとに進めるための時間です。
	float titleFrameTimer_ = 0.0f;
	//現在の画像番号
	std::size_t titleFrameIndex_ = 0;
};
