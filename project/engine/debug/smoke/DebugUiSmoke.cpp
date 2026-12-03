#include "DebugUiSmoke.h"

#include "CaptureManager.h"
#include "ModelManager.h"
#include "Object3d.h"
#include "Sprite.h"
#include "TextureManager.h"
#include "Input.h"
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#include "externals/imgui/imgui_internal.h"
#endif
#include <Windows.h>
#include <algorithm>
#include <chrono>
#include <fstream>

// 環境変数を確認済みのDebugSceneから呼ばれ、UI自動確認の初期状態を作ります。
void DebugUiSmoke::Start(
	State& state,
	const std::string& timestamp,
	bool isAnimationPreviewTest,
	bool isAnimationSceneTest,
	bool isHotReloadTest)
{
	state.isEnabled = true;
	state.isFinished = false;
	state.isPendingCapture = false;
	state.frame = 0;
	state.stage = 0;
	state.modelFile.clear();
	state.isAnimationPreviewTest = isAnimationPreviewTest;
	state.isAnimationSceneTest = isAnimationSceneTest;
	state.isHotReloadTest = isHotReloadTest;
	state.isQueuedReloadTest = false;
	state.queuedReloadStarted = false;
	state.queuedReloadCompleted = false;
	state.queuedModelAddress = nullptr;
	state.queuedHandTexture.clear();
	state.queuedPreviousModels = 0;
	state.queuedPreviousTextures = 0;
	state.queuedLastTick = 0;
	state.queuedMaxFrameMs = 0;
	state.animationObjectIndex = 0;

	std::error_code errorCode;
	std::filesystem::create_directories("logs", errorCode);
	state.logPath = std::filesystem::path("logs") / ("gameplay_ui_smoke_" + timestamp + ".log");
}

// モデル棚・プレビュー・Inspectorの自動確認を、画面初期化を待ちながら一段階ずつ進めます。
void DebugUiSmoke::Update(State& state, const Context& context)
{
	if (!state.isEnabled || state.isFinished) {
		return;
	}
	if (!context.modelLibrary || !context.normalObjects || !context.animationObjects || !context.sprites ||
		!context.getPreviewState || !context.getSelectionState ||
		!context.enterModelPreview || !context.enterTexturePreview || !context.resetModelPreviewCamera ||
		!context.exitModelPreview || !context.addModel || !context.addTexture ||
		!context.clearAddedSceneModels || !context.buildWorldAabb || !context.captureManager) {
		Finish(state, false, "Required Debug UI test context was not initialized.");
		return;
	}

	++state.frame;
	if (state.frame < 6) {
		return;
	}

	if (state.stage == 0) {
		const auto modelIt = std::find_if(
			context.modelLibrary->begin(),
			context.modelLibrary->end(),
			[&state](const SceneEditor::ShelfEntry& entry)
			{
				if (state.isAnimationPreviewTest || state.isAnimationSceneTest) {
					return entry.canLoad && entry.hasAnimation && entry.fileName == "debug/walk.gltf";
				}
				return entry.canLoad && !entry.hasAnimation && !entry.isTexture;
			});
		if (modelIt == context.modelLibrary->end()) {
			Finish(
				state,
				false,
				(state.isAnimationPreviewTest || state.isAnimationSceneTest)
					? "walk.gltf was not found as a loadable animation model."
					: "No loadable non-animation model was found in resources.");
			return;
		}

		state.modelFile = modelIt->fileName;
		if (state.isAnimationSceneTest) {
			// 棚の「Add Selected」と同じ生成・登録・選択を通し、通常のScene描画を保ちます。
			const size_t normalBefore = context.normalObjects->size();
			const size_t animationBefore = context.animationObjects->size();
			if (!context.addModel(state.modelFile) ||
				context.normalObjects->size() != normalBefore ||
				context.animationObjects->size() != animationBefore + 1) {
				Finish(state, false, "walk.gltf was not added to the scene animation list.");
				return;
			}
			state.animationObjectIndex = animationBefore;
			const SelectionState selection = context.getSelectionState();
			if (!selection.hasSelectedObject || !selection.selectedObjectIsAnimation ||
				selection.selectedObjectIndex != state.animationObjectIndex) {
				Finish(state, false, "Scene walk.gltf was not selected for inspector/gizmo editing.");
				return;
			}
			state.stage = 1;
			state.frame = 0;
			return;
		}
		if (!context.enterModelPreview(state.modelFile)) {
			Finish(state, false, "EnterModelPreview failed for " + state.modelFile);
			return;
		}
		const PreviewState previewState = context.getPreviewState();
		if (!previewState.isModelPreviewMode || !previewState.previewObject) {
			Finish(state, false, "Preview mode did not become active.");
			return;
		}

		MyMath::AABB previewAabb{};
		if (!context.buildWorldAabb(*previewState.previewObject, previewAabb)) {
			Finish(state, false, "Preview AABB could not be built.");
			return;
		}
		if (state.isAnimationPreviewTest) {
			// 単体PreviewはほかのModelや2D Spriteに隠れないため、walk.gltfの描画確認に使います。
			state.isPendingCapture = true;
			state.stage = 2;
			state.frame = 0;
			return;
		}

		state.stage = 1;
		state.frame = 0;
		return;
	}

	if (state.isAnimationSceneTest) {
		// アニメーション一周と撮影間隔が重ならないよう、異なる姿勢を二枚残します。
		if (context.getPreviewState().isModelPreviewMode ||
			state.animationObjectIndex >= context.animationObjects->size()) {
			Finish(state, false, "The scene animation path was replaced or the added model was removed.");
			return;
		}
		const Engine::Object3d* addedObject = context.animationObjects->at(state.animationObjectIndex).get();
		if (!addedObject || addedObject->GetModelName() != state.modelFile ||
			!addedObject->IsSkeletal() || !addedObject->IsAnimating() || addedObject->GetAnimationDuration() <= 0.0f) {
			Finish(state, false, "Added walk.gltf has no active skeletal animation.");
			return;
		}
		// 強制Reloadは別スレッドを使わず、各フレームの進捗と表示中の参照を検証します。
		if (state.isQueuedReloadTest && state.stage == 2 && state.frame == 60) {
			Engine::ModelManager* models = Engine::ModelManager::GetInstance();
			Engine::TextureManager* textures = Engine::TextureManager::GetInstance();
			Engine::Model* hand = models->FindModel("debug/sphere.obj");
			if (!addedObject->GetModel() || !hand || hand->GetModelData().materials.empty()) {
				Finish(state, false, "Models required for queued reload were not available.");
				return;
			}
			state.queuedModelAddress = addedObject->GetModel();
			state.queuedEnvironmentCoefficient = addedObject->GetEnvironmentCoefficient();
			state.queuedHandTexture = hand->GetModelData().materials.front().textureFilePath;
			if (!models->RequestReloadAllLoadedModels() || !textures->RequestReloadAllLoadedTextures() ||
				models->GetReloadTotalCount() == 0 || textures->GetReloadTotalCount() == 0 ||
				models->RequestReloadAllLoadedModels() || textures->RequestReloadAllLoadedTextures()) {
				Finish(state, false, "Queued reload could not start or accepted a duplicate request.");
				return;
			}
			state.queuedReloadStarted = true;
			state.queuedLastTick = GetTickCount64();
		}
		if (state.isQueuedReloadTest && state.queuedReloadStarted && !state.queuedReloadCompleted) {
			Engine::ModelManager* models = Engine::ModelManager::GetInstance();
			Engine::TextureManager* textures = Engine::TextureManager::GetInstance();
			// 最初の要求フレームの次から、Reload中はゲーム入力が遮断されていることを確認します。
			if (state.frame > 60 && !Engine::Input::GetInstance()->IsInteractionBlocked()) {
				Finish(state, false, "Input was available during queued reload.");
				return;
			}
			// ImGuiを直接読む編集カメラ等にも入力が届かない状態を確認します。
#ifdef USE_IMGUI
			if (state.frame > 60 && ImGui::GetIO().AppAcceptingEvents) {
				Finish(state, false, "ImGui accepted input during queued reload.");
				return;
			}
			// テスト専用の入力を投入し、次フレームでもImGuiが受け取らないことを確認します。
			if (state.frame == 65) {
				ImGui::GetIO().AddKeyEvent(ImGuiKey_Delete, true);
				ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
			} else if (state.frame == 66 &&
				(ImGui::IsKeyDown(ImGuiKey_Delete) || ImGui::IsMouseDown(ImGuiMouseButton_Left))) {
				Finish(state, false, "ImGui received a key or mouse event during queued reload.");
				return;
			}
			// Modalの配置と文字を収める幅を確認し、進捗が画面外へ隠れないようにします。
			if (state.frame > 64) {
				const ImGuiWindow* popup = ImGui::FindWindowByName("Reloading resources");
				const float messageWidth = ImGui::CalcTextSize("Please wait. Controls are temporarily disabled.").x;
				if (!popup || !popup->Active || popup->Pos.y > ImGui::GetIO().DisplaySize.y * 0.3f ||
					popup->Size.x < messageWidth || popup->DrawList->VtxBuffer.Size < 50) {
					Finish(state, false, "Reload progress window was missing, misplaced, or too small.");
					return;
				}
			}
#endif
			const size_t modelCount = models->GetReloadCompletedCount();
			const size_t textureCount = textures->GetReloadCompletedCount();
			if (modelCount < state.queuedPreviousModels || textureCount < state.queuedPreviousTextures ||
				modelCount - state.queuedPreviousModels + textureCount - state.queuedPreviousTextures > 1 ||
				(state.queuedPreviousModels < models->GetReloadTotalCount() && textureCount > 0)) {
				Finish(state, false, "Queued reload exceeded one asset per frame or changed the model-then-texture order.");
				return;
			}
			state.queuedPreviousModels = modelCount;
			state.queuedPreviousTextures = textureCount;
			const auto tick = GetTickCount64();
			state.queuedMaxFrameMs = (std::max)(state.queuedMaxFrameMs, tick - state.queuedLastTick);
			state.queuedLastTick = tick;
			if (state.frame > 2000) { Finish(state, false, "Queued reload did not finish."); return; }
			if (!models->IsReloadQueued() && !textures->IsReloadQueued()) {
				Engine::Model* hand = models->FindModel("debug/sphere.obj");
				if (models->GetReloadFailureCount() || textures->GetReloadFailureCount() ||
					modelCount != models->GetReloadTotalCount() || textureCount != textures->GetReloadTotalCount() ||
					addedObject->GetModel() != state.queuedModelAddress ||
					addedObject->GetEnvironmentCoefficient() != state.queuedEnvironmentCoefficient ||
					!hand || hand->GetModelData().materials.empty() ||
					hand->GetModelData().materials.front().textureFilePath != state.queuedHandTexture) {
					Finish(state, false, "Queued reload failed or changed a live model reference or material.");
					return;
				}
				state.queuedReloadCompleted = true;
				std::ofstream log(state.logPath, std::ios::app);
				if (log) { log << "QUEUED_RELOAD: models=" << modelCount << " textures=" << textureCount
					<< " max_frame_interval_ms=" << state.queuedMaxFrameMs << "\n"; }
			}
		}
		// 一枚目の描画後に再読込し、Modelの参照と実行中の材質指定を保って二枚目を描けるか確認します。
		if (state.isHotReloadTest && state.stage == 2 && state.frame == 60) {
			const Engine::Model* modelBeforeReload = addedObject->GetModel();
			Engine::Model* handModel = Engine::ModelManager::GetInstance()->FindModel("debug/sphere.obj");
			if (!modelBeforeReload || !handModel || handModel->GetModelData().materials.empty()) {
				Finish(state, false, "Models required for hot reload were not available.");
				return;
			}
			const float environmentBeforeReload = addedObject->GetEnvironmentCoefficient();
			const std::string handTextureBeforeReload =
				handModel->GetModelData().materials.front().textureFilePath;
			// モデルと画像の再読込を別々に計測し、待ち時間の原因を分けて確認します。
			const auto modelReloadStart = std::chrono::steady_clock::now();
			Engine::ModelManager::GetInstance()->ReloadAllLoadedModels();
			const auto textureReloadStart = std::chrono::steady_clock::now();
			Engine::TextureManager::GetInstance()->ReloadAllLoadedTextures();
			const auto textureReloadEnd = std::chrono::steady_clock::now();
			if (addedObject->GetModel() != modelBeforeReload ||
				addedObject->GetEnvironmentCoefficient() != environmentBeforeReload ||
				handModel->GetModelData().materials.empty() ||
				handModel->GetModelData().materials.front().textureFilePath != handTextureBeforeReload) {
				Finish(state, false, "Model address or runtime material changed during hot reload.");
				return;
			}
			std::ofstream log(state.logPath, std::ios::app);
			if (log) {
				log << "RELOAD: model and texture requested at frame 60. model_ms=" << std::chrono::duration_cast<std::chrono::milliseconds>(textureReloadStart - modelReloadStart).count() << " texture_ms=" << std::chrono::duration_cast<std::chrono::milliseconds>(textureReloadEnd - textureReloadStart).count() << "\n";
			}
		}
		// 安定後はImGui側の入力受付も必ず再開してから確認を終えます。
#ifdef USE_IMGUI
		if (state.isQueuedReloadTest && state.queuedReloadCompleted && !Engine::Input::GetInstance()->IsInteractionBlocked() && !ImGui::GetIO().AppAcceptingEvents) {
			Finish(state, false, "ImGui input did not resume after reload.");
			return;
		}
#endif
		if ((state.stage == 1 && state.frame == 30) || (state.stage == 2 && state.frame >= 75 && (!state.isQueuedReloadTest || (state.queuedReloadCompleted && !Engine::Input::GetInstance()->IsInteractionBlocked())))) {
			state.isPendingCapture = true;
		}
		return;
	}

	if (state.stage != 1) {
		return;
	}

	context.resetModelPreviewCamera();
	context.exitModelPreview();
	const PreviewState modelPreviewState = context.getPreviewState();
	if (modelPreviewState.isModelPreviewMode || modelPreviewState.previewObject) {
		Finish(state, false, "ExitModelPreview did not leave preview mode.");
		return;
	}

	const size_t normalBefore = context.normalObjects->size();
	const size_t animationBefore = context.animationObjects->size();
	if (!context.addModel(state.modelFile)) {
		Finish(state, false, "AddModelToScene failed for " + state.modelFile);
		return;
	}
	if (context.normalObjects->size() != normalBefore + 1 ||
		context.animationObjects->size() != animationBefore) {
		Finish(state, false, "Non-animation model did not add to the normal model list.");
		return;
	}

	Engine::Object3d* addedObject = context.normalObjects->back().get();
	const size_t addedObjectIndex = context.normalObjects->size() - 1;
	MyMath::AABB addedAabb{};
	if (!addedObject || !context.buildWorldAabb(*addedObject, addedAabb)) {
		Finish(state, false, "Added model AABB could not be built.");
		return;
	}
	if (addedObject->GetModelName() != state.modelFile) {
		Finish(state, false, "Added model name was not reflected on the inspector target.");
		return;
	}
	if (addedObjectIndex < context.baseNormalObjectCount) {
		Finish(state, false, "Added model was not placed in the editable inspector range.");
		return;
	}
	const SelectionState modelSelectionState = context.getSelectionState();
	if (!modelSelectionState.hasSelectedObject || modelSelectionState.selectedObjectIsAnimation ||
		modelSelectionState.selectedObjectIndex != addedObjectIndex) {
		Finish(state, false, "Added normal model was not selected for inspector/gizmo editing.");
		return;
	}

	// 存在しない画像はSpriteの追加・Preview開始のどちらでも拒否し、現在の選択を残します。
	constexpr const char* kMissingTexture = "Resources/debug/__missing_ui_texture_smoke_7f9ab3__.png";
	if (std::filesystem::exists(kMissingTexture)) {
		Finish(state, false, "The UI texture failure probe path already exists.");
		return;
	}
	const size_t spriteCountBeforeFailure = context.sprites->size();
	const bool addedMissingTexture = context.addTexture(kMissingTexture);
	const bool previewedMissingTexture = context.enterTexturePreview(kMissingTexture);
	const PreviewState previewAfterFailure = context.getPreviewState();
	const SelectionState selectionAfterFailure = context.getSelectionState();
	if (addedMissingTexture || previewedMissingTexture ||
		context.sprites->size() != spriteCountBeforeFailure ||
		previewAfterFailure.isModelPreviewMode || previewAfterFailure.isTexturePreviewMode ||
		selectionAfterFailure.selectedObjectIndex != addedObjectIndex ||
		!selectionAfterFailure.hasSelectedObject || selectionAfterFailure.hasSelectedSprite ||
		Engine::TextureManager::GetInstance()->Contains(kMissingTexture)) {
		Finish(state, false, "A missing UI texture changed the scene, preview, or texture registry.");
		return;
	}
	// 表示中のSpriteも、読めない画像への切替で元の設定を失わないことを確認します。
	Engine::Sprite* existingSprite = context.sprites->empty() ? nullptr : context.sprites->front().get();
	if (!existingSprite) {
		Finish(state, false, "No initialized Sprite was available for the texture change failure probe.");
		return;
	}
	const Vector2 originalSize = existingSprite->GetSize();
	const Vector2 originalTextureSize = existingSprite->GetTextureSize();
	if (existingSprite->SetTexture(kMissingTexture) ||
		existingSprite->GetSize().x != originalSize.x ||
		existingSprite->GetSize().y != originalSize.y ||
		existingSprite->GetTextureSize().x != originalTextureSize.x ||
		existingSprite->GetTextureSize().y != originalTextureSize.y ||
		Engine::TextureManager::GetInstance()->Contains(kMissingTexture)) {
		Finish(state, false, "A missing texture changed an existing Sprite or created a texture registration.");
		return;
	}

	// 未読込の画像を選ぶと、その画像が先に試され、失敗時は空の登録を残さないことを確認します。
	constexpr const char* kShelfFirstMissing = "Resources/debug/__missing_shelf_first_7f9ab3__.png";
	constexpr const char* kShelfSelectedMissing = "Resources/debug/__missing_shelf_selected_7f9ab3__.png";
	if (std::filesystem::exists(kShelfFirstMissing) || std::filesystem::exists(kShelfSelectedMissing)) {
		Finish(state, false, "A shelf failure probe path already exists.");
		return;
	}
	SceneEditor::ShelfState shelfProbe{};
	SceneEditor::ShelfEntry firstProbe{};
	firstProbe.fileName = "first";
	firstProbe.textureFilePath = kShelfFirstMissing;
	firstProbe.isTexture = true;
	SceneEditor::ShelfEntry selectedProbe{};
	selectedProbe.fileName = "selected";
	selectedProbe.textureFilePath = kShelfSelectedMissing;
	selectedProbe.isTexture = true;
	shelfProbe.entries.push_back(std::move(firstProbe));
	shelfProbe.entries.push_back(std::move(selectedProbe));
	shelfProbe.selectedEntry = "selected";
	SceneEditor::PrepareOneShelfTexture(shelfProbe);
	if (shelfProbe.entries[0].textureReady || shelfProbe.entries[0].textureFailed ||
		shelfProbe.entries[1].textureReady || !shelfProbe.entries[1].textureFailed ||
		Engine::TextureManager::GetInstance()->Contains(kShelfSelectedMissing)) {
		Finish(state, false, "The selected shelf texture was not prioritized or its failure was registered as success.");
		return;
	}
	SceneEditor::PrepareOneShelfTexture(shelfProbe);
	if (shelfProbe.entries[0].textureReady || !shelfProbe.entries[0].textureFailed ||
		Engine::TextureManager::GetInstance()->Contains(kShelfFirstMissing)) {
		Finish(state, false, "A failed shelf texture was registered as success.");
		return;
	}

	// 棚の画像は遅延読込なので、破損ファイルを避けて実際に読める画像を選びます。
	const auto textureIt = std::find_if(
		context.modelLibrary->begin(),
		context.modelLibrary->end(),
		[](const SceneEditor::ShelfEntry& entry)
		{
			return entry.isTexture && Engine::TextureManager::GetInstance()->LoadTexture(entry.textureFilePath);
		});
	if (textureIt == context.modelLibrary->end()) {
		Finish(state, false, "No 2D Texture was found in resources.");
		return;
	}
	if (!context.enterTexturePreview(textureIt->textureFilePath)) {
		Finish(state, false, "EnterTexturePreview failed for " + textureIt->textureFilePath);
		return;
	}
	const PreviewState texturePreviewState = context.getPreviewState();
	if (!texturePreviewState.isModelPreviewMode || !texturePreviewState.isTexturePreviewMode ||
		!texturePreviewState.previewSprite) {
		Finish(state, false, "2D Texture preview mode did not become active.");
		return;
	}
	context.resetModelPreviewCamera();
	context.exitModelPreview();
	const PreviewState exitedTexturePreviewState = context.getPreviewState();
	if (exitedTexturePreviewState.isModelPreviewMode || exitedTexturePreviewState.isTexturePreviewMode ||
		exitedTexturePreviewState.previewSprite) {
		Finish(state, false, "ExitModelPreview did not leave 2D Texture preview mode.");
		return;
	}

	const size_t spriteBefore = context.sprites->size();
	if (!context.addTexture(textureIt->textureFilePath)) {
		Finish(state, false, "AddTextureToScene failed for " + textureIt->textureFilePath);
		return;
	}
	const SelectionState spriteSelectionState = context.getSelectionState();
	if (context.sprites->size() != spriteBefore + 1 || !spriteSelectionState.hasSelectedSprite ||
		spriteSelectionState.selectedSpriteIndex != context.sprites->size() - 1 ||
		spriteSelectionState.hasSelectedObject) {
		Finish(state, false, "Added 2D Texture was not selected for Sprite inspector/gizmo editing.");
		return;
	}

	context.clearAddedSceneModels();
	if (context.normalObjects->size() != context.baseNormalObjectCount ||
		context.animationObjects->size() != context.baseAnimationObjectCount ||
		context.sprites->size() != context.baseSpriteCount) {
		Finish(state, false, "ClearAddedSceneModels did not restore base counts.");
		return;
	}

	state.isPendingCapture = true;
	state.stage = 2;
	state.frame = 0;
}

// Draw済みのGame Viewを保存し、作成結果まで確認してUI自動確認を終了します。
void DebugUiSmoke::UpdateAfterDraw(State& state, const Context& context)
{
	if (!state.isEnabled || state.isFinished || !state.isPendingCapture) {
		return;
	}
	if (!context.captureManager) {
		Finish(state, false, "Game View capture was not initialized.");
		return;
	}

	std::vector<unsigned char> pixels;
	int width = 0;
	int height = 0;
	if (!context.captureManager->CapturePixels(pixels, width, height)) {
		Finish(state, false, "CapturePixels failed.");
		return;
	}

	const std::string capturePrefix = state.isAnimationSceneTest
		? "ribonin_challenge_walk_scene_frame" + std::to_string(state.frame) + "_"
		: "ribonin_challenge_ui_smoke_";
	const std::filesystem::path screenshotPath =
		context.captureManager->GetCaptureDirectory("Screenshots") /
		(capturePrefix + context.captureManager->MakeTimestampString() + ".bmp");
	if (!context.captureManager->SavePixelsAsBmp(screenshotPath, pixels, width, height)) {
		Finish(state, false, "SavePixelsAsBmp failed: " + screenshotPath.string());
		return;
	}
	if (state.isAnimationSceneTest) {
		// 保存成功と画面上の可視性は別なので、ログは描画確認用画像を作れた事実だけを記録します。
		const Engine::Object3d& addedObject = *context.animationObjects->at(state.animationObjectIndex);
		const Vector3& position = addedObject.GetTranslate();
		const std::string captureMessage = "scene=DEBUG model=" + state.modelFile +
			" frame=" + std::to_string(state.frame) +
			" animationTime=" + std::to_string(addedObject.GetAnimationTime()) +
			" animationDuration=" + std::to_string(addedObject.GetAnimationDuration()) +
			" position=" + std::to_string(position.x) + "," + std::to_string(position.y) + "," + std::to_string(position.z) +
			" screenshot=" + screenshotPath.string();
		state.isPendingCapture = false;
		if (state.stage == 1) {
			std::ofstream log(state.logPath, std::ios::app);
			if (log) {
				log << "CAPTURE: " << captureMessage << '\n';
			}
			state.stage = 2;
			return;
		}
		Finish(state, true, "Scene animation capture completed; inspect both images. " + captureMessage);
		return;
	}

	const std::filesystem::path videoPath =
		context.captureManager->GetCaptureDirectory("Videos") /
		("ribonin_challenge_ui_smoke_" + context.captureManager->MakeTimestampString() + ".avi");
	if (!context.captureManager->SaveSingleFrameAvi(videoPath, pixels, width, height)) {
		Finish(state, false, "SaveSingleFrameAvi failed: " + videoPath.string());
		return;
	}

	std::error_code errorCode;
	const bool screenshotExists = std::filesystem::exists(screenshotPath, errorCode) && !errorCode;
	errorCode.clear();
	const bool videoExists = std::filesystem::exists(videoPath, errorCode) && !errorCode;
	if (!screenshotExists || !videoExists) {
		Finish(state, false, "Capture files were not created.");
		return;
	}

	state.isPendingCapture = false;
	Finish(state, true, "OK model=" + state.modelFile +
		" inspector=editable" +
		" screenshot=" + screenshotPath.string() +
		" video=" + videoPath.string());
}

// UI自動確認が有効な間だけtrueを返し、通常のキャプチャ更新との競合を防ぎます。
bool DebugUiSmoke::IsEnabled(const State& state)
{
	return state.isEnabled;
}

// 成功・失敗をログへ記録し、Smoke Test専用の実行を終了します。
void DebugUiSmoke::Finish(State& state, bool success, const std::string& message)
{
	if (state.isFinished) {
		return;
	}

	state.isFinished = true;
	std::ofstream log(state.logPath, std::ios::app);
	if (log) {
		log << (success ? "SUCCESS: " : "FAILURE: ") << message << '\n';
	}
	PostQuitMessage(success ? 0 : 1);
}
