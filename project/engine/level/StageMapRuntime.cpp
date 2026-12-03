#include "StageMapRuntime.h"

#include "Object3dRenderContext.h"
#include "Object3dFactory.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace
{
	// Catmull-Rom曲線の一成分を計算します。
	float CatmullRomValue(float p0, float p1, float p2, float p3, float t)
	{
		const float t2 = t * t;
		const float t3 = t2 * t;
		return 0.5f * (
			2.0f * p1 +
			(-p0 + p2) * t +
			(2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2 +
			(-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3);
	}

	// 制御点列と進行度から、現在の移動量を計算します。
	Vector3 EvaluateControlPointPath(
		const std::vector<Vector3>& controlPoints,
		float progress,
		bool loop)
	{
		if (controlPoints.empty()) {
			return {};
		}
		if (controlPoints.size() == 1) {
			return controlPoints.front();
		}

		const int pointCount = static_cast<int>(controlPoints.size());
		const int segmentCount = loop ? pointCount : pointCount - 1;
		float pathPosition = progress;
		if (loop) {
			pathPosition = std::fmod(pathPosition, static_cast<float>(segmentCount));
			if (pathPosition < 0.0f) {
				pathPosition += static_cast<float>(segmentCount);
			}
		} else {
			pathPosition = std::clamp(
				pathPosition,
				0.0f,
				static_cast<float>(segmentCount));
		}

		int segmentIndex = static_cast<int>(std::floor(pathPosition));
		float segmentT = pathPosition - static_cast<float>(segmentIndex);
		if (!loop && segmentIndex >= segmentCount) {
			segmentIndex = segmentCount - 1;
			segmentT = 1.0f;
		}

		auto getPoint = [&](int index) -> const Vector3&
		{
			if (loop) {
				index %= pointCount;
				if (index < 0) {
					index += pointCount;
				}
			} else {
				index = std::clamp(index, 0, pointCount - 1);
			}
			return controlPoints[index];
		};

		const Vector3& p0 = getPoint(segmentIndex - 1);
		const Vector3& p1 = getPoint(segmentIndex);
		const Vector3& p2 = getPoint(segmentIndex + 1);
		const Vector3& p3 = getPoint(segmentIndex + 2);
		return {
			CatmullRomValue(p0.x, p1.x, p2.x, p3.x, segmentT),
			CatmullRomValue(p0.y, p1.y, p2.y, p3.y, segmentT),
			CatmullRomValue(p0.z, p1.z, p2.z, p3.z, segmentT),
		};
	}

	// ObjectDataのCollider設定をRuntimeObjectへコピーします。
	void ApplyCollider(
		StageMapRuntime::RuntimeObject& runtimeObject,
		const LevelLoader::ObjectData& objectData)
	{
		runtimeObject.hasBoxCollider =
			objectData.hasCollider && objectData.collider.type == "BOX";
		if (!runtimeObject.hasBoxCollider) {
			return;
		}

		const Vector3 localHalfSize{
			std::abs(objectData.collider.size.x) * 0.5f,
			std::abs(objectData.collider.size.y) * 0.5f,
			std::abs(objectData.collider.size.z) * 0.5f,
		};
		runtimeObject.collider.SetLocalShape(objectData.collider.center, localHalfSize);
		// Goalは押し戻さず、Playerとの重なりだけをScene切替へ通知します。
		runtimeObject.collider.SetTrigger(objectData.tag == "Goal");
	}
}

// Factoryへの生成依頼を既存APIに渡し、配置物の採用手順を一つに保ちます。
bool StageMapRuntime::Rebuild(
	const std::vector<const LevelLoader::ObjectData*>& objectDataList,
	Engine::Object3dCommon* object3dCommon)
{
	if (!object3dCommon) {
		return false;
	}
	return Rebuild(
		objectDataList,
		[object3dCommon](const std::string& modelName)
		{
			return Engine::Object3dFactory::Create(object3dCommon, modelName);
		});
}

// 生成関数を使って全件を仮一覧へ作り、一つでも失敗したら旧一覧を変更しません。
bool StageMapRuntime::Rebuild(
	const std::vector<const LevelLoader::ObjectData*>& objectDataList,
	const CreateObjectFunction& createObject)
{
	std::vector<RuntimeObject> rebuiltObjects;
	rebuiltObjects.reserve(objectDataList.size());
	for (const LevelLoader::ObjectData* objectData : objectDataList) {
		if (!objectData) {
			return false;
		}

		RuntimeObject runtimeObject{};
		runtimeObject.sourceName = objectData->name;
		runtimeObject.tag = objectData->tag;
		// 生成が完成したObjectだけを所有し、失敗時の半端な一覧を採用しません。
		runtimeObject.visual = createObject(objectData->fileName);
		if (!runtimeObject.visual) {
			return false;
		}
		// 指定した画像はこの配置物だけへ適用し、失敗時は仮生成全体を採用しません。
		if (!objectData->textureOverride.empty() &&
			!runtimeObject.visual->SetTextureOverride(objectData->textureOverride)) {
			return false;
		}
		// 状態別モデルは先に生成し、欠けていれば新しい配置全体を採用しません。
		if (objectData->objectType == "CHECKPOINT") {
			for (size_t state = 0; state < objectData->checkpointModels.size(); ++state) {
				const auto& modelName = objectData->checkpointModels[state];
				if (modelName.empty() || modelName == objectData->fileName) { continue; }
				auto variant = createObject(modelName);
				if (!variant) { return false; }
				variant->SetTranslate(objectData->translation);
				variant->SetRotate(objectData->rotation);
				variant->SetScale(objectData->scaling);
				runtimeObject.checkpointVisuals[state] = std::move(variant);
			}
		}
		runtimeObject.visual->SetTranslate(objectData->translation);
		runtimeObject.visual->SetRotate(objectData->rotation);
		runtimeObject.visual->SetScale(objectData->scaling);
		runtimeObject.pathBasePosition = objectData->translation;
		runtimeObject.controlPoints = objectData->controlPoints;
		runtimeObject.pathSpeed = objectData->pathSpeed;
		runtimeObject.pathLoop = objectData->pathLoop;
		ApplyCollider(runtimeObject, *objectData);
		rebuiltObjects.push_back(std::move(runtimeObject));
	}

	objects_ = std::move(rebuiltObjects);
	SyncColliders();
	return true;
}

void StageMapRuntime::ApplyEdits(
	const std::vector<const LevelLoader::ObjectData*>& objectDataList)
{
	for (RuntimeObject& runtimeObject : objects_) {
		const auto found = std::find_if(
			objectDataList.begin(),
			objectDataList.end(),
			[&](const LevelLoader::ObjectData* objectData)
			{
				return objectData && objectData->name == runtimeObject.sourceName;
			});
		if (found == objectDataList.end() || !runtimeObject.visual) {
			continue;
		}

		const LevelLoader::ObjectData& objectData = **found;
		runtimeObject.tag = objectData.tag;
		runtimeObject.visual->SetTranslate(objectData.translation);
		runtimeObject.visual->SetRotate(objectData.rotation);
		runtimeObject.visual->SetScale(objectData.scaling);
		// どの状態へ切り替えても、Editorで指定した位置と大きさを共有します。
		for (const auto& variant : runtimeObject.checkpointVisuals) {
			if (variant) {
				variant->SetTranslate(objectData.translation);
				variant->SetRotate(objectData.rotation);
				variant->SetScale(objectData.scaling);
			}
		}
		runtimeObject.pathBasePosition = objectData.translation;
		runtimeObject.controlPoints = objectData.controlPoints;
		runtimeObject.pathSpeed = objectData.pathSpeed;
		runtimeObject.pathLoop = objectData.pathLoop;
		ApplyCollider(runtimeObject, objectData);
	}
	SyncColliders();
}

void StageMapRuntime::UpdatePaths(float deltaTime)
{
	for (RuntimeObject& runtimeObject : objects_) {
		if (!runtimeObject.visual || runtimeObject.controlPoints.size() < 2) {
			continue;
		}

		runtimeObject.pathProgress +=
			(std::max)(runtimeObject.pathSpeed, 0.0f) * deltaTime;
		const int segmentCount = runtimeObject.pathLoop
			? static_cast<int>(runtimeObject.controlPoints.size())
			: static_cast<int>(runtimeObject.controlPoints.size()) - 1;
		if (!runtimeObject.pathLoop) {
			runtimeObject.pathProgress = (std::min)(
				runtimeObject.pathProgress,
				static_cast<float>(segmentCount));
		}

		const Vector3 pathOffset = EvaluateControlPointPath(
			runtimeObject.controlPoints,
			runtimeObject.pathProgress,
			runtimeObject.pathLoop);
		const Vector3 position{
			runtimeObject.pathBasePosition.x + pathOffset.x,
			runtimeObject.pathBasePosition.y + pathOffset.y,
			runtimeObject.pathBasePosition.z + pathOffset.z,
		};
		runtimeObject.visual->SetTranslate(position);
		for (const auto& variant : runtimeObject.checkpointVisuals) { if (variant) { variant->SetTranslate(position); } }
	}
	SyncColliders();
}

// JSON・CSVから生成して所有するモデルだけへ、共通の描画準備をまとめて適用します。
void StageMapRuntime::UpdateRenderObjects(const Object3dRenderContext& renderContext)
{
	for (RuntimeObject& runtimeObject : objects_) {
		if (auto* visual = runtimeObject.GetDisplayVisual()) {
			renderContext.UpdateObject(*visual);
		}
	}
}

// 一枚のMirror反射Cameraまたは通常Cameraの行列を、所有する配置物全てへ反映します。
void StageMapRuntime::UpdateCameraForDraw(Engine::Camera* camera)
{
	for (RuntimeObject& runtimeObject : objects_) {
		if (auto* visual = runtimeObject.GetDisplayVisual()) {
			visual->UpdateCameraForDraw(camera);
		}
	}
}

// Sceneが決めた描画順の中で、Runtimeが所有する通常配置物だけを描画します。
void StageMapRuntime::Draw() const
{
	for (const RuntimeObject& runtimeObject : objects_) {
		if (auto* visual = runtimeObject.GetDisplayVisual()) {
			visual->Draw();
		}
	}
}

// 状態は中間地点ごとに選び、Colliderと保存済みの配置には触れません。
void StageMapRuntime::SetCheckpointProgress(const std::vector<std::string>& names, int activeIndex)
{
	for (size_t index = 0; index < names.size(); ++index) {
		const int state = activeIndex < 0 || static_cast<int>(index) > activeIndex ? 0 :
			(static_cast<int>(index) == activeIndex ? 1 : 2);
		for (auto& object : objects_) {
			if (object.sourceName == names[index]) { object.checkpointVisualState = state; break; }
		}
	}
}

void StageMapRuntime::SyncColliders()
{
	for (RuntimeObject& runtimeObject : objects_) {
		if (!runtimeObject.hasBoxCollider || !runtimeObject.visual) {
			continue;
		}
		runtimeObject.collider.SyncTransform(runtimeObject.visual->GetTransform());
	}
}

// JSONのGoalなど指定タグを持つ配置物だけを調べ、Triggerを床・壁の押し戻しと分離します。
bool StageMapRuntime::IsTouchingTag(const std::string& tag, const SphereCollider& other) const
{
	for (const RuntimeObject& runtimeObject : objects_) {
		if (runtimeObject.tag == tag && runtimeObject.hasBoxCollider &&
			runtimeObject.GetCollider().IsEnabled() &&
			runtimeObject.GetCollider().Check(other).isCollision) {
			return true;
		}
	}
	return false;
}

// 生成済みモデルの位置を使うギミックへ、最初の一致オブジェクトだけを渡します。
const StageMapRuntime::RuntimeObject* StageMapRuntime::FindByTag(const std::string& tag) const
{
	for (const RuntimeObject& runtimeObject : objects_) {
		if (runtimeObject.tag == tag && runtimeObject.visual) {
			return &runtimeObject;
		}
	}
	return nullptr;
}

// モデルそのものを公開せず、既存のタグ検索と同じ対象のTransformだけを借ります。
const Transform* StageMapRuntime::FindTransformByTag(const std::string& tag) const
{
	const RuntimeObject* object = FindByTag(tag);
	return object ? &object->visual->GetTransform() : nullptr;
}

void StageMapRuntime::Clear()
{
	objects_.clear();
}
