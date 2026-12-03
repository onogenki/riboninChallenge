#include "StageLevelEditor.h"

#include "Model.h"
#include "StageMapRuntime.h"
#include "StageMapObjectIndex.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace
{
	// 追加名・改名の両方で、子Objectを含む同名を一つの規則で調べます。
	bool HasObjectName(
		const std::vector<LevelLoader::ObjectData>& objects,
		const std::string& name,
		const LevelLoader::ObjectData* excluded = nullptr)
	{
		for (const LevelLoader::ObjectData& objectData : objects) {
			if (&objectData != excluded && objectData.name == name) {
				return true;
			}
			if (HasObjectName(objectData.children, name, excluded)) {
				return true;
			}
		}
		return false;
	}
}

// 各Stageで共通に使うModel Shelfのresources一覧を作ります。
void StageLevelEditor::Initialize()
{
	// Stageは2D画像を直接追加できないため、配置できる3Dモデルを先に見せます。
	shelfState_.filter = SceneEditor::ShelfFilter::Models;
	SceneEditor::ScanResourceShelf(shelfState_);
}

// Model Shelfからの追加・一括削除を現在Stageのメモリへ反映し、明示保存までJSONを変更しません。
void StageLevelEditor::DrawModelShelf(const Context& context)
{
#ifdef USE_IMGUI
	SceneEditor::ShelfCallbacks callbacks{};
	std::string actionMessage;
	callbacks.sceneLabel = "Stage " + std::to_string(context.stageId) + " Edit View";
	if (context.levelData) {
		callbacks.addedModelCount = static_cast<size_t>(std::count_if(
			context.levelData->objects.begin(),
			context.levelData->objects.end(),
			[](const LevelLoader::ObjectData& objectData) { return objectData.tag == "EditorAdded"; }));
	}
	callbacks.addModel = [this, &context, &actionMessage](const std::string& fileName)
	{
		const bool added = AddModel(context, fileName);
		if (added) {
			actionMessage = "Model added in memory. Press Save Map to keep it.";
		}
		return added;
	};
	callbacks.clearAdded = [this, &context, &actionMessage]()
	{
		actionMessage = ClearEditorAddedObjects(context);
	};
	SceneEditor::DrawModelShelf(shelfState_, callbacks);
	if (!actionMessage.empty()) {
		shelfState_.message = actionMessage;
	}
#else
	(void)context;
#endif
}

// Edit ViewへのDrag & Dropもメモリだけに追加し、Save Mapを押すまでJSONを変更しません。
void StageLevelEditor::HandleShelfDropOnEditView(const Context& context)
{
#ifdef USE_IMGUI
	SceneEditor::ShelfCallbacks callbacks{};
	std::string actionMessage;
	callbacks.sceneLabel = "Stage " + std::to_string(context.stageId) + " Edit View";
	callbacks.addModel = [this, &context, &actionMessage](const std::string& fileName)
	{
		const bool added = AddModel(context, fileName);
		if (added) {
			actionMessage = "Model added in memory. Press Save Map to keep it.";
		}
		return added;
	};
	SceneEditor::HandleShelfDropOnEditView(shelfState_, callbacks);
	if (!actionMessage.empty()) {
		shelfState_.message = actionMessage;
	}
#else
	(void)context;
#endif
}

// 指定モデルをPlayer前方へ追加し、実行中モデルを再構築します。
bool StageLevelEditor::AddModel(const Context& context, const std::string& fileName)
{
	if (!context.levelData || !context.selectedObjectIndex || fileName.empty()) {
		if (context.setStatus) {
			context.setStatus("Add failed. No map data or model name.");
		}
		return false;
	}

	LevelLoader::ObjectData objectData{};
	objectData.type = "MESH";
	objectData.name = MakeUniqueName(*context.levelData, "EditorModel");
	objectData.tag = "EditorAdded";
	objectData.objectType = "STATIC";
	objectData.fileName = fileName;
	objectData.translation = context.playerPosition;
	objectData.translation.y += 1.0f;
	objectData.translation.z += 3.0f;
	objectData.scaling = { 1.0f, 1.0f, 1.0f };
	return CommitAddedObject(
		context,
		std::move(objectData),
		"Added model from Edit View: " + fileName,
		"Add failed. Model could not be loaded: " + fileName);
}

// Editor追加モデルの名前をJSONとRuntimeで同時に変え、子Objectまで含めた同名を拒みます。
bool StageLevelEditor::RenameSelectedObject(const Context& context, const std::string& requestedName)
{
	if (!context.levelData || !context.selectedObjectIndex || !context.applyLevelData ||
		*context.selectedObjectIndex < 0 ||
		*context.selectedObjectIndex >= static_cast<int>(context.levelData->objects.size())) {
		return false;
	}
	LevelLoader::ObjectData& selected = context.levelData->objects[*context.selectedObjectIndex];
	if (selected.tag != "EditorAdded" ||
		requestedName.find_first_not_of(" \t\r\n") == std::string::npos ||
		HasObjectName(context.levelData->objects, requestedName, &selected)) {
		if (context.setStatus) {
			context.setStatus("Rename failed. Enter a unique, nonempty name for an added model.");
		}
		return false;
	}
	if (selected.name == requestedName) {
		return true;
	}
	const std::string previousName = selected.name;
	selected.name = requestedName;
	if (!context.applyLevelData(true)) {
		selected.name = previousName;
		if (context.setStatus) {
			context.setStatus("Rename failed. Current stage was kept.");
		}
		return false;
	}
	if (context.setStatus) {
		context.setStatus("Renamed " + previousName + " to " + selected.name + ". Press Save Map to keep it.");
	}
	return true;
}

// Runtimeが所有する通常モデルだけにBOX判定を作り、そのモデル名を結果へ明示します。
bool StageLevelEditor::AddBoxCollider(const Context& context)
{
	if (!context.levelData || !context.selectedObjectIndex || !context.applyLevelData ||
		*context.selectedObjectIndex < 0 ||
		*context.selectedObjectIndex >= static_cast<int>(context.levelData->objects.size())) {
		return false;
	}
	LevelLoader::ObjectData& selected = context.levelData->objects[*context.selectedObjectIndex];
	const bool isRuntimeMesh = selected.type == "MESH" && !selected.fileName.empty() &&
		selected.tag != "Mirror" && selected.tag != "Floor" && selected.tag != "PlayerStart" &&
		selected.objectType != "CARRYABLE_MIRROR" && selected.objectType != "EVENT_TRIGGER" &&
		selected.objectType != "EVENT_CAMERA" && selected.objectType != "CAMERA_AREA";
	if (!isRuntimeMesh || selected.hasCollider) {
		if (context.setStatus) {
			context.setStatus("Collider was not added. Select a normal model without a collider.");
		}
		return false;
	}
	const LevelLoader::ColliderData previousCollider = selected.collider;
	selected.hasCollider = true;
	selected.collider.type = "BOX";
	selected.collider.center = {};
	selected.collider.size = { 1.0f, 1.0f, 1.0f };
	bool fittedToModel = false;
	if (context.mapRuntime) {
		const auto& runtimeObjects = context.mapRuntime->GetObjects();
		const auto found = std::find_if(runtimeObjects.begin(), runtimeObjects.end(),
			[&](const StageMapRuntime::RuntimeObject& runtimeObject)
			{
				return runtimeObject.sourceName == selected.name;
			});
		if (found != runtimeObjects.end() && found->visual && found->visual->GetModel()) {
			const auto& vertices = found->visual->GetModel()->GetModelData().vertices;
			Vector3 minPoint{
				(std::numeric_limits<float>::max)(),
				(std::numeric_limits<float>::max)(),
				(std::numeric_limits<float>::max)(),
			};
			Vector3 maxPoint{
				std::numeric_limits<float>::lowest(),
				std::numeric_limits<float>::lowest(),
				std::numeric_limits<float>::lowest(),
			};
			for (const Engine::Model::VertexData& vertex : vertices) {
				if (!std::isfinite(vertex.position.x) || !std::isfinite(vertex.position.y) ||
					!std::isfinite(vertex.position.z)) {
					continue;
				}
				minPoint.x = (std::min)(minPoint.x, vertex.position.x);
				minPoint.y = (std::min)(minPoint.y, vertex.position.y);
				minPoint.z = (std::min)(minPoint.z, vertex.position.z);
				maxPoint.x = (std::max)(maxPoint.x, vertex.position.x);
				maxPoint.y = (std::max)(maxPoint.y, vertex.position.y);
				maxPoint.z = (std::max)(maxPoint.z, vertex.position.z);
				fittedToModel = true;
			}
			if (fittedToModel) {
				selected.collider.center = {
					(minPoint.x + maxPoint.x) * 0.5f,
					(minPoint.y + maxPoint.y) * 0.5f,
					(minPoint.z + maxPoint.z) * 0.5f,
				};
				selected.collider.size = {
					(std::max)(maxPoint.x - minPoint.x, 0.1f),
					(std::max)(maxPoint.y - minPoint.y, 0.1f),
					(std::max)(maxPoint.z - minPoint.z, 0.1f),
				};
			}
		}
	}
	if (!context.applyLevelData(false)) {
		selected.hasCollider = false;
		selected.collider = previousCollider;
		if (context.setStatus) {
			context.setStatus("Collider could not be applied. Current model was kept.");
		}
		return false;
	}
	if (context.setStatus) {
		context.setStatus("Box Collider added to " + selected.name +
			(fittedToModel ? ". Fitted to model; review size, then press Save Map."
				: ". Default size 1; adjust size, then press Save Map."));
	}
	return true;
}

// Box Collider付きのsphere.objを、Player前方へ追加します。
bool StageLevelEditor::AddSphere(const Context& context)
{
	if (!context.levelData || !context.selectedObjectIndex) {
		if (context.setStatus) {
			context.setStatus("Add failed. No map data is loaded.");
		}
		return false;
	}

	LevelLoader::ObjectData objectData{};
	objectData.type = "MESH";
	objectData.name = MakeUniqueName(*context.levelData, "MapSphere");
	objectData.tag = "MapObject";
	objectData.objectType = "STATIC";
	objectData.fileName = "debug/sphere.obj";
	objectData.translation = context.playerPosition;
	objectData.translation.y += 1.5f;
	objectData.translation.z += 3.0f;
	objectData.scaling = { 1.0f, 1.0f, 1.0f };
	objectData.hasCollider = true;
	objectData.collider.type = "BOX";
	objectData.collider.size = { 1.0f, 1.0f, 1.0f };
	return CommitAddedObject(context, std::move(objectData), "Added sphere object.", "Add failed. sphere.obj could not be created.");
}

// プレイヤー前方へ固定の危険Lightを追加し、既存の反射・接触判定へ同じ経路で渡します。
bool StageLevelEditor::AddStaticLight(const Context& context)
{
	if (!context.levelData || !context.selectedObjectIndex || !context.applyLevelData) {
		if (context.setStatus) { context.setStatus("Add failed. No map data is loaded."); }
		return false;
	}
	StageMapObjectIndex index;
	index.Build(*context.levelData);
	// 最大16本までという既存の描画・反射上限を、追加する前に説明します。
	if (index.GetStaticLights().size() >= 16) {
		if (context.setStatus) { context.setStatus("Add failed. A stage supports up to 16 static lights."); }
		return false;
	}
	LevelLoader::ObjectData light{};
	light.type = "EMPTY";
	light.name = MakeUniqueName(*context.levelData, "StaticHazardLight");
	light.objectType = "STATIC_LIGHT";
	light.translation = context.playerPosition;
	light.translation.y += 2.0f;
	light.translation.z += 4.0f;
	light.controlPoints.push_back({ light.translation.x + 6.0f, light.translation.y, light.translation.z });
	return CommitAddedObject(context, std::move(light),
		"Added static hazard light. Adjust its start and end in Object Details.",
		"Add failed. Static hazard light could not be applied.");
}

// 旧Stageの見た目を保って設定を明示化し、指定された動くLightを一つ追加します。
bool StageLevelEditor::AddMovingLight(const Context& context, int kind)
{
	if (!context.levelData || !context.selectedObjectIndex || !context.applyLevelData || kind < 0 || kind > 4) {
		return false;
	}
	StageMapObjectIndex index;
	index.Build(*context.levelData);
	if (kind == 0 && index.HasMovingLightSetup()) {
		if (context.setStatus) { context.setStatus("Moving lights are already ready to edit."); }
		return true;
	}
	auto objects = context.levelData->objects;
	const auto makeLight = [](const std::string& type, const std::string& name, const Vector3& position)
	{
		LevelLoader::ObjectData light{};
		light.type = "EMPTY";
		light.objectType = type;
		light.name = name;
		light.translation = position;
		return light;
	};
	if (!index.HasMovingLightSetup()) {
		// 旧形式で複数ある場合は、自動変換で意図しない光を増やさず編集を中止します。
		const auto& oldLights = index.GetMovingLights();
		if (oldLights.size() > 1 || (!oldLights.empty() && oldLights.front()->objectType != "ORBIT_LIGHT")) {
			if (context.setStatus) { context.setStatus("Add failed. Legacy moving-light data needs review."); }
			return false;
		}
		LevelLoader::ObjectData setup = makeLight("MOVING_LIGHT_CONFIG", MakeUniqueName(*context.levelData, "MovingLightSetup"), {});
		if (!index.GetFixedMirrors().empty()) {
			if (!oldLights.empty() && oldLights.front()->translation.y != 0.0f) {
				if (context.setStatus) { context.setStatus("Add failed. Legacy orbit height needs review before conversion."); }
				return false;
			}
			objects.push_back(makeLight("CEILING_SWEEP_LIGHT", MakeUniqueName(*context.levelData, "CeilingSweepLight"), { 18.0f, 4.25f, 26.0f }));
			objects.push_back(makeLight("HORIZONTAL_MOVE_LIGHT", MakeUniqueName(*context.levelData, "HorizontalMoveLight"), { 32.0f, 1.0f, 30.0f }));
			objects.push_back(makeLight("BOTTOM_PULSE_LIGHT", MakeUniqueName(*context.levelData, "BottomPulseLight"), { 28.0f, -1.98f, 45.0f }));
			if (oldLights.empty()) {
				objects.push_back(makeLight("ORBIT_LIGHT", MakeUniqueName(*context.levelData, "OrbitLight"), { 24.0f, 0.0f, 62.0f }));
			}
		} else if (!oldLights.empty()) {
			// 固定鏡がなく以前は表示されなかった設定を、値を消さずに無効のまま保持します。
			if (oldLights.front()->name.empty()) {
				if (context.setStatus) { context.setStatus("Add failed. Name the unused legacy orbit light first."); }
				return false;
			}
			setup.eventId = oldLights.front()->name;
		}
		objects.push_back(std::move(setup));
	}
	if (kind == 0) {
		return CommitObjectGroup(context, std::move(objects), -1, "Moving lights are ready to edit in Map Objects.");
	}
	static constexpr const char* types[] = { "CEILING_SWEEP_LIGHT", "HORIZONTAL_MOVE_LIGHT", "BOTTOM_PULSE_LIGHT", "ORBIT_LIGHT" };
	static constexpr const char* names[] = { "CeilingSweepLight", "HorizontalMoveLight", "BottomPulseLight", "OrbitLight" };
	LevelLoader::LevelData countData{};
	countData.objects = objects;
	StageMapObjectIndex countIndex;
	countIndex.Build(countData);
	const auto* setup = countIndex.GetMovingLightSetup();
	const auto count = std::count_if(countIndex.GetMovingLights().begin(), countIndex.GetMovingLights().end(),
		[&](const LevelLoader::ObjectData* light)
		{
			return light && light->objectType == types[kind - 1] &&
				(!setup || setup->eventId.empty() || light->name != setup->eventId);
		});
	if (count >= 4) {
		if (context.setStatus) { context.setStatus("Add failed. This moving-light type is limited to 4 per stage."); }
		return false;
	}
	Vector3 position = context.playerPosition;
	position.z += 4.0f;
	if (kind == 1) { position.y += 5.43f; }
	else if (kind == 2) { position.y += 2.18f; }
	else if (kind == 3) { position.y -= 0.80f; }
	else { position.y += 1.18f; }
	// 移行時に追加した既定名とも重ならない名前を選びます。
	LevelLoader::LevelData nameData{};
	nameData.objects = objects;
	if (setup && !setup->eventId.empty()) {
		// 非表示の旧Lightを削除後も、その名前を新Lightへ再利用して無効化しないよう予約します。
		LevelLoader::ObjectData reservedName{};
		reservedName.name = setup->eventId;
		nameData.objects.push_back(std::move(reservedName));
	}
	objects.push_back(makeLight(types[kind - 1], MakeUniqueName(nameData, names[kind - 1]), position));
	const int selectedIndex = static_cast<int>(objects.size()) - 1;
	return CommitObjectGroup(context, std::move(objects), selectedIndex,
		"Added moving hazard light. Adjust its Position in Object Details.");
}
// Event CameraとPlayer侵入用Triggerを一組で追加し、失敗時は選択も元へ戻します。
bool StageLevelEditor::AddEventPair(const Context& context)
{
	if (!context.levelData || !context.selectedObjectIndex || !context.applyLevelData) {
		if (context.setStatus) {
			context.setStatus("Add failed. No map data is loaded.");
		}
		return false;
	}

	int number = 1;
	std::string cameraName;
	std::string triggerName;
	do {
		cameraName = "EventCamera" + std::to_string(number);
		triggerName = "EventTrigger" + std::to_string(number++);
	} while (std::any_of(
		context.levelData->objects.begin(),
		context.levelData->objects.end(),
		[&](const LevelLoader::ObjectData& objectData)
		{
			return objectData.name == cameraName || objectData.name == triggerName;
		}));

	const Vector3 triggerPosition{ context.playerPosition.x, context.playerPosition.y, context.playerPosition.z + 6.0f };
	LevelLoader::ObjectData cameraData{};
	cameraData.type = "CAMERA";
	cameraData.name = cameraName;
	cameraData.tag = "EventCamera";
	cameraData.objectType = "EVENT_CAMERA";
	cameraData.translation = { triggerPosition.x + 6.0f, triggerPosition.y + 4.0f, triggerPosition.z - 8.0f };
	cameraData.scaling = { 1.0f, 1.0f, 1.0f };
	cameraData.hasCameraFocus = true;
	cameraData.cameraFocus = { triggerPosition.x, triggerPosition.y + 1.0f, triggerPosition.z };

	LevelLoader::ObjectData triggerData{};
	triggerData.type = "EMPTY";
	triggerData.name = triggerName;
	triggerData.tag = "EventTrigger";
	triggerData.objectType = "EVENT_TRIGGER";
	triggerData.eventId = "Event" + std::to_string(number - 1);
	triggerData.eventCameraName = cameraName;
	triggerData.translation = triggerPosition;
	triggerData.scaling = { 1.0f, 1.0f, 1.0f };
	triggerData.hasCollider = true;
	triggerData.collider.type = "BOX";
	triggerData.collider.size = { 4.0f, 3.0f, 4.0f };

	const size_t previousObjectCount = context.levelData->objects.size();
	const int previousSelectedIndex = *context.selectedObjectIndex;
	context.levelData->objects.push_back(std::move(cameraData));
	context.levelData->objects.push_back(std::move(triggerData));
	*context.selectedObjectIndex = static_cast<int>(previousObjectCount);
	if (!context.applyLevelData(true)) {
		context.levelData->objects.resize(previousObjectCount);
		*context.selectedObjectIndex = previousSelectedIndex;
		if (context.setStatus) {
			context.setStatus("Add failed. Event pair could not be created.");
		}
		return false;
	}
	if (context.setStatus) {
		context.setStatus("Added Event Trigger and Event Camera in memory. Press Save Map to keep them.");
	}
	return true;
}

// 通常Cameraの距離・角度・視野角を変えるAreaをPlayer位置へ追加します。
bool StageLevelEditor::AddCameraArea(const Context& context)
{
	if (!context.levelData || !context.selectedObjectIndex) {
		if (context.setStatus) {
			context.setStatus("Add failed. No map data is loaded.");
		}
		return false;
	}

	LevelLoader::ObjectData areaData{};
	areaData.type = "EMPTY";
	areaData.name = MakeUniqueName(*context.levelData, "CameraArea");
	areaData.tag = "CameraArea";
	areaData.objectType = "CAMERA_AREA";
	areaData.translation = context.playerPosition;
	areaData.scaling = { 1.0f, 1.0f, 1.0f };
	areaData.hasCollider = true;
	areaData.collider.type = "BOX";
	areaData.collider.size = { 8.0f, 6.0f, 8.0f };
	areaData.hasCameraArea = true;
	areaData.cameraArea.distance = 11.5f;
	areaData.cameraArea.pitch = 0.58f;
	areaData.cameraArea.fovY = 0.48f;
	return CommitAddedObject(context, std::move(areaData), "Added Camera Area. Adjust it in the Inspector.", "Add failed. Camera Area could not be created.");
}

// BOX判定と同じ形のbox.objを、制御点で動く任意の配置物としてPlayer左前方へ追加します。
bool StageLevelEditor::AddPathBox(const Context& context)
{
	if (!context.levelData || !context.selectedObjectIndex) {
		if (context.setStatus) {
			context.setStatus("Add failed. No map data is loaded.");
		}
		return false;
	}

	LevelLoader::ObjectData objectData{};
	objectData.type = "MESH";
	objectData.name = MakeUniqueName(*context.levelData, "PathBox");
	objectData.tag = "MapObject";
	objectData.objectType = "PATH_OBJECT";
	objectData.fileName = "debug/box.obj";
	objectData.translation = context.playerPosition;
	objectData.translation.x -= 4.0f;
	objectData.translation.y += 1.5f;
	objectData.scaling = { 1.0f, 1.0f, 1.0f };
	objectData.controlPoints = {{ 0.0f, 0.0f, 0.0f }, { 2.0f, 1.0f, 2.0f }, { -2.0f, 2.0f, 4.0f }, { 0.0f, 0.0f, 6.0f }};
	objectData.pathSpeed = 1.0f;
	objectData.pathLoop = true;
	objectData.hasCollider = true;
	objectData.collider.type = "BOX";
	objectData.collider.size = { 1.0f, 1.0f, 1.0f };
	return CommitAddedObject(context, std::move(objectData), "Added control point path box.", "Add failed. Path box could not be created.");
}

// 鏡２をStage開始位置へ追加します。既存の中間地点へは勝手に復帰先を増やしません。
bool StageLevelEditor::AddCarryMirrorTwo(const Context& context)
{
	if (!context.levelData) { return false; }
	std::vector<const LevelLoader::ObjectData*> mirrors;
	for (const auto& object : context.levelData->objects) {
		if (object.objectType == "CARRYABLE_MIRROR") { mirrors.push_back(&object); }
	}
	if (mirrors.size() == 2 && mirrors[1]->spawnOnCheckpoint) {
		auto objects = context.levelData->objects;
		for (size_t index = 0; index < objects.size(); ++index) {
			if (objects[index].objectType == "CARRYABLE_MIRROR" && objects[index].name == mirrors[1]->name) {
				objects[index].spawnOnCheckpoint = false;
				// 開始位置を再追加する操作は、新規追加と同じく現在のPlayer付近へ置きます。
				objects[index].translation = context.playerPosition;
				objects[index].translation.x += 3.0f;
				objects[index].translation.y += 0.38f;
				return CommitObjectGroup(context, std::move(objects), static_cast<int>(index), "Restored mirror 2 at stage start.");
			}
		}
	}
	if (mirrors.size() != 1) {
		if (context.setStatus) { context.setStatus("Add Mirror 2 requires exactly one carry mirror."); }
		return false;
	}
	LevelLoader::ObjectData mirror = *mirrors.front();
	mirror.name = MakeUniqueName(*context.levelData, "CarryableMirror");
	mirror.translation = context.playerPosition;
	mirror.translation.x += 3.0f;
	mirror.translation.y += 0.38f;
	mirror.children.clear();
	auto objects = context.levelData->objects;
	objects.push_back(std::move(mirror));
	const int selected = static_cast<int>(objects.size()) - 1;
	return CommitObjectGroup(context, std::move(objects), selected, "Added carry mirror 2.");
}

// 開始位置の鏡２を名前で探し、既存の削除処理へ渡して中間地点の設定を守ります。
bool StageLevelEditor::RemoveCarryMirrorTwo(const Context& context)
{
	if (!context.levelData || !context.selectedObjectIndex) { return false; }
	int count = 0;
	for (size_t index = 0; index < context.levelData->objects.size(); ++index) {
		const auto& object = context.levelData->objects[index];
		if (object.objectType != "CARRYABLE_MIRROR" || ++count != 2) { continue; }
		if (object.spawnOnCheckpoint) { return false; }
		const int previousSelection = *context.selectedObjectIndex;
		*context.selectedObjectIndex = static_cast<int>(index);
		if (RemoveSelectedObject(context)) { return true; }
		*context.selectedObjectIndex = previousSelection;
		return false;
	}
	return false;
}

// 中間地点と、その地点で必要な鏡の復帰位置を同時に作ります。
bool StageLevelEditor::AddCheckpoint(const Context& context, int mirrorCount)
{
	if (!context.levelData || (mirrorCount != 1 && mirrorCount != 2)) { return false; }
	std::vector<const LevelLoader::ObjectData*> mirrors;
	std::vector<const LevelLoader::ObjectData*> checkpoints;
	for (const auto& object : context.levelData->objects) {
		if (object.objectType == "CARRYABLE_MIRROR") { mirrors.push_back(&object); }
		if (object.objectType == "CHECKPOINT") { checkpoints.push_back(&object); }
	}
	if (mirrors.size() > 2 || mirrors.empty()) {
		if (context.setStatus) { context.setStatus("A stage needs one or two carry mirrors."); }
		return false;
	}
	if (checkpoints.size() == 1 && checkpoints.front()->name.empty()) {
		if (context.setStatus) { context.setStatus("The existing checkpoint needs a name first."); }
		return false;
	}
	auto objects = context.levelData->objects;
	std::vector<std::string> mirrorNames;
	for (const auto* mirror : mirrors) { mirrorNames.push_back(mirror->name); }
	// 二枚用を選んだ時に鏡２がまだなければ、開始位置も同じ編集として追加します。
	if (mirrorCount == 2 && mirrorNames.size() == 1) {
		LevelLoader::ObjectData second = *mirrors.front();
		second.name = MakeUniqueName(*context.levelData, "CarryableMirror");
		second.translation = context.playerPosition;
		second.translation.x += 3.0f;
		second.translation.y += 0.38f;
		second.children.clear();
		mirrorNames.push_back(second.name);
		objects.push_back(std::move(second));
	}
	// 一地点だけだった旧JSONの空の関連名を明示し、二地点に増えても対応を保ちます。
	if (checkpoints.size() == 1) {
		for (auto& object : objects) {
			if (object.objectType == "CHECKPOINT_MIRROR" && object.checkpointId.empty()) {
				object.checkpointId = checkpoints.front()->name;
			}
		}
	}
	LevelLoader::ObjectData checkpoint{};
	checkpoint.type = "MESH";
	checkpoint.name = MakeUniqueName(*context.levelData, "Checkpoint");
	checkpoint.objectType = "CHECKPOINT";
	checkpoint.tag = "Checkpoint";
	checkpoint.fileName = "stageObj/floor/floor.obj";
	checkpoint.textureOverride = "resources/debug/white.png";
	checkpoint.scaling = { 0.05f, 0.05f, 0.05f };
	checkpoint.translation = context.playerPosition;
	checkpoint.translation.y -= 0.72f;
	checkpoint.translation.z += 3.0f;
	const std::string checkpointName = checkpoint.name;
	const Vector3 checkpointPosition = checkpoint.translation;
	const int selected = static_cast<int>(objects.size());
	objects.push_back(std::move(checkpoint));
	for (int slot = 0; slot < mirrorCount; ++slot) {
		LevelLoader::ObjectData position{};
		position.type = "EMPTY";
		position.name = checkpointName + "Mirror" + std::to_string(slot + 1);
		// 編集対象名の重複は、位置の取り違えにつながるため採用しません。
		if (HasObjectName(objects, position.name)) {
			if (context.setStatus) { context.setStatus("Checkpoint mirror position name already exists."); }
			return false;
		}
		position.objectType = "CHECKPOINT_MIRROR";
		position.checkpointId = checkpointName;
		position.eventId = mirrorNames[slot];
		position.translation = checkpointPosition;
		position.translation.x += slot == 0 ? -2.5f : 2.5f;
		position.translation.y += 1.1f;
		objects.push_back(std::move(position));
	}
	return CommitObjectGroup(context, std::move(objects), selected, "Added checkpoint and mirror positions.");
}

// 中間地点の移動量だけ復帰位置も移し、他地点や個別調整した間隔を守ります。
void StageLevelEditor::MoveCheckpointMirrorPositions(LevelLoader::LevelData& data, const std::string& checkpointName, const Vector3& delta)
{
	if (checkpointName.empty()) { return; }
	const auto count = std::count_if(data.objects.begin(), data.objects.end(), [](const auto& object) {
		return object.objectType == "CHECKPOINT";
	});
	for (auto& object : data.objects) {
		if (object.objectType != "CHECKPOINT_MIRROR" ||
			(object.checkpointId != checkpointName && !(count == 1 && object.checkpointId.empty()))) { continue; }
		object.translation.x += delta.x;
		object.translation.y += delta.y;
		object.translation.z += delta.z;
	}
}

// 選んだ中間地点だけで、鏡２の復帰位置を追加または削除します。
bool StageLevelEditor::SetCheckpointMirrorTwo(const Context& context, bool enabled)
{
	if (!context.levelData || !context.selectedObjectIndex || *context.selectedObjectIndex < 0 ||
		*context.selectedObjectIndex >= static_cast<int>(context.levelData->objects.size())) { return false; }
	const auto& original = context.levelData->objects;
	std::vector<std::string> mirrorNames;
	std::vector<std::string> checkpointNames;
	for (const auto& object : original) {
		if (object.objectType == "CARRYABLE_MIRROR") { mirrorNames.push_back(object.name); }
		if (object.objectType == "CHECKPOINT") { checkpointNames.push_back(object.name); }
	}
	if (mirrorNames.empty() || mirrorNames.size() > 2 || (!enabled && mirrorNames.size() != 2) || checkpointNames.empty()) {
		if (context.setStatus) { context.setStatus("Select a checkpoint and add a carry mirror first."); }
		return false;
	}
	const auto& selectedObject = original[*context.selectedObjectIndex];
	std::string selectedName = selectedObject.objectType == "CHECKPOINT" ? selectedObject.name :
		(selectedObject.objectType == "CHECKPOINT_MIRROR" ? selectedObject.checkpointId : std::string{});
	if (selectedName.empty() && selectedObject.objectType == "CHECKPOINT_MIRROR" && checkpointNames.size() == 1) {
		selectedName = checkpointNames.front();
	}
	const auto selected = std::find(checkpointNames.begin(), checkpointNames.end(), selectedName);
	if (selected == checkpointNames.end()) {
		if (context.setStatus) { context.setStatus("Select a checkpoint or its mirror position first."); }
		return false;
	}
	const size_t selectedOrder = static_cast<size_t>(std::distance(checkpointNames.begin(), selected));
	auto objects = original;
	// 鏡２が未作成なら、選択地点への追加と同時にStage開始位置も用意します。
	if (enabled && mirrorNames.size() == 1) {
		const auto first = std::find_if(original.begin(), original.end(), [](const auto& object) {
			return object.objectType == "CARRYABLE_MIRROR";
		});
		if (first == original.end()) { return false; }
		LevelLoader::ObjectData second = *first;
		second.name = MakeUniqueName(*context.levelData, "CarryableMirror");
		second.translation = context.playerPosition;
		second.translation.x += 3.0f;
		second.translation.y += 0.38f;
		second.children.clear();
		mirrorNames.push_back(second.name);
		objects.push_back(std::move(second));
	}
	if (checkpointNames.size() == 1) {
		for (auto& object : objects) {
			if (object.objectType == "CHECKPOINT_MIRROR" && object.checkpointId.empty()) {
				object.checkpointId = checkpointNames.front();
			}
		}
	}
	for (size_t index = 0; index < checkpointNames.size(); ++index) {
		if (index != selectedOrder) { continue; }
		const std::string& name = checkpointNames[index];
		const auto match = [&](const LevelLoader::ObjectData& object) {
			return object.objectType == "CHECKPOINT_MIRROR" &&
				object.checkpointId == name && object.eventId == mirrorNames[1];
		};
		auto existing = std::find_if(objects.begin(), objects.end(), match);
		if (!enabled) {
			if (existing != objects.end()) { objects.erase(existing); }
			continue;
		}
		if (existing != objects.end()) { continue; }
		const auto marker = std::find_if(objects.begin(), objects.end(), [&](const auto& object) {
			return object.objectType == "CHECKPOINT" && object.name == name;
		});
		if (marker == objects.end()) { return false; }
		LevelLoader::ObjectData position{};
		position.type = "EMPTY";
		position.name = name + "Mirror2";
		if (HasObjectName(objects, position.name)) {
			if (context.setStatus) { context.setStatus("Checkpoint mirror position name already exists."); }
			return false;
		}
		position.objectType = "CHECKPOINT_MIRROR";
		position.checkpointId = name;
		position.eventId = mirrorNames[1];
		position.translation = marker->translation;
		position.translation.x += 2.5f;
		position.translation.y += 1.1f;
		objects.push_back(std::move(position));
	}
	// 削除で添字が変わる場合も、選択した地点へ戻します。
	int newSelection = 0;
	for (size_t index = 0; index < objects.size(); ++index) {
		if (objects[index].objectType == "CHECKPOINT" && objects[index].name == selectedName) {
			newSelection = static_cast<int>(index);
			break;
		}
	}
	return CommitObjectGroup(context, std::move(objects), newSelection,
		enabled ? "Added mirror 2 at the selected checkpoint." : "Removed mirror 2 at the selected checkpoint.");
}

// 複数の関連Objectをまとめて反映し、失敗時には元のデータと選択を維持します。
bool StageLevelEditor::CommitObjectGroup(const Context& context, std::vector<LevelLoader::ObjectData> objects,
	int selectedIndex, const std::string& successMessage)
{
	if (!context.levelData || !context.selectedObjectIndex || !context.applyLevelData) { return false; }
	auto previous = context.levelData->objects;
	const int previousSelection = *context.selectedObjectIndex;
	context.levelData->objects = std::move(objects);
	*context.selectedObjectIndex = selectedIndex;
	if (!context.applyLevelData(true)) {
		context.levelData->objects = std::move(previous);
		*context.selectedObjectIndex = previousSelection;
		if (context.setStatus) { context.setStatus("Edit failed. Current stage was kept; check mirror and checkpoint settings."); }
		return false;
	}
	if (context.setStatus) { context.setStatus(successMessage + " Press Save Map to keep it."); }
	return true;
}

// 選択中のObjectを実行中モデルへ反映してから確定し、失敗時はデータと選択を戻します。
bool StageLevelEditor::RemoveSelectedObject(const Context& context)
{
	if (!context.levelData || !context.selectedObjectIndex || !context.applyLevelData ||
		*context.selectedObjectIndex < 0 ||
		*context.selectedObjectIndex >= static_cast<int>(context.levelData->objects.size())) {
		return false;
	}

	const LevelLoader::ObjectData& selectedObject = context.levelData->objects[*context.selectedObjectIndex];
	if (selectedObject.tag == "Floor" || selectedObject.tag == "Mirror") {
		return false;
	}
	if (selectedObject.objectType == "CHECKPOINT_MIRROR") {
		if (context.setStatus) { context.setStatus("Select the checkpoint to remove the whole group, or use the Mirror 2 buttons."); }
		return false;
	}
	if (selectedObject.objectType == "CHECKPOINT" || selectedObject.objectType == "CARRYABLE_MIRROR") {
		const std::string name = selectedObject.name;
		const bool removingCheckpoint = selectedObject.objectType == "CHECKPOINT";
		size_t checkpointCount = 0;
		std::vector<std::string> mirrors;
		for (const auto& object : context.levelData->objects) {
			if (object.objectType == "CHECKPOINT") { ++checkpointCount; }
			if (object.objectType == "CARRYABLE_MIRROR") { mirrors.push_back(object.name); }
		}
		// 鏡１を消すとStageの必須配置が失われるため、鏡２だけを削除できます。
		if (!removingCheckpoint && (mirrors.size() != 2 || mirrors[1] != name)) {
			if (context.setStatus) { context.setStatus("Only carry mirror 2 can be removed."); }
			return false;
		}
		auto objects = context.levelData->objects;
		// 鏡２が中間地点で必要なら、開始位置だけを無効にして地点との関連を残します。
		const bool usedByCheckpoint = !removingCheckpoint && std::any_of(objects.begin(), objects.end(), [&](const auto& object) {
			return object.objectType == "CHECKPOINT_MIRROR" && object.eventId == name;
		});
		if (usedByCheckpoint) {
			objects[*context.selectedObjectIndex].spawnOnCheckpoint = true;
			return CommitObjectGroup(context, std::move(objects), -1,
				"Removed mirror 2 from stage start; checkpoint positions were kept.");
		}
		objects.erase(std::remove_if(objects.begin(), objects.end(), [&](const auto& object) {
			if (object.name == name && object.objectType == selectedObject.objectType) { return true; }
			if (object.objectType != "CHECKPOINT_MIRROR") { return false; }
			if (!removingCheckpoint) { return object.eventId == name; }
			return object.checkpointId == name || (checkpointCount == 1 && object.checkpointId.empty());
		}), objects.end());
		// 削除後は別の物を誤操作しないよう、選択を解除します。
		return CommitObjectGroup(context, std::move(objects), -1,
			removingCheckpoint ? "Removed checkpoint and its mirror positions." : "Removed carry mirror 2 and its checkpoint positions.");
	}
	const int previousSelectedIndex = *context.selectedObjectIndex;
	LevelLoader::ObjectData removedObject = std::move(context.levelData->objects[previousSelectedIndex]);
	context.levelData->objects.erase(context.levelData->objects.begin() + previousSelectedIndex);
	// 削除後に別のモデルへギズモが移らないよう未選択にします。
	*context.selectedObjectIndex = -1;
	if (!context.applyLevelData(true)) {
		context.levelData->objects.insert(
			context.levelData->objects.begin() + previousSelectedIndex,
			std::move(removedObject));
		*context.selectedObjectIndex = previousSelectedIndex;
		if (context.setStatus) {
			context.setStatus("Remove failed. Current stage was kept.");
		}
		return false;
	}
	if (context.setStatus) {
		context.setStatus("Removed selected object in memory. Press Save Map to keep the removal.");
	}
	return true;
}

// EditorAddedタグだけをメモリから消し、再構築失敗時は復元して結果を棚とInspectorへ返します。
std::string StageLevelEditor::ClearEditorAddedObjects(const Context& context)
{
	if (!context.levelData || !context.selectedObjectIndex || !context.applyLevelData) {
		return "Clear failed. No map data is loaded.";
	}
	std::vector<LevelLoader::ObjectData>& objects = context.levelData->objects;
	std::vector<LevelLoader::ObjectData> previousObjects = objects;
	const int previousSelectedIndex = *context.selectedObjectIndex;
	objects.erase(std::remove_if(objects.begin(), objects.end(), [](const LevelLoader::ObjectData& objectData)
	{
		return objectData.tag == "EditorAdded";
	}), objects.end());
	// 一括削除後も別のモデルを自動選択しません。
	*context.selectedObjectIndex = -1;
	if (!context.applyLevelData(true)) {
		objects = std::move(previousObjects);
		*context.selectedObjectIndex = previousSelectedIndex;
		if (context.setStatus) {
			context.setStatus("Clear failed. Current stage was kept.");
		}
		return "Clear failed. Current stage was kept.";
	}
	const std::string message = "Models cleared in memory. Press Save Map to keep it.";
	if (context.setStatus) {
		context.setStatus(message);
	}
	return message;
}

// 同じprefixの連番を調べ、まだ使われていない最初のObject名を返します。
std::string StageLevelEditor::MakeUniqueName(
	const LevelLoader::LevelData& levelData,
	const std::string& prefix)
{
	int number = 1;
	std::string objectName;
	do {
		objectName = prefix + std::to_string(number++);
	} while (HasObjectName(levelData.objects, objectName));
	return objectName;
}

// 追加したObjectDataを反映し、生成に失敗したらデータと選択を元に戻します。
bool StageLevelEditor::CommitAddedObject(
	const Context& context,
	LevelLoader::ObjectData objectData,
	const std::string& successMessage,
	const std::string& failureMessage)
{
	if (!context.levelData || !context.selectedObjectIndex || !context.applyLevelData) {
		return false;
	}
	const int previousSelectedIndex = *context.selectedObjectIndex;
	context.levelData->objects.push_back(std::move(objectData));
	*context.selectedObjectIndex = static_cast<int>(context.levelData->objects.size()) - 1;
	if (!context.applyLevelData(true)) {
		context.levelData->objects.pop_back();
		*context.selectedObjectIndex = previousSelectedIndex;
		if (context.setStatus) {
			context.setStatus(failureMessage);
		}
		return false;
	}
	if (context.setStatus) {
		context.setStatus(successMessage + " Press Save Map to keep it.");
	}
	return true;
}

// Scene切替時に、前回のShelf選択と表示メッセージを解放します。
void StageLevelEditor::Finalize()
{
	shelfState_.entries.clear();
	ResetForStage();
}

// 次のStageへ同じShelf資源を使い回し、前Stageの選択と操作結果だけを消します。
void StageLevelEditor::ResetForStage()
{
	shelfState_.selectedEntry.clear();
	shelfState_.message.clear();
}
