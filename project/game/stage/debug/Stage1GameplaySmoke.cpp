#include "Stage1GameplaySmoke.h"

#include "Camera.h"
#include "CameraController.h"
#include "CameraManager.h"
#include "CarryableMirror.h"
#include "Collider.h"
#include "Collision.h"
#include "EnemyManager.h"
#include "FixedMirror.h"
#include "Laser.h"
#include "LaserRenderer.h"
#include "Object3d.h"
#include "Object3dFactory.h"
#include "Object3dRenderContext.h"
#include "Player.h"
#include "StageCollisionWorld.h"
#include "StageHazardLights.h"
#include "StageLightDeath.h"
#include "StageLightPuzzle.h"
#include "StageLighting.h"
#include "StageLightWarning.h"
#include "StagePauseOverlay.h"
#include "../../StageProgress.h"
#include "Sprite.h"
#include "StageMapRepository.h"
#include "StageMapObjectIndex.h"
#include "StageMapRuntime.h"
#include "StageMirrorFactory.h"
#include "editor/StageLevelEditor.h"
#include "editor/StageEditViewport.h"
#include "editor/StageEditor.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <string>
#include <string_view>
#include <fstream>
#include <filesystem>
#include <numbers>
#include <utility>
#include <windows.h>

// 数学関数と判定形状は、この実装ファイル内だけで短い名前を使います。
// ヘッダへusing namespaceを置かないため、ほかのクラスへ名前空間の影響は漏れません。
using namespace MyMath;

// 本編からは変更できないRuntimeの中間状態を、異常系の試験でだけ作ります。
class StageMapRuntimeSmokeAccess
{
public:
	static void Add(StageMapRuntime& runtime, StageMapRuntime::RuntimeObject object)
	{
		runtime.objects_.push_back(std::move(object));
	}
	static void SetColliderFlags(StageMapRuntime& runtime, bool enabled, bool trigger)
	{
		runtime.objects_.front().collider.SetEnabled(enabled);
		runtime.objects_.front().collider.SetTrigger(trigger);
	}
	static void Rename(StageMapRuntime& runtime, const std::string& name)
	{
		runtime.objects_.front().sourceName = name;
	}
};

namespace
{
	// 縦の鏡と鏡床で、鏡の手前だけが反射Cameraの描画範囲に入ることを確認します。
	bool CheckReflectionClipPlane()
	{
		const auto check = [](const Vector3& cameraPosition, const Vector3& rotation,
			const Vector3& normal, const Vector3& visible, const Vector3& hidden) {
			Engine::Camera camera;
			camera.SetTranslate(cameraPosition);
			camera.SetRotate(rotation);
			camera.SetFovY(0.6f);
			camera.Update();
			if (!camera.SetObliqueNearPlane({}, normal)) { return false; }
			const auto& matrix = camera.GetViewProjectionMatrix();
			const auto depth = [&matrix](const Vector3& point) {
				return point.x * matrix.m[0][2] + point.y * matrix.m[1][2] +
					point.z * matrix.m[2][2] + matrix.m[3][2];
			};
			return depth(visible) > 0.0f && depth(hidden) < 0.0f;
		};
		return check({ 0.0f, 0.0f, -5.0f }, {}, { 0.0f, 0.0f, 1.0f },
			{ 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, -1.0f }) &&
			check({ 0.0f, -5.0f, 0.0f }, { -1.2f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f },
				{ 0.0f, 1.0f, 1.0f }, { 0.0f, -1.0f, 1.0f }) &&
			check({ 5.0f, 0.0f, 0.0f }, { 0.0f, -1.57079633f, 0.0f }, { -1.0f, 0.0f, 0.0f },
				{ -1.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f });
	}

	// 画面内・画面端・画面外・Cameraの後方で、鏡の更新対象を判定します。
	bool CheckMirrorVisibility()
	{
		Engine::Camera camera;
		camera.SetFovY(0.6f);
		camera.Update();
		FixedMirror mirror;
		mirror.SetSurface({ 0.0f, 0.0f, 5.0f }, 0.0f, 2.0f, 2.0f);
		const bool inside = mirror.IsPotentiallyVisible(camera);
		const float screenEdge = 5.0f / camera.GetProjectionMatrix().m[0][0];
		mirror.SetSurface({ screenEdge + 0.5f, 0.0f, 5.0f }, 0.0f, 2.0f, 2.0f);
		const bool partial = mirror.IsPotentiallyVisible(camera);
		mirror.SetSurface({ screenEdge + 10.0f, 0.0f, 5.0f }, 0.0f, 2.0f, 2.0f);
		const bool outside = !mirror.IsPotentiallyVisible(camera);
		mirror.SetSurface({ 0.0f, 0.0f, -5.0f }, 0.0f, 2.0f, 2.0f);
		return inside && partial && outside && !mirror.IsPotentiallyVisible(camera);
	}

	// 共通ギミック経由でも、同じフレームのLightがSwitchへ届き初期化できるか確認します。
	bool CheckGimmickDispatch()
	{
		StageHazardLights lights;
		lights.SetStaticLights({ { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 5.0f }, false, 0 } });
		StageLightPuzzle puzzle;
		StageLightPuzzle::Settings settings = puzzle.GetSettings();
		settings.chargeSwitchPosition = { 0.0f, 0.0f, 2.0f };
		settings.doorSwitchPosition = { 0.0f, 0.0f, 3.0f };
		puzzle.SetSettings(settings);
		FixedMirror mirror;
		Engine::Object3d chargeSwitch, doorSwitch, door;
		StageGimmickContext context{};
		context.deltaTime = 0.1f;
		context.reflectSegments = [](const std::vector<LaserSegment>& segments) { return segments; };
		context.hazardLights = &lights;
		context.puzzleMirror = &mirror;
		context.chargeSwitch = &chargeSwitch;
		context.doorSwitch = &doorSwitch;
		context.lightDoor = &door;
		StageGimmick* ordered[]{ &lights, &puzzle };
		for (StageGimmick* gimmick : ordered) {
			gimmick->UpdateGimmick(context);
		}
		const bool switched = puzzle.IsChargeSwitchReceivingLight() && puzzle.IsDoorSwitchReceivingLight();
		for (StageGimmick* gimmick : ordered) {
			gimmick->ResetForStage();
		}
		return switched && !puzzle.IsChargeSwitchReceivingLight() &&
			!puzzle.IsDoorSwitchReceivingLight() && lights.GetStaticSegments().empty();
	}

	// 接地と空中、それぞれの通常・鏡構えで移動とジャンプの従来値を確認します。
	bool CheckPlayerMovementStates(Engine::Object3dCommon* object3dCommon)
	{
		Player player;
		if (!player.Initialize(object3dCommon, "player/riboninRight.obj", { 0.0f, 1.0f, 0.0f }, 1.0f)) {
			return false;
		}
		const OBB floor = Collision::MakeOBB(
			{ { 1.0f, 1.0f, 1.0f }, {}, { 0.0f, -0.5f, 0.0f } }, { 20.0f, 0.5f, 20.0f });
		const std::vector<OBB> solids{ floor };
		const Vector3 cameraForward{ 0.0f, 0.0f, 1.0f };
		const auto settle = [&]() {
			player.ResetForRespawn({ 0.0f, 1.0f, 0.0f });
			player.UpdateWithControl(0.01f, solids, cameraForward, {});
			return player.IsGrounded();
		};
		if (!settle()) {
			return false;
		}
		Player::ControlInput move{};
		move.right = 1.0f;
		player.UpdateWithControl(0.1f, solids, cameraForward, move);
		const bool normalMove = std::abs(player.GetPosition().x - 0.4f) < 0.001f &&
			std::abs(player.GetFacingYaw() - 1.57079633f) < 0.001f;
		if (!settle()) {
			return false;
		}
		if (!settle()) { return false; }
		// 構えていない所持中は通常速度を保ち、向きも自由に変わります。
		player.SetMirrorCarried(true);
		player.UpdateWithControl(0.1f, solids, cameraForward, move);
		const bool carryMove = std::abs(player.GetPosition().x - 0.4f) < 0.001f &&
			std::abs(player.GetFacingYaw() - 1.57079633f) < 0.001f;
		if (!settle()) { return false; }
		// 正面移動も通常速度のままで、所持だけでジャンプ力は変えません。
		player.SetMirrorCarried(true);
		Player::ControlInput carryForward{};
		carryForward.forward = 1.0f;
		player.UpdateWithControl(0.1f, solids, cameraForward, carryForward);
		const bool carryForwardMove = std::abs(player.GetPosition().z - 0.448f) < 0.001f;
		Player::ControlInput carryJumpInput{};
		carryJumpInput.jumpPressed = true;
		player.UpdateWithControl(0.05f, solids, cameraForward, carryJumpInput);
		const bool carryJump = !player.IsGrounded() && std::abs(player.GetVelocity().y - 6.1f) < 0.001f;
		if (!settle()) { return false; }
		player.SetMirrorCarried(true);
		player.SetMirrorGuardMode(true);
		player.UpdateWithControl(0.1f, solids, cameraForward, move);
		const bool guardMove = std::abs(player.GetPosition().x - 0.32f) < 0.001f &&
			std::abs(player.GetFacingYaw()) < 0.001f;
		Player::ControlInput jump{};
		jump.jumpPressed = true;
		player.UpdateWithControl(0.05f, solids, cameraForward, jump);
		const float guardJumpVelocity = player.GetVelocity().y;
		const bool guardJump = !player.IsGrounded() && std::abs(guardJumpVelocity - 6.1f) < 0.001f;
		// 空中でも構え中は減速と向き固定を維持し、ジャンプを連続発動しません。
		const float guardAirStartX = player.GetPosition().x;
		Player::ControlInput airMove = move;
		airMove.jumpPressed = true;
		player.UpdateWithControl(0.05f, solids, cameraForward, airMove);
		const bool guardAirMove = std::abs(player.GetPosition().x - guardAirStartX - 0.16f) < 0.001f &&
			std::abs(player.GetFacingYaw()) < 0.001f;
		const bool noDoubleJump = player.GetVelocity().y < guardJumpVelocity;
		// 空中で構えを解除したら、鏡を持っていても通常速度へ戻します。
		player.SetMirrorGuardMode(false);
		const float normalAirStartX = player.GetPosition().x;
		player.UpdateWithControl(0.05f, solids, cameraForward, move);
		const bool normalAirMove = std::abs(player.GetPosition().x - normalAirStartX - 0.20f) < 0.001f &&
			std::abs(player.GetFacingYaw() - 1.57079633f) < 0.001f;
		if (!settle()) {
			return false;
		}
		player.UpdateWithControl(0.05f, solids, cameraForward, jump);
		const bool normalJump = !player.IsGrounded() && std::abs(player.GetVelocity().y - 6.1f) < 0.001f;
		// 斜め入力を離す時間差では向きを保ち、片方向を押し続けた場合はその方向へ変えます。
		if (!settle()) { return false; }
		Player::ControlInput diagonal{};
		diagonal.forward = 1.0f;
		diagonal.right = -1.0f;
		player.UpdateWithControl(0.016f, solids, cameraForward, diagonal);
		const float diagonalYaw = player.GetFacingYaw();
		Player::ControlInput forward{};
		forward.forward = 1.0f;
		player.UpdateWithControl(0.032f, solids, cameraForward, forward);
		player.UpdateWithControl(0.016f, solids, cameraForward, {});
		const bool diagonalStop = std::abs(player.GetFacingYaw() - diagonalYaw) < 0.001f;
		player.UpdateWithControl(0.016f, solids, cameraForward, diagonal);
		player.UpdateWithControl(0.12f, solids, cameraForward, forward);
		const bool continuedForwardTurns = std::abs(player.GetFacingYaw()) < 0.001f;
		return normalMove && carryMove && carryForwardMove && carryJump && guardMove && guardJump && guardAirMove && noDoubleJump && normalAirMove && normalJump &&
			diagonalStop && continuedForwardTurns;
	}

	// 五種類のLightを個別に通し、同じ光が両SwitchとPlayerに届くか本編の判定で調べます。
	bool CheckAllLightSwitches()
	{
		FixedMirror mirror;
		Engine::Object3d chargeSwitch;
		Engine::Object3d doorSwitch;
		Engine::Object3d door;
		StageLightPuzzle puzzle;
		StageLightPuzzle::Settings settings = puzzle.GetSettings();
		settings.chargeSwitchPosition = { 0.0f, 0.0f, 5.0f };
		settings.doorSwitchPosition = { 0.0f, 0.0f, 5.0f };
		settings.chargeSwitchRadius = 0.25f;
		settings.doorSwitchRadius = 0.25f;
		puzzle.SetSettings(settings);
		const Sphere playerSphere{ { 0.0f, 0.0f, 5.0f }, 0.25f };
		for (int selected = 0; selected < 5; ++selected) {
			StageHazardLights lights;
			int sourceIndex = 0;
			lights.Update(0.0f, &playerSphere, [&](const std::vector<LaserSegment>&) {
				const bool useSource = sourceIndex++ == selected;
				return useSource
					? std::vector<LaserSegment>{{ { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 10.0f }, false, 0 }}
					: std::vector<LaserSegment>{};
			});
			puzzle.Update(0.0f, lights, &mirror, &chargeSwitch, &doorSwitch, &door);
			// 光に近いPlayerへの予兆と、床・壁用SpotLightも種類ごとに作られるか調べます。
			Player nearPlayer;
			nearPlayer.SetPosition({ 1.0f, 0.0f, 5.0f });
			StageLightWarning warning;
			warning.Update(nearPlayer, lights, 1.0f);
			StageLighting lighting;
			lighting.InitializeDefaults();
			lighting.UpdateLaserSpotLights(lights);
			// 反射経路の順に、色と抑えた照射強度が反映されるか確認します。
			struct ExpectedLighting { Vector4 color; float intensity; };
			const ExpectedLighting expected[] = {
				{ { 0.95f, 0.20f, 1.00f, 1.0f }, 3.2f },
				{ { 1.00f, 0.82f, 0.10f, 1.0f }, 0.9f },
				{ { 0.15f, 0.55f, 1.00f, 1.0f }, 3.4f },
				{ { 0.20f, 1.00f, 0.35f, 1.0f }, 2.8f },
				{ { 0.95f, 0.20f, 1.00f, 1.0f }, 3.2f },
			};
			const auto& spot = lighting.GetSpotLights().front();
			const auto& wanted = expected[selected];
			const bool hasIllumination = spot.intensity == wanted.intensity * 0.80f && spot.color.x == wanted.color.x &&
				spot.color.y == wanted.color.y && spot.color.z == wanted.color.z && spot.color.w == wanted.color.w;
			if (!lights.IsPlayerHit() || !puzzle.IsChargeSwitchReceivingLight() ||
				!puzzle.IsDoorSwitchReceivingLight() || warning.GetStrength() <= 0.0f ||
				!hasIllumination) {
				return false;
			}
		}
		// 反射線分が16本を超えても、後から来たLightの照明を落とさないことを確認します。
		StageHazardLights manyLights;
		manyLights.Update(0.0f, nullptr, [](const std::vector<LaserSegment>&) {
			return std::vector<LaserSegment>(4,
				{ { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 10.0f }, false, 0 });
		});
		StageLighting manyLighting;
		manyLighting.InitializeDefaults();
		manyLighting.UpdateLaserSpotLights(manyLights);
		const auto& spots = manyLighting.GetSpotLights();
		if (spots.size() < 20 || spots[0].intensity != 3.2f * 0.80f || spots[4].intensity != 3.2f * 0.80f ||
			spots[8].intensity != 0.9f * 0.80f || spots[12].intensity != 3.4f * 0.80f || spots[16].intensity != 2.8f * 0.80f) {
			return false;
		}
		// 赤い予告線は本物のLightではなく、Switchを起動しません。
		StageHazardLights warningOnly;
		warningOnly.Update(13.0f, &playerSphere, [](const std::vector<LaserSegment>&) {
			return std::vector<LaserSegment>{};
		});
		puzzle.Update(0.0f, warningOnly, &mirror, &chargeSwitch, &doorSwitch, &door);
		return !warningOnly.GetBottomPulseWarningSegments().empty() &&
			!warningOnly.IsPlayerHit() && !puzzle.IsChargeSwitchReceivingLight() &&
			!puzzle.IsDoorSwitchReceivingLight();
	}

	// 環境変数を"1"にした時だけ、自動確認を実行します。
	bool IsEnvironmentEnabled(const char* name)
	{
		char* value = nullptr;
		size_t size = 0;
		if (_dupenv_s(&value, &size, name) != 0 || !value) {
			return false;
		}
		// 環境変数のC領域を自動解放し、判定途中の例外でも残しません。
		const std::unique_ptr<char, decltype(&std::free)> ownedValue(value, &std::free);
		return std::string(ownedValue.get()) == "1";
	}
	// 開始演出と床外への移動時間を含めた、自動確認の上限時間です。
	constexpr float kGameplaySmokeTimeoutSeconds = 12.0f;
	// 高フレームレート時に秒数より先に終了しないための、安全用フレーム上限です。
	constexpr int kGameplaySmokeMaximumFrameCount = 10000;

	// 本編を動かさず、横・下・回転Lightの周期と切替の境目を確認します。
	bool CheckHazardLightTiming()
	{
		StageHazardLights lights;
		const auto advance = [&lights](float seconds) {
			lights.Update(seconds, nullptr, {});
			const auto& segments = lights.GetHorizontalMoveSegments();
			return segments.empty() ? -1.0f : segments.front().start.z;
		};
		const auto nearPosition = [](float actual, float expected) {
			return std::abs(actual - expected) < 0.001f;
		};
		// 回転中の角度ではなく中心からの距離を調べ、3本の広がりを確認します。
		const auto orbitHasRadius = [&lights, &nearPosition](float radius) {
			const auto& segments = lights.GetOrbitSegments();
			return segments.size() == 3 && std::all_of(segments.begin(), segments.end(), [&](const LaserSegment& segment) {
				const float x = segment.start.x - 24.0f;
				const float z = segment.start.z - 62.0f;
				return nearPosition(std::sqrt(x * x + z * z), radius);
			});
		};
		const bool startsNear = nearPosition(advance(0.0f), 30.0f) && !lights.GetBottomPulseSegments().empty();
		const bool orbitStartsClosed = orbitHasRadius(1.2f);
		advance(2.0f);
		const bool orbitFullyOpen = orbitHasRadius(5.0f);
		const bool waitsNear = nearPosition(advance(1.0f), 30.0f);
		const bool movesForward = nearPosition(advance(1.0f), 42.5f);
		const bool orbitClosesAfterCycle = orbitHasRadius(1.2f);
		const bool reachesFar = nearPosition(advance(1.0f), 55.0f) && lights.GetBottomPulseSegments().empty();
		const bool waitsFar = nearPosition(advance(3.0f), 55.0f);
		const bool movesBack = nearPosition(advance(1.0f), 42.5f);
		const bool returnsNear = nearPosition(advance(1.0f), 30.0f);
		advance(2.0f);
		const bool warns = !lights.GetBottomPulseWarningSegments().empty() && lights.GetBottomPulseSegments().empty();
		advance(3.0f);
		const bool restarts = !lights.GetBottomPulseSegments().empty() && lights.GetBottomPulseWarningSegments().empty();
		return startsNear && orbitStartsClosed && orbitFullyOpen && orbitClosesAfterCycle &&
			waitsNear && movesForward && reachesFar && waitsFar && movesBack && returnsNear && warns && restarts;
	}

	// 一光源の三本をまとめて減速し、他光源・接触中・解除後の速度と色状態を確認します。
	bool CheckHazardSlowEffect()
	{
		StageHazardLights lights;
		StageHazardLights::MovingLightPositions positions{};
		positions.orbit = { { 0.0f, 0.0f, 0.0f }, { 100.0f, 0.0f, 0.0f } };
		if (!lights.SetMovingLightPositions(positions)) { return false; }
		const auto touchFirst = [](const std::vector<LaserSegment>& source) {
			std::vector<LaserSegment> result = source;
			if (!result.empty()) { result.front().horizontalMirrorImpact = true; }
			return result;
		};
		// 通常の鏡へ接触しただけでは、この能力を発動しません。
		const auto touchOrdinaryMirror = [](const std::vector<LaserSegment>& source) {
			std::vector<LaserSegment> result = source;
			if (!result.empty()) { result.front().touchedMirror = true; result.front().hitMirror = true; }
			return result;
		};
		lights.Update(0.1f, nullptr, touchOrdinaryMirror);
		const auto beforeSlow = lights.GetOrbitSegments();
		const bool ordinaryUnaffected = std::all_of(beforeSlow.begin(), beforeSlow.end(), [](const LaserSegment& s) { return s.slowAmount == 0.0f; });
		lights.Update(0.1f, nullptr, touchFirst);
		const auto first = lights.GetOrbitSegments();
		if (first.size() != 6) { return false; }
		// 速度はすぐ変え、色と風は0.5秒かけて現れます。
		const bool gradualVisualStart = std::abs(first[0].slowVisualAmount - 0.2f) < 0.001f;
		const bool grouped = std::all_of(first.begin(), first.begin() + 3, [](const LaserSegment& s) {
			return s.sourceIndex == 0 && std::abs(s.slowAmount - 1.0f) < 0.001f;
		}) && std::all_of(first.begin() + 3, first.end(), [](const LaserSegment& s) {
			return s.sourceIndex == 1 && s.slowAmount == 0.0f;
		});
		// 配置順だけを入れ替えても、減速状態が別の光源へ移らないことを確認します。
		std::swap(positions.orbit[0], positions.orbit[1]);
		if (!lights.SetMovingLightPositions(positions)) { return false; }
		lights.Update(0.0f, nullptr, {});
		const auto reordered = lights.GetOrbitSegments();
		const bool reorderPreserved = reordered.size() == 6 && reordered[0].slowAmount == 0.0f && reordered[3].slowAmount == 1.0f;
		std::swap(positions.orbit[0], positions.orbit[1]);
		if (!lights.SetMovingLightPositions(positions)) { return false; }
		const auto angle = [](const LaserSegment& s, float x) { return std::atan2(s.start.z, s.start.x - x); };
		lights.Update(0.25f, nullptr, {});
		const auto second = lights.GetOrbitSegments();
		const float slowedAngle = std::abs(std::remainder(angle(second[0], 0.0f) - angle(first[0], 0.0f), 2.0f * std::numbers::pi_v<float>));
		const float normalAngle = std::abs(std::remainder(angle(second[3], 100.0f) - angle(first[3], 100.0f), 2.0f * std::numbers::pi_v<float>));
		const bool speed = std::abs(slowedAngle - 0.225f) < 0.001f && std::abs(normalAngle - 0.45f) < 0.001f;
		lights.Update(0.55f, nullptr, {});
		const auto recovering = lights.GetOrbitSegments();
		const bool smoothRecovery = std::abs(recovering[0].slowAmount - 0.5f) < 0.001f && recovering[3].slowAmount == 0.0f;
		lights.Update(0.21f, nullptr, {});
		const bool restored = lights.GetOrbitSegments()[0].slowAmount == 0.0f;
		lights.Update(0.1f, nullptr, touchFirst);
		lights.Update(0.5f, nullptr, touchFirst);
		lights.Update(0.3f, nullptr, {});
		const bool sustained = lights.GetOrbitSegments()[0].slowAmount == 1.0f;
		lights.Reset();
		lights.Update(0.0f, nullptr, {});
		const bool reset = lights.GetOrbitSegments()[0].slowAmount == 0.0f;
		// 固定光も当たった時だけ同じ色変化を行い、時間経過後に戻します。
		StageHazardLights staticLights;
		staticLights.SetStaticLights({ { { 0.0f, 2.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, false, 0 } });
		staticLights.UpdateStaticOnly(nullptr, touchFirst, 0.1f);
		const bool staticTouched = staticLights.GetStaticSegments()[0].slowAmount == 1.0f;
		staticLights.UpdateStaticOnly(nullptr, {}, 1.1f);
		const bool staticRestored = staticLights.GetStaticSegments()[0].slowAmount == 0.0f;
		// 上・横・下の発射方向でも、接触した光源だけに同じ能力を適用します。
		bool otherTypes = true;
		for (int kind = 0; kind < 3; ++kind) {
			StageHazardLights testLights;
			StageHazardLights::MovingLightPositions testPositions{};
			if (kind == 0) { testPositions.ceilingSweep = { { 0.0f, 4.0f, 0.0f }, { 20.0f, 4.0f, 0.0f } }; }
			if (kind == 1) { testPositions.horizontalMove = { { 0.0f, 1.0f, 0.0f }, { 20.0f, 1.0f, 0.0f } }; }
			if (kind == 2) { testPositions.bottomPulse = { { 0.0f, -1.0f, 0.0f }, { 20.0f, -1.0f, 0.0f } }; }
			if (!testLights.SetMovingLightPositions(testPositions)) { return false; }
			testLights.Update(0.0f, nullptr, touchFirst);
			const std::vector<LaserSegment>* before[] = { &testLights.GetCeilingSweepSegments(), &testLights.GetHorizontalMoveSegments(), &testLights.GetBottomPulseSegments() };
			otherTypes = otherTypes && before[kind]->size() == 2 && (*before[kind])[0].slowAmount == 0.0f;
			testLights.Update(0.1f, nullptr, touchFirst);
			const std::vector<LaserSegment>* after[] = { &testLights.GetCeilingSweepSegments(), &testLights.GetHorizontalMoveSegments(), &testLights.GetBottomPulseSegments() };
			otherTypes = otherTypes && after[kind]->size() == 2 && (*after[kind])[0].slowAmount == 1.0f && (*after[kind])[1].slowAmount == 0.0f;
		}
		// Playerが光源から離れると即座に通常速度へ戻り、まだ接触中でも再発動しません。
		StageHazardLights distanceLights;
		StageHazardLights::MovingLightPositions distancePositions{};
		distancePositions.ceilingSweep = { { 0.0f, 0.0f, 0.0f } };
		if (!distanceLights.SetMovingLightPositions(distancePositions)) { return false; }
		distanceLights.SetSlowPlayerPosition({ 0.0f, 0.0f, 0.0f });
		distanceLights.Update(0.1f, nullptr, touchFirst);
		const bool nearSlowed = distanceLights.GetCeilingSweepSegments()[0].slowAmount == 1.0f;
		distanceLights.SetSlowPlayerPosition({ 26.0f, 0.0f, 0.0f });
		distanceLights.Update(0.1f, nullptr, touchFirst);
		const auto farBeam = distanceLights.GetCeilingSweepSegments()[0];
		const bool distantNormal = farBeam.slowAmount == 0.0f &&
			std::abs((farBeam.end.x - farBeam.start.x) - std::sin(0.2f * 1.30f) * 5.0f) < 0.001f;
		distanceLights.SetSlowPlayerPosition({ 0.0f, 0.0f, 0.0f });
		distanceLights.Update(0.1f, nullptr, touchFirst);
		const bool nearAgain = distanceLights.GetCeilingSweepSegments()[0].slowAmount == 1.0f;
		// 動く発射元の現在位置を使い、元の配置位置が近くても遠方では減速しません。
		StageHazardLights movingSource;
		StageHazardLights::MovingLightPositions movingPositions{};
		movingPositions.horizontalMove = { { 0.0f, 0.0f, 0.0f } };
		if (!movingSource.SetMovingLightPositions(movingPositions)) { return false; }
		movingSource.SetSlowPlayerPosition({ -1.0f, 0.0f, 0.0f });
		movingSource.Update(3.5f, nullptr, {});

		bool movingSourceDistance = false;
		for (int frame = 0; frame < 120; ++frame) {
			movingSource.Update(0.1f, nullptr, touchFirst);
			const LaserSegment& beam = movingSource.GetHorizontalMoveSegments()[0];
			if (beam.start.z > 24.99f) {
				movingSourceDistance = beam.slowAmount == 0.0f;
				break;
			}
		}
		return ordinaryUnaffected && gradualVisualStart && grouped && reorderPreserved && speed && smoothRecovery && restored && sustained && reset &&
			staticTouched && staticRestored && otherTypes && nearSlowed && distantNormal && nearAgain && movingSourceDistance;
	}
	// 各種類が実際に作った線分の中央にPlayerを置き、種類ごとの接触判定を確認します。
	bool CheckGeneratedMovingLightContact()
	{
		for (int kind = 0; kind < 4; ++kind) {
			StageHazardLights lights;
			StageHazardLights::MovingLightPositions positions{};
			if (kind == 0) { positions.ceilingSweep.push_back({ 0.0f, 4.25f, 0.0f }); }
			if (kind == 1) { positions.horizontalMove.push_back({ 7.0f, 1.0f, 0.0f }); }
			if (kind == 2) { positions.bottomPulse.push_back({ 0.0f, -1.98f, 0.0f }); }
			if (kind == 3) { positions.orbit.push_back({ 0.0f, 0.0f, 0.0f }); }
			if (!lights.SetMovingLightPositions(std::move(positions))) { return false; }
			lights.Update(0.0f, nullptr, {});
			const std::vector<LaserSegment>* segments[] = { &lights.GetCeilingSweepSegments(),
				&lights.GetHorizontalMoveSegments(), &lights.GetBottomPulseSegments(), &lights.GetOrbitSegments() };
			if (segments[kind]->empty()) { return false; }
			const LaserSegment& beam = segments[kind]->front();
			const Sphere player{ { (beam.start.x + beam.end.x) * 0.5f,
				(beam.start.y + beam.end.y) * 0.5f, (beam.start.z + beam.end.z) * 0.5f }, 0.25f };
			lights.Update(0.0f, &player, {});
			if (!lights.IsPlayerHit() || !lights.IsHitSphere(player)) { return false; }
		}
		return true;
	}
	// JSONの種類ごとに正しい位置へ追加し、未登録の種類では一覧を変えないことを確かめます。
	bool CheckMovingLightTypeTable()
	{
		StageHazardLights::MovingLightPositions positions{};
		if (!positions.Add("CEILING_SWEEP_LIGHT", { 1.0f, 2.0f, 3.0f }) ||
			!positions.Add("HORIZONTAL_MOVE_LIGHT", { 4.0f, 5.0f, 6.0f }) ||
			!positions.Add("BOTTOM_PULSE_LIGHT", { 7.0f, 8.0f, 9.0f }) ||
			!positions.Add("ORBIT_LIGHT", { 10.0f, 11.0f, 12.0f }) ||
			!positions.Add("ORBIT_LIGHT", { 13.0f, 14.0f, 15.0f }) ||
			positions.Add("UNKNOWN_LIGHT", { 0.0f, 0.0f, 0.0f })) {
			return false;
		}
		return positions.ceilingSweep.size() == 1 && positions.ceilingSweep[0].x == 1.0f &&
			positions.horizontalMove.size() == 1 && positions.horizontalMove[0].x == 4.0f &&
			positions.bottomPulse.size() == 1 && positions.bottomPulse[0].x == 7.0f &&
			positions.orbit.size() == 2 && positions.orbit[0].x == 10.0f && positions.orbit[1].x == 13.0f;
	}
	// 動くLightを複数置いても描画線分と予告が揃い、上限超過では旧設定を守ります。
	bool CheckMultipleMovingLights()
	{
		StageHazardLights lights;
		StageHazardLights::MovingLightPositions positions{};
		positions.ceilingSweep = { { 1.0f, 4.25f, 1.0f }, { 2.0f, 4.25f, 2.0f } };
		positions.horizontalMove = { { 3.0f, 1.0f, 3.0f }, { 4.0f, 1.0f, 4.0f } };
		positions.bottomPulse = { { 5.0f, -1.98f, 5.0f }, { 6.0f, -1.98f, 6.0f } };
		positions.orbit = { { 7.0f, 0.0f, 7.0f }, { 8.0f, 0.0f, 8.0f } };
		if (!lights.SetMovingLightPositions(positions)) { return false; }
		lights.Update(0.0f, nullptr, {});
		const bool active = lights.GetCeilingSweepSegments().size() == 2 &&
			lights.GetHorizontalMoveSegments().size() == 2 && lights.GetBottomPulseSegments().size() == 2 &&
			lights.GetOrbitSegments().size() == 6;
		lights.Update(12.0f, nullptr, {});
		const bool warning = lights.GetBottomPulseSegments().empty() && lights.GetBottomPulseWarningSegments().size() == 2;
		positions.ceilingSweep.resize(StageHazardLights::kMaximumMovingLightsPerType + 1);
		const bool rejected = !lights.SetMovingLightPositions(positions);
		lights.Update(0.0f, nullptr, {});
		return active && warning && rejected && lights.GetCeilingSweepSegments().size() == 2;
	}
	// 旧形式の既定値とEditor変換を比べ、既存の回転Lightを複製しないことを確認します。
	bool CheckLegacyLightMigration()
	{
		const auto& definitions = StageHazardLights::GetLegacyLightDefinitions();
		const auto positions = StageHazardLights::MakeLegacyMovingLightPositions();
		if (definitions.size() != 4 || std::string_view(definitions.back().type) != "ORBIT_LIGHT" ||
			positions.ceilingSweep.size() != 1 || positions.horizontalMove.size() != 1 ||
			positions.bottomPulse.size() != 1 || positions.orbit.size() != 1 ||
			positions.ceilingSweep.front().x != 18.0f || positions.horizontalMove.front().z != 30.0f ||
			positions.bottomPulse.front().y != -1.98f || positions.orbit.front().z != 62.0f) { return false; }
		for (bool hasOldOrbit : { false, true }) {
			LevelLoader::LevelData data{};
			LevelLoader::ObjectData mirror{};
			mirror.tag = "Mirror";
			data.objects.push_back(mirror);
			if (hasOldOrbit) {
				LevelLoader::ObjectData orbit{};
				orbit.objectType = "ORBIT_LIGHT";
				orbit.name = "ExistingOrbit";
				orbit.translation = { 5.0f, 0.0f, 6.0f };
				data.objects.push_back(orbit);
			}
			int selection = 0;
			StageLevelEditor editor;
			StageLevelEditor::Context context{};
			context.levelData = &data;
			context.selectedObjectIndex = &selection;
			context.applyLevelData = [](bool) { return true; };
			if (!editor.AddMovingLight(context, 0)) { return false; }
			StageMapObjectIndex index;
			index.Build(data);
			if (!index.HasMovingLightSetup() || index.GetMovingLights().size() != 4) { return false; }
			for (const auto& definition : definitions) {
				const auto found = std::find_if(index.GetMovingLights().begin(), index.GetMovingLights().end(),
					[&](const auto* light) { return light && light->objectType == definition.type; });
				if (found == index.GetMovingLights().end()) { return false; }
				const Vector3 expected = hasOldOrbit && std::string_view(definition.type) == "ORBIT_LIGHT"
					? Vector3{ 5.0f, 0.0f, 6.0f } : definition.position;
				const Vector3 actual = (*found)->translation;
				if (actual.x != expected.x || actual.y != expected.y || actual.z != expected.z) { return false; }
			}
		}
		return true;
	}
	// Editorの四種類について、追加名・種類・Playerからの相対位置を確認します。
	bool CheckMovingLightEditorDefaults()
	{
		LevelLoader::LevelData data{};
		LevelLoader::ObjectData setup{};
		setup.objectType = "MOVING_LIGHT_CONFIG";
		data.objects.push_back(setup);
		int selection = 0;
		StageLevelEditor editor;
		StageLevelEditor::Context context{};
		context.levelData = &data;
		context.selectedObjectIndex = &selection;
		context.playerPosition = { 2.0f, 10.0f, 3.0f };
		context.applyLevelData = [](bool) { return true; };
		struct Expected { const char* type; const char* prefix; float y; };
		const Expected expected[] = {
			{ "CEILING_SWEEP_LIGHT", "CeilingSweepLight", 15.43f },
			{ "HORIZONTAL_MOVE_LIGHT", "HorizontalMoveLight", 12.18f },
			{ "BOTTOM_PULSE_LIGHT", "BottomPulseLight", 9.20f },
			{ "ORBIT_LIGHT", "OrbitLight", 11.18f },
		};
		for (int kind = 1; kind <= 4; ++kind) {
			if (!editor.AddMovingLight(context, kind) || selection < 0 ||
				static_cast<size_t>(selection) >= data.objects.size()) { return false; }
			const auto& light = data.objects[selection];
			const auto& item = expected[kind - 1];
			if (light.objectType != item.type || light.name.find(item.prefix) != 0 ||
				light.translation.x != 2.0f || std::abs(light.translation.y - item.y) > 0.001f ||
				light.translation.z != 7.0f) { return false; }
		}
		return true;
	}
	// 未使用の旧緑Lightを削除後も、その名前が新しい緑Lightを無効にしないことを確認します。
	bool CheckMovingLightLegacyNameReservation()
	{
		LevelLoader::LevelData data{};
		LevelLoader::ObjectData legacy{};
		legacy.type = "EMPTY";
		legacy.name = "OrbitLight1";
		legacy.objectType = "ORBIT_LIGHT";
		data.objects.push_back(legacy);
		int selection = 0;
		StageLevelEditor editor;
		StageLevelEditor::Context context{};
		context.levelData = &data;
		context.selectedObjectIndex = &selection;
		context.applyLevelData = [](bool) { return true; };
		if (!editor.AddMovingLight(context, 4)) { return false; }
		selection = 0;
		if (!editor.RemoveSelectedObject(context)) { return false; }
		if (!editor.AddMovingLight(context, 4) || selection < 0 ||
			data.objects[selection].name == "OrbitLight1" || data.objects[selection].objectType != "ORBIT_LIGHT") { return false; }
		// 四組まで追加し、五組目ではデータと選択が変わらないことを確認します。
		if (!editor.AddMovingLight(context, 4) || !editor.AddMovingLight(context, 4)) { return false; }
		const auto countBefore = data.objects.size();
		const int selectionBefore = selection;
		return !editor.AddMovingLight(context, 4) && data.objects.size() == countBefore && selection == selectionBefore;
	}
	// 固定鏡のないStageでも、JSONの固定Lightだけが反射とPlayer接触へ届くことを確認します。
	bool CheckStaticLightWithoutFixedMirror()
	{
		StageHazardLights lights;
		lights.Update(0.0f, nullptr, {});
		lights.SetStaticLights({ { { 0.0f, 0.0f, 0.0f }, { 5.0f, 0.0f, 0.0f }, false, 0 } });
		const MyMath::Sphere player{ { 2.0f, 0.0f, 0.0f }, 0.5f };
		bool reflected = false;
		lights.UpdateStaticOnly(&player, [&reflected](const std::vector<LaserSegment>& segments)
		{
			reflected = true;
			return segments;
		});
		const bool valid = reflected && lights.GetStaticSegments().size() == 1 && lights.IsPlayerHit() &&
			lights.IsHitSphere(player) && lights.GetCeilingSweepSegments().empty() &&
			lights.GetHorizontalMoveSegments().empty() && lights.GetBottomPulseSegments().empty() &&
			lights.GetBottomPulseWarningSegments().empty() && lights.GetOrbitSegments().empty();
		lights.SetStaticLights({});
		lights.UpdateStaticOnly(&player, {});
		return valid && lights.GetStaticSegments().empty() && !lights.IsPlayerHit();
	}
	// 本編Playerを動かさず、接触一回・一秒の上昇・復帰後の再開を検証します。
	bool CheckStageLightDeath()
	{
		Player player;
		player.SetPosition({ 2.0f, 3.0f, 4.0f });
		player.SetMirrorGuardMode(true);
		StageLightWarning warning;
		StageLightDeath death;
		const bool startsFull = death.GetRemainingHp() == 3 && death.GetDisplayedHp() == 3;
		death.Begin(player, warning);
		death.Begin(player, warning);
		const bool countedOnce = death.IsPlaying() && death.GetDeathCount() == 1 && death.GetRemainingHp() == 2 &&
			death.GetDisplayedHp() == 3 &&
			!player.IsMirrorGuardMode() &&
			death.GetStartPosition().x == 2.0f &&
			death.GetStartPosition().y == 3.0f;
		const bool rising = !death.Update(player, warning, 0.55f) &&
			std::abs(player.GetPosition().y - 7.0f) < 0.001f;
		const bool completed = death.Update(player, warning, 0.45f) &&
			std::abs(player.GetPosition().y - 7.0f) < 0.001f;
		// Scene切替を予約できないフレームでも、次のUpdateで完了を再確認できます。
		const bool remainsCompleted = death.Update(player, warning, 0.1f) &&
			death.IsPlaying() && death.GetDeathCount() == 1;
		death.CompleteRespawn();
		const bool resumed = !death.IsPlaying() && death.GetDeathCount() == 1 && death.GetDisplayedHp() == 2;
		death.Begin(player, warning);
		const bool nextContact = death.IsPlaying() && death.GetDeathCount() == 2 && death.GetRemainingHp() == 1 &&
			death.GetDisplayedHp() == 2;
		death.CompleteRespawn();
		const bool secondRespawn = death.GetDisplayedHp() == 1;
		death.Begin(player, warning);
		const bool depleted = death.IsPlaying() && death.GetDeathCount() == 3 && death.GetRemainingHp() == 0 &&
			death.GetDisplayedHp() == 1 && death.Update(player, warning, 1.0f) && death.GetDisplayedHp() == 1;
		death.Reset();
		return startsFull && countedOnce && rising && completed && remainsCompleted && resumed && nextContact &&
			secondRespawn && depleted && !death.IsPlaying() && death.GetDeathCount() == 0 &&
			death.GetRemainingHp() == 3 && death.GetDisplayedHp() == 3;
	}

	// 境界の直上では生存し、-10以下では一度だけ死亡として数えることを確認します。
	bool CheckFallDeath()
	{
		Player player;
		StageLightWarning warning;
		StageLightDeath death;
		player.SetPosition({ 0.0f, -9.99f, 0.0f });
		if (death.BeginIfFallen(player, warning) || death.GetDeathCount() != 0) { return false; }
		player.SetPosition({ 0.0f, -10.0f, 0.0f });
		if (!death.BeginIfFallen(player, warning) || !death.IsPlaying() || death.GetRemainingHp() != 2 ||
			death.GetDisplayedHp() != 3) { return false; }
		return !death.BeginIfFallen(player, warning) && death.GetDeathCount() == 1;
	}

	// 描画前の実SpriteでHP切替とポーズ可能時だけの案内表示を確認します。
	bool CheckHpAndHint(StagePauseOverlay& overlay)
	{
		if (overlay.GetHpSprites().size() != 2 || overlay.GetTabSprites().size() != 1) {
			return false;
		}
		bool ok = overlay.SetRemainingHp(3) && overlay.SetRemainingHp(2) &&
			overlay.SetRemainingHp(1) && !overlay.SetRemainingHp(0) &&
			!overlay.SetRemainingHp(4) && overlay.SetRemainingHp(3);
		// 中間地点の前後で案内画像が変わり、選択中だけ明るいことを確かめます。
		const auto& pause = overlay.GetPauseSprites();
		if (pause.size() != 5) { return false; }
		ok = ok && overlay.SetCheckpointReached(true) && pause[2]->GetTextureLeftTop().x == 351.0f;
		ok = ok && overlay.SetCheckpointReached(false) && pause[2]->GetTextureLeftTop().x == 339.0f;
		overlay.SetPauseSelection(1);
		ok = ok && pause[2]->GetColor().x == 1.0f && pause[1]->GetColor().x == 0.40f && pause[3]->GetColor().x == 0.40f;
		overlay.SetPauseSelection(0);
		overlay.Update(1280.0f, 720.0f, 0.0f, false);
		const auto& tab = overlay.GetTabSprites().front();
		ok = ok && tab->GetColor().w == 0.0f;
		overlay.Update(1280.0f, 720.0f, 0.4f, true);
		ok = ok && tab->GetColor().w > 0.0f && tab->GetColor().w < 0.40f;
		overlay.Update(1280.0f, 720.0f, 0.4f, true);
		ok = ok && std::abs(tab->GetColor().w - 0.40f) < 0.001f && tab->GetPosition().x > 640.0f;
		overlay.DismissTabHint();
		ok = ok && tab->GetColor().w == 0.0f;
		// 移動を繰り返すと待ち時間が戻り、停止後だけゆっくり再表示します。
		overlay.Update(1280.0f, 720.0f, 2.0f, true);
		ok = ok && tab->GetColor().w == 0.0f;
		overlay.DismissTabHint();
		overlay.Update(1280.0f, 720.0f, 2.5f, true);
		ok = ok && tab->GetColor().w == 0.0f;
		overlay.Update(1280.0f, 720.0f, 0.5f, true);
		ok = ok && tab->GetColor().w == 0.0f;
		overlay.Update(1280.0f, 720.0f, 0.4f, true);
		ok = ok && tab->GetColor().w > 0.0f && tab->GetColor().w < 0.40f;
		overlay.Update(1280.0f, 720.0f, 0.4f, true);
		ok = ok && std::abs(tab->GetColor().w - 0.40f) < 0.001f;
		// 死亡や開始演出などPauseできない間は案内も待ち時間も進めません。
		overlay.DismissTabHint();
		overlay.Update(1280.0f, 720.0f, 10.0f, false);
		ok = ok && tab->GetColor().w == 0.0f;
		overlay.Update(1280.0f, 720.0f, 2.0f, true);
		return ok && tab->GetColor().w == 0.0f;
	}

	// 独立した検証先で保存と再読込を行い、壊れた記録を上書きしないことも確認します。
	bool CheckStageProgress()
	{
		const auto directory = std::filesystem::path("logs") /
			("stage_progress_smoke_" + std::to_string(GetCurrentProcessId()) + "_" + std::to_string(GetTickCount64()));
		std::error_code error;
		if (!std::filesystem::create_directories(directory, error) || error) { return false; }
		const auto path = directory / "progress.json";
		StageProgress first(path);
		if (!first.Load() || !first.IsStageUnlocked(1) || first.IsStageUnlocked(2) ||
			first.IsStageCleared(1) || first.RecordClear(0) || !first.RecordClear(1) ||
			!first.IsStageCleared(1) || !first.IsStageUnlocked(2)) { return false; }
		StageProgress reloaded(path);
		if (!reloaded.Load() || !reloaded.IsStageCleared(1) || !reloaded.IsStageUnlocked(2) ||
			!reloaded.SetRetryStageId(1) || !reloaded.RecordClear(1) ||
			!reloaded.IsStageCleared(1) || reloaded.GetRetryStageId() != 1) { return false; }
		const auto brokenPath = directory / "broken.json";
		{ std::ofstream broken(brokenPath); if (!broken || !(broken << "invalid progress")) { return false; } }
		StageProgress broken(brokenPath);
		if (broken.Load() || broken.RecordClear(1)) { return false; }
		std::ifstream input(brokenPath);
		std::string content;
		std::getline(input, content);
		return content == "invalid progress";
	}

	// 同じタグの空モデルを飛ばし、最初の有効モデルのTransformだけを取得できるか確認します。
	bool CheckStageMapTransformLookup()
	{
		StageMapRuntime runtime;
		StageMapRuntime::RuntimeObject missingVisual{};
		missingVisual.tag = "Goal";
		StageMapRuntimeSmokeAccess::Add(runtime, std::move(missingVisual));
		StageMapRuntime::RuntimeObject first{};
		first.tag = "Goal";
		first.visual = std::make_unique<Engine::Object3d>();
		first.visual->SetTranslate({ 2.0f, 3.0f, 4.0f });
		StageMapRuntimeSmokeAccess::Add(runtime, std::move(first));
		StageMapRuntime::RuntimeObject second{};
		second.tag = "Goal";
		second.visual = std::make_unique<Engine::Object3d>();
		second.visual->SetTranslate({ 8.0f, 9.0f, 10.0f });
		StageMapRuntimeSmokeAccess::Add(runtime, std::move(second));
		const Transform* found = runtime.FindTransformByTag("Goal");
		const bool firstValid = found && found->translate.x == 2.0f &&
			found->translate.y == 3.0f && found->translate.z == 4.0f;
		const bool missing = runtime.FindTransformByTag("Missing") == nullptr;
		runtime.Clear();
		return firstValid && missing && runtime.FindTransformByTag("Goal") == nullptr;
	}

	// ColliderのフラグをOBB一覧へ変換する時に失わないか、実素材を使わず確認します。
	bool CheckStageMapColliderFlags()
	{
		Engine::Object3d floor;
		floor.SetScale({ 1.0f, 1.0f, 1.0f });
		StageMapRuntime mapRuntime;
		StageMapRuntime::RuntimeObject runtimeObject{};
		runtimeObject.tag = "CameraBoundary";
		runtimeObject.visual = std::make_unique<Engine::Object3d>();
		runtimeObject.visual->SetScale({ 1.0f, 1.0f, 1.0f });
		runtimeObject.hasBoxCollider = true;
		runtimeObject.collider.SetLocalShape({}, { 1.0f, 1.0f, 1.0f });
		StageMapRuntimeSmokeAccess::Add(mapRuntime, std::move(runtimeObject));
		StageCollisionWorld collisionWorld;
		StageCollisionWorld::Context context{};
		context.floor = &floor;
		context.stageMapRuntime = &mapRuntime;

		collisionWorld.Rebuild(context);
		const bool enabledIsSolid = collisionWorld.GetSolidObbs().size() == 2 &&
			collisionWorld.GetCameraBoundaryObbs().size() == 1 &&
			collisionWorld.GetLightBlockingObbs().size() == 2;
		StageMapRuntimeSmokeAccess::SetColliderFlags(mapRuntime, false, false);
		collisionWorld.Rebuild(context);
		const bool disabledIsIgnored = collisionWorld.GetSolidObbs().size() == 1 &&
			collisionWorld.GetCameraBoundaryObbs().empty() &&
			collisionWorld.GetLightBlockingObbs().size() == 1;
		StageMapRuntimeSmokeAccess::SetColliderFlags(mapRuntime, true, true);
		collisionWorld.Rebuild(context);
		const bool triggerIsIgnored = collisionWorld.GetSolidObbs().size() == 1 &&
			collisionWorld.GetCameraBoundaryObbs().empty() &&
			collisionWorld.GetLightBlockingObbs().size() == 1;
		return enabledIsSolid && disabledIsIgnored && triggerIsIgnored;
	}

	// 二枚目の編集データが不正でも、一枚目の既存Mirrorを変更しないことを確認します。
	bool CheckMirrorEditsRejectPartialUpdate()
	{
		std::vector<std::unique_ptr<FixedMirror>> mirrors;
		mirrors.push_back(std::make_unique<FixedMirror>());
		mirrors.push_back(std::make_unique<FixedMirror>());
		mirrors.front()->SetSurface({ 1.0f, 2.0f, 3.0f }, 0.0f, 4.0f, 4.0f);
		LevelLoader::ObjectData firstEdit{};
		firstEdit.translation = { 4.0f, 5.0f, 6.0f };
		const std::vector<const LevelLoader::ObjectData*> edits{ &firstEdit, nullptr };
		const bool rejected = !StageMirrorFactory::ApplyFixedMirrorEdits(edits, mirrors);
		const Vector3& center = mirrors.front()->GetMirror().GetCenter();
		return rejected && center.x == 1.0f && center.y == 2.0f && center.z == 3.0f;
	}

	// Edit Viewで一枚目の鏡を動かした時、入れ子のJSONだけを同期して二枚目を保ちます。
	bool CheckStageEditorMirrorSynchronization()
	{
		LevelLoader::LevelData levelData{};
		LevelLoader::ObjectData parent{};
		parent.tag = "Group";
		LevelLoader::ObjectData firstMirror{};
		firstMirror.tag = "Mirror";
		parent.children.push_back(std::move(firstMirror));
		levelData.objects.push_back(std::move(parent));
		LevelLoader::ObjectData secondMirror{};
		secondMirror.tag = "Mirror";
		secondMirror.translation = { 9.0f, 9.0f, 9.0f };
		levelData.objects.push_back(std::move(secondMirror));

		FixedMirror fixedMirror;
		fixedMirror.SetSurface({ 1.0f, 2.0f, 3.0f }, 0.0f, 4.0f, 6.0f);
		StageEditor editor;
		const bool synchronized = editor.SynchronizeMirror(levelData, fixedMirror, 0.25f);
		const LevelLoader::ObjectData& edited = levelData.objects.front().children.front();
		const LevelLoader::ObjectData& unchanged = levelData.objects.back();
		const bool firstCorrect =
			edited.translation.x == 1.0f && edited.translation.y == 2.0f && edited.translation.z == 3.0f &&
			edited.rotation.y == 0.25f && edited.scaling.x == 2.0f && edited.scaling.y == 3.0f &&
			unchanged.translation.x == 9.0f && unchanged.translation.y == 9.0f;
		fixedMirror.SetSurface({ 5.0f, 6.0f, 7.0f }, 0.0f, 4.0f, 6.0f);
		const bool secondCorrect = editor.SynchronizeMirror(levelData, fixedMirror, 0.5f, 1) &&
			levelData.objects.back().translation.x == 5.0f &&
			levelData.objects.back().rotation.y == 0.5f &&
			levelData.objects.front().children.front().translation.x == 1.0f;
		LevelLoader::LevelData noMirrorData{};
		return synchronized && firstCorrect && secondCorrect &&
			!editor.SynchronizeMirror(noMirrorData, fixedMirror, 0.25f);
	}

	// Editorの再構築失敗時は元へ戻し、成功した一括削除も明示保存前のメモリだけに留めます。
	// ギズモの適用が失敗した際、中間地点と連動する鏡が両方とも復元されるか確認します。
	bool CheckViewportTransformRollback()
	{
		LevelLoader::LevelData data{};
		LevelLoader::ObjectData checkpoint{};
		checkpoint.name = "Checkpoint";
		checkpoint.objectType = "CHECKPOINT";
		checkpoint.translation = { 1.0f, 2.0f, 3.0f };
		LevelLoader::ObjectData mirror{};
		mirror.name = "ReturnA";
		mirror.objectType = "CHECKPOINT_MIRROR";
		mirror.checkpointId = checkpoint.name;
		mirror.translation = { 4.0f, 5.0f, 6.0f };
		data.objects = { checkpoint, mirror };
		Transform transform{};
		transform.translate = { 11.0f, 12.0f, 13.0f };
		transform.scale = { 1.0f, 1.0f, 1.0f };
		int applyCount = 0;
		bool sawCandidate = false;
		bool sawRestored = false;
		StageEditViewport::Context context{};
		context.levelData = &data;
		context.applyEdits = [&]() {
			++applyCount;
			if (applyCount == 1) {
				sawCandidate = data.objects[0].translation.x == 11.0f && data.objects[1].translation.x == 14.0f;
				return false;
			}
			sawRestored = data.objects[0].translation.x == 1.0f && data.objects[1].translation.x == 4.0f;
			return true;
		};
		const bool accepted = StageEditViewport::ApplyObjectTransform(context, "Checkpoint", transform);
		const bool rollbackOk = !accepted && applyCount == 2 && sawCandidate && sawRestored &&
			data.objects[0].translation.y == 2.0f && data.objects[1].translation.z == 6.0f;
		context.applyEdits = []() { return true; };
		const bool moved = StageEditViewport::ApplyObjectTransform(context, "Checkpoint", transform);
		return rollbackOk && moved && data.objects[0].translation.x == 11.0f &&
			data.objects[1].translation.x == 14.0f && data.objects[1].translation.z == 16.0f;
	}
	bool CheckStageEditorFailureRollback()
	{
		LevelLoader::LevelData levelData{};
		LevelLoader::ObjectData firstObject{};
		firstObject.name = "Existing";
		firstObject.tag = "MapObject";
		LevelLoader::ObjectData addedObject{};
		addedObject.name = "EditorAdded1";
		addedObject.tag = "EditorAdded";
		levelData.objects.push_back(std::move(firstObject));
		levelData.objects.push_back(std::move(addedObject));
		int selectedIndex = 1;
		int applyCalls = 0;
		std::string status;
		StageLevelEditor::Context context{};
		context.levelData = &levelData;
		context.selectedObjectIndex = &selectedIndex;
		context.applyLevelData = [&applyCalls](bool)
		{
			++applyCalls;
			return false;
		};
		context.setStatus = [&status](const std::string& message)
		{
			status = message;
		};
		const auto isOriginalState = [&]()
		{
			return levelData.objects.size() == 2 &&
				levelData.objects[0].name == "Existing" &&
				levelData.objects[1].name == "EditorAdded1" &&
				selectedIndex == 1;
		};
		StageLevelEditor editor;
		const bool removeRejected = !editor.RemoveSelectedObject(context) && isOriginalState();
		const bool clearRejected = editor.ClearEditorAddedObjects(context) ==
			"Clear failed. Current stage was kept." && isOriginalState();
		const bool addRejected = !editor.AddCameraArea(context) && isOriginalState();
		const bool pairRejected = !editor.AddEventPair(context) && isOriginalState();
		// 成功した削除もJSON保存済みと誤表示せず、既存モデルを残すことを確認します。
		context.applyLevelData = [](bool) { return true; };
		const std::string clearMessage = editor.ClearEditorAddedObjects(context);
		const bool clearedOnlyInMemory = levelData.objects.size() == 1 &&
			levelData.objects.front().name == "Existing" && selectedIndex == -1 &&
			status == "Models cleared in memory. Press Save Map to keep it." &&
			clearMessage == status;
		return removeRejected && clearRejected && addRejected && pairRejected &&
			clearedOnlyInMemory && applyCalls == 4;
	}

	// 実モデルに合うBOX判定と改名がRuntimeへ届き、不正対象と反映失敗では元のデータを保つか確認します。
	bool CheckStageEditorModelMetadata(
		Engine::Object3dCommon* object3dCommon,
		bool& playerCollision)
	{
		playerCollision = false;
		LevelLoader::LevelData levelData{};
		LevelLoader::ObjectData group{};
		group.name = "Group";
		LevelLoader::ObjectData child{};
		child.name = "UsedInside";
		group.children.push_back(std::move(child));
		LevelLoader::ObjectData nestedEditorName{};
		nestedEditorName.name = "EditorModel2";
		group.children.push_back(std::move(nestedEditorName));
		levelData.objects.push_back(std::move(group));
		LevelLoader::ObjectData added{};
		added.type = "MESH";
		added.name = "EditorModel1";
		added.tag = "EditorAdded";
		added.objectType = "STATIC";
		added.fileName = "debug/floor.obj";
		levelData.objects.push_back(std::move(added));
		int selectedIndex = 1;
		StageMapRuntime runtime;
		StageMapRuntime::RuntimeObject runtimeObject{};
		runtimeObject.sourceName = "EditorModel1";
		runtimeObject.visual = Engine::Object3dFactory::Create(object3dCommon, levelData.objects[1].fileName);
		if (!runtimeObject.visual || !runtimeObject.visual->GetModel()) {
			return false;
		}
		const auto& modelVertices = runtimeObject.visual->GetModel()->GetModelData().vertices;
		if (modelVertices.empty()) {
			return false;
		}
		Vector3 expectedMin{
			modelVertices.front().position.x,
			modelVertices.front().position.y,
			modelVertices.front().position.z,
		};
		Vector3 expectedMax = expectedMin;
		for (const auto& vertex : modelVertices) {
			expectedMin.x = (std::min)(expectedMin.x, vertex.position.x);
			expectedMin.y = (std::min)(expectedMin.y, vertex.position.y);
			expectedMin.z = (std::min)(expectedMin.z, vertex.position.z);
			expectedMax.x = (std::max)(expectedMax.x, vertex.position.x);
			expectedMax.y = (std::max)(expectedMax.y, vertex.position.y);
			expectedMax.z = (std::max)(expectedMax.z, vertex.position.z);
		}
		StageMapRuntimeSmokeAccess::Add(runtime, std::move(runtimeObject));
		StageLevelEditor::Context context{};
		context.levelData = &levelData;
		context.selectedObjectIndex = &selectedIndex;
		context.mapRuntime = &runtime;
		context.applyLevelData = [&](bool rebuild)
		{
			if (rebuild) {
				StageMapRuntimeSmokeAccess::Rename(runtime, levelData.objects[1].name);
			}
			runtime.ApplyEdits({ &levelData.objects[1] });
			return true;
		};
		StageLevelEditor editor;
		const bool rejectedDuplicate = !editor.RenameSelectedObject(context, "UsedInside") &&
			levelData.objects[1].name == "EditorModel1";
		const bool rejectedBlank = !editor.RenameSelectedObject(context, "   ") &&
			levelData.objects[1].name == "EditorModel1";
		const bool renamed = editor.RenameSelectedObject(context, "HallFloor") &&
			levelData.objects[1].name == "HallFloor" &&
			runtime.GetObjects().front().sourceName == "HallFloor";
		// Xだけの一致では縦方向の薄い床を検証できないため、三軸の中心と寸法を確認します。
		const auto matchesModelBounds = [&]()
		{
			const LevelLoader::ColliderData& collider = levelData.objects[1].collider;
			const auto nearlyEqual = [](float first, float second)
			{
				return std::abs(first - second) < 0.001f;
			};
			return nearlyEqual(collider.center.x, (expectedMin.x + expectedMax.x) * 0.5f) &&
				nearlyEqual(collider.center.y, (expectedMin.y + expectedMax.y) * 0.5f) &&
				nearlyEqual(collider.center.z, (expectedMin.z + expectedMax.z) * 0.5f) &&
				nearlyEqual(collider.size.x, (std::max)(expectedMax.x - expectedMin.x, 0.1f)) &&
				nearlyEqual(collider.size.y, (std::max)(expectedMax.y - expectedMin.y, 0.1f)) &&
				nearlyEqual(collider.size.z, (std::max)(expectedMax.z - expectedMin.z, 0.1f));
		};
		const bool addedCollider = editor.AddBoxCollider(context) &&
			levelData.objects[1].hasCollider && levelData.objects[1].collider.type == "BOX" &&
			runtime.GetObjects().front().hasBoxCollider && matchesModelBounds();
		Engine::Object3d floor;
		StageCollisionWorld collisionWorld;
		StageCollisionWorld::Context collisionContext{};
		collisionContext.floor = &floor;
		collisionContext.stageMapRuntime = &runtime;
		collisionWorld.Rebuild(collisionContext);
		const bool entersSolidWorld = collisionWorld.GetSolidObbs().size() == 2;
		if (entersSolidWorld) {
			// 追加モデルを回転しても、Playerの接地・側面停止を同じ判定経路で確認します。
			levelData.objects[1].rotation.y = 0.785398f;
			runtime.ApplyEdits({ &levelData.objects[1] });
			collisionWorld.Rebuild(collisionContext);
			const MyMath::OBB& modelObb = collisionWorld.GetSolidObbs()[1];
			constexpr float kProbeRadius = 0.5f;
			const Vector3 topStart = Add(
				modelObb.center,
				{ 0.0f, modelObb.size.y + kProbeRadius - 0.05f, 0.0f });
			Player collisionProbe;
			if (collisionProbe.Initialize(object3dCommon, "debug/sphere.obj", topStart, kProbeRadius)) {
				const std::vector<MyMath::OBB> modelOnly{ modelObb };
				collisionProbe.UpdateWithControl(1.0f / 60.0f, modelOnly, { 0.0f, 0.0f, 1.0f }, {});
				const bool landed = collisionProbe.IsGrounded() && collisionProbe.IsColliding() &&
					collisionProbe.GetPosition().y >= topStart.y;
				const Vector3 sideStart = Add(
					modelObb.center,
					Multiply(modelObb.size.x + kProbeRadius - 0.08f, modelObb.orientations[0]));
				collisionProbe.SetPosition(sideStart);
				collisionProbe.UpdateWithControl(1.0f / 60.0f, modelOnly, { 0.0f, 0.0f, 1.0f }, {});
				const Vector3 sidePush = Subtract(collisionProbe.GetPosition(), sideStart);
				const bool stoppedAtSide = collisionProbe.IsColliding() && !collisionProbe.IsGrounded() &&
					Dot(sidePush, modelObb.orientations[0]) > 0.02f;
				const Vector3 farStart = Add(
					modelObb.center,
					Multiply(modelObb.size.x + kProbeRadius + 2.0f, modelObb.orientations[0]));
				collisionProbe.SetPosition(farStart);
				collisionProbe.UpdateWithControl(1.0f / 60.0f, modelOnly, { 0.0f, 0.0f, 1.0f }, {});
				playerCollision = landed && stoppedAtSide && !collisionProbe.IsColliding();
			}
		}
		levelData.objects[1].hasCollider = false;
		levelData.objects[1].collider = {};
		levelData.objects[1].objectType = "CARRYABLE_MIRROR";
		const bool rejectsCarryableMirror = !editor.AddBoxCollider(context) &&
			!levelData.objects[1].hasCollider;
		levelData.objects[1].objectType = "STATIC";
		context.applyLevelData = [](bool) { return false; };
		const bool renameRollback = !editor.RenameSelectedObject(context, "RejectedName") &&
			levelData.objects[1].name == "HallFloor";
		const bool colliderRollback = !editor.AddBoxCollider(context) &&
			!levelData.objects[1].hasCollider;
		LevelLoader::ObjectData reservedName{};
		reservedName.name = "EditorModel1";
		levelData.objects.push_back(std::move(reservedName));
		context.applyLevelData = [](bool) { return true; };
		const bool uniqueAddedName = editor.AddModel(context, "debug/floor.obj") &&
			levelData.objects.back().name == "EditorModel3";
		return rejectedDuplicate && rejectedBlank && renamed && addedCollider && entersSolidWorld &&
			playerCollision &&
			rejectsCarryableMirror && renameRollback && colliderRollback && uniqueAddedName;
	}

	// 実Stageを触らず、JSONの採用失敗と別Stageへの切替失敗で旧データを保つか確認します。
	bool CheckStageMapRepositoryRollback()
	{
		StageMapRepository repository;
		std::string status;
		const bool loaded = repository.SelectAndReload(1, []() { return true; }, status);
		if (!loaded || !repository.GetLevelData()) {
			return false;
		}
		repository.StartWatchingCurrentStage();
		const LevelLoader::LevelData* originalData = repository.GetLevelData();
		const std::string originalPath = repository.GetJsonFilePath();
		int rejectedApplyCalls = 0;
		const bool rejectedApply = !repository.Reload(
			[&rejectedApplyCalls]()
			{
				++rejectedApplyCalls;
				return false;
			}, status) &&
			rejectedApplyCalls == 1 && repository.GetLevelData() == originalData;
		const bool rejectedStageSwitch = !repository.SelectAndReload(
			2, []() { return false; }, status) &&
			repository.GetStageId() == 1 && repository.GetLevelData() == originalData &&
			repository.GetJsonFilePath() == originalPath;
		const bool rejectedInvalidId = !repository.SelectAndReload(
			0, []() { return true; }, status) &&
			repository.GetStageId() == 1 && repository.GetLevelData() == originalData;
		return rejectedApply && rejectedStageSwitch && rejectedInvalidId;
	}
}

// 本編が所有する鏡・Player・固定設定を受け取り、配置に依存しない反射経路も自動確認します。
void Stage1GameplaySmoke::Initialize(const InitializeContext& context)
{
	player_ = context.player;
	carryableMirror_ = context.carryableMirror;
	fixedMirrors_ = context.fixedMirrors;
	mirrorFloor_ = context.mirrorFloor;
	largeMirrorBaseYaw_ = context.largeMirrorBaseYaw;
	largeMirrorTargetYawOffset_ = context.largeMirrorTargetYawOffset;
	gameplaySmokeEnabled_ = IsEnvironmentEnabled("RIBONIN_CHALLENGE_STAGE1_GAMEPLAY_SMOKE");
	if (!gameplaySmokeEnabled_ || !player_ || !carryableMirror_ || !fixedMirrors_ ||
		!context.object3dCommon) {
		return;
	}

	VerifyColliderAndEditorContracts(context.object3dCommon);
	// 演出の更新値は独立Playerで確認し、実プレイ中の移動や死亡回数を変えません。
	gameplaySmokeLightDeathState_ = CheckStageLightDeath() && CheckFallDeath();
	gameplaySmokeHpAndHint_ = context.pauseOverlay && CheckHpAndHint(*context.pauseOverlay);
	gameplaySmokeStageProgress_ = CheckStageProgress();
	gameplaySmokePauseTransitions_ = context.verifyPauseTransitions && context.verifyPauseTransitions();
	gameplaySmokeMirrorRecovery_ = context.verifyMirrorRecovery && context.verifyMirrorRecovery();
	gameplaySmokeHazardFocusFallback_ = context.verifyHazardFocusFallback && context.verifyHazardFocusFallback();
	// 実際のStage配置やPlayerに影響させず、危険Lightの周期だけを確認します。
	gameplaySmokeHazardTiming_ = CheckHazardLightTiming() && CheckHazardSlowEffect() && CheckGeneratedMovingLightContact() && CheckMovingLightTypeTable() && CheckLegacyLightMigration() && CheckMultipleMovingLights() && CheckMovingLightEditorDefaults() && CheckMovingLightLegacyNameReservation();
	gameplaySmokeAllLightSwitches_ = CheckAllLightSwitches() && CheckGimmickDispatch() && CheckStaticLightWithoutFixedMirror();
	if (context.hazardLights && context.lightPuzzle && context.reflectHazardSegments &&
		!context.hazardLights->GetStaticLightSources().empty()) {
		const LaserSegment& source = context.hazardLights->GetStaticLightSources().front();
		const auto& settings = context.lightPuzzle->GetSettings();
		const Sphere switchSphere{ settings.chargeSwitchPosition, settings.chargeSwitchRadius };
		const auto direct = context.reflectHazardSegments({ source });
		const bool unlitWithoutMirror = !Laser::IsAnySegmentHitSphere(direct, switchSphere, 0.16f);
		// 実際の手持ちMirrorの持ち位置と表面を使い、床上に立ったPlayerから反射できるか確認します。
		const float yaw = std::numbers::pi_v<float> * 0.25f;
		const auto& hold = carryableMirror_->GetHoldSettings();
		const Vector3 playerPosition{
			settings.chargeSwitchPosition.x - std::sin(yaw) * hold.verticalDistance,
			-1.18f,
			source.start.z - std::cos(yaw) * hold.verticalDistance,
		};
		carryableMirror_->SetCarried(true);
		carryableMirror_->Update(2.0f, playerPosition, yaw, false);
		const auto reflected = context.reflectHazardSegments({ source });
		const bool reachesSwitch = reflected.size() >= 2 && reflected.front().hitMirror &&
			Laser::IsAnySegmentHitSphere(reflected, switchSphere, 0.16f);
		StageHazardLights probeLights;
		probeLights.SetStaticLights({ source });
		probeLights.Update(0.0f, nullptr, context.reflectHazardSegments);
		StageLightPuzzle probePuzzle;
		probePuzzle.SetSettings(settings);
		FixedMirror probeMirror;
		Engine::Object3d chargeSwitch, doorSwitch, door;
		probePuzzle.Update(1.0f, probeLights, &probeMirror, &chargeSwitch, &doorSwitch, &door);
		gameplaySmokeHandheldSwitchPath_ = unlitWithoutMirror && reachesSwitch &&
			probePuzzle.IsChargeSwitchReceivingLight() &&
			probePuzzle.GetLargeMirrorRotationAmount() > 0.01f;
		carryableMirror_->ResetForRespawn();
	}
	if (context.mirrorFloor && context.reflectHazardSegments) {
		const Vector3 center = context.mirrorFloor->GetMirror().GetCenter();
		const auto reflected = context.reflectHazardSegments({
			{ { center.x, center.y + 3.0f, center.z },
				{ center.x, center.y - 3.0f, center.z }, false, 0 },
		});
		gameplaySmokeMirrorFloorActualBlocking_ = reflected.size() >= 2 &&
			reflected.front().hitMirror && reflected[1].end.y > reflected[1].start.y;
		// 鏡の本当に手前にある壁は、paddingの例外を通さず光を遮ります。
		const Mirror testMirror({ 0.0f, 0.0f, 5.0f }, { 0.0f, 0.0f, -1.0f }, 4.0f, 4.0f);
		Laser testLaser;
		testLaser.SetOrigin({ 0.0f, 0.0f, 0.0f });
		testLaser.SetDirection({ 0.0f, 0.0f, 1.0f });
		testLaser.SetMaxDistance(10.0f);
		const OBB wall = Collision::MakeOBB(
			{ { 1.0f, 1.0f, 1.0f }, {}, { 0.0f, 0.0f, 4.0f } },
			{ 2.0f, 2.0f, 0.5f });
		testLaser.Update({ &testMirror }, { wall }, 0.06f);
		gameplaySmokeMirrorFloorActualBlocking_ = gameplaySmokeMirrorFloorActualBlocking_ &&
			testLaser.GetSegments().size() == 1 && !testLaser.GetSegments().front().hitMirror;
	}

	VerifyEnemyManagerOwnership(context.object3dCommon);

	const auto& fixedMirrors = *fixedMirrors_;

	const Vector3 mirrorPosition = VerifyCarryMirrorControls(context);

	VerifyFixedMirrorAndDoor(fixedMirrors);

	VerifyLaserBlockingAndDrop(mirrorPosition);

	VerifyCameraControls();
}

// 携帯鏡の拾う操作・反射面・水平操作を順に確認し、元の床位置を返します。
Vector3 Stage1GameplaySmoke::VerifyCarryMirrorControls(const InitializeContext& context)
{
	gameplaySmokeStartPosition_ = player_->GetPosition();
	gameplaySmokeStartY_ = gameplaySmokeStartPosition_.y;
	const Vector3 mirrorPosition = carryableMirror_->GetMirror().GetCenter();

	// 本編ではJSONに置かれた鏡から開始するため、床に置かれた状態で拾う処理を確認します。
	carryableMirror_->SetCarried(false);
	// 鏡の中心にPlayerがいる条件を渡し、Eキーと同じ拾う処理を直接確認します。
	carryableMirror_->Update(1.0f, mirrorPosition, 0.0f, true);
	gameplaySmokePickedUpMirror_ = carryableMirror_->IsCarried();
	// 持った状態のままPlayer正面へ移動させてから、反射判定を行います。
	carryableMirror_->Update(1.0f, mirrorPosition, 0.0f, false);

	// 携帯中の鏡へ正面から光を当て、衝突後に反射線分が作られることを確認します。
	const Mirror& carryMirror = carryableMirror_->GetMirror();
	const Vector3 mirrorNormal = carryMirror.GetNormal();
	Laser carryMirrorProbe;
	carryMirrorProbe.SetOrigin({
		carryMirror.GetCenter().x + mirrorNormal.x * 3.0f,
		carryMirror.GetCenter().y + mirrorNormal.y * 3.0f,
		carryMirror.GetCenter().z + mirrorNormal.z * 3.0f,
	});
	carryMirrorProbe.SetDirection({ -mirrorNormal.x, -mirrorNormal.y, -mirrorNormal.z });
	carryMirrorProbe.SetMaxDistance(8.0f);
	carryMirrorProbe.SetMaxReflectionCount(1);
	carryMirrorProbe.Update({ &carryMirror });
	const std::vector<LaserSegment>& probeSegments = carryMirrorProbe.GetSegments();
	gameplaySmokeCarryMirrorReflectedLaser_ =
		probeSegments.size() >= 2 && probeSegments.front().hitMirror;

	// 現行の危険Lightと鏡の配置に依存しないよう、鏡のごく近くから本編の反射経路へ一本だけ渡します。
	// Sceneのライト配置は変えず、鏡一覧・遮蔽物・反射回数を含む実経路を確認します。
	if (context.reflectHazardSegments) {
		const Vector3 hazardProbeStart{
			carryMirror.GetCenter().x + mirrorNormal.x * 0.25f,
			carryMirror.GetCenter().y + mirrorNormal.y * 0.25f,
			carryMirror.GetCenter().z + mirrorNormal.z * 0.25f,
		};
		const Vector3 hazardProbeEnd{
			carryMirror.GetCenter().x - mirrorNormal.x * 0.25f,
			carryMirror.GetCenter().y - mirrorNormal.y * 0.25f,
			carryMirror.GetCenter().z - mirrorNormal.z * 0.25f,
		};
		const std::vector<LaserSegment> hazardProbeSegments = context.reflectHazardSegments({
			{ hazardProbeStart, hazardProbeEnd, false, 0 },
		});
		gameplaySmokeHazardReflectionRoute_ =
			hazardProbeSegments.size() >= 2 && hazardProbeSegments.front().hitMirror;
	}

	// 表側とは逆から当てたLaserは、携帯Mirrorでは反射しないことを確認します。
	Laser carryMirrorBackfaceProbe;
	carryMirrorBackfaceProbe.SetOrigin({
		carryMirror.GetCenter().x - mirrorNormal.x * 3.0f,
		carryMirror.GetCenter().y - mirrorNormal.y * 3.0f,
		carryMirror.GetCenter().z - mirrorNormal.z * 3.0f,
	});
	carryMirrorBackfaceProbe.SetDirection(mirrorNormal);
	carryMirrorBackfaceProbe.SetMaxDistance(8.0f);
	carryMirrorBackfaceProbe.SetMaxReflectionCount(1);
	carryMirrorBackfaceProbe.Update({ &carryMirror });
	gameplaySmokeCarryMirrorBackfaceIgnored_ =
		carryMirrorBackfaceProbe.GetSegments().size() == 1 &&
		!carryMirrorBackfaceProbe.GetSegments().front().hitMirror &&
		Length({
			carryMirrorBackfaceProbe.GetSegments().front().end.x - carryMirrorBackfaceProbe.GetSegments().front().start.x,
			carryMirrorBackfaceProbe.GetSegments().front().end.y - carryMirrorBackfaceProbe.GetSegments().front().start.y,
			carryMirrorBackfaceProbe.GetSegments().front().end.z - carryMirrorBackfaceProbe.GetSegments().front().start.z,
		}) < 3.10f;

	// Playerが右を向いた後は、鏡の中心と反射面がともに右前方へ移ることを確認します。
	carryableMirror_->Update(1.0f, mirrorPosition, 1.57079633f, false);
	const Vector3 turnedMirrorCenter = carryableMirror_->GetMirror().GetCenter();
	const Vector3 turnedMirrorNormal = carryableMirror_->GetMirror().GetNormal();
	gameplaySmokeCarryMirrorFollowsPlayerFacing_ =
		turnedMirrorCenter.x - mirrorPosition.x > 2.49f &&
		std::abs(turnedMirrorCenter.z - mirrorPosition.z) < 0.02f &&
		turnedMirrorNormal.x > 0.99f;
	// 縦構えでは鏡が近づき、上下左右へ動かした見た目・反射面・Colliderを一致させます。
	carryableMirror_->Update(1.0f, mirrorPosition, 0.0f, false);
	carryableMirror_->SetVerticalAimOffset(0.5f, 0.5f);
	carryableMirror_->Update(1.0f, mirrorPosition, 0.0f, false, true);
	const Vector3 guardCenter = carryableMirror_->GetMirror().GetCenter();
	const Vector3 guardNormal = carryableMirror_->GetMirror().GetNormal();
	const bool guardAligned = guardCenter.x > mirrorPosition.x &&
		guardCenter.y > mirrorPosition.y + carryableMirror_->GetHoldSettings().verticalHeight + 0.3f &&
		guardNormal.x > 0.3f && guardNormal.y > 0.3f &&
		// 反射面とColliderはBlenderの鏡面中心で一致させます。
		Length(Subtract(guardCenter, carryableMirror_->GetObb().center)) < 0.001f;
	const Vector3 guardOffset = Subtract(carryableMirror_->GetObject().GetTranslate(), mirrorPosition);
	const float guardDistance = std::sqrt(guardOffset.x * guardOffset.x + guardOffset.z * guardOffset.z);
	// 構え解除後は停止中の姿勢を保ち、移動開始後に通常の距離と正面へ戻します。
	carryableMirror_->Update(2.0f, mirrorPosition, 0.0f, false);
	const bool guardPoseHeld = Length(Subtract(carryableMirror_->GetMirror().GetCenter(), guardCenter)) < 0.01f &&
		Length(Subtract(carryableMirror_->GetMirror().GetNormal(), guardNormal)) < 0.01f;
	carryableMirror_->Update(2.0f, mirrorPosition, 0.0f, false, false, 0.0f, false, 0.0f, true);
	const Vector3 releasedCenter = carryableMirror_->GetObject().GetTranslate();
	const Vector3 releasedNormal = carryableMirror_->GetMirror().GetNormal();
	gameplaySmokeVerticalGuardMirror_ = guardAligned && guardPoseHeld && guardDistance < 1.5f &&
		std::abs(releasedCenter.x - mirrorPosition.x) < 0.02f &&
		releasedCenter.z - mirrorPosition.z > 2.45f && std::abs(releasedNormal.y) < 0.02f;
	// 移動途中で構えを離しても、その瞬間の鏡の位置と角度を保持します。
	carryableMirror_->SetVerticalAimOffset(-0.7f, -0.5f);
	carryableMirror_->Update(0.016f, mirrorPosition, 0.0f, false, true);
	const Vector3 earlyReleaseCenter = carryableMirror_->GetMirror().GetCenter();
	const Vector3 earlyReleaseNormal = carryableMirror_->GetMirror().GetNormal();
	carryableMirror_->Update(0.5f, mirrorPosition, 0.0f, false);
	const bool earlyReleaseHeld =
		Length(Subtract(carryableMirror_->GetMirror().GetCenter(), earlyReleaseCenter)) < 0.001f &&
		Length(Subtract(carryableMirror_->GetMirror().GetNormal(), earlyReleaseNormal)) < 0.001f;
	gameplaySmokeVerticalGuardMirror_ = gameplaySmokeVerticalGuardMirror_ && earlyReleaseHeld;
	// 後続の水平持ちテストは従来と同じ前方向から始めます。
	carryableMirror_->Update(2.0f, mirrorPosition, 0.0f, false, false, 0.0f, false, 0.0f, true);

	// 短い右クリックを離す操作を二回行い、上向き・下向きの水平Mirrorになることを確認します。
	carryableMirror_->Update(0.05f, mirrorPosition, 0.0f, false, false, 0.0f, true, 0.0f);
	carryableMirror_->Update(0.05f, mirrorPosition, 0.0f, false, false, 0.0f, false, 0.0f);
	const bool isHorizontalMirrorFacingUp = carryableMirror_->GetMirror().GetNormal().y > 0.90f;
	// 初期角度は表裏とも水平なことを確認します。
	const Vector3 initialUpNormal = carryableMirror_->GetMirror().GetNormal();
	const Vector3 initialUpCenter = carryableMirror_->GetMirror().GetCenter();
	const bool initialUpSlope = std::abs(initialUpNormal.z) < 0.01f;
	const Vector3 horizontalMirrorOffset = Subtract(carryableMirror_->GetObject().GetTranslate(), mirrorPosition);
	const bool isHorizontalMirrorFurtherForward =
		std::sqrt(horizontalMirrorOffset.x * horizontalMirrorOffset.x +
			horizontalMirrorOffset.z * horizontalMirrorOffset.z) > 2.50f;
	carryableMirror_->Update(0.05f, mirrorPosition, 0.0f, false, false, 0.0f, true, 0.0f);
	carryableMirror_->Update(0.05f, mirrorPosition, 0.0f, false, false, 0.0f, false, 0.0f);
	const bool isHorizontalMirrorFacingDown = carryableMirror_->GetMirror().GetNormal().y < -0.90f;
	const Vector3 initialDownNormal = carryableMirror_->GetMirror().GetNormal();
	// 表裏を反転しても鏡面中心が同じ位置にあることを確認します。
	const bool sameCenterBothSides = Length(Subtract(carryableMirror_->GetMirror().GetCenter(), initialUpCenter)) < 0.01f;
	const bool initialDownSlope = std::abs(initialDownNormal.z) < 0.01f;
	// 下向きの水平Mirrorを前方へ傾けると、真下からのLaserがPlayer正面へ進むことを確認します。
	carryableMirror_->Update(0.50f, mirrorPosition, 0.0f, false, false, 0.0f, true, 100.0f);
	Laser carryMirrorTiltProbe;
	const Mirror& tiltedCarryMirror = carryableMirror_->GetMirror();
	carryMirrorTiltProbe.SetOrigin({
		tiltedCarryMirror.GetCenter().x,
		tiltedCarryMirror.GetCenter().y - 3.0f,
		tiltedCarryMirror.GetCenter().z,
	});
	carryMirrorTiltProbe.SetDirection({ 0.0f, 1.0f, 0.0f });
	carryMirrorTiltProbe.SetMaxDistance(8.0f);
	carryMirrorTiltProbe.SetMaxReflectionCount(1);
	carryMirrorTiltProbe.Update({ &tiltedCarryMirror });
	const std::vector<LaserSegment>& tiltedProbeSegments = carryMirrorTiltProbe.GetSegments();
	gameplaySmokeCarryMirrorTiltRedirectsLaser_ =
		tiltedProbeSegments.size() >= 2 &&
		tiltedProbeSegments.front().hitMirror &&
		tiltedProbeSegments[1].end.z - tiltedProbeSegments[1].start.z > 0.50f;
	// 長押しを離しても、短押し扱いになって表裏が切り替わらないことを確認します。
	carryableMirror_->Update(0.01f, mirrorPosition, 0.0f, false, false, 0.0f, false, 0.0f);
	// 横持ちのままEで置き、Model・反射面・Colliderの向きが保たれることを確認します。
	const Vector3 horizontalDropPosition = carryableMirror_->GetMirror().GetCenter();
	const Vector3 horizontalDropNormal = carryableMirror_->GetMirror().GetNormal();
	const Vector3 horizontalDropRotation = carryableMirror_->GetObject().GetRotate();
	// 表・裏それぞれ同じ光を当て、置く前後の反射と遮蔽を比較します。
	const auto reflectionDirection = [&](float side, const Vector3& playerPosition, Vector3& result) {
		Vector3 aim{};
		if (!carryableMirror_->GetHorizontalReflectionAim(playerPosition, aim)) { return false; }
		Laser probe;
		probe.SetOrigin(Add(horizontalDropPosition, Multiply(3.0f * side, horizontalDropNormal)));
		probe.SetDirection(Multiply(-side, horizontalDropNormal));
		probe.SetMaxDistance(8.0f);
		probe.SetMaxReflectionCount(1);
		probe.SetHorizontalMirrorAim(&carryableMirror_->GetMirror(), aim);
		probe.Update({ &carryableMirror_->GetMirror() });
		const auto& path = probe.GetSegments();
		if (path.size() < 2 || !path.front().hitMirror) { return false; }
		result = Normalize(Subtract(path[1].end, path[1].start));
		return true;
	};
	Vector3 heldFront{}, heldBack{}, placedFront{}, placedBack{};
	const Vector3 actualPlayerPosition = player_->GetPosition();
	// 表は反射し、裏は置く前も光を止めます。
	const bool bothHeld = reflectionDirection(1.0f, actualPlayerPosition, heldFront) &&
		!reflectionDirection(-1.0f, actualPlayerPosition, heldBack);
	// Stageが使う遮蔽・照準補助を含め、持っている状態の経路を記録します。
	const LaserSegment stageSource{ Add(horizontalDropPosition, Multiply(0.25f, horizontalDropNormal)),
		Subtract(horizontalDropPosition, Multiply(2.0f, horizontalDropNormal)), false, 0 };
	const auto heldStagePath = context.reflectHazardSegments ? context.reflectHazardSegments({ stageSource }) : std::vector<LaserSegment>{};
	carryableMirror_->Update(0.01f, actualPlayerPosition, 0.0f, true);
	// Playerが離れた後も、置いた瞬間の表面の反射先と裏面の遮蔽を保ちます。
	const bool bothPlaced = reflectionDirection(1.0f, Add(actualPlayerPosition, Vector3{ 8.0f, 0.0f, -4.0f }), placedFront) &&
		!reflectionDirection(-1.0f, Add(actualPlayerPosition, Vector3{ 8.0f, 0.0f, -4.0f }), placedBack);
	const auto placedStagePath = context.reflectHazardSegments ? context.reflectHazardSegments({ stageSource }) : std::vector<LaserSegment>{};
	const bool stageDirectionPreserved = heldStagePath.size() >= 2 && placedStagePath.size() >= 2 &&
		heldStagePath[0].hitMirror && placedStagePath[0].hitMirror &&
		Length(Subtract(Normalize(Subtract(heldStagePath[1].end, heldStagePath[1].start)),
			Normalize(Subtract(placedStagePath[1].end, placedStagePath[1].start)))) < 0.001f;
	const bool directionPreserved = bothHeld && bothPlaced && stageDirectionPreserved &&
		Length(Subtract(heldFront, placedFront)) < 0.001f;
	gameplaySmokeDroppedHorizontalMirrorPreserved_ =
		directionPreserved && !carryableMirror_->IsCarried() &&
		Length(Subtract(carryableMirror_->GetMirror().GetNormal(), horizontalDropNormal)) < 0.001f &&
		Length(Subtract(carryableMirror_->GetObject().GetRotate(), horizontalDropRotation)) < 0.001f &&
		carryableMirror_->IsPlacedHorizontally() &&
		std::abs(carryableMirror_->GetMirror().GetNormal().y) > 0.5f &&
		Length(Subtract(carryableMirror_->GetMirror().GetCenter(), horizontalDropPosition)) < 0.001f &&
		carryableMirror_->CanBePickedUp(horizontalDropPosition) &&
		!carryableMirror_->CanBePickedUp({ horizontalDropPosition.x + 5.0f,
			horizontalDropPosition.y, horizontalDropPosition.z });
	// 横に置いた鏡へ実際のStage経路で当てても、減速対象として記録されます。
	if (context.reflectHazardSegments) {
		const Vector3 normal = carryableMirror_->GetMirror().GetNormal();
		const auto placedHits = context.reflectHazardSegments({ {
			Add(horizontalDropPosition, Multiply(0.25f, normal)),
			Subtract(horizontalDropPosition, Multiply(2.0f, normal)), false, 0 } });
		gameplaySmokeDroppedHorizontalMirrorPreserved_ = gameplaySmokeDroppedHorizontalMirrorPreserved_ &&
			!placedHits.empty() && placedHits.front().horizontalMirrorImpact;
	}
	carryableMirror_->Update(0.01f, horizontalDropPosition, 0.0f, true);
	// 左クリックと同じ操作で、水平状態から通常の縦向きMirrorへ戻します。
	carryableMirror_->Update(1.0f, mirrorPosition, 0.0f, false, true, 0.0f);
	// 縦持ちから右を押した瞬間に横持ちとなり、長押し中も離した後も維持します。
	carryableMirror_->Update(0.01f, mirrorPosition, 0.0f, false, false, 0.0f, true, 0.0f);
	const bool horizontalOnPress = carryableMirror_->IsHorizontalHeld();
	carryableMirror_->Update(0.30f, mirrorPosition, 0.0f, false, false, 0.0f, true, 0.0f);
	const bool horizontalWhileHeld = carryableMirror_->IsHorizontalHeld();
	carryableMirror_->Update(0.01f, mirrorPosition, 0.0f, false, false, 0.0f, false, 0.0f);
	const bool doesLongRightMouseHoldKeepHorizontal = horizontalOnPress && horizontalWhileHeld &&
		std::abs(carryableMirror_->GetMirror().GetNormal().y) > 0.99f;
	// 横持ちから左を押し続けても、縦持ちへ戻ったまま操作できます。
	carryableMirror_->Update(0.30f, mirrorPosition, 0.0f, false, true, 0.0f);
	const bool leftHoldKeepsVertical = !carryableMirror_->IsHorizontalHeld() &&
		std::abs(carryableMirror_->GetMirror().GetNormal().y) < 0.01f;
	// 横持ちは水色の表面で反射し、短いMouse操作を離しても角度が戻りません。
	carryableMirror_->SetCarried(true);
	carryableMirror_->Update(0.05f, mirrorPosition, 0.0f, false, false, 0.0f, true, 0.0f);
	carryableMirror_->Update(0.05f, mirrorPosition, 0.0f, false, false, 0.0f, false, 0.0f);
	const Mirror& horizontalMirror = carryableMirror_->GetMirror();
	const Vector3 horizontalNormal = horizontalMirror.GetNormal();
	const Vector3 horizontalCenter = horizontalMirror.GetCenter();
	// Stageの実際の反射経路でも、横持ち鏡への接触と元の光源番号が残ることを確認します。
	LaserSegment stageSlowProbe{ Add(horizontalCenter, Vector3{ 0.0f, 2.0f, 0.0f }),
		Subtract(horizontalCenter, Vector3{ 0.0f, 2.0f, 0.0f }), false, 0 };
	stageSlowProbe.sourceIndex = 1;
	stageSlowProbe.slowAmount = 0.4f;
	const auto stageSlowSegments = context.reflectHazardSegments ?
		context.reflectHazardSegments({ stageSlowProbe }) : std::vector<LaserSegment>{};
	const bool stageSlowContact = stageSlowSegments.size() >= 2 && stageSlowSegments[1].horizontalReflection &&
		stageSlowSegments[1].heldMirrorReflection &&
		Length(Subtract(stageSlowSegments[1].end, stageSlowSegments[1].start)) <= 30.01f &&
		stageSlowSegments.front().horizontalMirrorImpact &&
		stageSlowSegments.front().impactMirrorSlot == 0 && stageSlowSegments.front().sourceIndex == 1 &&
		std::abs(stageSlowSegments.front().slowAmount - 0.4f) < 0.001f;
	const auto fromFront = horizontalMirror.IntersectRay(Add(horizontalCenter, Multiply(2.0f, horizontalNormal)), Multiply(-1.0f, horizontalNormal), 4.0f);
	const auto fromBack = horizontalMirror.IntersectRay(Subtract(horizontalCenter, Multiply(2.0f, horizontalNormal)), horizontalNormal, 4.0f);
	// 実際のLaserで表面は反射し、裏面は反射せず止まるか確認します。
	const auto createsReflectedPath = [&](float side) {
		Laser probe;
		probe.SetOrigin(Add(horizontalCenter, Multiply(2.0f * side, horizontalNormal)));
		probe.SetDirection(Multiply(-side, horizontalNormal));
		probe.SetMaxDistance(8.0f);
		probe.SetMaxReflectionCount(1);
		probe.Update({ &horizontalMirror });
		const auto& segments = probe.GetSegments();
		return segments.size() == 2 && segments.front().hitMirror &&
			Dot(Subtract(segments[1].end, segments[1].start), Multiply(side, horizontalNormal)) > 0.5f;
	};
	// 横持ちでも水色の表面だけで反射し、裏面への光は遮ります。
	const bool reflectsFrontOnly = fromFront.isHit && fromFront.canReflect && fromBack.isHit && !fromBack.canReflect &&
		createsReflectedPath(1.0f) && !createsReflectedPath(-1.0f);
	// 上から来た光を、水平時は上へ、大きく傾けた時は下方向にも返せます。
	const bool pointsUp = horizontalMirror.ReflectDirection({ 0.0f, -1.0f, 0.0f }).y > 0.9f;
	// 水平な初期姿勢でも、真上から来たLaserをPlayerの前方へ少し返します。
	Laser overheadProbe;
	overheadProbe.SetOrigin(Add(horizontalCenter, Vector3{ 0.0f, 3.0f, 0.0f }));
	overheadProbe.SetDirection({ 0.0f, -1.0f, 0.0f });
	overheadProbe.SetMaxDistance(10.0f);
	overheadProbe.SetMaxReflectionCount(1);
	overheadProbe.SetHorizontalMirrorAim(&horizontalMirror, { 0.0f, 0.0f, 1.0f });
	overheadProbe.Update({ &horizontalMirror });
	const auto& overheadSegments = overheadProbe.GetSegments();
	const bool overheadReflectsForward = overheadSegments.size() == 2 && overheadSegments.front().hitMirror &&
		overheadSegments[1].end.y > overheadSegments[1].start.y + 0.5f && overheadSegments[1].end.z > overheadSegments[1].start.z + 0.5f;
	// 横から入った光でも、上下角は維持してPlayerから離れる水平向きへ反射します。
	Laser assistedProbe;
	assistedProbe.SetOrigin(Add(horizontalCenter, Vector3{ 2.0f, 2.0f, 0.0f }));
	assistedProbe.SetDirection({ -1.0f, -1.0f, 0.0f });
	assistedProbe.SetMaxDistance(10.0f);
	assistedProbe.SetMaxReflectionCount(1);
	assistedProbe.SetHorizontalMirrorAim(&horizontalMirror, { 0.0f, 0.0f, 1.0f });
	assistedProbe.Update({ &horizontalMirror });
	const auto& assistedSegments = assistedProbe.GetSegments();
	const Vector3 expectedDirection = horizontalMirror.ReflectDirection(Normalize(Vector3{ -1.0f, -1.0f, 0.0f }));
	const Vector3 assistedDirection = assistedSegments.size() == 2 ?
		Normalize(Subtract(assistedSegments[1].end, assistedSegments[1].start)) : Vector3{};
	const bool assistedForward = assistedSegments.size() == 2 && assistedSegments.front().hitMirror &&
		std::abs(assistedDirection.x) < 0.001f && assistedDirection.z > 0.1f &&
		std::abs(assistedDirection.y - expectedDirection.y) < 0.001f;
	// 実際に横鏡で反射した光も、近くの対象へ補助されて接触判定に届きます。
	const Sphere reflectedTarget{ Add(Add(horizontalCenter, Multiply(6.0f, assistedDirection)), Vector3{ 0.32f, 0.0f, 0.0f }), 0.16f };
	const bool missedBeforeAssist = !Laser::IsAnySegmentHitSphere(assistedSegments, reflectedTarget, 0.0f);
	assistedProbe.SetAimAssistTargets({ reflectedTarget });
	assistedProbe.Update({ &horizontalMirror });
	const auto& aimedSegments = assistedProbe.GetSegments();
	const bool reflectedTargetHit = missedBeforeAssist && aimedSegments.size() == 2 &&
		Laser::IsAnySegmentHitSphere(aimedSegments, reflectedTarget, 0.0f) && aimedSegments[1].hasSurfaceImpact;
	// 対象の近くだけへ寄せ、遮蔽物やPlayer側の対象は選ばないことを確かめます。
	const Vector3 testOrigin{};
	const Vector3 testDirection{ 0.0f, 0.0f, 1.0f };
	const Sphere testTarget{ { 0.60f, 0.0f, 8.0f }, 0.30f };
	const Vector3 targetDirection = Normalize(testTarget.center);
	const Vector3 corrected = Laser::AssistReflectedDirection(testOrigin, testDirection, { testTarget }, {}, 15.0f, testDirection);
	const OBB blockingWall = Collision::MakeOBB({ { 1.0f, 1.0f, 1.0f }, {}, { 0.0f, 0.0f, 4.0f } }, { 2.0f, 2.0f, 0.2f });
	const Vector3 blocked = Laser::AssistReflectedDirection(testOrigin, testDirection, { testTarget }, { blockingWall }, 15.0f, testDirection);
	const Vector3 behind = Laser::AssistReflectedDirection(testOrigin, testDirection, { { { 0.0f, 0.0f, -8.0f }, 0.3f } }, {}, 15.0f, testDirection);
	const bool aimAssistWorks = Dot(corrected, targetDirection) > Dot(testDirection, targetDirection) &&
		!Collision::SegmentSphere(testOrigin, Multiply(15.0f, testDirection), testTarget, 0.0f).isHit &&
		Collision::SegmentSphere(testOrigin, Multiply(15.0f, corrected), testTarget, 0.0f).isHit &&
		Length(Subtract(blocked, testDirection)) < 0.0001f && Length(Subtract(behind, testDirection)) < 0.0001f;
	// 二枚の横鏡が別々の送り先を保持し、一方の設定が他方を上書きしないことを確認します。
	Mirror firstAimMirror({ -5.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, 2.0f, 2.0f);
	Mirror secondAimMirror({ 5.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, 2.0f, 2.0f);
	const auto pointsToAssignedDirection = [&](const Mirror& target, const Vector3& expected) {
		Laser probe;
		probe.SetOrigin(Add(target.GetCenter(), Vector3{ 0.0f, 2.0f, 0.0f }));
		probe.SetDirection({ 0.0f, -1.0f, 0.0f });
		probe.SetMaxDistance(6.0f);
		probe.SetMaxReflectionCount(1);
		probe.AddHorizontalMirrorAim(&firstAimMirror, { 0.0f, 0.0f, 1.0f });
		probe.AddHorizontalMirrorAim(&secondAimMirror, { 1.0f, 0.0f, 0.0f });
		probe.Update({ &firstAimMirror, &secondAimMirror });
		const auto& path = probe.GetSegments();
		return path.size() >= 2 && path.front().hitMirror &&
			Dot(Normalize(Subtract(path[1].end, path[1].start)), expected) > 0.29f;
	};
	const bool separateMirrorDirections = pointsToAssignedDirection(firstAimMirror, { 0.0f, 0.0f, 1.0f }) &&
		pointsToAssignedDirection(secondAimMirror, { 1.0f, 0.0f, 0.0f });
	// 傾いた四角い鏡の角はモデルの軸で判定し、外側は反射させません。
	Mirror rotatedSurface({}, { 0.0f, 1.0f, 0.0f }, 4.0f, 4.0f);
	const Vector3 surfaceRight = Normalize(Vector3{ 1.0f, 0.0f, 1.0f });
	const Vector3 surfaceUp = Normalize(Vector3{ 1.0f, 0.0f, -1.0f });
	rotatedSurface.SetSurfaceAxes(surfaceRight, surfaceUp);
	const Vector3 insideCorner = Add(Multiply(1.9f, surfaceRight), Multiply(1.9f, surfaceUp));
	const Vector3 outsideEdge = Multiply(2.1f, surfaceRight);
	const bool rotatedSurfaceBounds =
		rotatedSurface.IntersectRay(Add(insideCorner, Vector3{ 0.0f, 2.0f, 0.0f }), { 0.0f, -1.0f, 0.0f }, 4.0f).isHit &&
		!rotatedSurface.IntersectRay(Add(outsideEdge, Vector3{ 0.0f, 2.0f, 0.0f }), { 0.0f, -1.0f, 0.0f }, 4.0f).isHit;
	// 床の向きと範囲を守って反射方向だけを投影し、床下・縦方向には案内を出しません。
	const OBB guideFloor = Collision::MakeOBB({ { 1.0f, 1.0f, 1.0f }, {}, {} }, { 10.0f, 0.5f, 5.0f });
	LaserSegment guideProbe{ { 0.0f, 2.0f, 0.0f }, { 20.0f, 4.0f, 0.0f }, false, 0 };
	guideProbe.heldMirrorReflection = true;
	Vector3 guideStart{}, guideEnd{};
	const bool guideClipsToFloor = LaserRenderer::ProjectBeamToFloor(guideProbe, guideFloor, guideStart, guideEnd) &&
		std::abs(guideStart.y - 0.525f) < 0.001f && std::abs(guideEnd.x - 10.0f) < 0.001f;
	guideProbe.heldMirrorReflection = false;
	const bool guideNeedsHeldMirror = !LaserRenderer::ProjectBeamToFloor(guideProbe, guideFloor, guideStart, guideEnd);
	guideProbe.heldMirrorReflection = true;
	guideProbe.start = { 0.0f, -2.0f, 0.0f };
	guideProbe.end = { 4.0f, -1.0f, 0.0f };
	const bool noGuideBelowFloor = !LaserRenderer::ProjectBeamToFloor(guideProbe, guideFloor, guideStart, guideEnd);
	guideProbe.start = { 0.0f, 2.0f, 0.0f };
	guideProbe.end = { 0.0f, 5.0f, 0.0f };
	const bool noGuideForVerticalBeam = !LaserRenderer::ProjectBeamToFloor(guideProbe, guideFloor, guideStart, guideEnd);
	// 回転した足場でも端で切り、斜めに床下から出る光は床上の部分だけ案内します。
	const OBB rotatedFloor = Collision::MakeOBB({ { 1.0f, 1.0f, 1.0f }, { 0.0f, 0.785398f, 0.0f }, {} }, { 10.0f, 0.5f, 5.0f });
	guideProbe.start = { -20.0f, 2.0f, 0.0f };
	guideProbe.end = { 20.0f, 2.0f, 0.0f };
	const bool rotatedGuideClips = LaserRenderer::ProjectBeamToFloor(guideProbe, rotatedFloor, guideStart, guideEnd) &&
		std::abs(Dot(Subtract(guideStart, rotatedFloor.center), rotatedFloor.orientations[2])) <= rotatedFloor.size.z + 0.001f &&
		std::abs(Dot(Subtract(guideEnd, rotatedFloor.center), rotatedFloor.orientations[2])) <= rotatedFloor.size.z + 0.001f;
	guideProbe.start = { 0.0f, -1.0f, 0.0f };
	guideProbe.end = { 8.0f, 2.0f, 0.0f };
	const bool guideEntersFromBelow = LaserRenderer::ProjectBeamToFloor(guideProbe, guideFloor, guideStart, guideEnd) &&
		std::abs(guideStart.x - 4.0f) < 0.01f && std::abs(guideEnd.x - 8.0f) < 0.01f;
	// 反射光の壁面接触だけを履歴に残し、止めた後1.2秒で消えることを確認します。
	Mirror trailMirror({ 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, -1.0f }, 4.0f, 4.0f);
	Laser trailProbe;
	trailProbe.SetOrigin({ 0.0f, 0.0f, -2.0f });
	trailProbe.SetDirection({ 0.0f, 0.0f, 1.0f });
	trailProbe.SetMaxDistance(12.0f);
	const OBB trailWall = Collision::MakeOBB({ { 1.0f, 1.0f, 1.0f }, {}, { 0.0f, 0.0f, -5.0f } }, { 2.0f, 2.0f, 0.2f });
	trailProbe.Update({ &trailMirror }, { trailWall }, 0.06f);
	auto trailSegments = trailProbe.GetSegments();
	// 鏡、反射先の壁、空中終点を描画が区別でき、縦横どちらの鏡も接触を伝えます。
	const bool impactKinds = trailSegments.size() == 2 && trailSegments[0].touchedMirror &&
		trailSegments[1].stoppedBySurface && fromFront.isHit && fromBack.isHit &&
		overheadSegments.size() == 2 && overheadSegments[0].touchedMirror;
	const bool surfaceRecorded = impactKinds && trailSegments.size() == 2 && trailSegments[1].isReflected &&
		trailSegments[1].hasSurfaceImpact && std::abs(trailSegments[1].surfaceImpactPosition.z + 4.8f) < 0.01f &&
		trailSegments[1].surfaceImpactNormal.z > 0.99f;
	// 元の光線は短いまま、反射後は遠方まで進み、途中の壁では止まります。
	Laser longReflection;
	longReflection.SetOrigin({ 0.0f, 0.0f, -2.0f });
	longReflection.SetDirection({ 0.0f, 0.0f, 1.0f });
	longReflection.SetMaxDistance(3.0f);
	longReflection.SetReflectedMaxDistance(120.0f);
	longReflection.Update({ &trailMirror }, {});
	const bool reachesFarTarget = longReflection.GetSegments().size() == 2 &&
		longReflection.IsHitSphere({ { 0.0f, 0.0f, -40.0f }, 0.5f }, 0.0f);
	longReflection.Update({ &trailMirror }, { trailWall });
	const bool wallStopsReflection = longReflection.GetSegments().size() == 2 &&
		!longReflection.IsHitSphere({ { 0.0f, 0.0f, -40.0f }, 0.5f }, 0.0f);
	longReflection.Update({}, {});
	const bool sourceLengthUnchanged = longReflection.GetSegments().size() == 1 &&
		!longReflection.GetSegments()[0].touchedMirror && !longReflection.GetSegments()[0].stoppedBySurface &&
		std::abs(Length(Subtract(longReflection.GetSegments()[0].end, longReflection.GetSegments()[0].start)) - 3.0f) < 0.01f;
	StageHazardLights trailLights;
	trailLights.UpdateStaticOnly(nullptr, [&trailSegments](const std::vector<LaserSegment>&) { return trailSegments; }, 0.1f);
	trailLights.UpdateStaticOnly(nullptr, [&trailSegments](const std::vector<LaserSegment>&) { return trailSegments; }, 0.2f);
	// 停止中の接触点は目印を描かず、動いた後に通過した位置を残します。
	const bool noStationaryMarker = trailLights.GetSurfaceTrails(4).empty();
	if (trailSegments.size() > 1) { trailSegments[1].surfaceImpactPosition.x += 0.5f; }
	trailLights.UpdateStaticOnly(nullptr, [&trailSegments](const std::vector<LaserSegment>&) { return trailSegments; }, 0.1f);
	const bool trailCreated = trailLights.GetSurfaceTrails(4).size() == 1;
	if (trailSegments.size() > 1) { trailSegments[1].surfaceImpactPosition.x += 0.5f; }
	trailLights.UpdateStaticOnly(nullptr, [&trailSegments](const std::vector<LaserSegment>&) { return trailSegments; }, 0.1f);
	const auto& movingTrails = trailLights.GetSurfaceTrails(4);
	const bool trailFollows = movingTrails.size() == 2 && movingTrails[0].position.x < movingTrails[1].position.x &&
		movingTrails[1].position.x < trailSegments[1].surfaceImpactPosition.x;
	trailLights.UpdateStaticOnly(nullptr, {}, 0.6f);
	const bool trailRemains = trailLights.GetSurfaceTrails(4).size() == 2;
	trailLights.UpdateStaticOnly(nullptr, {}, 0.51f);
	const bool olderTrailExpires = trailLights.GetSurfaceTrails(4).size() == 1;
	trailLights.UpdateStaticOnly(nullptr, {}, 0.11f);
	const bool trailExpires = trailLights.GetSurfaceTrails(4).empty();
	// 接触が途切れてから再開しても、離れた二点をつなぐ偽の跡は出しません。
	if (trailSegments.size() > 1) { trailSegments[1].surfaceImpactPosition.x += 0.5f; }
	trailLights.UpdateStaticOnly(nullptr, [&trailSegments](const std::vector<LaserSegment>&) { return trailSegments; }, 0.1f);
	const bool noReentryMarker = trailLights.GetSurfaceTrails(4).empty();
	// Stageで使う13単位なら中間地点付近まで届き、それより先へは伸びません。
	longReflection.SetReflectedMaxDistance(13.0f);
	longReflection.Update({ &trailMirror }, {});
	const bool boundedRange = longReflection.IsHitSphere({ { 0.0f, 0.0f, -10.0f }, 0.5f }, 0.0f) &&
		!longReflection.IsHitSphere({ { 0.0f, 0.0f, -16.0f }, 0.5f }, 0.0f);
	// 横鏡では止まっていた接触が消えても、その場所に最後の濃い色を残します。
	if (trailSegments.size() > 1) { trailSegments[1].horizontalReflection = true; }
	StageHazardLights horizontalTrails;
	horizontalTrails.UpdateStaticOnly(nullptr, [&trailSegments](const std::vector<LaserSegment>&) { return trailSegments; }, 0.1f);
	horizontalTrails.UpdateStaticOnly(nullptr, {}, 0.1f);
	const bool lastContactRetained = horizontalTrails.GetSurfaceTrails(4).size() == 1 &&
		horizontalTrails.GetSurfaceTrails(4)[0].strong;
	LaserSurfaceTrail opacityProbe{ {}, { 0.0f, 1.0f, 0.0f }, 0.0f, true };
	const float initialOpacity = opacityProbe.GetOpacity();
	opacityProbe.age = 0.30f;
	const float heldOpacity = opacityProbe.GetOpacity();
	opacityProbe.age = 0.75f;
	const float fadingOpacity = opacityProbe.GetOpacity();
	opacityProbe.age = 1.20f;
	const bool impactFadeCorrect = initialOpacity > 0.99f && heldOpacity > 0.99f &&
		fadingOpacity > 0.0f && fadingOpacity < heldOpacity && opacityProbe.GetOpacity() == 0.0f;
	horizontalTrails.UpdateStaticOnly(nullptr, {}, 1.21f);
	const bool lastContactExpires = horizontalTrails.GetSurfaceTrails(4).empty();
	carryableMirror_->Update(0.05f, mirrorPosition, 0.0f, false, false, 25.0f, true, 1000.0f);
	const bool pointsDown = horizontalMirror.ReflectDirection({ 0.0f, -1.0f, 0.0f }).y < -0.7f;
	carryableMirror_->Update(0.5f, mirrorPosition, 0.0f, false, false, 0.0f, false, 0.0f);
	const Vector3 aimedNormal = horizontalMirror.GetNormal();
	carryableMirror_->Update(0.5f, mirrorPosition, 0.0f, false);
	const bool shortDragHeld = carryableMirror_->IsHorizontalHeld() &&
		Length(Subtract(horizontalMirror.GetNormal(), aimedNormal)) < 0.01f;
	// 操作を離して移動すると、横持ちの左右と傾きが初期姿勢へ滑らかに戻ります。
	carryableMirror_->Update(0.05f, mirrorPosition, 0.0f, false, false, 0.0f, false, 0.0f, true);
	const Vector3 returningNormal = horizontalMirror.GetNormal();
	const bool returnIsGradual = Length(Subtract(returningNormal, aimedNormal)) > 0.001f && std::abs(returningNormal.x) > 0.01f;
	// 移動をすぐ止めても復帰が途中で止まらないことを確認します。
	carryableMirror_->Update(2.0f, mirrorPosition, 0.0f, false, false, 0.0f, false, 0.0f, false);
	const Vector3 returnedNormal = horizontalMirror.GetNormal();
	const bool movementRestoresAim = carryableMirror_->IsHorizontalHeld() && std::abs(returnedNormal.x) < 0.01f &&
		std::abs(returnedNormal.z) < 0.01f && std::abs(returnedNormal.y) > 0.99f;
	// 横持ちで左右へ大きく振ってもPlayerの前方内に収まります。
	carryableMirror_->Update(1.0f, mirrorPosition, 0.0f, false, false, 1000.0f, true, 0.0f);
	const float rightYaw = carryableMirror_->GetObject().GetRotate().y;
	carryableMirror_->Update(0.01f, mirrorPosition, 0.0f, false, false, 0.0f, false, 0.0f);
	carryableMirror_->SetCarried(true);
	carryableMirror_->Update(1.0f, mirrorPosition, 0.0f, false, false, -1000.0f, true, 0.0f);
	const float leftYaw = carryableMirror_->GetObject().GetRotate().y;
	const bool wideHorizontalAim = rightYaw > 1.35f && rightYaw < 1.50f && leftYaw < -1.35f && leftYaw > -1.50f;
	// 横持ちをほぼ縦まで傾けて置いても、水平姿勢だけで判別せず照準を保ちます。
	carryableMirror_->Update(0.5f, mirrorPosition, 0.0f, false, false, 0.0f, true, 1000.0f);
	const bool nearlyVertical = std::abs(carryableMirror_->GetMirror().GetNormal().y) < 0.5f;
	carryableMirror_->Update(0.01f, mirrorPosition, 0.0f, true);
	Vector3 droppedAim{};
	const bool extremeTiltPreserved = nearlyVertical && carryableMirror_->IsHorizontalReflectionMode() &&
		carryableMirror_->GetHorizontalReflectionAim(mirrorPosition, droppedAim);
	carryableMirror_->SetCarried(true);
	carryableMirror_->Update(0.30f, mirrorPosition, 0.0f, false, false, 0.0f, false, 0.0f);
	carryableMirror_->SetCarried(true);
	carryableMirror_->Update(1.0f, mirrorPosition, 0.0f, false);
	gameplaySmokeCarryMirrorHorizontalControl_ = stageSlowContact && reflectsFrontOnly && pointsUp && overheadReflectsForward && assistedForward && reflectedTargetHit && aimAssistWorks && separateMirrorDirections && rotatedSurfaceBounds && extremeTiltPreserved && guideClipsToFloor && guideNeedsHeldMirror && noGuideBelowFloor && noGuideForVerticalBeam && rotatedGuideClips && guideEntersFromBelow && boundedRange && surfaceRecorded && reachesFarTarget && wallStopsReflection && sourceLengthUnchanged && noStationaryMarker && trailCreated && trailFollows && trailRemains && olderTrailExpires && trailExpires && noReentryMarker && lastContactRetained && lastContactExpires && impactFadeCorrect && wideHorizontalAim && pointsDown && shortDragHeld && returnIsGradual && movementRestoresAim && initialUpSlope && initialDownSlope &&
		isHorizontalMirrorFacingUp &&
		isHorizontalMirrorFacingDown && sameCenterBothSides &&
		isHorizontalMirrorFurtherForward &&
		doesLongRightMouseHoldKeepHorizontal && leftHoldKeepsVertical;
	return mirrorPosition;
}

// 携帯鏡による遮光と床へ戻す操作を確認し、通常Laserの遮光も検証します。
void Stage1GameplaySmoke::VerifyLaserBlockingAndDrop(const Vector3& mirrorPosition)
{
	const Mirror& carryMirror = carryableMirror_->GetMirror();
	const auto laserHitsSphere = [&](const Laser& testLaser, const Sphere& sphere) {
		return testLaser.IsHitSphere(sphere, laserCollisionRadius_);
	};
	// 実際に持っている鏡の現在位置と法線を使い、鏡なしなら当たる光が遮られることを確認します。
	const Vector3 carriedMirrorCenter = carryMirror.GetCenter();
	const Vector3 carriedMirrorNormal = carryMirror.GetNormal();
	const Sphere carriedPlayerSphere{
		{
			carriedMirrorCenter.x - carriedMirrorNormal.x * 2.4f,
			carriedMirrorCenter.y - carriedMirrorNormal.y * 2.4f,
			carriedMirrorCenter.z - carriedMirrorNormal.z * 2.4f,
		},
		1.2f,
	};
	const Vector3 carriedTestOrigin{
		carriedMirrorCenter.x + carriedMirrorNormal.x * 3.0f,
		carriedMirrorCenter.y + carriedMirrorNormal.y * 3.0f,
		carriedMirrorCenter.z + carriedMirrorNormal.z * 3.0f,
	};
	const Vector3 carriedTestDirection{
		-carriedMirrorNormal.x,
		-carriedMirrorNormal.y,
		-carriedMirrorNormal.z,
	};
	Laser carriedUnblockedLaser;
	carriedUnblockedLaser.SetOrigin(carriedTestOrigin);
	carriedUnblockedLaser.SetDirection(carriedTestDirection);
	carriedUnblockedLaser.SetMaxDistance(12.0f);
	carriedUnblockedLaser.Update({});
	Laser carriedBlockedLaser;
	carriedBlockedLaser.SetOrigin(carriedTestOrigin);
	carriedBlockedLaser.SetDirection(carriedTestDirection);
	carriedBlockedLaser.SetMaxDistance(12.0f);
	carriedBlockedLaser.SetMaxReflectionCount(1);
	carriedBlockedLaser.Update({ &carryMirror });
	gameplaySmokeCarriedMirrorBlocksPlayer_ =
		laserHitsSphere(carriedUnblockedLaser, carriedPlayerSphere) &&
		carriedBlockedLaser.GetSegments().size() >= 2 &&
		!laserHitsSphere(carriedBlockedLaser, carriedPlayerSphere);
	carryableMirror_->Update(1.0f, mirrorPosition, 0.0f, true);
	gameplaySmokeDroppedMirror_ = !carryableMirror_->IsCarried();

	// 鏡がない時はPlayerへ届き、途中に鏡がある時は入射線が鏡で止まることを確認します。
	const Sphere testPlayerSphere{ { 0.0f, -0.8f, 5.0f }, 1.2f };
	Laser unblockedLaser;
	unblockedLaser.SetOrigin(laserOrigin_);
	unblockedLaser.SetDirection(laserDirection_);
	unblockedLaser.SetMaxDistance(30.0f);
	unblockedLaser.Update({});
	gameplaySmokeLaserHitsPlayer_ = laserHitsSphere(unblockedLaser, testPlayerSphere);

	const Vector3 normalizedLaserDirection = Normalize(laserDirection_);
	const Mirror shieldMirror(
		{
			laserOrigin_.x + normalizedLaserDirection.x * 1.2f,
			laserOrigin_.y + normalizedLaserDirection.y * 1.2f,
			laserOrigin_.z + normalizedLaserDirection.z * 1.2f,
		},
		Multiply(-1.0f, normalizedLaserDirection),
		3.0f,
		3.0f);
	Laser blockedLaser;
	blockedLaser.SetOrigin(laserOrigin_);
	blockedLaser.SetDirection(laserDirection_);
	blockedLaser.SetMaxDistance(30.0f);
	blockedLaser.SetMaxReflectionCount(1);
	blockedLaser.Update({ &shieldMirror });
	gameplaySmokeMirrorBlocksPlayer_ =
		blockedLaser.GetSegments().size() >= 2 &&
		!laserHitsSphere(blockedLaser, testPlayerSphere);

	// 鏡へ接しても反対側のLightでは死亡せず、遮られていないLightは当たることを確認します。
	const Mirror touchingMirror({ 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, 3.6f, 3.6f);
	const Sphere behindMirror{ { 0.0f, 0.0f, -1.20f }, 1.14f };
	Laser touchingLight;
	touchingLight.SetOrigin({ 0.0f, 0.0f, 5.0f });
	touchingLight.SetDirection({ 0.0f, 0.0f, -1.0f });
	touchingLight.SetMaxDistance(10.0f);
	touchingLight.SetMaxReflectionCount(1);
	touchingLight.Update({ &touchingMirror });
	StageHazardLights touchingHazard;
	touchingHazard.SetStaticLights(touchingLight.GetSegments());
	touchingHazard.UpdateStaticOnly(&behindMirror, {});
	const bool candidateTouches = touchingHazard.IsPlayerHit();
	const bool protectedByMirror = !touchingHazard.IsPlayerHitThroughPlacedMirrors(behindMirror, { &touchingMirror });
	const bool unprotectedWithoutMirror = touchingHazard.IsPlayerHitThroughPlacedMirrors(behindMirror, {});
	std::vector<LaserSegment> withOtherLight = touchingLight.GetSegments();
	withOtherLight.push_back({ { 0.0f, 0.0f, -5.0f }, { 0.0f, 0.0f, -1.0f }, false, 0 });
	touchingHazard.SetStaticLights(withOtherLight);
	touchingHazard.UpdateStaticOnly(&behindMirror, {});
	const bool otherLightStillHits = touchingHazard.IsPlayerHitThroughPlacedMirrors(behindMirror, { &touchingMirror });
	const Sphere besideMirror{ { 2.2f, 0.0f, -1.20f }, 1.14f };
	touchingHazard.SetStaticLights({ { { 2.2f, 0.0f, 5.0f }, { 2.2f, 0.0f, -5.0f }, false, 0 } });
	touchingHazard.UpdateStaticOnly(&besideMirror, {});
	const bool lightAroundEdgeStillHits = touchingHazard.IsPlayerHitThroughPlacedMirrors(besideMirror, { &touchingMirror });
	Mirror backfaceMirror({ 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, 3.6f, 3.6f);
	backfaceMirror.SetReflectBackface(false);
	Laser backfaceLight;
	backfaceLight.SetOrigin({ 0.0f, 0.0f, -5.0f });
	backfaceLight.SetDirection({ 0.0f, 0.0f, 1.0f });
	backfaceLight.SetMaxDistance(10.0f);
	backfaceLight.Update({ &backfaceMirror });
	const Sphere behindBackface{ { 0.0f, 0.0f, 1.20f }, 1.14f };
	touchingHazard.SetStaticLights(backfaceLight.GetSegments());
	touchingHazard.UpdateStaticOnly(&behindBackface, {});
	// 鏡の裏で止まるだけなら、反射中の光が来た場合も強い火花にしません。
	LaserSegment stoppedEffect{};
	stoppedEffect.touchedMirror = true;
	stoppedEffect.isReflected = true;
	LaserSegment reflectedEffect = stoppedEffect;
	reflectedEffect.hitMirror = true;
	const bool effectClassification = !stoppedEffect.HasBrightEndEffect() && reflectedEffect.HasBrightEndEffect();
	const bool backfaceStopsAndProtects = effectClassification && backfaceLight.GetSegments().size() == 1 &&
		backfaceLight.GetSegments()[0].touchedMirror && !backfaceLight.GetSegments()[0].hitMirror &&
		touchingHazard.IsPlayerHit() && !touchingHazard.IsPlayerHitThroughPlacedMirrors(behindBackface, { &backfaceMirror });
	gameplaySmokeMirrorBlocksPlayer_ = gameplaySmokeMirrorBlocksPlayer_ &&
		candidateTouches && protectedByMirror && unprotectedWithoutMirror && otherLightStillHits &&
		lightAroundEdgeStillHits && backfaceStopsAndProtects;

	// 持ち運んで向きを変えた鏡を死亡復帰させ、ModelとColliderを同じ開始位置へ戻します。
	carryableMirror_->SetCarried(true);
	carryableMirror_->Update(1.0f, mirrorPosition, 1.57079633f, false);
	carryableMirror_->ResetForRespawn();
	gameplaySmokeMirrorRespawn_ =
		!carryableMirror_->IsCarried() &&
		Length(Subtract(carryableMirror_->GetMirror().GetCenter(), mirrorPosition)) < 0.001f &&
		Length(Subtract(carryableMirror_->GetObb().center, mirrorPosition)) < 0.001f &&
		carryableMirror_->GetMirror().GetNormal().z < -0.99f;
}

// Colliderと編集処理の契約を、Stage本編を変えずに検証します。
void Stage1GameplaySmoke::VerifyColliderAndEditorContracts(Engine::Object3dCommon* object3dCommon)
{
	// GameObjectを作らずに、Colliderだけで重なり・非重なり・無効状態を確認します。
	SphereCollider firstSphereCollider({ 0.0f, 0.0f, 0.0f }, 1.0f);
	SphereCollider overlappingSphereCollider({ 1.5f, 0.0f, 0.0f }, 1.0f);
	SphereCollider separatedSphereCollider({ 3.0f, 0.0f, 0.0f }, 1.0f);
	const bool detectsOverlap = firstSphereCollider.Check(overlappingSphereCollider).isCollision;
	const bool ignoresSeparatedCollider = !firstSphereCollider.Check(separatedSphereCollider).isCollision;
	overlappingSphereCollider.SetEnabled(false);
	const bool ignoresDisabledCollider = !firstSphereCollider.Check(overlappingSphereCollider).isCollision;
	ObbCollider overlappingObbCollider{};
	overlappingObbCollider.SetLocalShape({}, { 1.0f, 1.0f, 1.0f });
	overlappingObbCollider.SyncTransform({ { 1.0f, 1.0f, 1.0f }, {}, { 1.5f, 0.0f, 0.0f } });
	const Collision::CollisionInfo sphereToObbCollision =
		firstSphereCollider.Check(overlappingObbCollider);
	const Collision::CollisionInfo obbToSphereCollision =
		overlappingObbCollider.Check(firstSphereCollider);
	const bool detectsSphereObbOverlap = sphereToObbCollision.isCollision;
	// 呼び出す側を入れ替えても衝突し、押し出す法線だけ反対向きになります。
	const bool detectsObbSphereOverlap =
		obbToSphereCollision.isCollision &&
		Dot(sphereToObbCollision.normal, obbToSphereCollision.normal) < -0.99f;
	ObbCollider secondObbCollider{};
	secondObbCollider.SetLocalShape({}, { 1.0f, 1.0f, 1.0f });
	secondObbCollider.SyncTransform({ { 1.0f, 1.0f, 1.0f }, {}, { 2.5f, 0.0f, 0.0f } });
	const bool detectsObbObbOverlap =
		overlappingObbCollider.Check(secondObbCollider).isCollision;
	// 基底Collider経由でも同じ結果と、呼び出し側の押し出し方向を保ちます。
	const Collider& baseSphere = firstSphereCollider;
	const Collider& baseBox = overlappingObbCollider;
	const Collider& baseSecondBox = secondObbCollider;
	const Collider& baseDisabledSphere = overlappingSphereCollider;
	const Collision::CollisionInfo baseSphereToBox = baseSphere.Check(baseBox);
	const Collision::CollisionInfo baseBoxToSphere = baseBox.Check(baseSphere);
	const bool polymorphicChecks = baseSphereToBox.isCollision && baseBoxToSphere.isCollision &&
		Dot(baseSphereToBox.normal, baseBoxToSphere.normal) < -0.99f &&
		baseBox.Check(baseSecondBox).isCollision && !baseSphere.Check(baseDisabledSphere).isCollision;
	// Player利用側ではColliderの取り出しを省き、Player自身へ判定を依頼できます。
	ObbCollider playerProbeCollider{};
	playerProbeCollider.SetLocalShape({}, { 2.0f, 2.0f, 2.0f });
	playerProbeCollider.SyncTransform({
		{ 1.0f, 1.0f, 1.0f },
		{},
		player_->GetPosition(),
	});
	const bool playerChecksObbDirectly =
		player_->CheckCollision(playerProbeCollider).isCollision;
	// Enemyなどの球Colliderも、Playerから直接判定を呼べます。
	SphereCollider playerSphereProbeCollider{};
	playerSphereProbeCollider.SetShape(player_->GetPosition(), 1.0f);
	const bool playerChecksSphereDirectly =
		player_->CheckCollision(playerSphereProbeCollider).isCollision;
	gameplaySmokeSphereColliderApi_ =
		detectsOverlap &&
		ignoresSeparatedCollider &&
		ignoresDisabledCollider &&
		detectsSphereObbOverlap &&
		detectsObbSphereOverlap &&
		detectsObbObbOverlap &&
		polymorphicChecks &&
		playerChecksObbDirectly &&
		playerChecksSphereDirectly;
	gameplaySmokePlayerMovementStates_ = CheckPlayerMovementStates(object3dCommon);
	gameplaySmokeStageMapColliderFlags_ = CheckStageMapColliderFlags();
	gameplaySmokeStageMapTransformLookup_ = CheckStageMapTransformLookup();
	gameplaySmokeMirrorEditAtomicity_ = CheckMirrorEditsRejectPartialUpdate();
	gameplaySmokeStageEditorRollback_ = CheckStageEditorFailureRollback() && CheckViewportTransformRollback();
	gameplaySmokeStageEditorModelMetadata_ = CheckStageEditorModelMetadata(
		object3dCommon, gameplaySmokeStageEditorPlayerCollision_);
	gameplaySmokeStageEditorMirrorSync_ = CheckStageEditorMirrorSynchronization();
	gameplaySmokeStageMapRepositoryRollback_ = CheckStageMapRepositoryRollback();
}

// Enemyの生成と所有・解放をManagerへ任せられるか検証します。
void Stage1GameplaySmoke::VerifyEnemyManagerOwnership(Engine::Object3dCommon* object3dCommon)
{
	// StageがEnemyを直接newせず、Managerへ一覧生成と寿命管理を任せられるか確認します。
	EnemyManager enemyManager;
	enemyManager.Initialize(object3dCommon);
	const std::vector<Enemy::SpawnData> enemySpawnDataList{
		{ "debug/sphere.obj", { -2.0f, 0.0f, 0.0f }, 0.5f, false },
		{ "debug/sphere.obj", { 2.0f, 0.0f, 0.0f }, 0.5f, false },
	};
	const std::vector<Enemy*> spawnedEnemies =
		enemyManager.SpawnAll(enemySpawnDataList);
	// よく使う一体生成は、SpawnDataを組み立てずに短い引数だけで呼べます。
	Enemy* simpleSpawnedEnemy =
		enemyManager.Spawn("debug/sphere.obj", { 0.0f, 0.0f, 0.0f }, 0.5f);
	const bool hasExpectedSpawnedEnemies =
		spawnedEnemies.size() == 2 && simpleSpawnedEnemy != nullptr && enemyManager.GetCount() == 3 &&
		enemyManager.GetEnemy(0) == spawnedEnemies[0] &&
		enemyManager.GetEnemy(1) == spawnedEnemies[1] &&
		enemyManager.GetEnemy(2) == simpleSpawnedEnemy;
	// EnemyもPlayerと同じように、自分のColliderを意識せず判定を呼べます。
	if (hasExpectedSpawnedEnemies) {
		spawnedEnemies[1]->SetPosition({ -1.25f, 0.0f, 0.0f });
	}
	const bool enemyChecksEnemyDirectly =
		hasExpectedSpawnedEnemies &&
		spawnedEnemies[0]->CheckCollision(spawnedEnemies[1]->GetCollider()).isCollision;
	// 同じManagerを再利用しても、前のステージのEnemyを残さないことを確認します。
	enemyManager.Initialize(object3dCommon);
	const bool initializeClearsEnemies = enemyManager.GetCount() == 0;
	// 異なる派生敵も基底型経由で更新・描画・破棄されることを、本編の敵を追加せずに確認します。
	class ProbeEnemy final : public BaseEnemy
	{
	public:
		ProbeEnemy(int& updates, int& draws, bool& destroyed)
			: updates_(updates), draws_(draws), destroyed_(destroyed) {}
		~ProbeEnemy() override { destroyed_ = true; }
		void Update(const Object3dRenderContext&) override { ++updates_; }
		void Draw() const override { ++draws_; }
	private:
		int& updates_;
		int& draws_;
		bool& destroyed_;
	};
	int updateCount = 0;
	int drawCount = 0;
	bool destroyed = false;
	BaseEnemy* probe = enemyManager.Add(std::make_unique<ProbeEnemy>(updateCount, drawCount, destroyed));
	const Engine::Object3d::DirectionalLight directional{};
	const Engine::Object3d::PointLight point{};
	const Engine::Object3d::SpotLight spot{};
	const Object3dRenderContext renderContext(nullptr, directional, point, spot);
	enemyManager.Update(renderContext);
	enemyManager.Draw();
	const bool polymorphicDispatch = probe && enemyManager.GetBaseEnemy(0) == probe &&
		enemyManager.GetEnemy(0) == nullptr && updateCount == 1 && drawCount == 1;
	enemyManager.Clear();
	gameplaySmokeEnemyManagerSpawn_ =
		hasExpectedSpawnedEnemies && enemyChecksEnemyDirectly && initializeClearsEnemies && polymorphicDispatch && destroyed &&
		enemyManager.GetCount() == 0;
}

// 鏡床とDoorの反射経路を、現在の固定鏡設定で検証します。
void Stage1GameplaySmoke::VerifyFixedMirrorAndDoor(const std::vector<std::unique_ptr<FixedMirror>>& fixedMirrors)
{
	// 鏡床は上から下へ向かうLightを、下から上へ反射することを確認します。
	if (mirrorFloor_) {
		Laser mirrorFloorProbe;
		const Mirror& mirrorFloor = mirrorFloor_->GetMirror();
		mirrorFloorProbe.SetOrigin({
			mirrorFloor.GetCenter().x,
			mirrorFloor.GetCenter().y + 3.0f,
			mirrorFloor.GetCenter().z,
		});
		mirrorFloorProbe.SetDirection({ 0.0f, -1.0f, 0.0f });
		mirrorFloorProbe.SetMaxDistance(8.0f);
		mirrorFloorProbe.SetMaxReflectionCount(1);
		mirrorFloorProbe.Update({ &mirrorFloor });
		Laser mirrorFloorBackfaceProbe;
		mirrorFloorBackfaceProbe.SetOrigin({
			mirrorFloor.GetCenter().x,
			mirrorFloor.GetCenter().y - 3.0f,
			mirrorFloor.GetCenter().z,
		});
		mirrorFloorBackfaceProbe.SetDirection({ 0.0f, 1.0f, 0.0f });
		mirrorFloorBackfaceProbe.SetMaxDistance(8.0f);
		mirrorFloorBackfaceProbe.SetMaxReflectionCount(1);
		mirrorFloorBackfaceProbe.Update({ &mirrorFloor });
		gameplaySmokeMirrorFloorReflectsLaser_ =
			mirrorFloorProbe.GetSegments().size() >= 2 &&
			mirrorFloorProbe.GetSegments().front().hitMirror &&
			mirrorFloorProbe.GetSegments()[1].end.y > mirrorFloorProbe.GetSegments()[1].start.y &&
			mirrorFloorBackfaceProbe.GetSegments().size() >= 2 &&
			mirrorFloorBackfaceProbe.GetSegments().front().hitMirror &&
			mirrorFloorBackfaceProbe.GetSegments()[1].end.y < mirrorFloorBackfaceProbe.GetSegments()[1].start.y;
	}

	// 置き場所に依存せず、回転後の大型MirrorでLightが反射することを確認します。
	if (!fixedMirrors.empty() && fixedMirrors.front()) {
		const Mirror diagonalDoorMirror(
			fixedMirrors.front()->GetMirror().GetCenter(),
			{ std::sin(largeMirrorBaseYaw_ + largeMirrorTargetYawOffset_), 0.0f,
				std::cos(largeMirrorBaseYaw_ + largeMirrorTargetYawOffset_) },
			fixedMirrors.front()->GetMirror().GetWidth(),
			fixedMirrors.front()->GetMirror().GetHeight());
		Laser diagonalDoorLaser;
		const Vector3 mirrorCenter = diagonalDoorMirror.GetCenter();
		const Vector3 mirrorNormal = diagonalDoorMirror.GetNormal();
		diagonalDoorLaser.SetOrigin(Add(mirrorCenter, Multiply(3.0f, mirrorNormal)));
		diagonalDoorLaser.SetDirection(Multiply(-1.0f, mirrorNormal));
		diagonalDoorLaser.SetMaxDistance(20.0f);
		diagonalDoorLaser.SetMaxReflectionCount(1);
		diagonalDoorLaser.Update({ &diagonalDoorMirror });
		gameplaySmokeDoorDiagonalReflection_ = diagonalDoorLaser.GetSegments().size() >= 2 &&
			diagonalDoorLaser.GetSegments().front().hitMirror;
	}
}

// 同名登録や別名共有の変更時に、CameraManagerが選択中の登録を正しく維持するか確認します。
void Stage1GameplaySmoke::VerifyCameraRegistration(Engine::Camera& testCamera)
{
	// 同名再登録と別名共有の両方で、選択中の登録だけが切り替わることを確認します。
	Engine::Camera replacementCamera;
	Engine::CameraManager testCameraManager;
	testCameraManager.AddCamera("MainCamera", &testCamera);
	testCameraManager.AddCamera("MainCamera", &replacementCamera);
	gameplaySmokeCameraRegistrationReplacement_ =
		testCameraManager.GetActiveCamera() == &replacementCamera;
	testCameraManager.AddCamera("AliasCamera", &replacementCamera);
	testCameraManager.AddCamera("AliasCamera", &testCamera);
	gameplaySmokeCameraRegistrationReplacement_ =
		gameplaySmokeCameraRegistrationReplacement_ &&
		testCameraManager.GetActiveCamera() == &replacementCamera;
	testCameraManager.SetActiveCamera("AliasCamera");
	gameplaySmokeCameraRegistrationReplacement_ =
		gameplaySmokeCameraRegistrationReplacement_ &&
		testCameraManager.GetActiveCamera() == &testCamera;
	testCameraManager.AddCamera("AliasCamera", &replacementCamera);
	gameplaySmokeCameraRegistrationReplacement_ =
		gameplaySmokeCameraRegistrationReplacement_ &&
		testCameraManager.GetActiveCamera() == &replacementCamera;
	testCameraManager.RemoveCamera("MainCamera");
	gameplaySmokeCameraRegistrationReplacement_ =
		gameplaySmokeCameraRegistrationReplacement_ &&
		testCameraManager.GetActiveCamera() == &replacementCamera;
	testCameraManager.RemoveCamera("AliasCamera");
	gameplaySmokeCameraRegistrationReplacement_ =
		gameplaySmokeCameraRegistrationReplacement_ &&
		testCameraManager.GetActiveCamera() == nullptr;
}

// 描画用Cameraとは独立したControllerで、段階操作と壁制限を検証します。
void Stage1GameplaySmoke::VerifyCameraControls()
{
	// CameraManagerの登録を先に確認し、その後に同じCameraで操作を確認します。
	Engine::Camera testCamera;
	VerifyCameraRegistration(testCamera);
	Engine::CameraController testController;
	testController.Initialize(&testCamera, { 0.0f, 0.0f, 0.0f });
	testController.SetAutoRecenterEnabled(false);

	// 左一段目のCamera候補へ壁を置き、壁側へ回れないことを確認します。
	constexpr float testYaw = 0.52359878f;
	const float testPitch = testController.GetOrbitPitch();
	const float testDistance = testController.GetDistance();
	const Vector3 testFocus = testController.GetFocus();
	const float horizontalDistance = testDistance * std::cos(testPitch);
	const Vector3 blockedCameraPosition{
		testFocus.x - std::sin(testYaw) * horizontalDistance,
		testFocus.y + std::sin(testPitch) * testDistance,
		testFocus.z - std::cos(testYaw) * horizontalDistance,
	};
	OBB testWall{};
	testWall.center = Lerp(testFocus, blockedCameraPosition, 0.5f);
	testWall.orientations[0] = { 1.0f, 0.0f, 0.0f };
	testWall.orientations[1] = { 0.0f, 1.0f, 0.0f };
	testWall.orientations[2] = { 0.0f, 0.0f, 1.0f };
	testWall.size = { 0.75f, 0.75f, 0.75f };
	gameplaySmokeCameraWallBlock_ =
		!testController.TryStepOrbit(1, { testWall }) &&
		testController.GetOrbitStepIndex() == 0;

	// 注目先が急に反対側へ移っても、Cameraが一Frameで急旋回しないことを確認します。
	Engine::Camera focusSpeedCamera;
	Engine::CameraController focusSpeedController;
	focusSpeedController.Initialize(&focusSpeedCamera, {});
	focusSpeedController.SetAutoRecenterEnabled(false);
	focusSpeedController.SetFocusViewEnabled(true);
	focusSpeedController.SetOrbitYaw(1.35f);
	focusSpeedController.Update(1.0f / 60.0f, {}, {}, false, {});
	const float firstFocusYaw = focusSpeedController.GetOrbitYaw();
	focusSpeedController.SetOrbitYaw(-1.35f);
	focusSpeedController.Update(1.0f / 60.0f, {}, {}, false, {});
	const bool focusTurnLimited = std::abs(focusSpeedController.GetOrbitYaw() - firstFocusYaw) <= 0.026f;
	// 注目中だけ画角が広がり、解除後に通常画角へ戻ることを投影行列で確認します。
	Engine::Camera focusFovCamera;
	Engine::CameraController focusFovController;
	focusFovController.Initialize(&focusFovCamera, {});
	focusFovController.SetAutoRecenterEnabled(false);
	for (int frame = 0; frame < 180; ++frame) { focusFovController.Update(1.0f / 60.0f, {}, {}, false, {}); }
	focusFovCamera.Update();
	const float normalProjectionY = focusFovCamera.GetProjectionMatrix().m[1][1];
	focusFovController.SetFocusViewEnabled(true);
	for (int frame = 0; frame < 180; ++frame) { focusFovController.Update(1.0f / 60.0f, {}, {}, false, {}); }
	focusFovCamera.Update();
	const float centeredFocusProjectionY = focusFovCamera.GetProjectionMatrix().m[1][1];
	const bool focusWidensView = centeredFocusProjectionY < normalProjectionY - 0.1f;
	focusFovController.SetFocusViewEnabled(false);
	for (int frame = 0; frame < 180; ++frame) { focusFovController.Update(1.0f / 60.0f, {}, {}, false, {}); }
	focusFovCamera.Update();
	const bool focusRestoresView = std::abs(focusFovCamera.GetProjectionMatrix().m[1][1] - normalProjectionY) < 0.01f;
	// 注目点の高さでは視線を動かさず、水平の補正と鏡を離した後の向き保持を確認します。
	Engine::Camera focusLookCamera;
	Engine::CameraController focusLookController;
	focusLookController.Initialize(&focusLookCamera, {});
	focusLookController.SetAutoRecenterEnabled(false);
	focusLookController.SetFocusViewEnabled(true);
	focusLookController.SetFocusViewTarget({ -20.0f, 100.0f, 10.0f });
	for (int frame = 0; frame < 180; ++frame) { focusLookController.Update(1.0f / 60.0f, {}, {}, false, {}); }
	focusLookCamera.Update();
	const bool offCenterWidensView = focusLookCamera.GetProjectionMatrix().m[1][1] < centeredFocusProjectionY - 0.1f;
	const Vector3 focusLookBeforeHeightChange = focusLookCamera.GetRotate();
	focusLookController.SetFocusViewTarget({ -20.0f, -100.0f, 10.0f });
	focusLookController.Update(1.0f / 60.0f, {}, {}, false, {});
	const Vector3 focusLookAfterHeightChange = focusLookCamera.GetRotate();
	const bool focusLookHorizontalOnly = std::abs(focusLookBeforeHeightChange.y) > 0.1f &&
		std::abs(focusLookAfterHeightChange.y - focusLookBeforeHeightChange.y) < 0.001f &&
		std::abs(focusLookAfterHeightChange.x - focusLookBeforeHeightChange.x) < 0.001f;
	focusLookController.KeepFocusViewYaw(true);
	focusLookController.SetFocusViewEnabled(false);
	for (int frame = 0; frame < 180; ++frame) { focusLookController.Update(1.0f / 60.0f, {}, {}, false, {}); }
	const bool focusLookKeptOnDrop = std::abs(focusLookCamera.GetRotate().y - focusLookAfterHeightChange.y) < 0.01f;
	focusLookController.ResetToInitialState({});
	focusLookController.Update(1.0f / 60.0f, {}, {}, false, {});
	const bool focusLookReset = std::abs(focusLookCamera.GetRotate().y) < 0.01f;
	// 縦構えでは見やすい距離を確保し、後方の壁がある場合は横側を選びます。
	Engine::Camera guardCamera;
	Engine::CameraController guardController;
	guardController.Initialize(&guardCamera, {});
	guardController.SetAutoRecenterEnabled(false);
	guardController.SetDistanceLock(true);
	guardController.SetGuardViewEnabled(true);
	guardController.SetGuardBehindYaw(0.0f, {});
	const bool openBehind = std::abs(guardController.GetTargetOrbitYaw()) < 0.001f;
	for (int frame = 0; frame < 180; ++frame) { guardController.Update(1.0f / 60.0f, {}, {}, false, {}); }
	const bool closerWhileGuarding = guardController.GetDistance() > 15.0f;
	const bool elevatedWhileGuarding = guardController.GetOrbitPitch() > 0.35f && guardController.GetOrbitPitch() < 0.38f;
	OBB guardWall{};
	guardWall.center = { 0.0f, 1.5f, -4.0f };
	guardWall.orientations[0] = { 1.0f, 0.0f, 0.0f };
	guardWall.orientations[1] = { 0.0f, 1.0f, 0.0f };
	guardWall.orientations[2] = { 0.0f, 0.0f, 1.0f };
	guardWall.size = { 2.0f, 5.0f, 0.3f };
	// 注目だけの場合も壁を避ける方向を選び、通常視点より長い距離を調べます。
	focusSpeedController.SetGuardBehindYaw(0.0f, { guardWall });
	const bool focusAvoidsWall = std::abs(focusSpeedController.GetTargetOrbitYaw()) > 0.2f;
	// 切替先が壁なら位置を変えず、安全な場所なら反対側へ切り替えます。
	Engine::Camera cutCamera;
	Engine::CameraController cutController;
	cutController.Initialize(&cutCamera, {});
	cutController.SetFocusViewEnabled(true);
	const Vector3 beforeBlockedCut = cutController.GetCameraPosition();
	const bool blocksUnsafeCut = !cutController.TryCutFocusOrbit(0.0f, { guardWall }) &&
		Length(Subtract(beforeBlockedCut, cutController.GetCameraPosition())) < 0.001f;
	const bool cutsToOpenSide = cutController.TryCutFocusOrbit(1.35f, {}) &&
		std::abs(cutController.GetOrbitYaw() - 1.35f) < 0.001f;
	guardController.SetGuardBehindYaw(0.0f, { guardWall });
	const bool choosesSide = std::abs(guardController.GetTargetOrbitYaw()) > 0.2f;
	// 壁の手前から構え視点に移る全Frameで、PlayerとCameraの間に壁を挟まないことを確認します。
	Engine::Camera wallGuardCamera;
	Engine::CameraController wallGuardController;
	wallGuardController.Initialize(&wallGuardCamera, {}, 3.0f, 0.0f, 0.32f);
	wallGuardController.SetAutoRecenterEnabled(false);
	wallGuardController.SetDistance(14.0f);
	wallGuardController.SetGuardViewEnabled(true);
	bool stayedInsideWall = true;
	for (int frame = 0; frame < 180; ++frame) {
		wallGuardController.SetGuardBehindYaw(0.0f, { guardWall });
		wallGuardController.Update(1.0f / 60.0f, {}, {}, false, { guardWall });
		if (Collision::SegmentOBB(wallGuardController.GetFocus(), wallGuardController.GetCameraPosition(), guardWall, 0.0f).isHit) {
			stayedInsideWall = false;
		}
	}
	// 壁のそばで注目を解除する間も、Cameraが壁を抜けず通常視点へ戻ることを確認します。
	Engine::Camera wallFocusCamera;
	Engine::CameraController wallFocusController;
	wallFocusController.Initialize(&wallFocusCamera, {}, 3.0f, 0.0f, 0.32f);
	wallFocusController.SetAutoRecenterEnabled(false);
	wallFocusController.SetDistance(14.0f);
	wallFocusController.SetFocusViewEnabled(true);
	for (int frame = 0; frame < 180; ++frame) {
		wallFocusController.SetGuardBehindYaw(1.0f, { guardWall });
		wallFocusController.Update(1.0f / 60.0f, {}, {}, false, { guardWall });
	}
	wallFocusController.SetFocusViewEnabled(false);
	wallFocusController.ReturnToInitialView();
	bool focusReturnStaysInsideWall = true;
	for (int frame = 0; frame < 180; ++frame) {
		wallFocusController.Update(1.0f / 60.0f, {}, {}, false, { guardWall });
		if (Collision::SegmentOBB(wallFocusController.GetFocus(), wallFocusController.GetCameraPosition(), guardWall, 0.0f).isHit) {
			focusReturnStaysInsideWall = false;
		}
	}
	// 壁のない場所でCameraが横にいる状態から解除し、目標値だけでなく実際の位置も戻るか確認します。
	guardController.SetOrbitYaw(1.57079633f);
	for (int frame = 0; frame < 180; ++frame) { guardController.Update(1.0f / 60.0f, {}, {}, false, {}); }
	const Vector3 beforeReturn = guardController.GetCameraPosition();
	guardController.SetGuardViewEnabled(false);
	guardController.ReturnToInitialView();
	const bool resetDoesNotTeleport = Length(Subtract(beforeReturn, guardController.GetCameraPosition())) < 0.001f && std::abs(guardController.GetTargetOrbitYaw()) < 0.001f;
	for (int frame = 0; frame < 180; ++frame) { guardController.Update(1.0f / 60.0f, {}, {}, false, {}); }
	const float actualDistanceAfterGuard = Length(Subtract(guardController.GetCameraPosition(), guardController.GetFocus()));
	gameplaySmokeGuardCamera_ = offCenterWidensView && focusLookHorizontalOnly && focusLookKeptOnDrop && focusLookReset && focusWidensView && focusRestoresView && focusReturnStaysInsideWall && blocksUnsafeCut && cutsToOpenSide && focusAvoidsWall && focusTurnLimited && resetDoesNotTeleport && openBehind && closerWhileGuarding && elevatedWhileGuarding && choosesSide && stayedInsideWall && guardController.GetDistance() > 13.9f &&
		actualDistanceAfterGuard > 13.5f && guardController.GetOrbitPitch() < 0.34f;
	// 壁越しシルエットを使うStageでは、壁があってもCameraをPlayer側へ縮めないことを確認します。
	Engine::Camera silhouetteCamera;
	Engine::CameraController silhouetteController;
	silhouetteController.Initialize(&silhouetteCamera, { 0.0f, 0.0f, 0.0f });
	silhouetteController.SetAutoRecenterEnabled(false);
	silhouetteController.SetWallAvoidanceEnabled(false);
	const Vector3 silhouetteTargetPosition = silhouetteController.GetCameraPosition();
	OBB silhouetteWall{};
	silhouetteWall.center = Lerp(
		silhouetteController.GetFocus(),
		silhouetteTargetPosition,
		0.5f);
	silhouetteWall.orientations[0] = { 1.0f, 0.0f, 0.0f };
	silhouetteWall.orientations[1] = { 0.0f, 1.0f, 0.0f };
	silhouetteWall.orientations[2] = { 0.0f, 0.0f, 1.0f };
	silhouetteWall.size = { 0.75f, 0.75f, 0.75f };
	silhouetteController.Update(
		1.0f / 60.0f,
		{ 0.0f, 0.0f, 0.0f },
		{},
		false,
		{ silhouetteWall });
	const Vector3 silhouettePositionDifference{
		silhouetteController.GetCameraPosition().x - silhouetteTargetPosition.x,
		silhouetteController.GetCameraPosition().y - silhouetteTargetPosition.y,
		silhouetteController.GetCameraPosition().z - silhouetteTargetPosition.z,
	};
	gameplaySmokeCameraKeepsDistanceBehindWall_ =
		Length(silhouettePositionDifference) < 0.0001f;

	// 一段目の直後も現在角度が目標へ瞬間移動せず、途中にあることを確認します。
	const float yawBeforeStep = testController.GetOrbitYaw();
	const bool firstOrbitStep = testController.TryStepOrbit(1, {});
	testController.Update(
		1.0f / 60.0f,
		{ 0.0f, 0.0f, 0.0f },
		{},
		true,
		{});
	const float yawAfterOneFrame = testController.GetOrbitYaw();
	gameplaySmokeCameraSmooth_ =
		firstOrbitStep &&
		yawAfterOneFrame > yawBeforeStep + 0.0001f &&
		yawAfterOneFrame < testYaw - 0.0001f;

	// PlayerがCamera側へ後退しても、Dead Zoneを越えたFocusがすぐ追いつくことを確認します。
	Engine::Camera backwardTestCamera;
	Engine::CameraController backwardTestController;
	backwardTestController.Initialize(&backwardTestCamera, { 0.0f, 0.0f, 0.0f });
	backwardTestController.SetAutoRecenterEnabled(false);
	backwardTestController.Update(
		0.25f,
		{ 0.0f, 0.0f, -8.0f },
		{ 0.0f, 0.0f, -1.0f },
		false,
		{});
	gameplaySmokeCameraBacktracks_ = backwardTestController.GetFocus().z < -5.0f;

	// 左右を十二回押すと、一回30度のまま360度回り切れることを確認します。
	Engine::Camera fullOrbitCamera;
	Engine::CameraController fullOrbitController;
	fullOrbitController.Initialize(&fullOrbitCamera, { 0.0f, 0.0f, 0.0f });
	fullOrbitController.SetAutoRecenterEnabled(false);
	bool canCompleteFullOrbit = true;
	for (int stepIndex = 0; stepIndex < 12; ++stepIndex) {
		canCompleteFullOrbit &= fullOrbitController.TryStepOrbit(1, {});
	}
	const bool canReturnFromFullOrbit =
		fullOrbitController.TryStepOrbit(-1, {}) &&
		fullOrbitController.GetOrbitStepIndex() == 11;
	const bool distanceReachedFarLimit =
		testController.TryStepDistance(1, {}) &&
		!testController.TryStepDistance(1, {}) &&
		testController.GetDistanceStepIndex() == 3;
	const bool distanceReachedNearLimit =
		testController.TryStepDistance(-1, {}) &&
		testController.TryStepDistance(-1, {}) &&
		testController.TryStepDistance(-1, {}) &&
		!testController.TryStepDistance(-1, {}) &&
		testController.GetDistanceStepIndex() == 0;
	gameplaySmokeCameraSteps_ =
		canCompleteFullOrbit &&
		canReturnFromFullOrbit &&
		distanceReachedFarLimit &&
		distanceReachedNearLimit;
	// 周回・距離を操作した後、復帰時のCamera本体とControllerが同じ初期視点を持つか確認します。
	testController.ResetToInitialState({ 3.0f, 0.0f, 4.0f });
	gameplaySmokeCameraRespawn_ =
		std::abs(testController.GetDistance() - 14.0f) < 0.001f &&
		std::abs(testController.GetOrbitYaw()) < 0.001f &&
		std::abs(testController.GetOrbitPitch() - 0.32f) < 0.001f &&
		std::abs(testController.GetFocus().x - 3.0f) < 0.001f &&
		std::abs(testController.GetFocus().z - 4.0f) < 0.001f &&
		Length(Subtract(testCamera.GetTranslate(), testController.GetCameraPosition())) < 0.001f;

	// 外壁へ後退しても球の中へ寄り切らず、天井の下へ上がってから通常視点へ戻るか確認します。
	Engine::Camera wallCamera;
	Engine::CameraController wallController;
	wallController.Initialize(&wallCamera, { 0.0f, 0.0f, 0.0f });
	wallController.SetAutoRecenterEnabled(false);
	OBB entranceWall{};
	entranceWall.center = { 0.0f, 1.5f, -4.0f };
	entranceWall.orientations[0] = { 1.0f, 0.0f, 0.0f };
	entranceWall.orientations[1] = { 0.0f, 1.0f, 0.0f };
	entranceWall.orientations[2] = { 0.0f, 0.0f, 1.0f };
	entranceWall.size = { 11.0f, 4.0f, 0.3f };
	OBB ceiling{};
	ceiling.center = { 0.0f, 7.0f, 0.0f };
	ceiling.orientations[0] = { 1.0f, 0.0f, 0.0f };
	ceiling.orientations[1] = { 0.0f, 1.0f, 0.0f };
	ceiling.orientations[2] = { 0.0f, 0.0f, 1.0f };
	ceiling.size = { 11.0f, 1.0f, 40.0f };
	for (int frame = 0; frame < 60; ++frame) {
		wallController.Update(1.0f / 60.0f, { 0.0f, 0.0f, 0.0f }, {}, false, { entranceWall, ceiling });
	}
	const Vector3 raisedPosition = wallController.GetCameraPosition();
	const Vector3 raisedFocus = wallController.GetFocus();
	const bool reachedSafeUpperView =
		Length(Subtract(raisedPosition, raisedFocus)) > 3.5f &&
		raisedPosition.y > raisedFocus.y + 3.0f &&
		!Collision::SegmentOBB(raisedFocus, raisedPosition, entranceWall, 0.3f).isHit &&
		!Collision::SegmentOBB(raisedFocus, raisedPosition, ceiling, 0.3f).isHit &&
		std::abs(wallController.GetOrbitPitch() - 0.32f) < 0.001f;
	for (int frame = 0; frame < 180; ++frame) {
		wallController.Update(1.0f / 60.0f, { 0.0f, 0.0f, 0.0f }, {}, false, {});
	}
	// 横壁では手動角度を保持したまま室内側へ回り、毎Frame外壁を越えないか確認します。
	Engine::Camera sideWallCamera;
	Engine::CameraController sideWallController;
	sideWallController.Initialize(&sideWallCamera, { 0.0f, 0.0f, 0.0f });
	sideWallController.SetAutoRecenterEnabled(false);
	OBB sideWall = entranceWall;
	sideWall.center = { -4.0f, 1.5f, 0.0f };
	sideWall.size = { 0.3f, 4.0f, 40.0f };
	sideWallController.SetOrbitYaw(0.7f);
	for (int frame = 0; frame < 60; ++frame) {
		sideWallController.Update(1.0f / 60.0f, { 0.0f, 0.0f, 0.0f }, {}, false, { sideWall, ceiling });
	}
	bool remainedInsideSideWall = true;
	for (int frame = 0; frame < 90; ++frame) {
		sideWallController.Update(1.0f / 60.0f, { 0.0f, 0.0f, 0.0f }, {}, false, { sideWall, ceiling });
		remainedInsideSideWall &=
			!Collision::SegmentOBB(sideWallController.GetFocus(),
				sideWallController.GetCameraPosition(), sideWall, 0.3f).isHit;
	}
	const Vector3 sideWallPosition = sideWallController.GetCameraPosition();
	const bool turnedInsideSideWall =
		remainedInsideSideWall &&
		sideWallPosition.x > -3.6f &&
		sideWallPosition.z < -5.0f &&
		Length(Subtract(sideWallPosition, sideWallController.GetFocus())) > 6.0f &&
		std::abs(sideWallController.GetOrbitYaw() - 0.7f) < 0.001f &&
		!sideWallController.TryStepOrbit(1, { sideWall, ceiling });
	gameplaySmokeCameraRisesNearWall_ =
		reachedSafeUpperView &&
		turnedInsideSideWall &&
		Length(Subtract(wallController.GetCameraPosition(),
			{ 0.0f, 1.2f + 14.0f * std::sin(0.32f), -14.0f * std::cos(0.32f) })) < 0.15f;
}

// 自動確認が有効かを返し、Stage1が専用の入力制御を選ぶために使います。
bool Stage1GameplaySmoke::IsEnabled() const
{
	return gameplaySmokeEnabled_;
}

// 接地・反射Texture・危険Light・Doorの結果を、各フレームで先に蓄積します。
void Stage1GameplaySmoke::ObserveFrame(const UpdateContext& context, float deltaTime)
{
	const auto& fixedMirrors = *fixedMirrors_;

	++gameplaySmokeFrame_;
	gameplaySmokeElapsedTime_ += (std::max)(deltaTime, 0.0f);
	if (player_->IsGrounded()) {
		gameplaySmokeSawGrounded_ = true;
	}
	for (const auto& fixedMirror : fixedMirrors) {
		if (fixedMirror && fixedMirror->HasReflectionCapture()) {
			gameplaySmokeFixedMirrorReflection_ = true;
			break;
		}
	}
	if (mirrorFloor_ && mirrorFloor_->HasReflectionCapture()) {
		gameplaySmokeMirrorFloorReflection_ = true;
	}
	const auto hasReflectedSegment = [](const std::vector<LaserSegment>& segments) {
		return std::any_of(
			segments.begin(),
			segments.end(),
			[](const LaserSegment& segment) { return segment.hitMirror; });
	};
	gameplaySmokeHazardLightReflection_ =
		gameplaySmokeHazardLightReflection_ ||
		hasReflectedSegment(context.hazardLights->GetCeilingSweepSegments()) ||
		hasReflectedSegment(context.hazardLights->GetHorizontalMoveSegments()) ||
		hasReflectedSegment(context.hazardLights->GetBottomPulseSegments()) ||
		hasReflectedSegment(context.hazardLights->GetOrbitSegments());
	const auto& staticSegments = context.hazardLights->GetStaticSegments();
	gameplaySmokeStaticMirrorReflection_ = gameplaySmokeStaticMirrorReflection_ ||
		std::any_of(staticSegments.begin(), staticSegments.end(),
			[](const LaserSegment& segment) { return segment.hitMirror; });
	const auto startsAt = [&staticSegments](const Vector3& position)
	{
		return std::any_of(staticSegments.begin(), staticSegments.end(), [&](const LaserSegment& segment) {
			return Length(Subtract(segment.start, position)) < 0.001f;
		});
	};
	const auto& staticSources = context.hazardLights->GetStaticLightSources();
	gameplaySmokeStaticLightsLoaded_ = gameplaySmokeStaticLightsLoaded_ ||
		(!staticSources.empty() && std::all_of(staticSources.begin(), staticSources.end(),
			[&](const LaserSegment& source) { return startsAt(source.start); }));
	if (context.lightPuzzle) {
		gameplaySmokeSwitchInitiallyUnlit_ = gameplaySmokeSwitchInitiallyUnlit_ ||
			!context.lightPuzzle->IsChargeSwitchReceivingLight();
	}
	const auto& orbit = context.hazardLights->GetOrbitSegments();
	if (orbit.size() == 3) {
		Vector3 average{};
		for (const LaserSegment& beam : orbit) {
			average.x += beam.start.x / 3.0f;
			average.z += beam.start.z / 3.0f;
		}
		const Vector3& center = context.hazardLights->GetOrbitCenter();
		gameplaySmokeOrbitCenterApplied_ = gameplaySmokeOrbitCenterApplied_ ||
			(std::abs(average.x - center.x) < 0.01f && std::abs(average.z - center.z) < 0.01f);
	}
	gameplaySmokeDoorStartsClosed_ =
		gameplaySmokeDoorStartsClosed_ ||
		(!context.isDoorSwitchReceivingLight && context.doorOpenAmount <= 0.01f);
}

// 置いた鏡の衝突登録を見てから、Playerへ一時的に持たせて向きの追従を確認します。
void Stage1GameplaySmoke::VerifyDroppedMirrorAndFacing(const UpdateContext& context)
{
	// 置いたMirrorのOBBが、実際にPlayerへ渡す障害物一覧へ含まれるかを確認します。
	// Collider単体の存在だけでなく、StageCollisionWorldへの登録漏れもここで検出できます。
	if (gameplaySmokeDroppedMirror_ && carryableMirror_ &&
		!carryableMirror_->IsCarried() && context.solidObbs) {
		const MyMath::OBB& droppedMirrorObb = carryableMirror_->GetObb();
		gameplaySmokeDroppedMirrorIsSolid_ = std::any_of(
			context.solidObbs->begin(),
			context.solidObbs->end(),
			[&droppedMirrorObb](const MyMath::OBB& solidObb)
			{
				const Vector3 centerDifference{
					solidObb.center.x - droppedMirrorObb.center.x,
					solidObb.center.y - droppedMirrorObb.center.y,
					solidObb.center.z - droppedMirrorObb.center.z,
				};
				const Vector3 sizeDifference{
					solidObb.size.x - droppedMirrorObb.size.x,
					solidObb.size.y - droppedMirrorObb.size.y,
					solidObb.size.z - droppedMirrorObb.size.z,
				};
				return Length(centerDifference) < 0.001f && Length(sizeDifference) < 0.001f;
			});
	}
	// 本編のStage1::UpdateMirrorGameplayを通し、横向きのPlayerへ鏡面と持ち位置が追従するかを確認します。
	// 確認後は元の床位置へ戻し、後続の落下確認へ影響させません。
	if (carryableMirror_ && !gameplaySmokeStageMirrorProbeStarted_ &&
		gameplaySmokeDroppedMirrorIsSolid_ && gameplaySmokeElapsedTime_ < 6.0f &&
		player_->GetFacingYaw() > 1.3f) {
		gameplaySmokeStageMirrorDropPosition_ = carryableMirror_->GetMirror().GetCenter();
		carryableMirror_->SetCarried(true);
		gameplaySmokeStageMirrorProbeStarted_ = true;
	} else if (carryableMirror_ && gameplaySmokeStageMirrorProbeStarted_ &&
		!gameplaySmokeStageMirrorProbeFinished_) {
		const float facingYaw = player_->GetFacingYaw();
		const Vector3 playerForward{ std::sin(facingYaw), 0.0f, std::cos(facingYaw) };
		const Mirror& heldMirror = carryableMirror_->GetMirror();
		const Vector3 heldOffset{
			heldMirror.GetCenter().x - player_->GetPosition().x,
			0.0f,
			heldMirror.GetCenter().z - player_->GetPosition().z,
		};
		const float heldDistance = Length(heldOffset);
		gameplaySmokeStageMirrorFollowsPlayerFacing_ =
			heldDistance > 0.001f &&
			Dot(heldOffset, playerForward) / heldDistance > 0.95f &&
			Dot(heldMirror.GetNormal(), playerForward) > 0.95f;
		if (gameplaySmokeStageMirrorFollowsPlayerFacing_ || gameplaySmokeElapsedTime_ >= 6.5f) {
			carryableMirror_->SetCarried(false);
			carryableMirror_->SetDroppedPosition(gameplaySmokeStageMirrorDropPosition_);
			gameplaySmokeStageMirrorProbeFinished_ = true;
		}
	}
}

// 鏡の追従検証後に一度だけ床外へ移し、Playerの接地解除と落下を記録します。
void Stage1GameplaySmoke::VerifyFallProbe()
{
	// 床の端へ歩かせる検証は、Stageの床形状が変わると成立しません。
	// 開始演出後に床から離れた位置へ一度だけ移し、重力と落下だけを独立して確認します。
	if (gameplaySmokeSawGrounded_ &&
		!gameplaySmokeStartedFallProbe_ &&
		gameplaySmokeElapsedTime_ >= 7.0f) {
		player_->SetPosition({
			gameplaySmokeStartPosition_.x + 20.0f,
			gameplaySmokeStartY_,
			gameplaySmokeStartPosition_.z,
		});
		gameplaySmokeStartedFallProbe_ = true;
	}
	if (gameplaySmokeStartedFallProbe_ && !player_->IsGrounded()) {
		gameplaySmokeLeftFloor_ = true;
	}
	if (gameplaySmokeLeftFloor_ &&
		player_->GetPosition().y < gameplaySmokeStartY_ - 1.0f) {
		gameplaySmokeFell_ = true;
	}
}

// Stage1の本編結果を順に確認し、終了条件を満たした時だけログを出力します。
void Stage1GameplaySmoke::Update(const UpdateContext& context, float deltaTime)
{
	if (!gameplaySmokeEnabled_ || !player_) {
		return;
	}

	if (!fixedMirrors_ || !context.hazardLights) {
		return;
	}
	ObserveFrame(context, deltaTime);
	VerifyDroppedMirrorAndFacing(context);
	VerifyFallProbe();
	FinishWhenReady();
}

// 成功条件か時間制限に達した時だけ全項目を判定し、今回の結果を記録します。
void Stage1GameplaySmoke::FinishWhenReady()
{
	const bool finishedSuccessfully =
		gameplaySmokeFell_ && gameplaySmokeElapsedTime_ >= 3.0f;
	const bool timedOut =
		gameplaySmokeElapsedTime_ >= kGameplaySmokeTimeoutSeconds ||
		gameplaySmokeFrame_ >= kGameplaySmokeMaximumFrameCount;
	if (!finishedSuccessfully && !timedOut) {
		return;
	}

	const bool reflectionClipPlane = CheckReflectionClipPlane();
	const bool mirrorVisibility = CheckMirrorVisibility();
	const bool success =
		reflectionClipPlane && mirrorVisibility &&
		gameplaySmokeSphereColliderApi_ &&
		gameplaySmokePlayerMovementStates_ &&
		gameplaySmokeStageMapColliderFlags_ &&
		gameplaySmokeStageMapTransformLookup_ &&
		gameplaySmokeLightDeathState_ &&
		gameplaySmokeHpAndHint_ &&
		gameplaySmokeStageProgress_ &&
		gameplaySmokePauseTransitions_ &&
		gameplaySmokeMirrorRecovery_ &&
		gameplaySmokeHazardFocusFallback_ &&
		gameplaySmokeHazardTiming_ &&
		gameplaySmokeAllLightSwitches_ &&
		gameplaySmokeStaticLightsLoaded_ &&
		gameplaySmokeStaticMirrorReflection_ &&
		gameplaySmokeHandheldSwitchPath_ &&
		gameplaySmokeSwitchInitiallyUnlit_ &&
		gameplaySmokeOrbitCenterApplied_ &&
		gameplaySmokeMirrorEditAtomicity_ &&
		gameplaySmokeStageEditorRollback_ &&
		gameplaySmokeStageEditorModelMetadata_ &&
		gameplaySmokeStageEditorPlayerCollision_ &&
		gameplaySmokeStageEditorMirrorSync_ &&
		gameplaySmokeStageMapRepositoryRollback_ &&
		gameplaySmokeEnemyManagerSpawn_ &&
		gameplaySmokePickedUpMirror_ &&
		gameplaySmokeDroppedMirror_ &&
		gameplaySmokeDroppedHorizontalMirrorPreserved_ &&
		gameplaySmokeMirrorRespawn_ &&
		gameplaySmokeDroppedMirrorIsSolid_ &&
		gameplaySmokeCarryMirrorReflectedLaser_ &&
		gameplaySmokeCarryMirrorBackfaceIgnored_ &&
		gameplaySmokeCarryMirrorFollowsPlayerFacing_ &&
		gameplaySmokeVerticalGuardMirror_ &&
		gameplaySmokeStageMirrorFollowsPlayerFacing_ &&
		gameplaySmokeCarryMirrorHorizontalControl_ &&
		gameplaySmokeCarryMirrorTiltRedirectsLaser_ &&
		gameplaySmokeCarriedMirrorBlocksPlayer_ &&
		gameplaySmokeLaserHitsPlayer_ &&
		gameplaySmokeMirrorBlocksPlayer_ &&
		gameplaySmokeFixedMirrorReflection_ &&
		gameplaySmokeMirrorFloorReflectsLaser_ &&
		gameplaySmokeMirrorFloorActualBlocking_ &&
		gameplaySmokeMirrorFloorReflection_ &&
		gameplaySmokeHazardReflectionRoute_ &&
		gameplaySmokeDoorStartsClosed_ &&
		gameplaySmokeDoorDiagonalReflection_ &&
		gameplaySmokeCameraRegistrationReplacement_ &&
		gameplaySmokeCameraSteps_ &&
		gameplaySmokeCameraRespawn_ &&
		gameplaySmokeCameraWallBlock_ &&
		gameplaySmokeGuardCamera_ &&
		gameplaySmokeCameraKeepsDistanceBehindWall_ &&
		gameplaySmokeCameraSmooth_ &&
		gameplaySmokeCameraBacktracks_ &&
		gameplaySmokeCameraRisesNearWall_ &&
		gameplaySmokeSawGrounded_ &&
		gameplaySmokeLeftFloor_ &&
		gameplaySmokeFell_;
	std::ofstream log("logs/stage1_gameplay_smoke.log", std::ios::trunc);
	if (log) {
		log << (success ? "SUCCESS" : "FAILURE")
			<< ": reflectionClipPlane=" << reflectionClipPlane
			<< " mirrorVisibility=" << mirrorVisibility
			<< " sphereColliderApi=" << gameplaySmokeSphereColliderApi_
			<< " playerMovementStates=" << gameplaySmokePlayerMovementStates_
			<< " stageMapColliderFlags=" << gameplaySmokeStageMapColliderFlags_
			<< " stageMapTransformLookup=" << gameplaySmokeStageMapTransformLookup_
			<< " lightDeathState=" << gameplaySmokeLightDeathState_
			<< " hpAndHint=" << gameplaySmokeHpAndHint_ << " stageProgress=" << gameplaySmokeStageProgress_
			<< " pauseTransitions=" << gameplaySmokePauseTransitions_
			<< " mirrorRecovery=" << gameplaySmokeMirrorRecovery_
			<< " hazardFocusFallback=" << gameplaySmokeHazardFocusFallback_
			<< " hazardTiming=" << gameplaySmokeHazardTiming_
			<< " allLightSwitches=" << gameplaySmokeAllLightSwitches_
			<< " staticLightsLoaded=" << gameplaySmokeStaticLightsLoaded_
			<< " staticMirrorReflection=" << gameplaySmokeStaticMirrorReflection_
			<< " handheldSwitchPath=" << gameplaySmokeHandheldSwitchPath_
			<< " switchInitiallyUnlit=" << gameplaySmokeSwitchInitiallyUnlit_
			<< " orbitCenterApplied=" << gameplaySmokeOrbitCenterApplied_
			<< " mirrorEditAtomicity=" << gameplaySmokeMirrorEditAtomicity_
			<< " stageEditorRollback=" << gameplaySmokeStageEditorRollback_
			<< " stageEditorModelMetadata=" << gameplaySmokeStageEditorModelMetadata_
			<< " stageEditorPlayerCollision=" << gameplaySmokeStageEditorPlayerCollision_
			<< " stageEditorMirrorSync=" << gameplaySmokeStageEditorMirrorSync_
			<< " stageMapRepositoryRollback=" << gameplaySmokeStageMapRepositoryRollback_
			<< " enemyManager=" << gameplaySmokeEnemyManagerSpawn_
			<< " picked=" << gameplaySmokePickedUpMirror_
			<< " dropped=" << gameplaySmokeDroppedMirror_
			<< " horizontalDropPreserved=" << gameplaySmokeDroppedHorizontalMirrorPreserved_
			<< " mirrorRespawn=" << gameplaySmokeMirrorRespawn_
			<< " droppedMirrorSolid=" << gameplaySmokeDroppedMirrorIsSolid_
			<< " carryLaser=" << gameplaySmokeCarryMirrorReflectedLaser_
			<< " carryBackface=" << gameplaySmokeCarryMirrorBackfaceIgnored_
			<< " carryFollowsPlayerFacing=" << gameplaySmokeCarryMirrorFollowsPlayerFacing_
			<< " verticalGuardMirror=" << gameplaySmokeVerticalGuardMirror_
			<< " stageMirrorFollowsPlayerFacing=" << gameplaySmokeStageMirrorFollowsPlayerFacing_
			<< " carryHorizontal=" << gameplaySmokeCarryMirrorHorizontalControl_
			<< " carryTiltLaser=" << gameplaySmokeCarryMirrorTiltRedirectsLaser_
			<< " carriedMirrorBlocksPlayer=" << gameplaySmokeCarriedMirrorBlocksPlayer_
			<< " laserHitsPlayer=" << gameplaySmokeLaserHitsPlayer_
			<< " mirrorBlocksPlayer=" << gameplaySmokeMirrorBlocksPlayer_
			<< " fixedMirrorReflection=" << gameplaySmokeFixedMirrorReflection_
			<< " mirrorFloorLaser=" << gameplaySmokeMirrorFloorReflectsLaser_
			<< " mirrorFloorBlockedWorld=" << gameplaySmokeMirrorFloorActualBlocking_
			<< " mirrorFloorReflection=" << gameplaySmokeMirrorFloorReflection_
			<< " hazardReflection=" << gameplaySmokeHazardLightReflection_
			<< " hazardReflectionRoute=" << gameplaySmokeHazardReflectionRoute_
			<< " doorStartsClosed=" << gameplaySmokeDoorStartsClosed_
			<< " doorDiagonal=" << gameplaySmokeDoorDiagonalReflection_
			<< " cameraRegistrationReplacement=" << gameplaySmokeCameraRegistrationReplacement_
			<< " cameraSteps=" << gameplaySmokeCameraSteps_
			<< " cameraRespawn=" << gameplaySmokeCameraRespawn_
			<< " cameraWall=" << gameplaySmokeCameraWallBlock_
			<< " guardCamera=" << gameplaySmokeGuardCamera_
			<< " cameraKeepsDistance=" << gameplaySmokeCameraKeepsDistanceBehindWall_
			<< " cameraSmooth=" << gameplaySmokeCameraSmooth_
			<< " cameraBacktracks=" << gameplaySmokeCameraBacktracks_
			<< " cameraRisesNearWall=" << gameplaySmokeCameraRisesNearWall_
			<< " grounded=" << gameplaySmokeSawGrounded_
			<< " fallProbe=" << gameplaySmokeStartedFallProbe_
			<< " leftFloor=" << gameplaySmokeLeftFloor_
			<< " fell=" << gameplaySmokeFell_
			<< " startPosition=" << gameplaySmokeStartPosition_.x
			<< ',' << gameplaySmokeStartPosition_.y
			<< ',' << gameplaySmokeStartPosition_.z
			<< " position=" << player_->GetPosition().x
			<< ',' << player_->GetPosition().y
			<< ',' << player_->GetPosition().z
			<< " seconds=" << gameplaySmokeElapsedTime_
			<< '\n';
	}
	gameplaySmokeEnabled_ = false;
	PostQuitMessage(success ? 0 : 1);
}
