#pragma once

#include "Enemy.h"
#include <memory>
#include <vector>

namespace Engine { class Object3dCommon; }
class Object3dRenderContext;

// Enemyの一覧と寿命を所有し、Sceneから出現処理を依頼されるクラスです。
// 現在はStage1GameplaySmokeで生成・解放を確認し、Stage1本編には配置していません。
class EnemyManager
{
public:
	// Scene開始時にEnemy一覧を空にしてから、モデル生成で使う共通3D設定を受け取ります。
	// Object3dCommonは共有のSingletonです。SceneもEnemyManagerも借りるだけで、解放しません。
	void Initialize(Engine::Object3dCommon* object3dCommon);
	// SpawnDataに従ってEnemyを一体生成します。失敗時はnullptrです。
	Enemy* Spawn(const Enemy::SpawnData& spawnData);
	// 通常のEnemyを、モデル名・出現位置・Collider半径だけで一体生成します。失敗時はnullptrです。
	Enemy* Spawn(
		const std::string& modelName,
		const Vector3& position,
		float colliderRadius = 0.5f);
	// 出現データ一覧からEnemyをまとめて生成し、生成成功分の操作用ポインタを返します。
	std::vector<Enemy*> SpawnAll(const std::vector<Enemy::SpawnData>& spawnDataList);
	// 呼び出し側が準備した別種類の敵を所有し、共通更新へ追加します。nullptrは受け付けません。
	BaseEnemy* Add(std::unique_ptr<BaseEnemy> enemy);
	// 管理中の全Enemyを、利用側から借りた共通の描画Contextで更新します。
	void Update(const Object3dRenderContext& renderContext);
	// 管理中の全Enemyを描画します。
	void Draw() const;
	// Scene終了時やStage再読込時に、管理中のEnemyを全て解放します。
	void Clear();

	// 現在Managerが所有しているEnemy数を返します。
	size_t GetCount() const { return enemies_.size(); }
	// 従来のEnemyを返します。範囲外または別種類の敵ならnullptrです。
	Enemy* GetEnemy(size_t index);
	// constな呼び出し元向けに、生成順のEnemyを返します。範囲外ならnullptrです。
	const Enemy* GetEnemy(size_t index) const;
	// 敵の種類に依存せず、生成順に参照するための窓口です。
	BaseEnemy* GetBaseEnemy(size_t index);
	const BaseEnemy* GetBaseEnemy(size_t index) const;

private:
	// EnemyモデルをFactory経由で作るための共通3D設定です。共有Singletonへの非所有参照です。
	Engine::Object3dCommon* object3dCommon_ = nullptr;
	// EnemyManagerだけがEnemyの寿命を所有します。
	std::vector<std::unique_ptr<BaseEnemy>> enemies_;
};
