#pragma once

#include "../ecs/EcsWorld.h"
#include <memory>
#include <string>
#include <vector>

namespace Engine { class Object3d; }
namespace Engine { class Sprite; }

// DebugScene内のObject・SpriteをECS Entityとして登録し、選択中Entityを管理する部品です。
// ObjectとSpriteそのものは所有せず、Sceneが生存中の一覧を毎フレーム渡して同期します。
class DebugEntityRegistry
{
public:
	// 新しく追加したモデル・SpriteをEntityとして登録し、Inspector選択をそのEntityへ移します。
	void RegisterModel(Engine::Object3d* object, const std::string& sourceFile, bool isAnimated);
	void RegisterSprite(Engine::Sprite* sprite, const std::string& sourceFile);
	// 初期配置やLevel再読込の要素を、Inspector選択を変えずに登録します。
	void RegisterInitialModel(Engine::Object3d* object, const std::string& sourceFile, bool isAnimated);
	void RegisterInitialSprite(Engine::Sprite* sprite, const std::string& sourceFile);
	// 現在のScene一覧にない古いEntityを外し、ECS Systemを更新します。
	void Synchronize(
		const std::vector<std::unique_ptr<Engine::Object3d>>& normalObjects,
		const std::vector<std::unique_ptr<Engine::Object3d>>& animationObjects,
		const std::vector<std::unique_ptr<Engine::Sprite>>& sprites);
	// 選択した見た目Objectに対応するEntityをInspector選択にします。
	void SelectObject(const Engine::Object3d* object);
	void SelectSprite(const Engine::Sprite* sprite);
	// Worldと選択中Entityへの参照を、InspectorやCollider表示へ渡します。
	Ecs::World& GetWorld() { return world_; }
	const Ecs::World& GetWorld() const { return world_; }
	// 選択IDは値で返し、外部から内部変数を直接書き換えないようにします。
	Ecs::Entity GetSelectedEntity() const { return selectedEntity_; }
	// Inspectorの選択変更を明示的に反映します。
	void SetSelectedEntity(Ecs::Entity entity) { selectedEntity_ = entity; }
	// Scene終了時に登録済みEntityと選択状態をまとめて消去します。
	void Clear();

private:
	Ecs::World world_{};
	Ecs::Entity selectedEntity_ = Ecs::kInvalidEntity;
};
