#pragma once

#include "Laser.h"
#include <functional>
#include <vector>

class FixedMirror;
class StageHazardLights;
namespace Engine { class Object3d; }

// Stageが所有するデータを借り、ライトの更新後に同じフレームのSwitchへ渡します。
struct StageGimmickContext
{
	float deltaTime = 0.0f;
	const MyMath::Sphere* playerSphere = nullptr;
	std::function<std::vector<LaserSegment>(const std::vector<LaserSegment>&)> reflectSegments;
	const StageHazardLights* hazardLights = nullptr;
	FixedMirror* puzzleMirror = nullptr;
	Engine::Object3d* chargeSwitch = nullptr;
	Engine::Object3d* doorSwitch = nullptr;
	Engine::Object3d* lightDoor = nullptr;
};

// ギミックの進行だけを共通化し、見た目の描画は既存Rendererに任せます。
class StageGimmick
{
public:
	virtual ~StageGimmick() = default;
	virtual void UpdateGimmick(const StageGimmickContext& context) = 0;
	virtual void ResetForStage() = 0;
};
