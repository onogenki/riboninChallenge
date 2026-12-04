#include "ImGuiManager.h"

#include <algorithm>
#include <numbers>

// 選択中StageのJSON再読込と配置物の編集を表示し、削除操作は対象の詳細欄へ置きます。
LevelEditorResult ImGuiManager::LevelHotReloadWindow(
	bool& autoReload,
	const std::string& filePath,
	const std::string& status,
	LevelLoader::LevelData* levelData,
	int& selectedObjectIndex,
	bool playerSelected,
	bool canUndo,
	bool canRedo)
{
	LevelEditorResult result{};
#ifdef USE_IMGUI
	if (!BeginInspectorWindow(true)) { return result; }

	// 保存先と再読込を独立した欄にまとめ、選択物の編集欄を探しやすくします。
	if (ImGui::CollapsingHeader("Map File", ImGuiTreeNodeFlags_DefaultOpen)) {
		ImGui::TextWrapped("%s", filePath.c_str());
		ImGui::Checkbox("Auto Reload", &autoReload);
		if (ImGui::IsItemHovered()) { ImGui::SetTooltip("Watches changes saved by an external editor."); }
		result.saveRequested = ImGui::Button("Save Map");
		// 幅に余裕がある時は一行に収め、狭い画面では従来どおり改行します。
		const ImGuiStyle& style = ImGui::GetStyle();
		const float remainingButtonsWidth = ImGui::CalcTextSize("Reload Now").x + ImGui::CalcTextSize("Undo").x +
			ImGui::CalcTextSize("Redo").x + style.FramePadding.x * 6.0f + style.ItemSpacing.x * 3.0f;
		if (ImGui::GetContentRegionAvail().x - ImGui::GetItemRectSize().x >= remainingButtonsWidth) { ImGui::SameLine(); }
		result.reloadRequested = ImGui::Button("Reload Now");
		if (ImGui::IsItemHovered()) {
			ImGui::SetTooltip("Discards unsaved edits and reloads the JSON file.");
		}
		// 履歴がある側だけ黄色にし、狭いInspectorでもReloadの右へ二つの操作を収めます。
		ImGui::SameLine();
		if (canUndo) {
			ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.78f, 0.63f, 0.12f, 1.0f));
			ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.92f, 0.75f, 0.20f, 1.0f));
			ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.65f, 0.50f, 0.08f, 1.0f));
		}
		result.undoRequested = ImGui::Button("Undo") && canUndo;
		if (canUndo) {
			ImGui::PopStyleColor(3);
		}
		if (ImGui::IsItemHovered()) {
			ImGui::SetTooltip(canUndo
				? "Undo one Stage map edit in memory. Press Save Map to keep it."
				: "No Stage map edit to undo.");
		}
		ImGui::SameLine();
		if (canRedo) {
			ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.78f, 0.63f, 0.12f, 1.0f));
			ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.92f, 0.75f, 0.20f, 1.0f));
			ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.65f, 0.50f, 0.08f, 1.0f));
		}
		result.redoRequested = ImGui::Button("Redo") && canRedo;
		if (canRedo) {
			ImGui::PopStyleColor(3);
		}
		if (ImGui::IsItemHovered()) {
			ImGui::SetTooltip(canRedo
				? "Redo one undone Stage map edit in memory. Press Save Map to keep it."
				: "No undone Stage map edit to redo.");
		}
		ImGui::TextWrapped("Only Save Map writes the JSON. Unsaved edits disappear on stage or scene change and exit.");
	}
	ImGui::TextWrapped("Status: %s", status.c_str());

	// 追加操作を対象物の詳細より前に置き、新規作成と既存地点の変更を区別します。
	if (levelData && !levelData->objects.empty()) {
		if (ImGui::CollapsingHeader("New Hazard Light")) {
			ImGui::TextWrapped("Add a straight hazard light near the player. Set its start and end in Object Details, then Save Map.");
			result.addStaticLightRequested = ImGui::Button("Add Static Hazard Light");
			ImGui::TextDisabled("Up to 16 static lights per stage.");
			ImGui::SeparatorText("Moving Hazard Lights");
			ImGui::TextWrapped("To edit existing moving lights, prepare them first, then select one in Map Objects.");
			if (ImGui::Button("Prepare Existing Moving Lights")) { result.addMovingLightRequested = -1; }
			ImGui::TextWrapped("Add a moving light near the player. Position it in Object Details, then Save Map.");
			if (ImGui::Button("Add Pink: Sweeping")) { result.addMovingLightRequested = 1; }
			if (ImGui::Button("Add Yellow: Moving")) { result.addMovingLightRequested = 2; }
			if (ImGui::Button("Add Blue: Pulsing")) { result.addMovingLightRequested = 3; }
			if (ImGui::Button("Add Green: Three Orbiting")) { result.addMovingLightRequested = 4; }
			ImGui::TextDisabled("Up to 4 of each moving type per stage.");
		}
		if (ImGui::CollapsingHeader("Start - Carry Mirror Setup")) {
			ImGui::TextWrapped("Stage start placement is separate from checkpoint return positions.");
			const LevelLoader::ObjectData* secondMirror = nullptr;
			int mirrorCount = 0;
			for (const auto& object : levelData->objects) {
				if (object.objectType == "CARRYABLE_MIRROR" && ++mirrorCount == 2) { secondMirror = &object; break; }
			}
			const bool hasStartMirror = secondMirror && !secondMirror->spawnOnCheckpoint;
			if (hasStartMirror) {
				// 開始位置の削除は赤く表示し、中間地点の復帰位置を消す操作とは区別します。
				ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.65f, 0.16f, 0.16f, 1.0f));
				ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.82f, 0.24f, 0.24f, 1.0f));
				ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.50f, 0.10f, 0.10f, 1.0f));
				result.removeCarryMirrorRequested = ImGui::Button("Remove Start Mirror B");
				ImGui::PopStyleColor(3);
				ImGui::TextWrapped("Removes the start placement. Checkpoint return positions stay.");
			} else {
				result.addCarryMirrorRequested = ImGui::Button("Add Start Mirror B");
				ImGui::TextWrapped("Adds the second mirror at the stage start without changing checkpoints.");
			}
		}
		if (ImGui::CollapsingHeader("New Checkpoint")) {
			ImGui::TextWrapped("Each new checkpoint includes Mirror A (required). Choose whether it also has Mirror B.");
			result.addCheckpointOneMirrorRequested = ImGui::Button("Create Checkpoint: Mirror A");
			result.addCheckpointTwoMirrorsRequested = ImGui::Button("Create Checkpoint: Mirror A + B");
		}
		if (ImGui::CollapsingHeader("Existing Checkpoint - Mirror A / B")) {
			int selectedMirrorCount = -1;
			if (selectedObjectIndex >= 0 && selectedObjectIndex < static_cast<int>(levelData->objects.size())) {
				const auto& selected = levelData->objects[selectedObjectIndex];
				const std::string checkpointName = selected.objectType == "CHECKPOINT" ? selected.name :
					(selected.objectType == "CHECKPOINT_MIRROR" ? selected.checkpointId : std::string{});
				ImGui::TextWrapped("Selected checkpoint: %s", checkpointName.empty() ? "(select below)" : checkpointName.c_str());
				int order = 0;
				for (const auto& object : levelData->objects) {
					if (object.objectType != "CHECKPOINT") { continue; }
					++order;
					if (object.name == checkpointName) {
						int mirrorCount = 0;
						for (const auto& mirrorPosition : levelData->objects) {
							if (mirrorPosition.objectType == "CHECKPOINT_MIRROR" && mirrorPosition.checkpointId == checkpointName) { ++mirrorCount; }
						}
						// 名前と順番、座標を同時に示し、別の地点を誤って変更しないようにします。
						selectedMirrorCount = mirrorCount;
						ImGui::Text("Checkpoint %d: %s", order, mirrorCount >= 2 ? "Mirror A + B (2)" : "Mirror A only (1)");
						ImGui::Text("Position: %.2f, %.2f, %.2f", object.translation.x, object.translation.y, object.translation.z);
						std::vector<std::string> mirrorNames;
						for (const auto& mirror : levelData->objects) {
							if (mirror.objectType == "CARRYABLE_MIRROR") { mirrorNames.push_back(mirror.name); }
						}
						for (size_t slot = 0; slot < 2; ++slot) {
							const LevelLoader::ObjectData* found = nullptr;
							for (const auto& position : levelData->objects) {
								if (position.objectType == "CHECKPOINT_MIRROR" && position.checkpointId == checkpointName && slot < mirrorNames.size() && position.eventId == mirrorNames[slot]) { found = &position; break; }
							}
							if (found) {
								ImGui::Text("Mirror %s: %.2f, %.2f, %.2f", slot == 0 ? "A (required)" : "B", found->translation.x, found->translation.y, found->translation.z);
								// 対応先を探し直さず、選んだ復帰位置のPositionを直接編集できます。
								ImGui::PushID(static_cast<int>(slot));
								if (ImGui::Button(slot == 0 ? "Edit Mirror A return position" : "Edit Mirror B return position")) {
									selectedObjectIndex = static_cast<int>(found - levelData->objects.data());
								}
								ImGui::PopID();
							} else { ImGui::TextDisabled("Mirror %s: not set", slot == 0 ? "A (required)" : "B"); }
						}
						break;
					}
				}
			}
			ImGui::TextWrapped("Select a checkpoint or its mirror return position in Map Objects below.");
			// 現在の地点に必要な一方だけを表示し、１枚用と２枚用の切替を明確にします。
			ImGui::BeginDisabled(selectedMirrorCount < 0);
			if (selectedMirrorCount >= 2) {
				ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.65f, 0.16f, 0.16f, 1.0f));
				ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.82f, 0.24f, 0.24f, 1.0f));
				ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.50f, 0.10f, 0.10f, 1.0f));
				result.removeCheckpointMirrorTwoRequested = ImGui::Button("Change to Mirror A only");
				ImGui::PopStyleColor(3);
			} else {
				result.addCheckpointMirrorTwoRequested = ImGui::Button("Change to Mirror A + B");
			}
			ImGui::EndDisabled();
			ImGui::TextWrapped("Mirror A is required. Add/Remove changes B only at the selected checkpoint; other checkpoints are unchanged.");
		}
	}
	ImGui::SeparatorText("Map Objects");
	if (!levelData || levelData->objects.empty()) {
		ImGui::TextDisabled("No editable map objects.");
	} else {
		std::vector<LevelLoader::ObjectData>& objects = levelData->objects;
		// -1 は未選択を表し、削除した物を自動的に選び直さないようにします。
		if (selectedObjectIndex < -1 || selectedObjectIndex >= static_cast<int>(objects.size())) {
			selectedObjectIndex = -1;
		}

		auto findTriggerIndexForCamera = [&](const std::string& cameraName) {
			for (int index = 0; index < static_cast<int>(objects.size()); ++index) {
				if (objects[index].objectType == "EVENT_TRIGGER" &&
					objects[index].eventCameraName == cameraName) {
					return index;
				}
			}
			return -1;
		};
		if (selectedObjectIndex >= 0 && objects[selectedObjectIndex].objectType == "EVENT_CAMERA") {
			const int triggerIndex = findTriggerIndexForCamera(objects[selectedObjectIndex].name);
			if (triggerIndex >= 0) {
				selectedObjectIndex = triggerIndex;
			}
		}

		// 旧Stageで未使用だった緑Lightは値を残し、編集しても出現しないことを示します。
		const auto isInactiveLegacyLight = [&](const LevelLoader::ObjectData& data) {
			return data.objectType == "ORBIT_LIGHT" && std::any_of(objects.begin(), objects.end(), [&](const auto& setup) {
				return setup.objectType == "MOVING_LIGHT_CONFIG" && !setup.eventId.empty() && setup.eventId == data.name;
			});
		};
		auto makeObjectDisplayName = [&](int index) {
			const LevelLoader::ObjectData& data = objects[index];
			if (data.objectType == "EVENT_TRIGGER") {
				return std::string("Event Camera + Trigger: ") + data.name;
			}
			if (data.objectType == "CARRYABLE_MIRROR" || data.objectType == "CHECKPOINT_MIRROR") {
				std::vector<std::string> mirrors;
				for (const auto& object : objects) { if (object.objectType == "CARRYABLE_MIRROR") { mirrors.push_back(object.name); } }
				const std::string target = data.objectType == "CARRYABLE_MIRROR" ? data.name : data.eventId;
				const bool second = mirrors.size() > 1 && mirrors[1] == target;
				const char* label = second ? "Mirror B" : "Mirror A";
				return data.objectType == "CARRYABLE_MIRROR"
					? std::string("Start ") + label + " (" + data.name + ")"
					: data.checkpointId + " - " + label + " Return (" + data.name + ")";
			}
			return isInactiveLegacyLight(data) ? data.name + " (inactive legacy)" : data.name;
		};

		const std::string selectedName = selectedObjectIndex >= 0 ? makeObjectDisplayName(selectedObjectIndex) : (playerSelected ? "Player (current position)" : "(none)");
		if (ImGui::BeginCombo("Selected Object", selectedName.c_str())) {
			// JSONの順序や添字は変えず、選択一覧だけを役割別に表示します。
			const auto categoryOf = [](const LevelLoader::ObjectData& data) {
				// 種類と表示分類を表で対応させ、該当しない配置物は最後の分類へ入れます。
				struct CategoryMapping { const char* type; int category; };
				static constexpr CategoryMapping mappings[] = {
					{ "CHECKPOINT", 0 }, { "CHECKPOINT_MIRROR", 0 }, { "CARRYABLE_MIRROR", 1 },
					{ "STATIC_LIGHT", 2 }, { "ORBIT_LIGHT", 2 }, { "CEILING_SWEEP_LIGHT", 2 },
					{ "HORIZONTAL_MOVE_LIGHT", 2 }, { "BOTTOM_PULSE_LIGHT", 2 },
					{ "CHARGE_SWITCH", 2 }, { "PUZZLE_MIRROR", 2 }, { "MIRROR_FLOOR", 2 },
					{ "EVENT_CAMERA", 3 }, { "EVENT_TRIGGER", 3 }, { "CAMERA_AREA", 3 },
				};
				for (const CategoryMapping& mapping : mappings) {
					if (data.objectType == mapping.type) { return mapping.category; }
				}
				return 4;
			};
			constexpr const char* categories[] = {
				"Checkpoints and return positions", "Carry mirrors", "Lights and puzzle",
				"Cameras and triggers", "Stage objects and other" };
			for (int category = 0; category < 5; ++category) {
				bool headingShown = false;
				for (int index = 0; index < static_cast<int>(objects.size()); ++index) {
					if (objects[index].objectType == "MOVING_LIGHT_CONFIG" || categoryOf(objects[index]) != category ||
						(objects[index].objectType == "EVENT_CAMERA" && findTriggerIndexForCamera(objects[index].name) >= 0) ||
						(objects[index].objectType == "CARRYABLE_MIRROR" && objects[index].spawnOnCheckpoint)) {
						continue;
					}
					if (!headingShown) {
						ImGui::SeparatorText(categories[category]);
						headingShown = true;
					}
					const bool isSelected = index == selectedObjectIndex;
					const std::string displayName = makeObjectDisplayName(index);
					ImGui::PushID(index);
					if (ImGui::Selectable(displayName.c_str(), isSelected)) { selectedObjectIndex = index; }
					ImGui::PopID();
					if (isSelected) { ImGui::SetItemDefaultFocus(); }
				}
			}
			ImGui::EndCombo();
		}

		// 未選択なら詳細欄を描かず、次の選択操作までギズモを表示しません。
		if (selectedObjectIndex < 0) {
			// Playerの現在位置は保存用配置ではないため、ギズモで一時的に移動します。
			ImGui::TextDisabled(playerSelected ? "Player position is temporary. Use the Move gizmo in Edit View." : "Select an object to edit.");
			ImGui::End();
			return result;
		}
		LevelLoader::ObjectData& objectData = objects[selectedObjectIndex];
		ImGui::SeparatorText("Object Details");
		// 狭いInspectorでも選択対象の名前を最後まで読み、判定先を取り違えないよう折り返します。
		ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.50f, 0.82f, 1.0f, 1.0f));
		ImGui::TextWrapped("Editing: %s", makeObjectDisplayName(selectedObjectIndex).c_str());
		ImGui::PopStyleColor();
		ImGui::TextWrapped("Model: %s", objectData.fileName.empty() ? "(none)" : objectData.fileName.c_str());
		if (isInactiveLegacyLight(objectData)) {
			ImGui::TextWrapped("This legacy light was inactive before editing was enabled. Add a new Green light to use it in this stage.");
		}
		if (objectData.objectType == "CARRYABLE_MIRROR" && objectData.spawnOnCheckpoint) {
			ImGui::TextWrapped("Not present at stage start; appears at its checkpoint. Use Add Start Mirror B to restore the start placement.");
		}
		// Tagと削除を同じ行に置き、狭いInspectorでも対象名を確認してから押せるようにします。
		if (ImGui::BeginTable("ObjectTagActions", 2, ImGuiTableFlags_SizingStretchProp)) {
			ImGui::TableSetupColumn("Tag", ImGuiTableColumnFlags_WidthStretch);
			ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed, 72.0f);
			ImGui::TableNextRow();
			ImGui::TableSetColumnIndex(0);
			ImGui::TextWrapped("Tag: %s", objectData.tag.empty() ? "(none)" : objectData.tag.c_str());
			ImGui::TableSetColumnIndex(1);
			const bool protectedObject = objectData.tag == "Floor" || objectData.tag == "Mirror";
			// 削除できるモデルを選んだ時だけ赤くし、それ以外は通常のボタン色で表示します。
			const bool highlightRemovableModel = !protectedObject && objectData.type == "MESH";
			ImGui::BeginDisabled(protectedObject);
			if (highlightRemovableModel) {
				ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.65f, 0.16f, 0.16f, 1.0f));
				ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.82f, 0.24f, 0.24f, 1.0f));
				ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.50f, 0.10f, 0.10f, 1.0f));
			}
			result.removeSelectedRequested = ImGui::Button("Remove", ImVec2(-1.0f, 0.0f));
			if (highlightRemovableModel) {
				ImGui::PopStyleColor(3);
			}
			ImGui::EndDisabled();
			if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
				if (protectedObject) {
					ImGui::SetTooltip("Floor and Mirror cannot be removed.");
				} else {
					ImGui::SetTooltip("Remove %s. Press Save Map to keep this change.", objectData.name.c_str());
				}
			}
			ImGui::EndTable();
		}
		if (objectData.tag == "EditorAdded") {
			// 入力中の文字をフレーム間で保持し、確定後だけRuntimeの名前対応を作り直します。
			static int nameEditIndex = -1;
			static std::string originalName;
			static std::string originalFilePath;
			static char nameBuffer[128]{};
			if (nameEditIndex != selectedObjectIndex || originalName != objectData.name ||
				originalFilePath != filePath) {
				nameEditIndex = selectedObjectIndex;
				originalName = objectData.name;
				originalFilePath = filePath;
				strncpy_s(nameBuffer, objectData.name.c_str(), _TRUNCATE);
			}
			const bool enterPressed = ImGui::InputText("Object Name", nameBuffer, sizeof(nameBuffer), ImGuiInputTextFlags_EnterReturnsTrue);
			ImGui::SameLine();
			const bool renameClicked = ImGui::Button("Rename");
			if (enterPressed || renameClicked) {
				result.renameRequested = true;
				result.requestedName = nameBuffer;
			}
		}

		constexpr float kRadianToDegree = 180.0f / std::numbers::pi_v<float>;
		constexpr float kDegreeToRadian = std::numbers::pi_v<float> / 180.0f;
		if (ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen)) {
			const char* positionLabel = objectData.objectType == "EVENT_TRIGGER"
				? "Trigger Position"
				: (objectData.objectType == "CAMERA_AREA" ? "Area Position" : "Position");
			result.dataChanged |= ImGui::DragFloat3(
				positionLabel,
				&objectData.translation.x,
				0.05f);

			float rotationDegrees[3]{
				objectData.rotation.x * kRadianToDegree,
				objectData.rotation.y * kRadianToDegree,
				objectData.rotation.z * kRadianToDegree,
			};
			const char* rotationLabel = objectData.objectType == "EVENT_TRIGGER"
				? "Trigger Rotation (deg)"
				: (objectData.objectType == "CAMERA_AREA" ? "Area Rotation (deg)" : "Rotation (deg)");
			if (ImGui::DragFloat3(rotationLabel, rotationDegrees, 1.0f)) {
				objectData.rotation = {
					rotationDegrees[0] * kDegreeToRadian,
					rotationDegrees[1] * kDegreeToRadian,
					rotationDegrees[2] * kDegreeToRadian,
				};
				result.dataChanged = true;
			}

			const char* scaleLabel = objectData.objectType == "EVENT_TRIGGER"
				? "Trigger Scale"
				: (objectData.objectType == "CAMERA_AREA" ? "Area Scale" : "Scale");
			result.dataChanged |= ImGui::DragFloat3(
				scaleLabel,
				&objectData.scaling.x,
				0.05f,
				0.01f,
				100.0f);
		}

		if (ImGui::CollapsingHeader("Collision", ImGuiTreeNodeFlags_DefaultOpen)) {
			// 対象名とモデルを判定操作の直前にも示し、別の配置物への誤追加を防ぎます。
			ImGui::TextWrapped("Target: %s", objectData.name.c_str());
			ImGui::TextWrapped("Model: %s", objectData.fileName.empty() ? "(none)" : objectData.fileName.c_str());
		if (isInactiveLegacyLight(objectData)) {
			ImGui::TextWrapped("This legacy light was inactive before editing was enabled. Add a new Green light to use it in this stage.");
		}

			const bool canAddSolidCollider = objectData.type == "MESH" && !objectData.fileName.empty() &&
				objectData.tag != "Mirror" && objectData.tag != "Floor" && objectData.tag != "PlayerStart" &&
				objectData.objectType != "CARRYABLE_MIRROR" && objectData.objectType != "EVENT_TRIGGER" &&
				objectData.objectType != "EVENT_CAMERA" && objectData.objectType != "CAMERA_AREA";
			if (!objectData.hasCollider && canAddSolidCollider) {
				ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.25f, 1.0f), "No collider: player passes through.");
				// 対象名を直上に示したまま、狭いInspectorへ収まる幅で操作を出します。
				if (ImGui::Button("Add Box Collider", ImVec2(-1.0f, 0.0f))) {
					result.addBoxColliderRequested = true;
				}
				if (ImGui::IsItemHovered()) {
					ImGui::SetTooltip("Add a solid box to %s", objectData.name.c_str());
				}
			}
			if (objectData.objectType == "CARRYABLE_MIRROR") {
				ImGui::TextDisabled("The carryable mirror owns its collider outside this JSON field.");
			} else if (objectData.objectType == "EVENT_CAMERA") {
				ImGui::TextDisabled("Event cameras do not use a solid collider.");
			} else if (objectData.hasCollider) {
				if (objectData.objectType == "EVENT_TRIGGER" || objectData.objectType == "CAMERA_AREA") {
					ImGui::TextUnformatted("Detection area: not a solid wall.");
				} else if (objectData.collider.type == "BOX") {
					ImGui::TextColored(ImVec4(0.55f, 0.88f, 0.55f, 1.0f), "Box Collider enabled.");
				} else {
					ImGui::TextUnformatted("Collider data is present.");
				}
				if (objectData.collider.type == "BOX") {
					ImGui::TextDisabled("The box follows Position, Rotation, and Scale above.");
					result.dataChanged |= ImGui::DragFloat3(
						"Collider Center",
						&objectData.collider.center.x,
						0.05f);
					result.dataChanged |= ImGui::DragFloat3(
						"Collider Size",
						&objectData.collider.size.x,
						0.05f,
						0.01f,
						100.0f);
				} else {
					ImGui::TextDisabled("This collider type is not editable here: %s", objectData.collider.type.c_str());
				}
			} else if (!canAddSolidCollider) {
				ImGui::TextDisabled("No solid collider for this object.");
			}
		}

		if (objectData.objectType == "EVENT_TRIGGER") {
			ImGui::SeparatorText("Event Trigger");
			ImGui::TextDisabled("This box changes the camera. It is not a solid wall.");
			ImGui::Text(
				"Event ID: %s",
				objectData.eventId.empty() ? "(none)" : objectData.eventId.c_str());

			const char* currentCameraName = objectData.eventCameraName.empty()
				? "(none)"
				: objectData.eventCameraName.c_str();
			if (ImGui::BeginCombo("Event Camera", currentCameraName)) {
				for (const LevelLoader::ObjectData& cameraData : objects) {
					if (cameraData.objectType != "EVENT_CAMERA") {
						continue;
					}
					const bool isSelected =
						cameraData.name == objectData.eventCameraName;
					if (ImGui::Selectable(cameraData.name.c_str(), isSelected)) {
						objectData.eventCameraName = cameraData.name;
						result.dataChanged = true;
					}
					if (isSelected) {
						ImGui::SetItemDefaultFocus();
					}
				}
				ImGui::EndCombo();
			}

			const auto cameraFound = std::find_if(
				objects.begin(),
				objects.end(),
				[&](const LevelLoader::ObjectData& cameraData)
				{
					return cameraData.objectType == "EVENT_CAMERA" &&
						cameraData.name == objectData.eventCameraName;
				});
			if (cameraFound != objects.end()) {
				LevelLoader::ObjectData& cameraData = *cameraFound;
				ImGui::SeparatorText("Event Camera View");
				ImGui::TextDisabled("Camera Position is where the camera is placed. Camera Focus is what it looks at.");
				result.dataChanged |= ImGui::DragFloat3(
					"Camera Position",
					&cameraData.translation.x,
					0.05f);
				if (!cameraData.hasCameraFocus) {
					cameraData.hasCameraFocus = true;
					cameraData.cameraFocus = cameraData.translation;
					result.dataChanged = true;
				}
				result.dataChanged |= ImGui::DragFloat3(
					"Camera Focus",
					&cameraData.cameraFocus.x,
					0.05f);
			}
		}

		if (objectData.objectType == "EVENT_CAMERA") {
			ImGui::SeparatorText("Event Camera");
			ImGui::TextDisabled("Position is the camera location. Camera Focus is the point it looks at.");
			if (findTriggerIndexForCamera(objectData.name) < 0) {
				ImGui::TextColored(
					ImVec4(1.0f, 0.72f, 0.25f, 1.0f),
					"This camera has no Event Trigger, so it will not become active.");
			}
			if (!objectData.hasCameraFocus) {
				objectData.hasCameraFocus = true;
				objectData.cameraFocus = objectData.translation;
				result.dataChanged = true;
			}
			result.dataChanged |= ImGui::DragFloat3(
				"Camera Focus",
				&objectData.cameraFocus.x,
				0.05f);
		}

		if (objectData.objectType == "CAMERA_AREA") {
			ImGui::SeparatorText("Camera Area");
			ImGui::TextDisabled("This box keeps player control and changes only the follow camera settings.");
			if (!objectData.hasCameraArea) {
				objectData.hasCameraArea = true;
				result.dataChanged = true;
			}
			if (!objectData.hasCollider) {
				objectData.hasCollider = true;
				objectData.collider.type = "BOX";
				objectData.collider.size = { 8.0f, 6.0f, 8.0f };
				result.dataChanged = true;
			}
			result.dataChanged |= ImGui::DragFloat(
				"Camera Distance",
				&objectData.cameraArea.distance,
				0.05f,
				3.0f,
				20.0f);
			float pitchDegrees = objectData.cameraArea.pitch * kRadianToDegree;
			if (ImGui::DragFloat("Camera Pitch (deg)", &pitchDegrees, 0.5f, -8.0f, 65.0f)) {
				objectData.cameraArea.pitch = pitchDegrees * kDegreeToRadian;
				result.dataChanged = true;
			}
			result.dataChanged |= ImGui::DragFloat(
				"Base FOV",
				&objectData.cameraArea.fovY,
				0.005f,
				0.2f,
				1.2f);
		}

		if (objectData.objectType == "STATIC_LIGHT" && objectData.controlPoints.size() == 1) {
			ImGui::SeparatorText("Static Light");
			ImGui::TextDisabled("Position is the start; edit the end in world coordinates.");
			result.dataChanged |= ImGui::DragFloat3(
				"Light End", &objectData.controlPoints.front().x, 0.05f);
		}

		if (objectData.objectType == "PATH_OBJECT") {
			ImGui::SeparatorText("Control Point Path");
			ImGui::TextDisabled("Path movement runs while Game View is active.");
			result.dataChanged |= ImGui::DragFloat(
				"Path Speed",
				&objectData.pathSpeed,
				0.05f,
				0.0f,
				20.0f);
			result.dataChanged |= ImGui::Checkbox(
				"Loop Path",
				&objectData.pathLoop);

			int removeControlPointIndex = -1;
			for (int pointIndex = 0;
				pointIndex < static_cast<int>(objectData.controlPoints.size());
				++pointIndex) {
				ImGui::PushID(pointIndex);
				ImGui::Text("Point %d", pointIndex);
				ImGui::SameLine();
				if (ImGui::SmallButton("Remove")) {
					removeControlPointIndex = pointIndex;
				}
				result.dataChanged |= ImGui::DragFloat3(
					"Offset",
					&objectData.controlPoints[pointIndex].x,
					0.05f);
				ImGui::PopID();
			}
			if (removeControlPointIndex >= 0 &&
				objectData.controlPoints.size() > 2) {
				objectData.controlPoints.erase(
					objectData.controlPoints.begin() + removeControlPointIndex);
				result.dataChanged = true;
			}
			if (ImGui::Button("Add Control Point")) {
				Vector3 newPoint{};
				if (!objectData.controlPoints.empty()) {
					newPoint = objectData.controlPoints.back();
					newPoint.z += 2.0f;
				}
				objectData.controlPoints.push_back(newPoint);
				result.dataChanged = true;
			}
		}


		if (ImGui::CollapsingHeader("Object Actions")) {
			ImGui::Text("Selected: %s", objectData.name.c_str());
			result.addSphereRequested = ImGui::Button("Add Sphere Object");
			ImGui::SameLine();
			result.addEventPairRequested = ImGui::Button("Add Event Camera + Trigger");
			if (ImGui::IsItemHovered()) {
				ImGui::SetTooltip("Adds a camera and its detection box. The new camera is selected for editing.");
			}
			result.addCameraAreaRequested = ImGui::Button("Add Camera Area");
			if (ImGui::IsItemHovered()) {
				ImGui::SetTooltip("Adds a box that changes distance, pitch, and FOV while player stays in control.");
			}
			result.addPathBoxRequested = ImGui::Button("Add Path Box");
			if (ImGui::IsItemHovered()) {
				ImGui::SetTooltip("Optional moving block or obstacle. Edit its path and BOX collider in Object Details.");
			}
		}
	}
	ImGui::End();
#else
	(void)autoReload;
	(void)filePath;
	(void)status;
	(void)levelData;
	(void)selectedObjectIndex;
	(void)playerSelected;
	(void)canUndo;
	(void)canRedo;
#endif
	return result;
}
