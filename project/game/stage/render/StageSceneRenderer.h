#pragma once

#include "MyMath.h"
#include "StageMapRuntime.h"
#include <memory>
#include <vector>

namespace Engine { class Camera; }
class CarryableMirror;
class FixedMirror;
namespace Engine { class Object3d; }
namespace Engine { class Object3dCommon; }
class Player;
namespace Engine { class SkyBox; }
class StageHazardLights;
class StageLightPuzzle;
class StageContactShadowRenderer;
class StagePlayerGlow;
class StageLighting;
class StageGoal;

// Stage IDに関係なく、通常Game Viewへ所有済みObjectを決まった順で描くRendererです。
// Sceneの進行・Objectの寿命・Camera計算は持たず、Stageが渡す描画対象を使うだけです。
class StageSceneRenderer
{
public:
	struct Context
	{
		Engine::Object3dCommon* object3dCommon = nullptr;
		Engine::Camera* activeCamera = nullptr;
		Engine::SkyBox* skyBox = nullptr;
		const std::vector<std::unique_ptr<Engine::Object3d>>* sceneObjects = nullptr;
		Engine::Object3d* floor = nullptr;
		bool drawStagePuzzle = true;
		const StageMapRuntime* stageMapRuntime = nullptr;
		const std::vector<std::unique_ptr<FixedMirror>>* fixedMirrors = nullptr;
		FixedMirror* mirrorFloor = nullptr;
		CarryableMirror* carryableMirror = nullptr;
		Player* player = nullptr;
		StageContactShadowRenderer* contactShadows = nullptr;
		StagePlayerGlow* playerGlow = nullptr;
		const std::vector<MyMath::OBB>* groundObbs = nullptr;
		float playerShadowVisibility = 1.0f;
		Vector3 warningLightDirection{ 0.0f, 0.0f, 1.0f };
		float warningLightStrength = 0.0f;
		Vector3 ordinaryLightDirection{};
		float ordinaryLightStrength = 0.0f;
		const StageLighting* lighting = nullptr;
		const StageLightPuzzle* lightPuzzle = nullptr;
		const StageHazardLights* hazardLights = nullptr;
		StageGoal* goal = nullptr;
		const std::vector<std::unique_ptr<CarryableMirror>>* additionalCarryableMirrors = nullptr;
		bool drawParticles = false;
	};

	// 夜空を背景に描いてから、部屋・JSON配置物・鏡・Player・Laserを重ねます。
	static void Draw(const Context& context);
};
