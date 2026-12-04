#include "StageHazardLights.h"

// 共通ギミック更新から従来の反射・接触処理へ必要な値を渡します。
void StageHazardLights::UpdateGimmick(const StageGimmickContext& context)
{
	Update(context.deltaTime, context.playerSphere, context.reflectSegments);
}

#include "Camera.h"
#include "DirectXCommon.h"
#include "LaserRenderer.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <utility>

using namespace MyMath;

namespace
{
	// 横Lightは手前で停止し、奥へ移動・停止してから同じ時間で戻ります。
	constexpr float kHorizontalCycleSeconds = 10.0f;
	constexpr float kHorizontalForwardStartSeconds = 3.0f;
	constexpr float kHorizontalForwardEndSeconds = 5.0f;
	constexpr float kHorizontalReturnStartSeconds = 8.0f;
	constexpr float kHorizontalTravelSeconds = 2.0f;
	// 下Lightは周期の先頭で点灯し、次の点灯前に床へ予告を出します。
	constexpr float kBottomCycleSeconds = 15.0f;
	constexpr float kBottomActiveEndSeconds = 5.0f;
	constexpr float kBottomWarningStartSeconds = 12.0f;
	// 軌道Lightは一周期の前半で広がり、後半で閉じます。
	constexpr float kOrbitCycleSeconds = 4.0f;
}

// 種類名を変更せず参照し、格納先の表から同じ追加手順を使います。
bool StageHazardLights::MovingLightPositions::Add(const std::string_view& objectType, const Vector3& position)
{
	using PositionList = std::vector<Vector3> MovingLightPositions::*;
	struct Mapping { std::string_view objectType; PositionList destination; };
	static constexpr std::array<Mapping, 4> kMappings = {{
		{ "CEILING_SWEEP_LIGHT", &MovingLightPositions::ceilingSweep },
		{ "HORIZONTAL_MOVE_LIGHT", &MovingLightPositions::horizontalMove },
		{ "BOTTOM_PULSE_LIGHT", &MovingLightPositions::bottomPulse },
		{ "ORBIT_LIGHT", &MovingLightPositions::orbit },
	}};
	for (const Mapping& mapping : kMappings) {
		if (mapping.objectType == objectType) {
			(this->*mapping.destination).push_back(position);
			return true;
		}
	}
	return false;
}
// 旧形式の既定値を一か所に保ち、Stage読込とEditor変換で同じ順番を使います。
const std::array<StageHazardLights::LegacyLightDefinition, 4>& StageHazardLights::GetLegacyLightDefinitions()
{
	static const std::array<LegacyLightDefinition, 4> definitions = {{
		{ "CEILING_SWEEP_LIGHT", "CeilingSweepLight", { 18.0f, 4.25f, 26.0f } },
		{ "HORIZONTAL_MOVE_LIGHT", "HorizontalMoveLight", { 32.0f, 1.0f, 30.0f } },
		{ "BOTTOM_PULSE_LIGHT", "BottomPulseLight", { 28.0f, -1.98f, 45.0f } },
		{ "ORBIT_LIGHT", "OrbitLight", { 24.0f, 0.0f, 62.0f } },
	}};
	return definitions;
}

// 旧形式に設定がない時は、表にある順に従来のLightを作ります。
StageHazardLights::MovingLightPositions StageHazardLights::MakeLegacyMovingLightPositions()
{
	MovingLightPositions positions{};
	for (const LegacyLightDefinition& definition : GetLegacyLightDefinitions()) {
		positions.Add(definition.type, definition.position);
	}
	return positions;
}
StageHazardLights::StageHazardLights() = default;

StageHazardLights::~StageHazardLights() = default;

// Stageの切替時にも前のStageの固定Lightを持ち越さないよう、一覧を丸ごと差し替えます。
void StageHazardLights::SetStaticLights(std::vector<LaserSegment> lights)
{
	staticLightSources_ = std::move(lights);
}

// 移動範囲と周期は保ち、三本が回る中心だけをStageデータに合わせます。
void StageHazardLights::SetOrbitCenter(const Vector3& center)
{
	orbitCenter_ = center;
	movingLightPositions_.orbit = { { center.x, 0.0f, center.z } };
}

// 設置上限を超えた場合は以前の配置を維持し、描画されない危険Lightを防ぎます。
bool StageHazardLights::SetMovingLightPositions(MovingLightPositions positions)
{
	if (positions.ceilingSweep.size() > kMaximumMovingLightsPerType ||
		positions.horizontalMove.size() > kMaximumMovingLightsPerType ||
		positions.bottomPulse.size() > kMaximumMovingLightsPerType ||
		positions.orbit.size() > kMaximumMovingLightsPerType) {
		return false;
	}
	if (!positions.orbit.empty()) { orbitCenter_ = positions.orbit.front(); }
	movingLightPositions_ = std::move(positions);
	return true;
}

// 各危険LightのRendererを作り、見えない光の判定だけが残らないよう失敗を返します。
bool StageHazardLights::Initialize(Engine::DirectXCommon* directXCommon)
{
	Reset();
	const auto createRenderer = [directXCommon](
		std::unique_ptr<LaserRenderer>& renderer,
		const Vector4& color,
		float beamWidth,
		size_t maximumSegmentCount)
	{
		renderer = std::make_unique<LaserRenderer>();
		if (!renderer->Initialize(directXCommon, maximumSegmentCount)) {
			renderer.reset();
			return false;
		}
		renderer->SetColor(color);
		renderer->SetBeamWidth(beamWidth);
		return true;
	};
	if (!createRenderer(ceilingSweepRenderer_, { 0.95f, 0.20f, 1.00f, 1.0f }, 0.70f, 16) ||
		!createRenderer(horizontalMoveRenderer_, { 1.00f, 0.82f, 0.10f, 1.0f }, 0.68f, 16) ||
		!createRenderer(bottomPulseRenderer_, { 0.15f, 0.55f, 1.00f, 1.0f }, 0.78f, 16) ||
		!createRenderer(bottomPulseWarningRenderer_, { 1.00f, 0.05f, 0.05f, 0.80f }, 2.40f, 4) ||
		!createRenderer(orbitRenderer_, { 0.20f, 1.00f, 0.35f, 1.0f }, 0.74f, 48) ||
		!createRenderer(staticRenderer_, { 0.95f, 0.20f, 1.00f, 1.0f }, 0.70f, 64)) {
		return false;
	}
	return true;
}

// Stage間で前Frameの線分や軌道の経過時間を持ち越さないよう、実行状態だけを初期化します。
void StageHazardLights::Reset()
{
	ceilingSweepSegments_.clear();
	horizontalMoveSegments_.clear();
	bottomPulseSegments_.clear();
	bottomPulseWarningSegments_.clear();
	orbitSegments_.clear();
	staticSegments_.clear();
	time_ = 0.0f;
	isPlayerHit_ = false;
}

// 時刻から4種類の危険Lightを作り、反射・Player接触・軌道Lightの太さまで更新します。
void StageHazardLights::Update(
	float deltaTime,
	const Sphere* playerSphere,
	const ReflectSegments& reflectSegments)
{
	const float safeDeltaTime = (std::max)(deltaTime, 0.0f);
	time_ += safeDeltaTime;
	const auto easeInOutSine = [](float progress)
	{
		const float clampedProgress = std::clamp(progress, 0.0f, 1.0f);
		return -(std::cos(clampedProgress * std::numbers::pi_v<float>) - 1.0f) * 0.5f;
	};
	const auto easeOutSine = [](float progress)
	{
		const float clampedProgress = std::clamp(progress, 0.0f, 1.0f);
		return std::sin(clampedProgress * std::numbers::pi_v<float> * 0.5f);
	};
	const auto easeInSine = [](float progress)
	{
		const float clampedProgress = std::clamp(progress, 0.0f, 1.0f);
		return 1.0f - std::cos(clampedProgress * std::numbers::pi_v<float> * 0.5f);
	};

	// 1. 上の始点を固定し、床へ当たる先端だけを左右へ振るLightです。
	const float ceilingEndOffset = std::sin(time_ * 1.30f) * 5.0f;
	ceilingSweepSegments_.clear();
	for (const Vector3& start : movingLightPositions_.ceilingSweep) {
		ceilingSweepSegments_.push_back({ start, { start.x + ceilingEndOffset, start.y - 8.25f, start.z }, false, 0 });
	}

	// 2. 三秒停止してから奥・手前へ往復する横一直線のLightです。
	const float horizontalCycleTime = std::fmod(time_, kHorizontalCycleSeconds);
	float horizontalMoveProgress = 0.0f;
	if (horizontalCycleTime >= kHorizontalForwardStartSeconds && horizontalCycleTime < kHorizontalForwardEndSeconds) {
		horizontalMoveProgress = easeInOutSine((horizontalCycleTime - kHorizontalForwardStartSeconds) / kHorizontalTravelSeconds);
	} else if (horizontalCycleTime >= kHorizontalForwardEndSeconds && horizontalCycleTime < kHorizontalReturnStartSeconds) {
		horizontalMoveProgress = 1.0f;
	} else if (horizontalCycleTime >= kHorizontalReturnStartSeconds) {
		horizontalMoveProgress = 1.0f - easeInOutSine((horizontalCycleTime - kHorizontalReturnStartSeconds) / kHorizontalTravelSeconds);
	}
	horizontalMoveSegments_.clear();
	for (const Vector3& nearStart : movingLightPositions_.horizontalMove) {
		const Vector3 farStart{ nearStart.x, nearStart.y, nearStart.z + 25.0f };
		const Vector3 start = Lerp(nearStart, farStart, horizontalMoveProgress);
		horizontalMoveSegments_.push_back({ start, { start.x - 14.0f, start.y, start.z }, false, 0 });
	}

	// 3. 下から出るLightは五秒表示・十秒停止、出現三秒前だけ床を赤く予告します。
	const float bottomPulseCycleTime = std::fmod(time_, kBottomCycleSeconds);
	const bool isBottomPulseActive = bottomPulseCycleTime < kBottomActiveEndSeconds;
	const bool isBottomPulseWarning = bottomPulseCycleTime >= kBottomWarningStartSeconds;
	bottomPulseSegments_.clear();
	bottomPulseWarningSegments_.clear();
	for (const Vector3& position : movingLightPositions_.bottomPulse) {
		if (isBottomPulseActive) {
			bottomPulseSegments_.push_back({ position, { position.x, position.y + 6.48f, position.z }, false, 0 });
		}
		if (isBottomPulseWarning) {
			bottomPulseWarningSegments_.push_back({
				{ position.x - 1.40f, position.y + 0.02f, position.z },
				{ position.x + 1.40f, position.y + 0.02f, position.z },
				false,
				0,
			});
		}
	}

	// 4. 三本の上向きLightを回転しながら広げたり閉じたりさせます。
	const float orbitCycleProgress = std::fmod(time_, kOrbitCycleSeconds) / kOrbitCycleSeconds;
	const bool isOrbitClosing = orbitCycleProgress >= 0.5f;
	const float orbitRadiusProgress = isOrbitClosing
		? 1.0f - easeInSine((orbitCycleProgress - 0.5f) * 2.0f)
		: easeOutSine(orbitCycleProgress * 2.0f);
	const float orbitRadius = 1.20f + (5.00f - 1.20f) * orbitRadiusProgress;
	if (orbitRenderer_) {
		orbitRenderer_->SetBeamWidth(
			isOrbitClosing ? 0.38f + (0.74f - 0.38f) * orbitRadiusProgress : 0.74f);
	}
	orbitSegments_.clear();
	const float orbitBaseAngle = time_ * 1.80f;
	for (const Vector3& center : movingLightPositions_.orbit) {
		for (int lightIndex = 0; lightIndex < 3; ++lightIndex) {
			const float angle = orbitBaseAngle + std::numbers::pi_v<float> * 2.0f * static_cast<float>(lightIndex) / 3.0f;
			const Vector3 position{
				center.x + std::cos(angle) * orbitRadius,
				center.y + 4.50f,
				center.z + std::sin(angle) * orbitRadius,
			};
			orbitSegments_.push_back({ position, { position.x, center.y - 4.00f, position.z }, false, 0 });
		}
	}

	// JSON由来の固定Lightも、動くLightと同じ反射処理と接触判定を通します。
	staticSegments_ = staticLightSources_;
	if (reflectSegments) {
		ceilingSweepSegments_ = reflectSegments(ceilingSweepSegments_);
		horizontalMoveSegments_ = reflectSegments(horizontalMoveSegments_);
		bottomPulseSegments_ = reflectSegments(bottomPulseSegments_);
		orbitSegments_ = reflectSegments(orbitSegments_);
		staticSegments_ = reflectSegments(staticSegments_);
	}

	// 反射後を含む有効な危険Lightだけ、Playerの球Colliderと接触判定します。
	isPlayerHit_ = false;
	if (!playerSphere) {
		return;
	}
	// Switchと同じ接触判定を使い、対象のLightと判定順を一致させます。
	isPlayerHit_ = IsHitSphere(*playerSphere);
}

// 固定鏡がないStageでは旧来のStage1専用Lightを出さず、JSONで設置した光だけを更新します。
void StageHazardLights::UpdateStaticOnly(const Sphere* playerSphere, const ReflectSegments& reflectSegments)
{
	ceilingSweepSegments_.clear();
	horizontalMoveSegments_.clear();
	bottomPulseSegments_.clear();
	bottomPulseWarningSegments_.clear();
	orbitSegments_.clear();
	staticSegments_ = reflectSegments ? reflectSegments(staticLightSources_) : staticLightSources_;
	isPlayerHit_ = playerSphere && Laser::IsAnySegmentHitSphere(staticSegments_, *playerSphere, kCollisionPadding);
}
// 見えている危険Lightだけを対象とし、出現前の予告線でスイッチを動かしません。
bool StageHazardLights::IsHitSphere(const Sphere& sphere) const
{
	return Laser::IsAnySegmentHitSphere(ceilingSweepSegments_, sphere, kCollisionPadding) ||
		Laser::IsAnySegmentHitSphere(horizontalMoveSegments_, sphere, kCollisionPadding) ||
		Laser::IsAnySegmentHitSphere(bottomPulseSegments_, sphere, kCollisionPadding) ||
		Laser::IsAnySegmentHitSphere(orbitSegments_, sphere, kCollisionPadding) ||
		Laser::IsAnySegmentHitSphere(staticSegments_, sphere, kCollisionPadding);
}

// 全危険Lightを同じCameraへ描画し、通常画面とMirror反射画面で同じ見た目にします。
void StageHazardLights::Draw(const Engine::Camera& camera) const
{
	// Rendererと線分の組を従来の描画順に並べ、同じ描画手順を適用します。
	struct DrawSource { LaserRenderer* renderer; const std::vector<LaserSegment>* segments; };
	const DrawSource sources[] = {
		{ ceilingSweepRenderer_.get(), &ceilingSweepSegments_ },
		{ horizontalMoveRenderer_.get(), &horizontalMoveSegments_ },
		{ bottomPulseRenderer_.get(), &bottomPulseSegments_ },
		{ bottomPulseWarningRenderer_.get(), &bottomPulseWarningSegments_ },
		{ orbitRenderer_.get(), &orbitSegments_ },
		{ staticRenderer_.get(), &staticSegments_ },
	};
	for (const DrawSource& source : sources) {
		if (source.renderer) { source.renderer->Draw(*source.segments, camera); }
	}
}
