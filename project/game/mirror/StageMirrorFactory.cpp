#include "StageMirrorFactory.h"

#include "CarryableMirror.h"
#include "DirectXCommon.h"
#include "FixedMirror.h"
#include "SrvManager.h"
#include <cmath>
#include <utility>

namespace
{
	// 鏡床に大きく映るPlayerの輪郭を保つ反射画像の幅・高さです。
	constexpr uint32_t kMirrorFloorReflectionSize = 1024;

	// JSONのBOXは全辺長、Colliderは半辺長なので、生成時と編集時で同じ変換を使います。
	bool ApplyBoxColliderData(FixedMirror& mirror, const LevelLoader::ObjectData& data)
	{
		if (!data.hasCollider || data.collider.type != "BOX") {
			return false;
		}
		mirror.SetColliderShape(
			data.collider.center,
			{
				std::abs(data.collider.size.x) * 0.5f,
				std::abs(data.collider.size.y) * 0.5f,
				std::abs(data.collider.size.z) * 0.5f,
			});
		return true;
	}
}

// 携帯鏡自身にModelとColliderの準備を任せ、生成できた時だけSceneへ渡します。
std::unique_ptr<CarryableMirror> StageMirrorFactory::CreateCarryableMirror(
	Engine::Object3dCommon* object3dCommon,
	const std::string& modelName,
	const Vector3& position,
	float width,
	float height)
{
	auto mirror = std::make_unique<CarryableMirror>();
	if (!mirror->Initialize(object3dCommon, modelName, position, width, height)) {
		return nullptr;
	}
	return mirror;
}

// 鏡床固有の向き・両面反射・Collider同期をまとめ、Sceneに設定漏れを作らないようにします。
std::unique_ptr<FixedMirror> StageMirrorFactory::CreateMirrorFloor(
	Engine::Object3dCommon* object3dCommon,
	const std::string& modelName,
	const Vector3& position,
	float width,
	float height)
{
	auto mirror = std::make_unique<FixedMirror>();
	if (!mirror->Initialize(
		object3dCommon,
		Engine::DirectXCommon::GetInstance(),
		Engine::SrvManager::GetInstance(),
		modelName,
		position,
		0.0f,
		width,
		height,
		kMirrorFloorReflectionSize)) {
		return nullptr;
	}
	mirror->SetOrientation(-1.57079633f, 0.0f);
	// 鏡床は上下どちらから来たLightも反射する特殊ギミックです。
	mirror->SetReflectBackface(true);
	return mirror;
}

// Sceneの本番一覧とは別の仮一覧へ、反射TextureとColliderを持つMirrorを順番に作ります。
bool StageMirrorFactory::CreateFixedMirrors(
	Engine::Object3dCommon* object3dCommon,
	const std::vector<const LevelLoader::ObjectData*>& mirrorDataList,
	std::vector<std::unique_ptr<FixedMirror>>& outFixedMirrors)
{
	outFixedMirrors.clear();
	outFixedMirrors.reserve(mirrorDataList.size());
	for (const LevelLoader::ObjectData* mirrorData : mirrorDataList) {
		if (!mirrorData) {
			return false;
		}

		auto fixedMirror = std::make_unique<FixedMirror>();
		if (!fixedMirror->Initialize(
			object3dCommon,
			Engine::DirectXCommon::GetInstance(),
			Engine::SrvManager::GetInstance(),
			mirrorData->fileName.empty() ? "debug/plane.obj" : mirrorData->fileName,
			mirrorData->translation,
			mirrorData->rotation.y,
			std::abs(mirrorData->scaling.x) * 2.0f,
			std::abs(mirrorData->scaling.y) * 2.0f,
			512)) {
			return false;
		}

		// BOX指定がなければ、FixedMirror::Initializeが設定した従来の判定形状を使います。
		ApplyBoxColliderData(*fixedMirror, *mirrorData);
		outFixedMirrors.push_back(std::move(fixedMirror));
	}
	return true;
}

// Editorで変更した配置だけを既存Mirrorへ反映し、反射Textureの再生成を避けます。
// 後ろのデータが不正でも前のMirrorだけ変わらないよう、全件を確認してから適用します。
bool StageMirrorFactory::ApplyFixedMirrorEdits(
	const std::vector<const LevelLoader::ObjectData*>& mirrorDataList,
	std::vector<std::unique_ptr<FixedMirror>>& fixedMirrors)
{
	if (fixedMirrors.size() != mirrorDataList.size()) {
		return false;
	}

	for (size_t index = 0; index < mirrorDataList.size(); ++index) {
		if (!mirrorDataList[index] || !fixedMirrors[index]) {
			return false;
		}
	}

	for (size_t index = 0; index < mirrorDataList.size(); ++index) {
		const LevelLoader::ObjectData* mirrorData = mirrorDataList[index];
		FixedMirror* fixedMirror = fixedMirrors[index].get();
		fixedMirror->SetSurface(
			mirrorData->translation,
			mirrorData->rotation.y,
			std::abs(mirrorData->scaling.x) * 2.0f,
			std::abs(mirrorData->scaling.y) * 2.0f);
		// BOX指定があればローカル形状だけ上書きし、指定がなければ既存形状を保ちます。
		ApplyBoxColliderData(*fixedMirror, *mirrorData);
	}
	return true;
}
