#pragma once

#include <array>
#include <filesystem>

// ステージのクリア記録と、クリア画面からの再挑戦先を管理します。
// 配置データやSceneの生成は所有せず、保存先を指定して独立に検証できます。
class StageProgress
{
public:
	explicit StageProgress(std::filesystem::path savePath = "resources/save/stage_progress.json");
	static StageProgress& GetInstance();
	// 記録を読み、破損や未対応形式では既存ファイルを上書きしません。
	bool Load();
	// 実際にクリアしたStageだけを保存し、成功時に再挑戦先へ記録します。
	bool RecordClear(int stageId);
	// Stage1は常に解放され、それ以降は直前Stageのクリアが必要です。
	bool IsStageCleared(int stageId) const;
	bool IsStageUnlocked(int stageId) const;
	// Game Overでも同じStageへ戻れるよう、再挑戦先を設定します。
	bool SetRetryStageId(int stageId);
	int GetRetryStageId() const { return retryStageId_; }

private:
	bool Save(const std::array<bool, 5>& cleared) const;
	std::filesystem::path savePath_;
	std::array<bool, 5> cleared_{};
	bool loaded_ = false;
	int retryStageId_ = 1;
};