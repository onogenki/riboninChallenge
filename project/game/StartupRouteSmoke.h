#pragma once

#include <string>

// 通常起動のTitle演出・停止画像と白フェードを通るScene切替を確認します。
class StartupRouteSmoke
{
public:
	// 環境変数が指定された場合だけ有効にし、直接Scene起動との混同を防ぎます。
	void Initialize(bool requested, bool startsWithLoading, bool checkTitleSkip);
	// SceneManagerが現在Sceneを更新した後に、次のSceneへの要求と成否を調べます。
	void Update();
	// GameのDrawが終わった後に呼び、各Sceneが少なくとも一度描画されたことを記録します。
	void AfterDraw();
	bool IsFinished() const { return finished_; }
	bool WasSuccessful() const { return wasSuccessful_; }

private:
	// 結果をlogsへ一度だけ書き、Gameが終了要求を出せる状態にします。
	void Finish(bool success, const std::string& reason);

	bool enabled_ = false;
	bool finished_ = false;
	bool wasSuccessful_ = false;
	bool checkTitleSkip_ = false;
	bool titleSkipConfirmed_ = false;
	bool earlyPreparationInputQueued_ = false;
	bool firstIntroInputQueued_ = false;
	bool earlyPreparationInputChecked_ = false;
	bool firstIntroInputChecked_ = false;
	bool titleSkipKeyQueued_ = false;
	bool titleReturnSkipKeyQueued_ = false;
	bool titleReturnRequested_ = false;
	bool titleReturnSkipConfirmed_ = false;
	bool titleReturnSelectRequested_ = false;
	int titleVisitCount_ = 0;
	bool titleIntroCaptured_ = false;
	std::string titleIntroCapturePath_;
	bool titleHoldCaptured_ = false;
	std::string titleHoldCapturePath_;
	float titleHoldElapsedSeconds_ = 0.0f;
	bool titleStopCaptured_ = false;
	std::string titleStopCapturePath_;
	bool titleLogoFadeCaptured_ = false;
	std::string titleLogoFadeCapturePath_;
	bool spacePromptOffCaptured_ = false;
	std::string spacePromptOffCapturePath_;
	bool stageSelectCaptured_ = false;
	bool stage1Captured_ = false;
	std::string stage1CapturePath_;
	std::string stageSelectCapturePath_;
	bool stage1Requested_ = false;
	bool stageSelectRequested_ = false;
	std::string currentSceneName_;
	int totalUpdateCount_ = 0;
	int sceneUpdateCount_ = 0;
	int loadingVisitCount_ = 0;
	int firstLoadingDrawCount_ = 0;
	int secondLoadingDrawCount_ = 0;
	int thirdLoadingDrawCount_ = 0;
	int titleDrawCount_ = 0;
	int lastImGuiFrameCount_ = -1;
	int titleIntroUiFrames_ = 0;
	int stageSelectDrawCount_ = 0;
	int stage1DrawCount_ = 0;
	// Titleが停止した後もしばらく描画し、終了直後の画面を確認できます。
	float titleReadyElapsedSeconds_ = 0.0f;
	// 開始演出の終了後まで通常更新を進めてからInspectorを確認します。
	float stage1ElapsedSeconds_ = 0.0f;
};
