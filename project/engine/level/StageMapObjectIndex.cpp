#include "StageMapObjectIndex.h"

namespace
{
// 読込時の分類と同じ順番で調べ、最後のPlayerStartを編集対象にします。
LevelLoader::ObjectData* FindPlayerStartInObjects(std::vector<LevelLoader::ObjectData>& objects)
{
	LevelLoader::ObjectData* found = nullptr;
	for (LevelLoader::ObjectData& objectData : objects) {
		if (objectData.tag == "PlayerStart") {
			found = &objectData;
		}
		if (LevelLoader::ObjectData* child = FindPlayerStartInObjects(objectData.children)) {
			found = child;
		}
	}
	return found;
}

// 読込時と同じ深さ優先順で探し、同じ種類が複数ある場合は最後のデータを返します。
LevelLoader::ObjectData* FindObjectTypeInObjects(std::vector<LevelLoader::ObjectData>& objects, const std::string& objectType)
{
	LevelLoader::ObjectData* found = nullptr;
	for (LevelLoader::ObjectData& objectData : objects) {
		if (objectData.objectType == objectType) {
			found = &objectData;
		}
		if (LevelLoader::ObjectData* child = FindObjectTypeInObjects(objectData.children, objectType)) {
			found = child;
		}
	}
	return found;
}
}

// JSONへ保存できる元データを返し、実行中Playerの位置とは分けて編集します。
LevelLoader::ObjectData* StageMapObjectIndex::FindPlayerStartForEdit(LevelLoader::LevelData& levelData)
{
	return FindPlayerStartInObjects(levelData.objects);
}

LevelLoader::ObjectData* StageMapObjectIndex::FindObjectTypeForEdit(LevelLoader::LevelData& levelData, const std::string& objectType)
{
	return FindObjectTypeInObjects(levelData.objects, objectType);
}

// 鏡の追加や順番変更で操作対象が変わらないよう、JSON内で明示された一枚を選びます。
std::size_t StageMapObjectIndex::GetPuzzleMirrorIndex() const
{
	for (std::size_t index = 0; index < fixedMirrors_.size(); ++index) {
		if (fixedMirrors_[index]->objectType == "PUZZLE_MIRROR") {
			return index;
		}
	}
	return 0;
}

// 鏡ごとに指定された復帰位置を名前で照合し、欠落や重複を採用しません。
bool StageMapObjectIndex::GetCheckpointMirrorIndices(std::vector<size_t>& indices) const
{
	indices.clear();
	if (!checkpoint_ || carryableMirrors_.empty()) { return true; }
	if (checkpointMirrors_.size() != carryableMirrors_.size()) { return false; }
	for (const auto* mirror : carryableMirrors_) {
		if (!mirror) { return false; }
		size_t matched = checkpointMirrors_.size();
		for (size_t index = 0; index < checkpointMirrors_.size(); ++index) {
			if (!checkpointMirrors_[index]) { return false; }
			if (!mirror->name.empty() && checkpointMirrors_[index]->eventId == mirror->name) {
				if (matched != checkpointMirrors_.size()) { return false; }
				matched = index;
			}
		}
		// 以前の一枚だけのStageではevent_idなしも使えるようにします。
		if (carryableMirrors_.size() == 1 && checkpointMirrors_[0]->eventId.empty()) { matched = 0; }
		if (matched == checkpointMirrors_.size()) { return false; }
		indices.push_back(matched);
	}
	return true;
}
// 以前のLevelDataを参照しないよう、全一覧を空にしてから現在のLevelDataを分類します。
void StageMapObjectIndex::Build(const LevelLoader::LevelData& levelData)
{
	floor_ = nullptr;
	playerStart_ = nullptr;
	checkpoint_ = nullptr;
	checkpoints_.clear();
	checkpointMirror_ = nullptr;
	checkpointMirrors_.clear();
	carryableMirror_ = nullptr;
	carryableMirrors_.clear();
	chargeSwitch_ = nullptr;
	mirrorFloor_ = nullptr;
	orbitLight_ = nullptr;
	movingLightSetup_ = nullptr;
	movingLights_.clear();
	staticLights_.clear();
	fixedMirrors_.clear();
	runtimeObjects_.clear();
	eventTriggers_.clear();
	eventCameras_.clear();
	cameraAreas_.clear();
	Collect(levelData.objects);
}

// タグ・object_typeごとに使用者を決め、どのStageでも同じ分類規則を使えるようにします。
void StageMapObjectIndex::Collect(const std::vector<LevelLoader::ObjectData>& objects)
{
	for (const LevelLoader::ObjectData& objectData : objects) {
		if (objectData.tag == "Floor") {
			floor_ = &objectData;
		} else if (objectData.tag == "PlayerStart") {
			playerStart_ = &objectData;
		} else if (objectData.objectType == "CHECKPOINT") {
			checkpoint_ = &objectData;
			checkpoints_.push_back(&objectData);
			// 表示用モデルも通常描画へ渡し、当たり判定のない目印として使います。
			if (objectData.type == "MESH" && !objectData.fileName.empty()) {
				runtimeObjects_.push_back(&objectData);
			}
		} else if (objectData.objectType == "CHECKPOINT_MIRROR") {
			checkpointMirror_ = &objectData;
			checkpointMirrors_.push_back(&objectData);
		} else if (objectData.objectType == "CARRYABLE_MIRROR") {
			carryableMirror_ = &objectData;
			carryableMirrors_.push_back(&objectData);
		} else if (objectData.objectType == "CHARGE_SWITCH") {
			chargeSwitch_ = &objectData;
		} else if (objectData.objectType == "MIRROR_FLOOR") {
			mirrorFloor_ = &objectData;
		} else if (objectData.objectType == "MOVING_LIGHT_CONFIG") {
			movingLightSetup_ = &objectData;
		} else if (objectData.objectType == "ORBIT_LIGHT") {
			orbitLight_ = &objectData;
			movingLights_.push_back(&objectData);
		} else if (objectData.objectType == "CEILING_SWEEP_LIGHT" ||
			objectData.objectType == "HORIZONTAL_MOVE_LIGHT" ||
			objectData.objectType == "BOTTOM_PULSE_LIGHT") {
			movingLights_.push_back(&objectData);
		} else if (objectData.objectType == "STATIC_LIGHT") {
			staticLights_.push_back(&objectData);
		} else if (objectData.tag == "Mirror") {
			fixedMirrors_.push_back(&objectData);
		} else if (objectData.objectType == "EVENT_TRIGGER") {
			eventTriggers_.push_back(&objectData);
		} else if (objectData.objectType == "EVENT_CAMERA") {
			eventCameras_.push_back(&objectData);
		} else if (objectData.objectType == "CAMERA_AREA" && objectData.hasCameraArea) {
			cameraAreas_.push_back(&objectData);
		} else if (objectData.type == "MESH" && !objectData.fileName.empty()) {
			runtimeObjects_.push_back(&objectData);
		}
		Collect(objectData.children);
	}
}
