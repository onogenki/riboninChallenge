#include "StageHazardLights.h"

// 共通ギミック更新から従来の反射・接触処理へ必要な値を渡します。
void StageHazardLights::UpdateGimmick(const StageGimmickContext& context)
{
	Update(context.deltaTime, context.playerSphere, context.reflectSegments);
}

#include "Camera.h"
#include "Collision.h"
#include "DirectXCommon.h"
#include "LaserRenderer.h"
#include "Object3d.h"
#include "Object3dCommon.h"
#include "Object3dFactory.h"
#include "Object3dRenderContext.h"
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
	staticSlowStates_.assign(staticLightSources_.size(), {});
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
	// 編集で順序が変わっても、同じ位置の光源には元の時計と減速を引き継ぎます。
	const std::vector<Vector3>* oldLists[] = { &movingLightPositions_.ceilingSweep, &movingLightPositions_.horizontalMove,
		&movingLightPositions_.bottomPulse, &movingLightPositions_.orbit };
	const std::vector<Vector3>* newLists[] = { &positions.ceilingSweep, &positions.horizontalMove,
		&positions.bottomPulse, &positions.orbit };
	auto updatedStates = movingSlowStates_;
	for (size_t type = 0; type < std::size(oldLists); ++type) {
		std::array<bool, kMaximumMovingLightsPerType> used{};
		for (size_t i = 0; i < kMaximumMovingLightsPerType; ++i) {
			updatedStates[type][i] = {};
			updatedStates[type][i].phase = time_;
			if (i >= newLists[type]->size()) { continue; }
			for (size_t j = 0; j < oldLists[type]->size(); ++j) {
				const Vector3& before = (*oldLists[type])[j];
				const Vector3& after = (*newLists[type])[i];
				if (!used[j] && before.x == after.x && before.y == after.y && before.z == after.z) {
					updatedStates[type][i] = movingSlowStates_[type][j];
					used[j] = true;
					break;
				}
			}
		}
	}
	movingSlowStates_ = updatedStates;
	if (!positions.orbit.empty()) { orbitCenter_ = positions.orbit.front(); }
	movingLightPositions_ = std::move(positions);
	return true;
}

// 各危険LightのRendererを作り、見えない光の判定だけが残らないよう失敗を返します。
bool StageHazardLights::Initialize(Engine::DirectXCommon* directXCommon, Engine::Object3dCommon* object3dCommon)
{
	Reset();
	// 同じModelを共有しながら個別位置で描けるObjectを用意し、失敗時は開始しません。
	for (auto& model : horizontalSourceModels_) {
		model = std::make_unique<Engine::Object3d>();
		if (!Engine::Object3dFactory::InitializeObject(*model, object3dCommon, "Light/moveLight.obj")) {
			return false;
		}
	}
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
	// 危険Lightの発射側を太く先端を細くし、どの向きへ進む光か見分けやすくします。
	// 赤い予告線は発射中の光ではないため、従来の幅を保ちます。
	// 先端が急に細く見えないよう、根元から先端までの幅の変化を緩やかにします。
	ceilingSweepRenderer_->SetEndWidthRatio(0.65f);
	horizontalMoveRenderer_->SetEndWidthRatio(0.65f);
	// 発射元のモデルの外側へ、控えめな白いにじみを重ねます。
	horizontalMoveRenderer_->SetSourceMarkerEnabled(true);

	bottomPulseRenderer_->SetEndWidthRatio(0.65f);
	orbitRenderer_->SetEndWidthRatio(0.65f);
	staticRenderer_->SetEndWidthRatio(0.65f);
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
	for (auto& trails : surfaceTrails_) { trails.clear(); }
	for (auto& tracks : surfaceImpactTracks_) { tracks.clear(); }
	time_ = 0.0f;
	movingSlowStates_ = {};
	staticSlowStates_.assign(staticLightSources_.size(), {});
	hasSlowPlayerPosition_ = false;
	isPlayerHit_ = false;
}

// Playerと発射元の距離を使い、遠くの光源へ減速が残らないようにします。
bool StageHazardLights::IsSourceWithinSlowRange(const SourceSlowState& state) const
{
	if (!hasSlowPlayerPosition_ || !state.hasSourcePosition) { return true; }
	const Vector3 offset = Subtract(state.sourcePosition, slowPlayerPosition_);
	return Dot(offset, offset) <= kSlowMaxSourceDistance * kSlowMaxSourceDistance;
}

// 前フレームの減速状態で光源の時計を進め、接触が切れた後は元の速さへ戻します。
void StageHazardLights::AdvanceSourceSlow(SourceSlowState& state, float deltaTime)
{
	const float dt = (std::max)(deltaTime, 0.0f);
	// 範囲外では位相を戻さず、速さと色だけを通常へ戻します。
	if (dt > 0.0f && !IsSourceWithinSlowRange(state)) { state.holdRemaining = 0.0f; state.amount = 0.0f; }
	const float recoveryTime = (std::max)(0.0f, dt - state.holdRemaining);
	state.holdRemaining = (std::max)(0.0f, state.holdRemaining - dt);
	if (recoveryTime > 0.0f) {
		state.amount = (std::max)(0.0f, state.amount - recoveryTime / kSlowRecoverySeconds);
	}
	state.phase += dt * (1.0f - (1.0f - kSlowSpeedRate) * state.amount);
}

// 横持ち鏡への接触を光源単位で記録し、反射後も同じ色の変化を使います。
void StageHazardLights::ApplySourceSlow(std::vector<LaserSegment>& segments, SourceSlowState* states, size_t count, float deltaTime)
{
	if (deltaTime > 0.0f) {
		// 発射元がこのフレームに範囲外へ出た場合も、色と速さをすぐ戻します。
		for (size_t i = 0; i < count; ++i) {
			if (!IsSourceWithinSlowRange(states[i])) { states[i].holdRemaining = 0.0f; states[i].amount = 0.0f; }
		}
		for (const LaserSegment& segment : segments) {
			if (segment.horizontalMirrorImpact && segment.sourceIndex < count && IsSourceWithinSlowRange(states[segment.sourceIndex])) {
				states[segment.sourceIndex].holdRemaining = kSlowHoldSeconds;
				states[segment.sourceIndex].amount = 1.0f;
			}
		}
		// 減速そのものは即時、色と風はゆっくり現れ、解除時は自然に消します。
		for (size_t i = 0; i < count; ++i) {
			const float target = states[i].amount;
			const float step = deltaTime / (target > states[i].visualAmount ? 0.5f : 0.25f);
			states[i].visualAmount += std::clamp(target - states[i].visualAmount, -step, step);
		}
	}
	for (LaserSegment& segment : segments) {
		segment.slowAmount = segment.sourceIndex < count ? states[segment.sourceIndex].amount : 0.0f;
		segment.slowVisualAmount = segment.sourceIndex < count ? states[segment.sourceIndex].visualAmount : 0.0f;
	}
}

// 照射位置が動いた時だけ通過位置を記録し、目印を出さず1.2秒で消します。
void StageHazardLights::UpdateSurfaceTrails(float deltaTime)
{
	const float dt = (std::max)(0.0f, deltaTime);
	if (dt <= 0.0f) { return; }
	const std::vector<LaserSegment>* groups[]{ &ceilingSweepSegments_, &horizontalMoveSegments_,
		&bottomPulseSegments_, &orbitSegments_, &staticSegments_ };
	for (size_t index = 0; index < surfaceTrails_.size(); ++index) {
		auto& trails = surfaceTrails_[index];
		auto& tracks = surfaceImpactTracks_[index];
		for (auto& trail : trails) { trail.age += dt; }
		trails.erase(std::remove_if(trails.begin(), trails.end(),
			[](const LaserSurfaceTrail& trail) { return trail.age >= 1.2f; }), trails.end());
		for (auto& track : tracks) { track.seen = false; }
		for (size_t segmentIndex = 0; segmentIndex < groups[index]->size(); ++segmentIndex) {
			const LaserSegment& segment = (*groups[index])[segmentIndex];
			if (!segment.isReflected || !segment.hasSurfaceImpact || Length(segment.surfaceImpactNormal) < 0.0001f) { continue; }
			auto found = std::find_if(tracks.begin(), tracks.end(), [&](const SurfaceImpactTrack& track) {
				return track.segmentIndex == segmentIndex && track.sourceIndex == segment.sourceIndex;
			});
			if (found == tracks.end()) {
				tracks.push_back({ segmentIndex, segment.sourceIndex, segment.surfaceImpactPosition, segment.surfaceImpactNormal, true, segment.horizontalReflection });
				continue;
			}
			found->seen = true;
			const float distance = Length(Subtract(found->position, segment.surfaceImpactPosition));
			if (distance < 0.15f) { continue; }
			// 突然別の面に移った時は結ばず、同じ面を通った元の位置だけを残します。
			if (distance <= 2.0f && Dot(found->normal, segment.surfaceImpactNormal) > 0.9f) {
				if (trails.size() >= 48) { trails.erase(trails.begin()); }
				trails.push_back({ found->position, found->normal, 0.0f, found->horizontalReflection });
			}
			found->position = segment.surfaceImpactPosition;
			found->horizontalReflection = segment.horizontalReflection;
			found->normal = segment.surfaceImpactNormal;
		}
		// 横鏡の光が消えた時も最後の照射位置を残し、0.3秒後から薄くします。
		for (const SurfaceImpactTrack& track : tracks) {
			if (!track.seen && track.horizontalReflection) {
				if (trails.size() >= 48) { trails.erase(trails.begin()); }
				trails.push_back({ track.position, track.normal, 0.0f, true });
			}
		}
		// 接触が途切れた線分の基準点を消し、別の場所で再開しても長い跡を作りません。
		tracks.erase(std::remove_if(tracks.begin(), tracks.end(),
			[](const SurfaceImpactTrack& track) { return !track.seen; }), tracks.end());
	}
}
// 光源ごとの時計で危険Lightを作り、鏡との接触後に減速状態とPlayer接触を更新します。
void StageHazardLights::Update(float deltaTime, const Sphere* playerSphere, const ReflectSegments& reflectSegments)
{
	const float dt = (std::max)(deltaTime, 0.0f);
	time_ += dt;
	// 三本組は個々の先端ではなく、共通の光源中心との距離を使います。
	const auto setSourcePosition = [](SourceSlowState& state, const Vector3& position) {
		state.sourcePosition = position;
		state.hasSourcePosition = true;
	};
	for (size_t i = 0; i < movingLightPositions_.ceilingSweep.size(); ++i) { setSourcePosition(movingSlowStates_[0][i], movingLightPositions_.ceilingSweep[i]); }
	for (size_t i = 0; i < movingLightPositions_.horizontalMove.size(); ++i) {
		if (!movingSlowStates_[1][i].hasSourcePosition) { setSourcePosition(movingSlowStates_[1][i], movingLightPositions_.horizontalMove[i]); }
	}
	for (size_t i = 0; i < movingLightPositions_.bottomPulse.size(); ++i) { setSourcePosition(movingSlowStates_[2][i], movingLightPositions_.bottomPulse[i]); }
	for (size_t i = 0; i < movingLightPositions_.orbit.size(); ++i) {
		const Vector3& center = movingLightPositions_.orbit[i];
		setSourcePosition(movingSlowStates_[3][i], { center.x, center.y + 4.50f, center.z });
	}
	for (size_t i = 0; i < staticSlowStates_.size() && i < staticLightSources_.size(); ++i) { setSourcePosition(staticSlowStates_[i], staticLightSources_[i].start); }
	for (auto& type : movingSlowStates_) {
		for (SourceSlowState& state : type) { AdvanceSourceSlow(state, dt); }
	}
	for (SourceSlowState& state : staticSlowStates_) { AdvanceSourceSlow(state, dt); }
	// 減速中の流れる光を、種類の異なるLightでも同じ時間で動かします。
	LaserRenderer* timedRenderers[] = { ceilingSweepRenderer_.get(), horizontalMoveRenderer_.get(),
		bottomPulseRenderer_.get(), orbitRenderer_.get(), staticRenderer_.get() };
	for (LaserRenderer* renderer : timedRenderers) { if (renderer) { renderer->SetSourceMarkerTime(time_); } }
	const auto easeInOutSine = [](float progress) {
		const float t = std::clamp(progress, 0.0f, 1.0f);
		return -(std::cos(t * std::numbers::pi_v<float>) - 1.0f) * 0.5f;
	};
	const auto easeOutSine = [](float progress) {
		return std::sin(std::clamp(progress, 0.0f, 1.0f) * std::numbers::pi_v<float> * 0.5f);
	};
	const auto easeInSine = [](float progress) {
		return 1.0f - std::cos(std::clamp(progress, 0.0f, 1.0f) * std::numbers::pi_v<float> * 0.5f);
	};
	ceilingSweepSegments_.clear();
	for (size_t i = 0; i < movingLightPositions_.ceilingSweep.size(); ++i) {
		const Vector3& start = movingLightPositions_.ceilingSweep[i];
		const SourceSlowState& state = movingSlowStates_[0][i];
		const float offset = std::sin(state.phase * 1.30f) * 5.0f;
		ceilingSweepSegments_.push_back({ start, { start.x + offset, start.y - 8.25f, start.z }, false, 0 });
		ceilingSweepSegments_.back().sourceIndex = i;
		ceilingSweepSegments_.back().slowAmount = state.amount;
	}
	horizontalMoveSegments_.clear();
	for (size_t i = 0; i < movingLightPositions_.horizontalMove.size(); ++i) {
		const Vector3& nearStart = movingLightPositions_.horizontalMove[i];
		const SourceSlowState& state = movingSlowStates_[1][i];
		const float cycle = std::fmod(state.phase, kHorizontalCycleSeconds);
		float progress = 0.0f;
		if (cycle >= kHorizontalForwardStartSeconds && cycle < kHorizontalForwardEndSeconds) {
			progress = easeInOutSine((cycle - kHorizontalForwardStartSeconds) / kHorizontalTravelSeconds);
		} else if (cycle >= kHorizontalForwardEndSeconds && cycle < kHorizontalReturnStartSeconds) {
			progress = 1.0f;
		} else if (cycle >= kHorizontalReturnStartSeconds) {
			progress = 1.0f - easeInOutSine((cycle - kHorizontalReturnStartSeconds) / kHorizontalTravelSeconds);
		}
		const Vector3 farStart{ nearStart.x, nearStart.y, nearStart.z + 25.0f };
		const Vector3 start = Lerp(nearStart, farStart, progress);
		setSourcePosition(movingSlowStates_[1][i], start);
		horizontalMoveSegments_.push_back({ start, { start.x - 14.0f, start.y, start.z }, false, 0 });
		horizontalMoveSegments_.back().sourceIndex = i;
		horizontalMoveSegments_.back().slowAmount = state.amount;
	}
	bottomPulseSegments_.clear();
	bottomPulseWarningSegments_.clear();
	for (size_t i = 0; i < movingLightPositions_.bottomPulse.size(); ++i) {
		const Vector3& position = movingLightPositions_.bottomPulse[i];
		const SourceSlowState& state = movingSlowStates_[2][i];
		const float cycle = std::fmod(state.phase, kBottomCycleSeconds);
		if (cycle < kBottomActiveEndSeconds) {
			bottomPulseSegments_.push_back({ position, { position.x, position.y + 6.48f, position.z }, false, 0 });
			bottomPulseSegments_.back().sourceIndex = i;
			bottomPulseSegments_.back().slowAmount = state.amount;
		}
		if (cycle >= kBottomWarningStartSeconds) {
			bottomPulseWarningSegments_.push_back({ { position.x - 1.40f, position.y + 0.02f, position.z },
				{ position.x + 1.40f, position.y + 0.02f, position.z }, false, 0 });
			bottomPulseWarningSegments_.back().sourceIndex = i;
		}
	}
	orbitSegments_.clear();
	for (size_t i = 0; i < movingLightPositions_.orbit.size(); ++i) {
		const Vector3& center = movingLightPositions_.orbit[i];
		const SourceSlowState& state = movingSlowStates_[3][i];
		const float cycle = std::fmod(state.phase, kOrbitCycleSeconds) / kOrbitCycleSeconds;
		const bool closing = cycle >= 0.5f;
		const float progress = closing ? 1.0f - easeInSine((cycle - 0.5f) * 2.0f) : easeOutSine(cycle * 2.0f);
		const float radius = 1.20f + (5.00f - 1.20f) * progress;
		const float widthScale = closing ? (0.38f + (0.74f - 0.38f) * progress) / 0.74f : 1.0f;
		for (int lightIndex = 0; lightIndex < 3; ++lightIndex) {
			const float angle = state.phase * 1.80f + std::numbers::pi_v<float> * 2.0f * static_cast<float>(lightIndex) / 3.0f;
			const Vector3 position{ center.x + std::cos(angle) * radius, center.y + 4.50f, center.z + std::sin(angle) * radius };
			orbitSegments_.push_back({ position, { position.x, center.y - 4.00f, position.z }, false, 0 });
			orbitSegments_.back().sourceIndex = i;
			orbitSegments_.back().slowAmount = state.amount;
			orbitSegments_.back().widthScale = widthScale;
		}
	}
	staticSegments_ = staticLightSources_;
	for (size_t i = 0; i < staticSegments_.size(); ++i) {
		staticSegments_[i].sourceIndex = i;
		staticSegments_[i].slowAmount = i < staticSlowStates_.size() ? staticSlowStates_[i].amount : 0.0f;
	}
	if (reflectSegments) {
		ceilingSweepSegments_ = reflectSegments(ceilingSweepSegments_);
		horizontalMoveSegments_ = reflectSegments(horizontalMoveSegments_);
		bottomPulseSegments_ = reflectSegments(bottomPulseSegments_);
		orbitSegments_ = reflectSegments(orbitSegments_);
		staticSegments_ = reflectSegments(staticSegments_);
	}
	ApplySourceSlow(ceilingSweepSegments_, movingSlowStates_[0].data(), movingSlowStates_[0].size(), dt);
	ApplySourceSlow(horizontalMoveSegments_, movingSlowStates_[1].data(), movingSlowStates_[1].size(), dt);
	ApplySourceSlow(bottomPulseSegments_, movingSlowStates_[2].data(), movingSlowStates_[2].size(), dt);
	ApplySourceSlow(orbitSegments_, movingSlowStates_[3].data(), movingSlowStates_[3].size(), dt);
	ApplySourceSlow(staticSegments_, staticSlowStates_.data(), staticSlowStates_.size(), dt);
	UpdateSurfaceTrails(dt);
	isPlayerHit_ = playerSphere && IsHitSphere(*playerSphere);
}

// 固定Lightも接触時に色を変え、時間を進めないEdit Viewでは減速状態を変更しません。
void StageHazardLights::UpdateStaticOnly(const Sphere* playerSphere, const ReflectSegments& reflectSegments, float deltaTime)
{
	// 固定LightだけのStageでも流れる表示の時間を進めます。
	time_ += (std::max)(deltaTime, 0.0f);
	if (staticRenderer_) { staticRenderer_->SetSourceMarkerTime(time_); }
	ceilingSweepSegments_.clear();
	horizontalMoveSegments_.clear();
	bottomPulseSegments_.clear();
	bottomPulseWarningSegments_.clear();
	orbitSegments_.clear();
	for (size_t i = 0; i < staticSlowStates_.size() && i < staticLightSources_.size(); ++i) {
		staticSlowStates_[i].sourcePosition = staticLightSources_[i].start;
		staticSlowStates_[i].hasSourcePosition = true;
		AdvanceSourceSlow(staticSlowStates_[i], deltaTime);
	}
	staticSegments_ = staticLightSources_;
	for (size_t i = 0; i < staticSegments_.size(); ++i) {
		staticSegments_[i].sourceIndex = i;
		staticSegments_[i].slowAmount = i < staticSlowStates_.size() ? staticSlowStates_[i].amount : 0.0f;
	}
	if (reflectSegments) { staticSegments_ = reflectSegments(staticSegments_); }
	ApplySourceSlow(staticSegments_, staticSlowStates_.data(), staticSlowStates_.size(), deltaTime);
	UpdateSurfaceTrails(deltaTime);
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


// 反射後の光線とPlayerの接触点から中心へ向かい、置かれた鏡が間にある場合だけ遮ります。
bool StageHazardLights::IsPlayerHitThroughPlacedMirrors(
	const Sphere& sphere, const std::vector<const Mirror*>& mirrors) const
{
	if (!isPlayerHit_) { return false; }
	const std::vector<LaserSegment>* sources[] = {
		&ceilingSweepSegments_, &horizontalMoveSegments_, &bottomPulseSegments_,
		&orbitSegments_, &staticSegments_,
	};
	for (const auto* segments : sources) {
		for (const LaserSegment& segment : *segments) {
			const Collision::SegmentHit hit = Collision::SegmentSphere(
				segment.start, segment.end, sphere, kCollisionPadding);
			if (!hit.isHit) { continue; }
			const Vector3 beam = Subtract(segment.end, segment.start);
			const float beamLength = Length(beam);
			if (beamLength <= 0.0001f) { return true; }
			// 接触点が鏡面ちょうどでも遮蔽を確認できるよう、光線の元側へ僅かに戻します。
			const Vector3 contact = Lerp(segment.start, segment.end, hit.t);
			const Vector3 origin = Subtract(contact, Multiply(0.005f, Normalize(beam)));
			const Vector3 toCenter = Subtract(sphere.center, origin);
			const float distance = Length(toCenter);
			bool blocked = false;
			if (distance > 0.0001f) {
				for (const Mirror* mirror : mirrors) {
					if (mirror && mirror->IntersectRay(origin, toCenter, distance).isHit) {
						blocked = true;
						break;
					}
				}
			}
			// 別のLightや鏡の横を通ったLightは、従来通りPlayerに当てます。
			if (!blocked) { return true; }
		}
	}
	return false;
}

// 反射後の線分から各発射元を拾い、反射点にはモデルを置きません。
void StageHazardLights::PrepareSourceModels(const Object3dRenderContext& context, float scale)
{
	activeHorizontalSourceModels_ = 0;
	if (horizontalMoveRenderer_) { horizontalMoveRenderer_->SetSourceMarkerScale(std::clamp(scale, 0.1f, 10.0f)); }
	for (size_t index = 0; index < horizontalMoveSegments_.size(); ++index) {
		const LaserSegment& segment = horizontalMoveSegments_[index];
		const bool reflected = index > 0 && horizontalMoveSegments_[index - 1].hitMirror &&
			Length(Subtract(segment.start, horizontalMoveSegments_[index - 1].end)) <= 0.02f;
		if (reflected || activeHorizontalSourceModels_ >= horizontalSourceModels_.size()) { continue; }
		auto& model = horizontalSourceModels_[activeHorizontalSourceModels_++];
		if (!model) { --activeHorizontalSourceModels_; continue; }
		const float safeScale = std::clamp(scale, 0.1f, 10.0f);
		model->SetScale({ safeScale, safeScale, safeScale });
		model->SetTranslate(segment.start);
		// 以前の反射設定が共有Modelに残っても、球体本来の色で描きます。
		model->SetEnvironmentCoefficient(0.0f);
		model->SetSpecularGlow(1.0f, 0.0f);
		context.UpdateObject(*model);
	}
}

// 発射元モデルは通常描画と鏡内でCameraを切り替え、同じ位置を描きます。
void StageHazardLights::DrawSourceModels(Engine::Camera& camera) const
{
	for (size_t index = 0; index < activeHorizontalSourceModels_; ++index) {
		horizontalSourceModels_[index]->UpdateCameraForDraw(&camera);
		horizontalSourceModels_[index]->Draw();
	}
}
// 全危険Lightを同じCameraへ描画し、通常画面とMirror反射画面で同じ見た目にします。
void StageHazardLights::Draw(const Engine::Camera& camera, const std::vector<MyMath::OBB>* guideFloors) const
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
		if (source.renderer) {
			source.renderer->Draw(*source.segments, camera);
			// 予告線は攻撃ではないため、接触や先端の火花を描きません。
			if (source.renderer != bottomPulseWarningRenderer_.get()) { source.renderer->DrawEndEffects(*source.segments, camera); }
			// Game Viewの床だけに重ね、未所持の鏡や予告Lightには出しません。
			if (guideFloors) { source.renderer->DrawFloorGuide(*source.segments, *guideFloors, camera); }
		}
	}
	// 光色ごとのRendererを使い、同じ履歴を通常Cameraと反射Cameraへ描きます。
	LaserRenderer* trailRenderers[]{ ceilingSweepRenderer_.get(), horizontalMoveRenderer_.get(),
		bottomPulseRenderer_.get(), orbitRenderer_.get(), staticRenderer_.get() };
	for (size_t index = 0; index < surfaceTrails_.size(); ++index) {
		if (!trailRenderers[index]) { continue; }
		// 横鏡の現在の着地点を先に描き、動かして離れた場所は履歴で消します。
		std::vector<LaserSurfaceTrail> visible;
		const std::vector<LaserSegment>* groups[]{ &ceilingSweepSegments_, &horizontalMoveSegments_,
			&bottomPulseSegments_, &orbitSegments_, &staticSegments_ };
		for (const LaserSegment& segment : *groups[index]) {
			if (segment.horizontalReflection && segment.hasSurfaceImpact) {
				visible.push_back({ segment.surfaceImpactPosition, segment.surfaceImpactNormal, 0.0f, true });
			}
		}
		visible.insert(visible.end(), surfaceTrails_[index].begin(), surfaceTrails_[index].end());
		trailRenderers[index]->DrawSurfaceTrails(visible, camera);
	}
}

// 更新済みの危険Lightが近い位置と接触点を各Lightの色で描き、予告だけの線には表示しません。
void StageHazardLights::DrawMirrorImpacts(
	const Engine::Camera& camera, const Mirror& mirror, const Vector3& playerPosition, int mirrorSlot) const
{
	struct DrawSource { LaserRenderer* renderer; const std::vector<LaserSegment>* segments; };
	const DrawSource sources[] = {
		{ ceilingSweepRenderer_.get(), &ceilingSweepSegments_ },
		{ horizontalMoveRenderer_.get(), &horizontalMoveSegments_ },
		{ bottomPulseRenderer_.get(), &bottomPulseSegments_ },
		{ orbitRenderer_.get(), &orbitSegments_ },
		{ staticRenderer_.get(), &staticSegments_ },
	};
	for (const DrawSource& source : sources) {
		if (source.renderer) { source.renderer->DrawMirrorImpacts(*source.segments, mirror, playerPosition, mirrorSlot, camera); }
	}
}
