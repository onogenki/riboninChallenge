#include "StageRenderContext.h"

#include "CarryableMirror.h"
#include "DirectXCommon.h"
#include "FixedMirror.h"
#include "Object3dRenderContext.h"
#include "ParticleManager.h"
#include "Player.h"
#include "SkyBox.h"
#include "StageLighting.h"
#include "StageHazardLights.h"
#include "StageMapRuntime.h"
#include "StagePauseOverlay.h"

// Stageが決めたCamera・Lightを全Objectへ同じ順番で渡し、描画前の行列をそろえます。
void StageRenderContext::Prepare(const Context& context)
{
	Object3dRenderContext renderContext(
		context.activeCamera,
		context.lighting.GetDirectionalLight(),
		context.lighting.GetPointLight(),
		context.lighting.GetSpotLights());
	renderContext.UpdateObjects(context.sceneObjects);
	// 発射元は光線の更新後、Stage全体と同じ照明で描画準備します。
	if (context.hazardLights) {
		context.hazardLights->PrepareSourceModels(renderContext, context.moveLightScale);
	}
	context.stageMapRuntime.UpdateRenderObjects(renderContext);
	for (const auto& fixedMirror : context.fixedMirrors) {
		if (fixedMirror) {
			fixedMirror->PrepareRender(renderContext);
		}
	}
	if (context.mirrorFloor) {
		context.mirrorFloor->PrepareRender(renderContext);
	}
	if (context.carryableMirror) {
		context.carryableMirror->PrepareRender(renderContext);
	}
	if (context.additionalCarryableMirrors) {
		for (const auto& mirror : *context.additionalCarryableMirrors) {
			if (mirror) { mirror->PrepareRender(renderContext); }
		}
	}
	if (context.player) {
		context.player->PrepareRender(renderContext);
	}
	// Cameraの更新後にSkyBoxの行列を作り、Stageで正しい向きを描きます。
	context.skyBox.Update();
	if (context.updateGoalParticles || context.updateMirrorParticles) {
		// Goalと鏡の粒子をまとめて一度だけ進め、同じFrameのCameraへ合わせます。
		Engine::ParticleManager::GetInstance()->Update("Stage");
	}
	if (context.pauseOverlay) {
		// Cameraと鏡の更新後にE案内を投影し、同じFrameの3D位置へ追従させます。
		Engine::DirectXCommon* directXCommon = Engine::DirectXCommon::GetInstance();
		context.pauseOverlay->UpdatePickupPrompt(
			context.activeCamera,
			context.promptMirror ? context.promptMirror : context.carryableMirror,
			context.player ? context.player->GetPosition() : Vector3{},
			context.showPickupPrompt && context.player,
			static_cast<float>(directXCommon->GetClientWidth()),
			static_cast<float>(directXCommon->GetClientHeight()));
		// 注目先の目印も現在のCameraに合わせて準備します。
		context.pauseOverlay->UpdateFocusMarker(context.activeCamera,
			context.focusPosition ? *context.focusPosition : Vector3{}, context.showPickupPrompt && context.focusPosition,
			static_cast<float>(directXCommon->GetClientWidth()), static_cast<float>(directXCommon->GetClientHeight()));
		// PlayerとCameraの更新後、失敗時のNoE案内を頭上へ合わせます。
		if (context.player) {
			const MyMath::Sphere& sphere = context.player->GetSphere();
			context.pauseOverlay->UpdateNoWarpPrompt(context.activeCamera,
				{ sphere.center.x, sphere.center.y + sphere.radius + 0.45f, sphere.center.z },
				context.showPickupPrompt,
				static_cast<float>(directXCommon->GetClientWidth()),
				static_cast<float>(directXCommon->GetClientHeight()));
		}
	}
}
