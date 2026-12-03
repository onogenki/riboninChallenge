#include "StageProgress.h"

#include "../externals/nlohmann/json.hpp"
#include <fstream>
#include <exception>
#include <string>
#include <system_error>
#include <utility>
#include <Windows.h>

namespace
{
	bool IsValidStageId(int stageId) { return stageId >= 1 && stageId <= 5; }
}

// 指定された保存先を使い、StageのScene切替と独立して進行状況を保持します。
StageProgress::StageProgress(std::filesystem::path savePath) : savePath_(std::move(savePath)) {}

// 実ゲームでは一つの進行管理を共有し、テストは別インスタンスを使います。
StageProgress& StageProgress::GetInstance()
{
	static StageProgress progress;
	return progress;
}

// 初回は空の記録とし、破損した記録や読めない記録を空として扱いません。
bool StageProgress::Load()
{
	if (loaded_) { return true; }
	std::error_code error;
	const bool exists = std::filesystem::exists(savePath_, error);
	if (error) { return false; }
	if (!exists) { loaded_ = true; return true; }
	try {
		std::ifstream input(savePath_);
		if (!input) { return false; }
		nlohmann::json data;
		input >> data;
		if (!data.is_object() || !data.contains("version") || !data["version"].is_number_integer() ||
			data["version"].get<int>() != 1 || !data.contains("cleared") ||
			!data["cleared"].is_array() || data["cleared"].size() != cleared_.size()) { return false; }
		std::array<bool, 5> loaded{};
		for (size_t index = 0; index < loaded.size(); ++index) {
			if (!data["cleared"][index].is_boolean()) { return false; }
			loaded[index] = data["cleared"][index].get<bool>();
		}
		cleared_ = loaded;
		loaded_ = true;
		return true;
	} catch (const std::exception&) {
		return false;
	}
}

// 一時ファイルの書込成功後に置き換え、失敗時は以前のクリア記録を保ちます。
bool StageProgress::Save(const std::array<bool, 5>& cleared) const
{
	std::error_code error;
	if (!savePath_.parent_path().empty()) {
		std::filesystem::create_directories(savePath_.parent_path(), error);
		if (error) { return false; }
	}
	std::filesystem::path temp = savePath_;
	temp += ".tmp." + std::to_string(GetCurrentProcessId());
	try {
		nlohmann::json data = { { "version", 1 }, { "cleared", cleared } };
		std::ofstream output(temp, std::ios::binary | std::ios::trunc);
		if (!output) { return false; }
		output << data.dump(4) << '\n';
		output.flush();
		if (!output) { return false; }
		output.close();
		if (!output) { return false; }
		return MoveFileExW(temp.c_str(), savePath_.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
	} catch (const std::exception&) {
		return false;
	}
}

// 同じStageを再挑戦しても過去のクリアを消さず、保存成功時だけ状態を確定します。
bool StageProgress::RecordClear(int stageId)
{
	if (!IsValidStageId(stageId) || !Load()) { return false; }
	if (cleared_[static_cast<size_t>(stageId - 1)]) {
		retryStageId_ = stageId;
		return true;
	}
	auto next = cleared_;
	next[static_cast<size_t>(stageId - 1)] = true;
	if (!Save(next)) { return false; }
	cleared_ = next;
	retryStageId_ = stageId;
	return true;
}

// クリア済みと解放済みは別に問い合わせ、未ロードの記録を成功扱いしません。
bool StageProgress::IsStageCleared(int stageId) const
{
	return loaded_ && IsValidStageId(stageId) && cleared_[static_cast<size_t>(stageId - 1)];
}
bool StageProgress::IsStageUnlocked(int stageId) const
{
	return loaded_ && IsValidStageId(stageId) && (stageId == 1 || cleared_[static_cast<size_t>(stageId - 2)]);
}
// リトライ先を保存記録とは別に保持し、死亡時はクリア記録を変更しません。
bool StageProgress::SetRetryStageId(int stageId)
{
	if (!IsValidStageId(stageId)) { return false; }
	retryStageId_ = stageId;
	return true;
}