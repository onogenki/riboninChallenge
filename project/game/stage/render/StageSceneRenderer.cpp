#include "StageSceneRenderer.h"

#include "Camera.h"
#include "CarryableMirror.h"
#include "FixedMirror.h"
#include "Object3d.h"
#include "Object3dCommon.h"
#include "ParticleManager.h"
#include "Player.h"
#include "SceneRenderPipeline.h"
#include "SkyBox.h"
#include "StageHazardLights.h"
#include "StageContactShadowRenderer.h"
#include "StagePlayerGlow.h"
#include "StageLightPuzzle.h"
#include "StageGoal.h"

// 夜空→Object一覧・JSON配置物→鏡面→床影→携帯鏡・Player→光の順にGame Viewを描きます。
// 鏡面の専用Pipelineから通常設定へ戻し、後続Objectの描画形式が変わらないようにします。
void StageSceneRenderer::Draw(const Context& context)
{
	if (!context.object3dCommon || !context.activeCamera || !context.skyBox || !context.sceneObjects || !context.floor ||
		!context.stageMapRuntime || !context.fixedMirrors || !context.lightPuzzle ||
		!context.hazardLights) {
		return;
	}

	// 深度を書かないSkyBoxを先に置き、後から描く半透明の光を夜空で上書きしません。
	context.skyBox->Draw();
	// 固定鏡のない設計開始Stageでは、共通生成済みのStage1パズル部品を描かず床だけを残します。
	if (context.drawStagePuzzle) {
		SceneRenderPipeline::DrawObjects(context.object3dCommon, *context.sceneObjects);
	} else {
		context.object3dCommon->SetCommonDrawSetting();
		context.floor->Draw();
	}
	context.stageMapRuntime->Draw();
	for (const std::unique_ptr<FixedMirror>& fixedMirror : *context.fixedMirrors) {
		if (!fixedMirror) {
			continue;
		}
		fixedMirror->DrawSurface(*context.activeCamera);
		// Mirror用Pipelineの後、通常Object用Pipelineを次の描画へ戻します。
		context.object3dCommon->SetCommonDrawSetting();
	}
	if (context.mirrorFloor) {
		context.mirrorFloor->DrawSurface(*context.activeCamera);
		context.object3dCommon->SetCommonDrawSetting();
	}
	if (context.contactShadows && context.groundObbs) {
		// 横方向の危険Lightも床への位置と発射方向が分かるよう影を付けます。
		context.contactShadows->DrawHorizontalLightShadows(
			*context.activeCamera, context.hazardLights->GetHorizontalMoveSegments(), *context.groundObbs);
		// 床と鏡面の後、Playerより前に描き、透明な影が球や鏡面を黒く覆わないようにします。
		context.contactShadows->Draw(
			*context.activeCamera,
			context.player,
			context.playerShadowVisibility,
			context.warningLightDirection,
			context.warningLightStrength,
			context.ordinaryLightDirection,
			context.ordinaryLightStrength,
			context.lighting,
			context.carryableMirror,
			*context.fixedMirrors,
			*context.groundObbs);
	}
	if (context.playerGlow && context.player) {
		// Playerの周囲にだけ白い光を置き、体は後から描いて表面の見た目を保ちます。
		context.playerGlow->Draw(*context.activeCamera, *context.player);
	}
	if (context.carryableMirror) {
		// 反射Cameraで使ったWVPが残らないよう、Game View用Cameraを描画直前に必ず設定し直します。
		// Playerと同じ通常Object3d経路で描くため、Mirror専用Pipelineへ依存しません。
		context.carryableMirror->UpdateCameraForDraw(context.activeCamera);
		context.object3dCommon->SetCommonDrawSetting();
		context.carryableMirror->Draw();
	}
	// 追加した鏡もそれぞれGame ViewのCameraで描画します。
	if (context.additionalCarryableMirrors) {
		for (const auto& mirror : *context.additionalCarryableMirrors) {
			if (mirror) {
				mirror->UpdateCameraForDraw(context.activeCamera);
				context.object3dCommon->SetCommonDrawSetting();
				mirror->Draw();
			}
		}
	}
	if (context.player) {
		context.player->Draw();
	}
	// 発射装置はsceneObjectsの通常描画だけにし、壁越しのシルエットを重ねません。
	// 後続Objectが通常Pipelineを前提にできるよう、描画設定を戻します。
	context.object3dCommon->SetCommonDrawSetting();
	// 固定鏡がないStageでも、JSONで配置した危険Lightは当たり判定と一緒に表示します。
	// 発射元モデルは通常の3D描画で先に描き、その後で光線を重ねます。
	context.hazardLights->DrawSourceModels(*context.activeCamera);
	// 足場も含むCollider一覧を渡し、光の真下が実際に床のある場所だけに案内を出します。
	context.hazardLights->Draw(*context.activeCamera, context.groundObbs);
	// 携帯鏡の見える面へ、持っている時も置いている時も予兆と接触位置を重ねます。
	if (context.player) {
		if (context.carryableMirror && context.carryableMirror->IsActive()) {
			context.hazardLights->DrawMirrorImpacts(
				*context.activeCamera, context.carryableMirror->GetMirror(), context.player->GetPosition(), 0);
		}
		if (context.additionalCarryableMirrors) {
			for (size_t index = 0; index < context.additionalCarryableMirrors->size(); ++index) {
				const auto& mirror = (*context.additionalCarryableMirrors)[index];
				if (mirror && mirror->IsActive()) {
					context.hazardLights->DrawMirrorImpacts(
						*context.activeCamera, mirror->GetMirror(), context.player->GetPosition(), static_cast<int>(index) + 1);
				}
			}
		}
	}
	// Goalの光は台座とPlayerの後に描き、白い芯と柔らかい外側を同じCameraへ重ねます。
	if (context.goal) {
		context.goal->DrawLight(*context.activeCamera);
	}
	// 鏡の目印とGoalの粒子を、通常3Dと光柱の後で一度だけ描きます。
	if (context.drawParticles) {
		Engine::ParticleManager::GetInstance()->Draw("Stage");
	}
}
