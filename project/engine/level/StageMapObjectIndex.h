#pragma once

#include "LevelLoader.h"
#include <vector>

// LevelDataのタグとobject_typeを一度だけ分類し、Stage1やStage2が必要な配置物を取り出すクラスです。
// ObjectData自体はLevelDataが所有するため、このクラスはコピーせず参照用ポインタだけを保持します。
class StageMapObjectIndex
{
public:
	// LevelDataのobjectsとchildrenを最後まで調べ、用途別の一覧を作り直します。
	void Build(const LevelLoader::LevelData& levelData);
	// 編集用に、childrenを含むPlayerStartを元のLevelDataから探します。
	static LevelLoader::ObjectData* FindPlayerStartForEdit(LevelLoader::LevelData& levelData);
	// Editorが変更した仕掛けをJSON用データへ戻せるよう、同じ種類の最後のObjectを探します。
	static LevelLoader::ObjectData* FindObjectTypeForEdit(LevelLoader::LevelData& levelData, const std::string& objectType);

	// Stageに一枚だけ必要な床を返します。見つからない場合はnullptrです。
	const LevelLoader::ObjectData* GetFloor() const { return floor_; }
	// Stage開始時のPlayer位置を返します。見つからない場合はnullptrです。
	const LevelLoader::ObjectData* GetPlayerStart() const { return playerStart_; }
	// 中間地点と鏡の配置を、StageごとのJSONから借ります。
	const LevelLoader::ObjectData* GetCheckpoint() const { return checkpoint_; }
	// 中間地点をJSON順に返し、後ろの地点ほど先の進行として扱います。
	const std::vector<const LevelLoader::ObjectData*>& GetCheckpoints() const { return checkpoints_; }
	const LevelLoader::ObjectData* GetCheckpointMirror() const { return checkpointMirror_; }
	// 個々の携帯鏡に対応する中間地点をJSON順で返します。
	const std::vector<const LevelLoader::ObjectData*>& GetCheckpointMirrors() const { return checkpointMirrors_; }
	// 鏡名とevent_idを照合し、鏡ごとの中間地点の添字を返します。
	bool GetCheckpointMirrorIndices(std::vector<size_t>& indices) const;
	// Playerが持てるMirrorの初期配置を返します。見つからない場合はnullptrです。
	const LevelLoader::ObjectData* GetCarryableMirror() const { return carryableMirror_; }
	// 全ての持てる鏡をJSON順で返し、一枚ずつ別の状態として扱います。
	const std::vector<const LevelLoader::ObjectData*>& GetCarryableMirrors() const { return carryableMirrors_; }
	// 光の仕掛けに使う配置をJSONから参照します。
	const LevelLoader::ObjectData* GetChargeSwitch() const { return chargeSwitch_; }
	const LevelLoader::ObjectData* GetMirrorFloor() const { return mirrorFloor_; }
	const LevelLoader::ObjectData* GetOrbitLight() const { return orbitLight_; }
	// 明示設定では種類別の全配置を読み、旧JSONには従来の既定配置を使います。
	bool HasMovingLightSetup() const { return movingLightSetup_ != nullptr; }
	const LevelLoader::ObjectData* GetMovingLightSetup() const { return movingLightSetup_; }
	const std::vector<const LevelLoader::ObjectData*>& GetMovingLights() const { return movingLights_; }
	const std::vector<const LevelLoader::ObjectData*>& GetStaticLights() const { return staticLights_; }
	// 固定Mirrorとして生成する配置物一覧です。
	const std::vector<const LevelLoader::ObjectData*>& GetFixedMirrors() const { return fixedMirrors_; }
	// 指定されたPuzzle Mirrorを優先し、旧JSONでは先頭の鏡を使います。
	std::size_t GetPuzzleMirrorIndex() const;
	// 通常の3DモデルとしてStageMapRuntimeが生成する配置物一覧です。
	const std::vector<const LevelLoader::ObjectData*>& GetRuntimeObjects() const { return runtimeObjects_; }
	// Playerが入るとCameraを切り替えるTrigger一覧です。
	const std::vector<const LevelLoader::ObjectData*>& GetEventTriggers() const { return eventTriggers_; }
	// Triggerから呼び出すEvent Camera一覧です。
	const std::vector<const LevelLoader::ObjectData*>& GetEventCameras() const { return eventCameras_; }
	// Playerが入っている間、通常Cameraの設定を変えるArea一覧です。
	const std::vector<const LevelLoader::ObjectData*>& GetCameraAreas() const { return cameraAreas_; }

private:
	// childrenを含むObjectDataツリーを再帰的に分類します。
	void Collect(const std::vector<LevelLoader::ObjectData>& objects);

	const LevelLoader::ObjectData* floor_ = nullptr;
	const LevelLoader::ObjectData* playerStart_ = nullptr;
	const LevelLoader::ObjectData* checkpoint_ = nullptr;
	std::vector<const LevelLoader::ObjectData*> checkpoints_;
	const LevelLoader::ObjectData* checkpointMirror_ = nullptr;
	std::vector<const LevelLoader::ObjectData*> checkpointMirrors_;
	const LevelLoader::ObjectData* carryableMirror_ = nullptr;
	std::vector<const LevelLoader::ObjectData*> carryableMirrors_;
	const LevelLoader::ObjectData* chargeSwitch_ = nullptr;
	const LevelLoader::ObjectData* mirrorFloor_ = nullptr;
	const LevelLoader::ObjectData* orbitLight_ = nullptr;
	const LevelLoader::ObjectData* movingLightSetup_ = nullptr;
	std::vector<const LevelLoader::ObjectData*> movingLights_;
	std::vector<const LevelLoader::ObjectData*> staticLights_;
	std::vector<const LevelLoader::ObjectData*> fixedMirrors_;
	std::vector<const LevelLoader::ObjectData*> runtimeObjects_;
	std::vector<const LevelLoader::ObjectData*> eventTriggers_;
	std::vector<const LevelLoader::ObjectData*> eventCameras_;
	std::vector<const LevelLoader::ObjectData*> cameraAreas_;
};
