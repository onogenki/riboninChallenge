#include "StartupRouteSmoke.h"

#include "SceneManager.h"
#include "DirectXCommon.h"
#include "ImGuiManager.h"
#include "title/TitleScene.h"
#include "CaptureManager.h"
#include "PostEffect.h"
#ifdef USE_IMGUI
#include "Input.h"
#include <dinput.h>
#endif
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#endif
#include <vector>
#include <fstream>

// 通常起動以外を指定したテストは、誤って成功扱いにしないで停止します。
void StartupRouteSmoke::Initialize(bool requested, bool startsWithLoading, bool checkTitleSkip)
{
	enabled_ = requested;
	checkTitleSkip_ = checkTitleSkip;
	if (enabled_ && !startsWithLoading) {
		Finish(false, "RIBONIN_CHALLENGE_START_SCENE must be unset.");
	}
}

// 自動確認の入力またはScene予約で遷移し、Sceneの順番と描画回数を確認します。
void StartupRouteSmoke::Update()
{
	if (!enabled_ || finished_) {
		return;
	}

	Engine::SceneManager* sceneManager = Engine::SceneManager::GetInstance();
	const std::string& sceneName = sceneManager->GetCurrentSceneName();
	if (sceneName != currentSceneName_) {
		currentSceneName_ = sceneName;
		sceneUpdateCount_ = 0;
		if (sceneName == "TITLE") {
			++titleVisitCount_;
			titleReadyElapsedSeconds_ = 0.0f;
		}
		if (sceneName == "LOADING") {
			++loadingVisitCount_;
		}
	}
	++sceneUpdateCount_;
	++totalUpdateCount_;
	if (sceneName == "STAGE1") {
		stage1ElapsedSeconds_ += Engine::DirectXCommon::GetInstance()->GetDeltaTime();
		// Inspectorの初期選択は、Pause操作を加える前に確認します。
		if (!inspectorCheckedBeforePause_ && stage1ElapsedSeconds_ >= 3.5f) {
			inspectorSelectedBeforePause_ = ImGuiManager::GetInstance()->IsInspectorSelected();
			inspectorCheckedBeforePause_ = true;
		}
	}

	// 開発構成は実際のTriggerKeyとTitleScene::Updateを通してスキップを確認します。
	auto* title = dynamic_cast<TitleScene*>(sceneManager->GetCurrentScene());
#ifdef USE_IMGUI
	// 初回の準備前と準備後にSpaceを押し、12枚の導入が途中で終わらないことを確かめます。
	if (checkTitleSkip_ && sceneName == "TITLE" && title && titleVisitCount_ == 1) {
		if ((sceneUpdateCount_ == 1 || sceneUpdateCount_ == 5) && !Engine::Input::GetInstance()->IsInteractionBlocked()) {
			Engine::Input::GetInstance()->QueueSmokeKey(DIK_SPACE);
			if (sceneUpdateCount_ == 1) { earlyPreparationInputQueued_ = true; }
			else { firstIntroInputQueued_ = true; }
		}
		if (sceneUpdateCount_ == 2 || sceneUpdateCount_ == 6) {
			const bool wasQueued = sceneUpdateCount_ == 2 ? earlyPreparationInputQueued_ : firstIntroInputQueued_;
			if (!wasQueued || !title->IsShowingIntroSprites() || title->IsPresentationReady()) {
				Finish(false, "Early input skipped the first title introduction.");
				return;
			}
			if (sceneUpdateCount_ == 2) { earlyPreparationInputChecked_ = true; }
			else { firstIntroInputChecked_ = true; }
		}
	}
	if (checkTitleSkip_ && sceneName == "TITLE" && title &&
		((titleVisitCount_ == 1 && !titleSkipConfirmed_) || (titleVisitCount_ == 2 && !titleReturnSkipConfirmed_))) {
		bool& queued = titleVisitCount_ == 1 ? titleSkipKeyQueued_ : titleReturnSkipKeyQueued_;
		// 初回はノイズ中、再訪時は最終準備が完了する次フレームにSpaceを押します。
		const bool pressDuringFirstNoise = titleVisitCount_ == 1 && !title->IsShowingIntroSprites() && !title->IsPresentationReady();
		const bool pressOnReturnPreparation = titleVisitCount_ == 2 && sceneUpdateCount_ == 3 && title->IsShowingIntroSprites();
		if (!queued && (pressDuringFirstNoise || pressOnReturnPreparation) &&
			!Engine::Input::GetInstance()->IsInteractionBlocked()) {
			Engine::Input::GetInstance()->QueueSmokeKey(DIK_SPACE);
			queued = true;
		} else if (queued && title->IsPresentationReady()) {
			if ((titleVisitCount_ == 2 && sceneUpdateCount_ > 8) || PostEffect::GetInstance()->IsRandomNoise() ||
				title->TrySkipCameraPresentation()) {
				Finish(false, "Title input skip did not reach Ready once with noise disabled.");
				return;
			}
			if (titleVisitCount_ == 1) { titleSkipConfirmed_ = true; }
			else { titleReturnSkipConfirmed_ = true; }
		}
	}
#else
	// Releaseはテスト専用の入力注入を持たないため、公開操作を直接確認します。
	if (checkTitleSkip_ && sceneName == "TITLE" && title &&
		((titleVisitCount_ == 1 && !titleSkipConfirmed_) || (titleVisitCount_ == 2 && !titleReturnSkipConfirmed_))) {
		const bool wasIntro = title->IsShowingIntroSprites();
		if (title->TrySkipCameraPresentation()) {
			if (wasIntro || (titleVisitCount_ == 2 && sceneUpdateCount_ > 8) || !title->IsPresentationReady() ||
				PostEffect::GetInstance()->IsRandomNoise() || title->TrySkipCameraPresentation()) {
				Finish(false, "Title skip did not reach Ready once with noise disabled.");
				return;
			}
			if (titleVisitCount_ == 1) { titleSkipConfirmed_ = true; }
			else { titleReturnSkipConfirmed_ = true; }
		}
	}
#endif
	if (sceneName == "TITLE" && title && title->IsMonitorHolding()) {
		titleHoldElapsedSeconds_ += Engine::DirectXCommon::GetInstance()->GetDeltaTime();
	}
	if (sceneName == "TITLE" && title && title->IsPresentationReady()) {
		titleReadyElapsedSeconds_ += Engine::DirectXCommon::GetInstance()->GetDeltaTime();
	}
	if (sceneName == "TITLE" && title && title->IsPresentationReady() && titleReadyElapsedSeconds_ >= 1.8f &&
		titleDrawCount_ > 0 && !stageSelectRequested_ && !sceneManager->HasPendingScene()) {
		// 未登録名やLoading自身を行き先にして、白画面だけが予約されないか確認します。
		if (sceneManager->ChangeSceneWithLoading("__INVALID_LOADING_DESTINATION_SMOKE__") ||
			sceneManager->ChangeSceneWithLoading("LOADING") ||
			sceneManager->HasPendingScene()) {
			Finish(false, "An invalid destination changed to Loading.");
			return;
		}
#ifdef USE_IMGUI
		if (checkTitleSkip_) {
			Engine::Input::GetInstance()->QueueSmokeKey(DIK_SPACE);
			stageSelectRequested_ = true;
		} else
#endif
		{ stageSelectRequested_ = sceneManager->ChangeSceneWithFade("STAGE_SELECT"); }
	}
#ifdef USE_IMGUI
	// 選択画面を戻る前にPでルールを開閉し、表示中の画像を記録します。
	if (checkTitleSkip_ && sceneName == "STAGE_SELECT" && !titleReturnRequested_ &&
		!sceneManager->IsTransitionInProgress() && !Engine::Input::GetInstance()->IsInteractionBlocked()) {
		if (!ruleOpenKeyQueued_ && stageSelectDrawCount_ >= 25) {
			Engine::Input::GetInstance()->QueueSmokeKey(DIK_P);
			ruleOpenKeyQueued_ = true;
		} else if (ruleImageCaptured_ && !ruleCloseKeyQueued_) {
			Engine::Input::GetInstance()->QueueSmokeKey(DIK_P);
			ruleCloseKeyQueued_ = true;
		}
	}
#endif
	// 再訪テストは選択画面からTitleへ戻り、もう一度選択画面へ進んでからStage1へ入ります。
	if (checkTitleSkip_ && sceneName == "STAGE_SELECT" && !titleReturnRequested_ && stageSelectCaptured_ &&
#ifdef USE_IMGUI
		ruleCloseKeyQueued_ &&
#endif
		!sceneManager->HasPendingScene()) {
#ifdef USE_IMGUI
		Engine::Input::GetInstance()->QueueSmokeKey(DIK_BACK);
		titleReturnRequested_ = true;
#else
		titleReturnRequested_ = sceneManager->ChangeSceneWithFade("TITLE");
#endif
	}
	if (checkTitleSkip_ && sceneName == "TITLE" && titleVisitCount_ == 2 && titleReturnSkipConfirmed_ &&
		titleReadyElapsedSeconds_ >= 1.0f && !titleReturnSelectRequested_ && !sceneManager->HasPendingScene()) {
#ifdef USE_IMGUI
		Engine::Input::GetInstance()->QueueSmokeKey(DIK_SPACE);
		titleReturnSelectRequested_ = true;
#else
		titleReturnSelectRequested_ = sceneManager->ChangeSceneWithFade("STAGE_SELECT");
#endif
	}
	if (sceneName == "STAGE_SELECT" && sceneUpdateCount_ >= (checkTitleSkip_ ? 60 : 8) && stageSelectDrawCount_ > 0 &&
		(!checkTitleSkip_ || titleReturnSelectRequested_) && !stage1Requested_ && !sceneManager->HasPendingScene()) {
#ifdef USE_IMGUI
		if (checkTitleSkip_) {
			Engine::Input::GetInstance()->QueueSmokeKey(DIK_SPACE);
			stage1Requested_ = true;
		} else
#endif
		{ stage1Requested_ = sceneManager->ChangeSceneWithFade("STAGE1"); }
	}
#ifdef USE_IMGUI
	// 開始演出後にPauseのルールも開閉し、通常操作へ戻します。
	if (checkTitleSkip_ && sceneName == "STAGE1" && !Engine::Input::GetInstance()->IsInteractionBlocked()) {
		if (!pauseKeyQueued_ && stage1ElapsedSeconds_ >= 4.0f) {
			Engine::Input::GetInstance()->QueueSmokeKey(DIK_TAB);
			pauseKeyQueued_ = true;
		} else if (pauseKeyQueued_ && !pauseRuleKeyQueued_ && stage1ElapsedSeconds_ >= 4.3f) {
			Engine::Input::GetInstance()->QueueSmokeKey(DIK_P);
			pauseRuleKeyQueued_ = true;
		} else if (pauseRuleImageCaptured_ && !pauseRuleCloseKeyQueued_) {
			Engine::Input::GetInstance()->QueueSmokeKey(DIK_P);
			pauseRuleCloseKeyQueued_ = true;
		} else if (pauseRuleCloseKeyQueued_ && !pauseResumeKeyQueued_ && stage1ElapsedSeconds_ >= 5.0f) {
			Engine::Input::GetInstance()->QueueSmokeKey(DIK_TAB);
			pauseResumeKeyQueued_ = true;
		}
	}
#endif
	if (sceneName == "STAGE1" && stage1ElapsedSeconds_ >= 6.0f && stage1DrawCount_ > 0) {
		bool earlyInputChecksPassed = true;
#ifdef USE_IMGUI
		if (checkTitleSkip_) { earlyInputChecksPassed = earlyPreparationInputChecked_ && firstIntroInputChecked_; }
#endif
		const bool passed =
			earlyInputChecksPassed &&
			loadingVisitCount_ == (checkTitleSkip_ ? 5 : 3) &&
			firstLoadingDrawCount_ > 0 &&
			secondLoadingDrawCount_ > 0 &&
			thirdLoadingDrawCount_ > 0 &&
			titleDrawCount_ > 0 && titleIntroCaptured_ && titleStopCaptured_ && titleLogoFadeCaptured_ && spacePromptOffCaptured_ &&
			(checkTitleSkip_ ? (titleSkipConfirmed_ && titleReturnSkipConfirmed_) : (titleHoldCaptured_ && titleHoldElapsedSeconds_ >= 0.9f && titleHoldElapsedSeconds_ < 1.2f)) &&
			stageSelectCaptured_ && stageSelectDrawCount_ > 0 && stage1Captured_ &&
#ifdef USE_IMGUI
			(!checkTitleSkip_ || (ruleImageCaptured_ && ruleCloseKeyQueued_ && pauseRuleImageCaptured_ && pauseResumeKeyQueued_)) &&
#endif
			inspectorCheckedBeforePause_ && inspectorSelectedBeforePause_;
		Finish(passed, passed ? "Fade route and Stage1 Inspector after start succeeded." : "A scene or Stage1 Inspector check failed.");
	} else if (totalUpdateCount_ >= 2400) {
		Finish(false, "The route did not reach Stage1 within 2400 updates.");
	}
}

// 更新しただけでは画面に出た証拠にならないため、Draw後にScene別の回数を数えます。
void StartupRouteSmoke::AfterDraw()
{
	if (!enabled_ || finished_) {
		return;
	}
	const std::string& sceneName = Engine::SceneManager::GetInstance()->GetCurrentSceneName();
#ifdef USE_IMGUI
	// 画像の保存先だけでは画面全体の黒表示を検出できないため、初期表示中のImGuiも毎回確認します。
	const int imguiFrame = ImGui::GetFrameCount();
	const auto* titleForUi = dynamic_cast<const TitleScene*>(Engine::SceneManager::GetInstance()->GetCurrentScene());
	if (sceneName == "TITLE" && titleForUi && titleForUi->IsShowingIntroSprites()) {
		const ImDrawData* drawData = ImGui::GetDrawData();
		if (imguiFrame <= lastImGuiFrameCount_ || !drawData || !drawData->Valid || drawData->TotalVtxCount <= 0) {
			Finish(false, "Title introduction did not produce a new ImGui frame.");
			return;
		}
		++titleIntroUiFrames_;
	}
	lastImGuiFrameCount_ = imguiFrame;
#endif
	if (sceneName == "LOADING" && loadingVisitCount_ == 1) {
		++firstLoadingDrawCount_;
	} else if (sceneName == "LOADING" && loadingVisitCount_ == 2) {
		++secondLoadingDrawCount_;
	} else if (sceneName == "LOADING" && loadingVisitCount_ == 3) {
		++thirdLoadingDrawCount_;
	} else if (sceneName == "TITLE") {
		++titleDrawCount_;
		const auto* title = dynamic_cast<const TitleScene*>(Engine::SceneManager::GetInstance()->GetCurrentScene());
		if (!title || (title->IsShowingIntroSprites() && title->HasDrawnCameraModel())) {
			Finish(false, "The camera model was drawn during the 2D introduction.");
			return;
		}
		// 最初の描画を保存し、モザイク前に2D画像だけが見えることを確認します。
		if (!titleIntroCaptured_ && title->IsShowingIntroSprites()) {
			if (!CaptureSceneImage("title_intro_smoke_", titleIntroCapturePath_)) {
				Finish(false, "Title introduction screenshot could not be saved.");
				return;
			}
			titleIntroCaptured_ = true;
		}
		// 後退後に監視画面と周囲が見える構図を保存します。
		if (!checkTitleSkip_ && !titleHoldCaptured_ && titleHoldElapsedSeconds_ >= 0.3f) {
			if (!title->HasDrawnCameraModel()) {
				Finish(false, "The camera model was not drawn after the mosaic transition.");
				return;
			}
			if (!CaptureSceneImage("title_hold_smoke_", titleHoldCapturePath_)) {
				Finish(false, "Title monitor hold screenshot could not be saved.");
				return;
			}
			titleHoldCaptured_ = true;
		}
		// 演出完了後の画面を保存し、監視画面が外れた実際の構図を確認します。
		if (!titleStopCaptured_ && titleReadyElapsedSeconds_ >= 0.2f) {
			if (!CaptureSceneImage("title_stop_smoke_", titleStopCapturePath_)) {
				Finish(false, "Title stop screenshot could not be saved.");
				return;
			}
			titleStopCaptured_ = true;
		}
		// タイトル名が浮かぶ途中と完了後を別々に保存し、見た目の変化を確認します。
		if (!titleLogoFadeCaptured_ && titleReadyElapsedSeconds_ >= 0.85f) {
			if (!CaptureSceneImage("title_fade_complete_smoke_", titleLogoFadeCapturePath_)) {
				Finish(false, "Title fade screenshot could not be saved.");
				return;
			}
			titleLogoFadeCaptured_ = true;
		}
		// 点滅周期の暗い側も撮影し、Space案内が出続けるだけでないか確認します。
		if (!spacePromptOffCaptured_ && titleReadyElapsedSeconds_ >= 1.55f) {
			if (!CaptureSceneImage("title_space_dim_smoke_", spacePromptOffCapturePath_)) {
				Finish(false, "Title Space prompt screenshot could not be saved.");
				return;
			}
			spacePromptOffCaptured_ = true;
		}
	} else if (sceneName == "STAGE_SELECT") {
		++stageSelectDrawCount_;
#ifdef USE_IMGUI
		// P入力後の実画面を保存し、ルール画像の表示を目視で確認できるようにします。
		if (checkTitleSkip_ && ruleOpenKeyQueued_ && !ruleImageCaptured_ && stageSelectDrawCount_ >= 29) {
			if (!CaptureSceneImage("stage_select_rule_smoke_", ruleCapturePath_)) {
				Finish(false, "Stage Select rule screenshot could not be saved.");
				return;
			}
			ruleImageCaptured_ = true;
		}
#endif
		// Fadeが終わった選択画面も保存し、不要な操作案内が残らないか確認します。
		if (!stageSelectCaptured_ && stageSelectDrawCount_ >= 35) {
			if (!CaptureSceneImage("stage_select_smoke_", stageSelectCapturePath_)) {
				Finish(false, "Stage Select screenshot could not be saved.");
				return;
			}
			stageSelectCaptured_ = true;
		}
	} else if (sceneName == "STAGE1") {
		++stage1DrawCount_;
#ifdef USE_IMGUI
		// ポーズ中のルール画像を保存し、Game View上の実際の表示を確認します。
		if (checkTitleSkip_ && pauseRuleKeyQueued_ && !pauseRuleImageCaptured_ && stage1ElapsedSeconds_ >= 4.5f) {
			if (!CaptureSceneImage("stage_pause_rule_smoke_", pauseRuleCapturePath_)) {
				Finish(false, "Pause rule screenshot could not be saved.");
				return;
			}
			pauseRuleImageCaptured_ = true;
		}
#endif
		// Stage1も描画後の画像を残し、Scene名や描画回数だけで成功扱いしません。
		if (!stage1Captured_ && stage1ElapsedSeconds_ >= 3.0f) {
			if (!CaptureSceneImage("stage1_route_smoke_", stage1CapturePath_)) {
				Finish(false, "Stage1 screenshot could not be saved.");
				return;
			}
			stage1Captured_ = true;
		}
	}
}

// 描画済みの画像だけを取得して保存し、失敗時は呼び出し側がScene別の理由を記録します。
bool StartupRouteSmoke::CaptureSceneImage(const char* prefix, std::string& capturePath)
{
	Engine::CaptureManager* capture = Engine::CaptureManager::GetInstance();
	std::vector<unsigned char> pixels;
	int width = 0;
	int height = 0;
	const auto path = capture->GetCaptureDirectory("Screenshots") /
		(std::string(prefix) + capture->MakeTimestampString() + ".bmp");
	if (!capture->CapturePixels(pixels, width, height) || !capture->SavePixelsAsBmp(path, pixels, width, height)) {
		return false;
	}
	capturePath = path.string();
	return true;
}

// ログには順番と描画回数を残し、単なる起動成功と区別できるようにします。
void StartupRouteSmoke::Finish(bool success, const std::string& reason)
{
	if (finished_) {
		return;
	}
	// ログだけでなく実行ファイルの終了コードにも、同じ成否を渡します。
	wasSuccessful_ = success;
	std::ofstream log("logs/startup_route_smoke.log", std::ios::trunc);
	if (log) {
		log << (success ? "SUCCESS" : "FAILURE") << ": " << reason
			<< " loadingVisits=" << loadingVisitCount_
			<< " firstLoadingDraws=" << firstLoadingDrawCount_
			<< " titleIntroUiFrames=" << titleIntroUiFrames_ << " titleDraws=" << titleDrawCount_
			<< " stageSelectDraws=" << stageSelectDrawCount_
			<< " secondLoadingDraws=" << secondLoadingDrawCount_
			<< " thirdLoadingDraws=" << thirdLoadingDrawCount_
			<< " ruleCheck=" << ruleImageCaptured_ << "," << ruleCloseKeyQueued_ << "," << pauseRuleImageCaptured_ << "," << pauseResumeKeyQueued_ << " inspector=" << ImGuiManager::GetInstance()->IsInspectorSelected()
			<< " stage1Capture=" << stage1CapturePath_ << " stage1Draws=" << stage1DrawCount_ << " titleHoldSeconds=" << titleHoldElapsedSeconds_
			<< " earlyInputs=" << earlyPreparationInputChecked_ << "," << firstIntroInputChecked_ << " titleVisits=" << titleVisitCount_ << " returnSkip=" << titleReturnSkipConfirmed_ << " titleIntroCapture=" << titleIntroCapturePath_ << " titleHoldCapture=" << titleHoldCapturePath_ << " titleSkipConfirmed=" << titleSkipConfirmed_ << " titleStopCapture=" << titleStopCapturePath_ << " titleFadeCapture=" << titleLogoFadeCapturePath_ << " spaceDimCapture=" << spacePromptOffCapturePath_ << " stageSelectCapture=" << stageSelectCapturePath_ << '\n';
	}
	finished_ = true;
}
