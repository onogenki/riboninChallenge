#include "StageEditViewport.h"

#include "Camera.h"
#include "CarryableMirror.h"
#include "FixedMirror.h"
#include "LevelLoader.h"
#include "Player.h"
#include "StageMapRuntime.h"
#include "StageLevelEditor.h"
#include "ImGuiManager.h"
#include <algorithm>
#include <cmath>
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#endif

namespace {
#ifdef USE_IMGUI
// 編集中の地点だけ復帰位置を重ね、ゲーム中の鏡を増やさず配置場所を見えるようにします。
void DrawCheckpointReturnMarkers(const StageEditViewport::Context& context)
{
	if (!context.levelData || !context.camera || !context.selectedObjectIndex ||
		!ImGuiManager::GetInstance()->IsEditViewActive()) { return; }
	const int index = *context.selectedObjectIndex;
	if (index < 0 || index >= static_cast<int>(context.levelData->objects.size())) { return; }
	const auto& selected = context.levelData->objects[index];
	std::string checkpointName = selected.objectType == "CHECKPOINT" ? selected.name :
		(selected.objectType == "CHECKPOINT_MIRROR" ? selected.checkpointId : std::string{});
	int checkpointCount = 0;
	std::string onlyCheckpoint;
	std::vector<std::string> mirrorNames;
	for (const auto& object : context.levelData->objects) {
		if (object.objectType == "CHECKPOINT") { ++checkpointCount; onlyCheckpoint = object.name; }
		if (object.objectType == "CARRYABLE_MIRROR") { mirrorNames.push_back(object.name); }
	}
	if (checkpointName.empty() && selected.objectType == "CHECKPOINT_MIRROR" && checkpointCount == 1) { checkpointName = onlyCheckpoint; }
	if (checkpointName.empty()) { return; }
	float x = 0.0f, y = 0.0f, width = 0.0f, height = 0.0f;
	if (!ImGuiManager::GetInstance()->GetGameViewRect(x, y, width, height) || width <= 1.0f || height <= 1.0f) { return; }
	const Matrix4x4& m = context.camera->GetViewProjectionMatrix();
	ImDrawList* draw = ImGui::GetForegroundDrawList();
	draw->PushClipRect(ImVec2(x, y), ImVec2(x + width, y + height), true);
	for (const auto& object : context.levelData->objects) {
		if (object.objectType != "CHECKPOINT_MIRROR" ||
			(object.checkpointId != checkpointName && !(checkpointCount == 1 && object.checkpointId.empty()))) { continue; }
		const Vector3& p = object.translation;
		const float cx = p.x*m.m[0][0] + p.y*m.m[1][0] + p.z*m.m[2][0] + m.m[3][0];
		const float cy = p.x*m.m[0][1] + p.y*m.m[1][1] + p.z*m.m[2][1] + m.m[3][1];
		const float cz = p.x*m.m[0][2] + p.y*m.m[1][2] + p.z*m.m[2][2] + m.m[3][2];
		const float cw = p.x*m.m[0][3] + p.y*m.m[1][3] + p.z*m.m[2][3] + m.m[3][3];
		if (!std::isfinite(cx) || !std::isfinite(cy) || !std::isfinite(cz) || !std::isfinite(cw) || cw <= 0.0f || cz < 0.0f || cz > cw) { continue; }
		const ImVec2 point(x + (cx/cw + 1.0f)*0.5f*width, y + (1.0f - cy/cw)*0.5f*height);
		const bool second = mirrorNames.size() > 1 && object.eventId == mirrorNames[1];
		const ImU32 color = second ? IM_COL32(255, 195, 70, 255) : IM_COL32(100, 220, 255, 255);
		draw->AddCircleFilled(point, 6.0f, color);
		draw->AddCircle(point, 11.0f, color, 0, 2.0f);
		const std::string label = checkpointName + (second ? " - Mirror B return" : " - Mirror A return");
		draw->AddText(ImVec2(point.x + 13.0f, point.y - 8.0f), color, label.c_str());
	}
	draw->PopClipRect();
}
#endif
}

// JSONと実行中の配置を一緒に更新し、失敗した時は中間地点に属する鏡も戻します。
bool StageEditViewport::ApplyObjectTransform(const Context& context, const std::string& objectName, const Transform& transform)
{
	if (!context.levelData || !context.applyEdits) { return false; }
	for (LevelLoader::ObjectData& objectData : context.levelData->objects) {
		if (objectData.name != objectName) { continue; }
		const auto previousObjects = context.levelData->objects;
		if (objectData.objectType == "CHECKPOINT") {
			const Vector3 delta{ transform.translate.x - objectData.translation.x, transform.translate.y - objectData.translation.y, transform.translate.z - objectData.translation.z };
			StageLevelEditor::MoveCheckpointMirrorPositions(*context.levelData, objectData.name, delta);
		}
		objectData.translation = transform.translate;
		objectData.rotation = transform.rotate;
		objectData.scaling = transform.scale;
		if (context.applyEdits()) {
			if (context.setStatus) { context.setStatus("Edited in Edit View. Press Save Map to keep it."); }
			return true;
		}
		context.levelData->objects = previousObjects;
		const bool restored = context.applyEdits();
		if (context.setStatus) {
			context.setStatus(restored ? "Invalid edit was discarded. Check positions and sizes."
				: "Edit was discarded, but the previous stage could not be reapplied.");
		}
		return false;
	}
	return false;
}
// JSON由来の見た目をViewportへ並べ、選択したObjectDataへギズモ編集結果を反映します。
void StageEditViewport::Draw(const Context& context)
{
#ifdef USE_IMGUI
	if (!context.levelData || !context.fixedMirrors || !context.mapRuntime || !context.selectedObjectIndex) {
		return;
	}

	SceneEditor::ViewportOptions options{};
	options.camera = context.camera;
	std::vector<std::string> sourceNames;
	const auto addObject = [&](const std::string& sourceName, Engine::Object3d* object)
	{
		if (!object) {
			return;
		}
		sourceNames.push_back(sourceName);
		options.objects.push_back({ sourceName, object });
	};

	// Playerの見た目で選択し、座標変更はPlayer本人へ依頼します。
	const int playerIndex = context.player ? static_cast<int>(options.objects.size()) : -1;
	if (context.player) {
		sourceNames.push_back({});
		options.objects.push_back({ "Player (current position)", &context.player->GetEditorSelectionObject(), true });
	}

	size_t fixedMirrorIndex = 0;
	for (const LevelLoader::ObjectData& objectData : context.levelData->objects) {
		if (objectData.tag == "Floor") {
			addObject(objectData.name, context.floor);
		} else if (objectData.objectType == "CARRYABLE_MIRROR") {
			// JSONの名前ごとに別の鏡を選び、他の鏡を誤って移動しないようにします。
			CarryableMirror* mirror = context.findCarryableMirror ?
				context.findCarryableMirror(objectData.name) : context.carryableMirror;
			// 非表示の鏡を選択対象に含めず、削除後にギズモが残らないようにします。
			if (mirror && mirror->IsActive()) { addObject(objectData.name, &mirror->EditObject()); }
		} else if (objectData.tag == "Mirror") {
			if (fixedMirrorIndex < context.fixedMirrors->size() && (*context.fixedMirrors)[fixedMirrorIndex]) {
				addObject(objectData.name, &(*context.fixedMirrors)[fixedMirrorIndex]->EditObject());
			}
			++fixedMirrorIndex;
		}
	}
	// 一覧とColliderを変更せず、ギズモが操作するモデルだけをViewportへ渡します。
	const StageMapRuntime& mapRuntime = *context.mapRuntime;
	for (const StageMapRuntime::RuntimeObject& runtimeObject : mapRuntime.GetObjects()) {
		addObject(runtimeObject.sourceName, runtimeObject.visual.get());
	}

	viewportState_.selectedIndex = -1;
	if (*context.selectedObjectIndex >= 0) { playerSelected_ = false; }
	if (playerSelected_ && playerIndex >= 0) { viewportState_.selectedIndex = playerIndex; }
	if (*context.selectedObjectIndex >= 0 &&
		*context.selectedObjectIndex < static_cast<int>(context.levelData->objects.size())) {
		const std::string& selectedName = context.levelData->objects[*context.selectedObjectIndex].name;
		const auto found = std::find(sourceNames.begin(), sourceNames.end(), selectedName);
		if (found != sourceNames.end()) {
			viewportState_.selectedIndex = static_cast<int>(std::distance(sourceNames.begin(), found));
		}
	}

	options.onSelectionChanged = [this, &context, &sourceNames, playerIndex](int viewportIndex)
	{
		playerSelected_ = viewportIndex >= 0 && viewportIndex == playerIndex;
		if (playerSelected_ || viewportIndex < 0) { *context.selectedObjectIndex = -1; return; }
		if (viewportIndex >= static_cast<int>(sourceNames.size())) { return; }
		const std::string& selectedName = sourceNames[viewportIndex];
		for (int objectIndex = 0; objectIndex < static_cast<int>(context.levelData->objects.size()); ++objectIndex) {
			if (context.levelData->objects[objectIndex].name == selectedName) {
				*context.selectedObjectIndex = objectIndex;
				return;
			}
		}
	};
	options.onTransformChanged = [&context, &sourceNames, playerIndex](int viewportIndex, const Transform& transform)
	{
		if (context.player && viewportIndex == playerIndex) {
			const Vector3 visual = context.player->GetEditorSelectionObject().GetTransform().translate;
			const Vector3 current = context.player->GetPosition();
			context.player->SetPosition({ current.x + transform.translate.x - visual.x, current.y + transform.translate.y - visual.y, current.z + transform.translate.z - visual.z });
			if (context.setStatus) { context.setStatus("Moved current Player. Restart restores PlayerStart."); }
			return;
		}
		if (viewportIndex < 0 || viewportIndex >= static_cast<int>(sourceNames.size())) {
			return;
		}
		ApplyObjectTransform(context, sourceNames[viewportIndex], transform);
	};
	SceneEditor::DrawViewportEditor(viewportState_, options);
	DrawCheckpointReturnMarkers(context);
#else
	(void)context;
#endif
}

// Sceneを切り替えた時に前のViewport選択・Drag状態を持ち込まないよう初期化します。
void StageEditViewport::Finalize()
{
	viewportState_ = {};
	playerSelected_ = false;
}
