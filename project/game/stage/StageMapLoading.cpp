#include "Stage.h"

#include "Player.h"
#include "CarryableMirror.h"

// Sceneを切り替えずに次のLevelを読み、成功後だけ監視対象とPlayer開始位置を更新します。
bool Stage::LoadStage(int stageId, bool resetPlayerPosition)
{
	// Repositoryが選択・読込を一組で確定し、失敗した番号とデータを残しません。
	std::string reloadStatus;
	// 別Stageの読込では中間地点を初期化し、失敗時は元の到達状態を戻します。
	const bool previousCheckpointReached = checkpointReached_;
	checkpointReached_ = false;
	if (!stageMapRepository_.SelectAndReload(
		stageId,
		[this]() { return ApplyStageMapData(true); },
		reloadStatus)) {
		checkpointReached_ = previousCheckpointReached;
		stageEditor_.SetReloadStatus(reloadStatus);
		return false;
	}
	// Stageを切り替えた後は、前の鏡の所持履歴とワープ停止を残しません。
	lastDroppedMirror_ = nullptr;
	mirrorWarpHoldSeconds_ = 0.0f;
	mirrorWarpHoldEligible_ = false;
	playerInvulnerabilityRemaining_ = 0.0f;
	isPlayerBlinkHidden_ = false;
	blinkDuringPlayerInvulnerability_ = false;
	if (carryableMirror_) { carryableMirror_->ResetForStage(); }
	for (const auto& mirror : additionalCarryableMirrors_) {
		if (mirror) { mirror->ResetForStage(); }
	}
	stageEditor_.ResetForStage(*stageMapRepository_.GetLevelData());
	if (resetPlayerPosition && player_) {
		const Vector3 playerStartPosition = GetStagePlayerStartPosition();
		player_->SetPosition(playerStartPosition);
	}
	stageEditor_.SetReloadStatus(reloadStatus);
	// 前のStageで開いたDoorや危険Lightの時刻を持ち越さず、新しい配置を初期状態から動かします。
	for (StageGimmick* gimmick : { static_cast<StageGimmick*>(&lightPuzzle_),
		static_cast<StageGimmick*>(&hazardLights_) }) {
		gimmick->ResetForStage();
	}
	// 別Stageへ切り替えた時だけ死亡回数と演出を初期化し、前Stageの失敗を持ち越しません。
	lightDeath_.Reset();
	isLeavingForGameOver_ = false;
	isLeavingForClear_ = false;
	if (player_) {
		player_->SetVisualOpacity(1.0f);
		// Stageを読み直した後は強い消失光を消し、専用の白い輪郭光だけを保ちます。
		player_->ResetVisualSpecularGlow();
		stageLightWarning_.Reset(*player_);
	}
	stageMapRepository_.StartWatchingCurrentStage();
	return true;
}

// Stage固有Behaviorから呼べるよう、要求だけを記録してUpdate中の安全な順番で切り替えます。
bool Stage::RequestStage(int stageId)
{
	return stageMapRepository_.RequestStage(stageId);
}

// 更新途中に所有物を入れ替えないよう、予約されたStage変更をUpdateの先頭で一度だけ反映します。
void Stage::ApplyRequestedStageChange()
{
	const int requestedStageId = stageMapRepository_.TakeRequestedStageId();
	if (requestedStageId == 0 || requestedStageId == stageMapRepository_.GetStageId()) {
		return;
	}
	LoadStage(requestedStageId, true);
}

// JSONまたはCSVの保存時刻を確認し、変更があった時だけStageデータを読み直します。
void Stage::UpdateStageMapHotReload()
{
	if (!stageEditor_.IsAutoMapReloadEnabled()) {
		return;
	}

	// JSONまたはCSVを保存したフレームだけ、二つのマップデータをまとめて再読込する。
	if (stageMapRepository_.ConsumeFileChange()) {
		ReloadStageMap();
	}
}

// RepositoryがJSON・CSVを仮読込した後、床・鏡・Cameraの反映に成功した時だけ採用します。
bool Stage::ReloadStageMap(bool resetPlayerPosition)
{
	std::string reloadStatus;
	if (!stageMapRepository_.Reload(
		[this]() { return ApplyStageMapData(true); },
		reloadStatus)) {
		stageEditor_.SetReloadStatus(reloadStatus);
		return false;
	}
	stageEditor_.ClampSelectedObjectIndex(stageMapRepository_.GetLevelData()->objects.size());
	stageEditor_.ResetHistory(*stageMapRepository_.GetLevelData());
	if (resetPlayerPosition && player_) {
		const Vector3 playerStartPosition = GetStagePlayerStartPosition();
		player_->SetPosition(playerStartPosition);
	}

	stageEditor_.SetReloadStatus(reloadStatus);
	return true;
}

// Edit Viewの保存要求だけをRepositoryへ渡し、結果をEditorに表示します。
bool Stage::SaveStageMap()
{
	std::string saveStatus;
	const bool saved = stageMapRepository_.Save(saveStatus);
	stageEditor_.SetReloadStatus(saveStatus);
	return saved;
}
