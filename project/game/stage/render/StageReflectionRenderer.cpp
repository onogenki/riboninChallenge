#include "StageReflectionRenderer.h"

#include "Camera.h"
#include "CarryableMirror.h"
#include "DirectXCommon.h"
#include "FixedMirror.h"
#include "Object3d.h"
#include "Object3dCommon.h"
#include "Player.h"
#include "SkyBox.h"
#include "StageHazardLights.h"
#include "StageLightPuzzle.h"

// 一フレームに一枚だけ鏡を描画し、負荷を抑えながら反射Textureを更新します。
void StageReflectionRenderer::DrawOne(Context& context, size_t& reflectionUpdateCursor)
{
	if (!context.directXCommon || !context.object3dCommon || !context.activeCamera ||
		!context.sceneObjects || !context.stageMapRuntime || !context.fixedMirrors ||
		!context.lightPuzzle || !context.hazardLights) {
		return;
	}

	std::vector<FixedMirror*> reflectionMirrors;
	reflectionMirrors.reserve(context.fixedMirrors->size() + 1);
	for (const std::unique_ptr<FixedMirror>& fixedMirror : *context.fixedMirrors) {
		if (fixedMirror) {
			reflectionMirrors.push_back(fixedMirror.get());
		}
	}
	if (context.mirrorFloor) {
		reflectionMirrors.push_back(context.mirrorFloor);
	}
	if (reflectionMirrors.empty()) {
		return;
	}

	const size_t updateCount = reflectionMirrors.size();
	for (size_t attempt = 0; attempt < updateCount; ++attempt) {
		const size_t mirrorIndex = reflectionUpdateCursor % updateCount;
		reflectionUpdateCursor = (reflectionUpdateCursor + 1) % updateCount;
		FixedMirror* fixedMirror = reflectionMirrors[mirrorIndex];
		// 初回は各鏡の画像を準備し、その後は画面に見えない鏡の更新を省きます。
		if (!fixedMirror || !fixedMirror->IsReady() ||
			(fixedMirror->HasReflectionCapture() && !fixedMirror->IsPotentiallyVisible(*context.activeCamera))) {
			continue;
		}

		Engine::Camera& reflectionCamera = fixedMirror->GetReflectionCamera();
		fixedMirror->BeginReflection();
		// 反射先でも背景を先に描き、通常Cameraの背景行列は変更しません。
		if (context.skyBox) { context.skyBox->DrawForCamera(reflectionCamera); }
		context.object3dCommon->SetCommonDrawSetting();

		// 鏡面同士の無限反射は行わず、通常Object・JSON配置物・Playerだけを描画します。
		for (const std::unique_ptr<Engine::Object3d>& object : *context.sceneObjects) {
			if (!object) {
				continue;
			}
			object->UpdateCameraForDraw(&reflectionCamera);
			object->Draw();
		}
		context.stageMapRuntime->UpdateCameraForDraw(&reflectionCamera);
		context.stageMapRuntime->Draw();
		if (context.carryableMirror) {
			context.carryableMirror->UpdateCameraForDraw(&reflectionCamera);
			context.carryableMirror->Draw();
		}
		// 追加の手持ち鏡も反射Cameraに映します。
		if (context.additionalCarryableMirrors) {
			for (const auto& mirror : *context.additionalCarryableMirrors) {
				if (mirror) { mirror->UpdateCameraForDraw(&reflectionCamera); mirror->Draw(); }
			}
		}
		if (context.player) {
			context.player->UpdateCameraForDraw(&reflectionCamera);
			context.player->Draw();
		}
		// 発射元も鏡の反射Cameraで描いた後、光線を重ねます。
		context.hazardLights->DrawSourceModels(reflectionCamera);
		context.hazardLights->Draw(reflectionCamera);

		fixedMirror->EndReflection();
		RestoreMainCameraMatrices(context);
		break;
	}
}

// 反射Camera用の行列を使ったObjectへ、通常Game Camera用の行列を戻します。
void StageReflectionRenderer::RestoreMainCameraMatrices(const Context& context)
{
	if (!context.activeCamera || !context.sceneObjects || !context.stageMapRuntime ||
		!context.fixedMirrors) {
		return;
	}

	for (const std::unique_ptr<Engine::Object3d>& object : *context.sceneObjects) {
		if (object) {
			object->UpdateCameraForDraw(context.activeCamera);
		}
	}
	context.stageMapRuntime->UpdateCameraForDraw(context.activeCamera);
	for (const std::unique_ptr<FixedMirror>& fixedMirror : *context.fixedMirrors) {
		if (fixedMirror) {
			fixedMirror->UpdateCameraForDraw(context.activeCamera);
		}
	}
	if (context.mirrorFloor) {
		context.mirrorFloor->UpdateCameraForDraw(context.activeCamera);
	}
	if (context.carryableMirror) {
		context.carryableMirror->UpdateCameraForDraw(context.activeCamera);
	}
	// 追加の鏡も通常Cameraへ戻し、次の描画に反射行列を残しません。
	if (context.additionalCarryableMirrors) {
		for (const auto& mirror : *context.additionalCarryableMirrors) {
			if (mirror) { mirror->UpdateCameraForDraw(context.activeCamera); }
		}
	}
	if (context.player) {
		context.player->UpdateCameraForDraw(context.activeCamera);
	}
}
