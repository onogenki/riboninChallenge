#include "StageLighting.h"

#include "StageHazardLights.h"
#include "MyMath.h"
#include <algorithm>
#include <cmath>

using namespace MyMath;

// JSONにLightingがない場合も使える、Stage1の従来の初期照明を設定します。
void StageLighting::InitializeDefaults()
{
	directionalLight_.color = { 1.0f, 1.0f, 1.0f, 1.0f };
	directionalLight_.direction = Normalize({ 0.5f, -1.0f, 0.5f });
	directionalLight_.intensity = 0.3f;
	directionalLight_.ambientColor = { 1.0f, 1.0f, 1.0f };
	directionalLight_.ambientIntensity = 0.0f;
	pointLight_.color = { 1.0f, 1.0f, 1.0f, 1.0f };
	pointLight_.position = { 0.0f, 3.0f, -2.0f };
	pointLight_.intensity = 5.0f;
	pointLight_.radius = 20.0f;
	pointLight_.decay = 1.0f;
}

// JSONのLighting値だけをStage全体のLightへ反映し、指定がない時は現在の平行光・点光源を保ちます。
void StageLighting::ApplyLevel(const LevelLoader::LightingData* lighting)
{
	stageSpotLights_.clear();
	if (!lighting) {
		return;
	}

	directionalLight_.color = {
		lighting->directionalColor.x,
		lighting->directionalColor.y,
		lighting->directionalColor.z,
		1.0f,
	};
	directionalLight_.direction = Normalize(lighting->directionalDirection);
	directionalLight_.intensity = lighting->directionalIntensity;
	directionalLight_.ambientColor = lighting->ambientColor;
	directionalLight_.ambientIntensity = lighting->ambientIntensity;
	pointLight_.color = {
		lighting->pointColor.x,
		lighting->pointColor.y,
		lighting->pointColor.z,
		1.0f,
	};
	pointLight_.position = lighting->pointPosition;
	pointLight_.intensity = lighting->pointIntensity;
	pointLight_.radius = lighting->pointRadius;
	pointLight_.decay = lighting->pointDecay;
	for (const LevelLoader::SpotLightData& spotLightData : lighting->spotLights) {
		if (stageSpotLights_.size() >= kStageLightingSpotLightCount) {
			break;
		}
		if (spotLightData.intensity <= 0.0f || spotLightData.distance <= 0.0f) {
			continue;
		}

		Engine::Object3d::SpotLight spotLight{};
		spotLight.color = {
			spotLightData.color.x,
			spotLightData.color.y,
			spotLightData.color.z,
			1.0f,
		};
		spotLight.position = spotLightData.position;
		spotLight.intensity = spotLightData.intensity;
		spotLight.direction = Normalize(spotLightData.direction);
		spotLight.distance = spotLightData.distance;
		spotLight.decay = spotLightData.decay;
		spotLight.cosAngle = spotLightData.cosAngle;
		spotLight.cosFalloffStart = spotLightData.cosFalloffStart;
		stageSpotLights_.push_back(spotLight);
	}
}

// Laserと危険Lightの線分を、壁や床を照らす従来と同じ優先順のSpotLightへ変換します。
void StageLighting::UpdateLaserSpotLights(
	const StageHazardLights& hazardLights,
	const Engine::Object3d::SpotLight* goalLight)
{
	// 見えるLaser線分と別にSpotLightを作り、光線が近くの壁・床を実際に照らすようにします。
	// 前フレームのLightが残らないよう、まず全要素を無効化します。
	spotLights_.fill({});
	size_t lightIndex = 0;
	// ゴールの白い光を最初の枠に固定し、危険Lightが多いフレームでも消さないようにします。
	if (goalLight && goalLight->intensity > 0.0f) {
		spotLights_[lightIndex++] = *goalLight;
	}
	// 最初にJSONで決めたキー・フィル・バックライトを入れ、残りの枠をLaser用に使います。
	for (const Engine::Object3d::SpotLight& stageSpotLight : stageSpotLights_) {
		if (lightIndex >= spotLights_.size()) {
			break;
		}
		spotLights_[lightIndex++] = stageSpotLight;
	}
	const auto addSegmentsAsSpotLights =
		[this, &lightIndex](
			const std::vector<LaserSegment>& segments,
			const Vector4& color,
			float intensity,
			bool narrowHorizontal)
	{
		for (const LaserSegment& segment : segments) {
			if (lightIndex >= spotLights_.size()) {
				return;
			}
			const Vector3 segmentDirection{
				segment.end.x - segment.start.x,
				segment.end.y - segment.start.y,
				segment.end.z - segment.start.z,
			};
			const float segmentLength = Length(segmentDirection);
			if (segmentLength <= 0.05f) {
				continue;
			}

			// Laserの始点・方向・遮蔽物までの長さを、そのまま円錐Lightへ使います。
			Engine::Object3d::SpotLight& spotLight = spotLights_[lightIndex++];
			// 減速中は、床や壁へ当たる色も光線と同じ割合だけ暗くします。
			const float brightness = 1.0f - std::clamp(segment.slowVisualAmount, 0.0f, 1.0f) * 0.22f;
			spotLight.color = { color.x * brightness, color.y * brightness, color.z * brightness, color.w };
			spotLight.position = segment.start;
			spotLight.direction = Normalize(segmentDirection);
			// 照明の復帰後に床が白く飛ばないよう、光線周辺への照射を控えめにします。
			spotLight.intensity = intensity * 0.80f;
			spotLight.distance = segmentLength * (narrowHorizontal ? 0.75f : 1.25f) + 0.35f;
			spotLight.decay = 1.20f;
			// 光の中心は保ったまま照射の円錐を絞り、周囲への広がりを小さくします。
			spotLight.cosAngle = narrowHorizontal ? 0.96f : 0.90f;
			spotLight.cosFalloffStart = narrowHorizontal ? 0.985f : 0.97f;
			// Laserだけ周辺を滑らかに減衰させ、通常SpotLightの設定は維持します。
			spotLight.padding[0] = 1.0f;
		}
	};

	// 優先順位・色・強さを一組のデータとして並べ、全Lightに同じ変換を行います。
	struct LaserLighting { const std::vector<LaserSegment>* segments; Vector4 color; float intensity; bool narrowHorizontal; };
	const LaserLighting sources[] = {
		{ &hazardLights.GetStaticSegments(), { 0.95f, 0.20f, 1.00f, 1.0f }, 3.2f, false },
		{ &hazardLights.GetCeilingSweepSegments(), { 0.95f, 0.20f, 1.00f, 1.0f }, 3.2f, false },
		// 横向きの光は床の影を読みやすくするため、周囲の照射を薄くします。
		{ &hazardLights.GetHorizontalMoveSegments(), { 1.00f, 0.82f, 0.10f, 1.0f }, 0.9f, true },
		{ &hazardLights.GetBottomPulseSegments(), { 0.15f, 0.55f, 1.00f, 1.0f }, 3.4f, false },
		{ &hazardLights.GetOrbitSegments(), { 0.20f, 1.00f, 0.35f, 1.0f }, 2.8f, false },
	};
	for (const LaserLighting& source : sources) {
		addSegmentsAsSpotLights(*source.segments, source.color, source.intensity, source.narrowHorizontal);
	}
}

// 球に届く点光源とJSONの通常SpotLightを比較し、Laserの予兆影とは独立した床影を作ります。
StageLighting::ShadowInfluence StageLighting::GetShadowInfluence(const Vector3& playerPosition) const
{
	ShadowInfluence result{};
	float strongest = 0.0f;
	if (pointLight_.intensity > 0.0f && pointLight_.radius > 0.0f) {
		const Vector3 fromLight = Subtract(playerPosition, pointLight_.position);
		const float distance = Length(fromLight);
		const float attenuation = std::pow(std::clamp(1.0f - distance / pointLight_.radius, 0.0f, 1.0f), pointLight_.decay);
		strongest = pointLight_.intensity * attenuation;
		if (distance > 0.0001f) {
			result.direction = Normalize(Subtract(pointLight_.position, playerPosition));
		}
	}
	for (const Engine::Object3d::SpotLight& light : stageSpotLights_) {
		const Vector3 fromLight = Subtract(playerPosition, light.position);
		const float distance = Length(fromLight);
		if (distance <= 0.0001f || distance >= light.distance) {
			continue;
		}
		const float attenuation = std::pow(std::clamp(1.0f - distance / light.distance, 0.0f, 1.0f), light.decay);
		const float cone = std::clamp(
			(Dot(Normalize(fromLight), light.direction) - light.cosAngle) /
			(std::max)(light.cosFalloffStart - light.cosAngle, 0.00001f), 0.0f, 1.0f);
		const float influence = light.intensity * attenuation * cone;
		if (influence > strongest) {
			strongest = influence;
			result.direction = Normalize(Subtract(light.position, playerPosition));
		}
	}
	// Stage1の点光源は開始位置にも届くため、早く最大値へ張り付かないよう近距離側を強調します。
	const float normalized = std::clamp(strongest / 0.30f, 0.0f, 1.0f);
	result.strength = normalized * normalized;
	return result;
}
