#include "Stage.h"

#include "CarryableMirror.h"
#include "Camera.h"
#include "CameraManager.h"
#include "StageHazardLights.h"
#include "Collision.h"
#include "DirectXCommon.h"
#include "FixedMirror.h"
#include "ImGuiManager.h"
#include "Input.h"
#include "Player.h"
#include "StagePauseOverlay.h"
#include <dinput.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

using namespace MyMath;

// Player自身の向きを携帯鏡へ渡し、操作・Puzzle Laserの反射・Player接触を更新します。
void Stage::UpdateMirrorGameplay()
{
	// Eキー・Mouse入力をCarryableMirrorへ渡し、鏡のTransformとLaser反射経路を同じフレームで更新します。
	if (!player_ || !carryableMirror_) {
		return;
	}

	Engine::Input* input = Engine::Input::GetInstance();
	const Vector2 mouseScreen = input->GetMouseScreen();
	// ImGuiのInspectorやSliderを右クリックしても、Game View外ならMirror操作へ渡しません。
	const bool isMouseOverGameView =
		ImGuiManager::GetInstance()->IsGameViewActive() &&
		ImGuiManager::GetInstance()->IsMouseOverGameView(mouseScreen.x, mouseScreen.y);
	const bool interactPressed =
		ImGuiManager::GetInstance()->IsGameViewActive() &&
		input->TriggerKey(DIK_E);
	const bool eHeld = ImGuiManager::GetInstance()->IsGameViewActive() && input->PushKey(DIK_E);
	// 何も持っていない時は、Eを押した近くの鏡を操作対象にします。
	if (interactPressed) {
		SelectCarryableMirrorForInteraction();
	}
	const bool mirrorInteract = UpdateMirrorInteraction(
		interactPressed, eHeld, Engine::DirectXCommon::GetInstance()->GetDeltaTime());
	const bool wasCarried = carryableMirror_->IsCarried();
	// 横持ちから縦へ戻すクリックと、次の構え操作を区別します。
	const bool leftHeld = input->IsMouseButtonPressed(0);
	if (!leftHeld) { waitForVerticalGuardRelease_ = false; }
	if (isMouseOverGameView && leftHeld && carryableMirror_->IsHorizontalHeld()) {
		carryableMirror_->ReturnToVerticalHold();
		waitForVerticalGuardRelease_ = true;
	}
	// 左クリックは縦向きの盾、右クリックは押した瞬間から水平Mirrorを操作します。
	const bool isMirrorAiming =
		isMouseOverGameView &&
		carryableMirror_->IsCarried() && !waitForVerticalGuardRelease_ &&
		leftHeld;
	const bool isHorizontalMirrorHeld =
		isMouseOverGameView &&
		carryableMirror_->IsCarried() &&
		input->IsMouseButtonPressed(1);
	float mirrorAimMouseX = (isMirrorAiming || isHorizontalMirrorHeld)
		? static_cast<float>(input->GetMouseX())
		: 0.0f;
	// 右クリック中はMouse横移動で左右へ向け、Mouse縦移動で水平Mirrorを前後へ傾けます。
	const float mirrorAimMouseY = isHorizontalMirrorHeld
		? static_cast<float>(input->GetMouseY())
		: 0.0f;
	// 縦構えでは可動範囲の鏡位置を画面へ投影し、マウスに最も近い位置を選びます。
	// 円弧上に制限するため、鏡・反射面・ColliderがPlayerから離れず一緒に動きます。
	if (isMirrorAiming && (input->TriggerMouseButton(0) || input->GetMouseX() != 0 || input->GetMouseY() != 0) &&
		cameraManager_ && cameraManager_->GetActiveCamera()) {
		float x = 0.0f, y = 0.0f, width = 0.0f, height = 0.0f;
		if (!ImGuiManager::GetInstance()->GetGameViewRect(x, y, width, height)) {
			width = static_cast<float>(Engine::DirectXCommon::GetInstance()->GetClientWidth());
			height = static_cast<float>(Engine::DirectXCommon::GetInstance()->GetClientHeight());
		}
		if (width > 1.0f && height > 1.0f) {
			const Matrix4x4& vp = cameraManager_->GetActiveCamera()->GetViewProjectionMatrix();
			const auto& settings = carryableMirror_->GetHoldSettings();
			const float radius = (std::min)(settings.verticalDistance, 1.4f);
			float bestDistance = (std::numeric_limits<float>::max)();
			float bestOffset = 0.0f;
			float bestPitch = 0.0f;
			bool found = false;
			for (int i = 0; i <= 40; ++i) {
				const float maximumOffset = carryableMirror_->GetMaximumVerticalAimOffset();
				const float offset = maximumOffset * (-1.0f + 2.0f * static_cast<float>(i) / 40.0f);
				const float yaw = player_->GetFacingYaw() + offset;
				const Vector3 forward{ std::sin(yaw), 0.0f, std::cos(yaw) };
				const Vector3 right{ forward.z, 0.0f, -forward.x };
				for (int j = 0; j <= 20; ++j) {
					const float pitch = carryableMirror_->GetMaximumVerticalAimPitch() * (-1.0f + 2.0f * static_cast<float>(j) / 20.0f);
					const Vector3 point = Add(Add(player_->GetPosition(), Multiply(radius * std::cos(pitch), forward)),
						Add(Multiply(settings.verticalSide, right), Vector3{ 0.0f, settings.verticalHeight + radius * std::sin(pitch), 0.0f }));
					const float cx = point.x*vp.m[0][0] + point.y*vp.m[1][0] + point.z*vp.m[2][0] + vp.m[3][0];
					const float cy = point.x*vp.m[0][1] + point.y*vp.m[1][1] + point.z*vp.m[2][1] + vp.m[3][1];
					const float w = point.x*vp.m[0][3] + point.y*vp.m[1][3] + point.z*vp.m[2][3] + vp.m[3][3];
					if (w <= 0.0001f) { continue; }
					const float dx = x + (cx / w + 1.0f) * width * 0.5f - mouseScreen.x;
					const float dy = y + (1.0f - cy / w) * height * 0.5f - mouseScreen.y;
					const float distance = dx*dx + dy*dy;
					if (std::isfinite(distance) && distance < bestDistance) { bestDistance = distance; bestOffset = offset; bestPitch = pitch; found = true; }
				}
			}
			if (found) { carryableMirror_->SetVerticalAimOffset(bestOffset, bestPitch); mirrorAimMouseX = 0.0f; }
		}
	}
	// Cameraが別の方向を向いていても、鏡はPlayerが向く正面へ追従させます。
	carryableMirror_->Update(
		Engine::DirectXCommon::GetInstance()->GetDeltaTime(),
		player_->GetPosition(),
		player_->GetFacingYaw(),
		mirrorInteract,
		isMirrorAiming,
		mirrorAimMouseX,
		isHorizontalMirrorHeld,
		mirrorAimMouseY,
		Length(player_->GetMoveDirection()) > 0.01f);
	// 置いた時に対象だけを記録し、他の鏡とはワープ先を混同しません。
	if (wasCarried && !carryableMirror_->IsCarried()) {
		lastDroppedMirror_ = carryableMirror_.get();
	}
	// 鏡を動かした後の実際の角度へPlayerの見た目を追従させ、反射面と同じフレームに表示します。
	const Vector3 mirrorRotation = carryableMirror_->GetObject().GetRotate();
	player_->UpdateMirrorPose(
		Engine::DirectXCommon::GetInstance()->GetDeltaTime(),
		carryableMirror_->IsCarried(), mirrorRotation.y, mirrorRotation.x);
}

// 遠近法とCamera前後の切り取りを考慮し、画面のMouseに対応する危険Light上の位置を返します。
bool Stage::ProjectHazardForFocus(const LaserSegment& segment, const Matrix4x4& vp,
	const Vector2& origin, const Vector2& size, const Vector2& mouse, float& distanceSquared, float& worldT)
{
	const auto project = [&](const Vector3& p, Vector2& screen, float& w) {
		const float cx = p.x * vp.m[0][0] + p.y * vp.m[1][0] + p.z * vp.m[2][0] + vp.m[3][0];
		const float cy = p.x * vp.m[0][1] + p.y * vp.m[1][1] + p.z * vp.m[2][1] + vp.m[3][1];
		const float cz = p.x * vp.m[0][2] + p.y * vp.m[1][2] + p.z * vp.m[2][2] + vp.m[3][2];
		w = p.x * vp.m[0][3] + p.y * vp.m[1][3] + p.z * vp.m[2][3] + vp.m[3][3];
		if (!std::isfinite(w) || w <= 0.0001f || cz < -0.0001f || cz > w + 0.0001f) { return false; }
		screen = { origin.x + (cx / w + 1.0f) * size.x * 0.5f, origin.y + (1.0f - cy / w) * size.y * 0.5f };
		return std::isfinite(screen.x) && std::isfinite(screen.y);
	};
	// 線分の端が画面の奥やCameraの背後にあっても、見えている区間を選べるようにします。
	const auto visibleInterval = [&](const LaserSegment& segment, float& first, float& last) {
		const auto depth = [&](const Vector3& p, float& z, float& w) {
			z = p.x * vp.m[0][2] + p.y * vp.m[1][2] + p.z * vp.m[2][2] + vp.m[3][2];
			w = p.x * vp.m[0][3] + p.y * vp.m[1][3] + p.z * vp.m[2][3] + vp.m[3][3];
		};
		float z0, w0, z1, w1;
		depth(segment.start, z0, w0);
		depth(segment.end, z1, w1);
		if (!std::isfinite(z0) || !std::isfinite(w0) || !std::isfinite(z1) || !std::isfinite(w1)) { return false; }
		first = 0.0f;
		last = 1.0f;
		const auto clip = [&](float a, float b) {
			if (a < 0.0f && b < 0.0f) { return false; }
			if (a < 0.0f) { first = (std::max)(first, a / (a - b)); }
			if (b < 0.0f) { last = (std::min)(last, a / (a - b)); }
			return first <= last;
		};
		return clip(z0, z1) && clip(w0 - z0, w1 - z1) && clip(w0 - 0.0002f, w1 - 0.0002f);
	};
	float first = 0.0f, last = 1.0f;
	if (!visibleInterval(segment, first, last)) { return false; }
	const Vector3 visibleStart = Lerp(segment.start, segment.end, first);
	const Vector3 visibleEnd = Lerp(segment.start, segment.end, last);
	Vector2 a{}, b{}; float wa = 0.0f, wb = 0.0f;
	if (!project(visibleStart, a, wa) || !project(visibleEnd, b, wb)) { return false; }
	const float dx = b.x - a.x, dy = b.y - a.y;
	const float length2 = dx * dx + dy * dy;
	const float t = length2 > 0.0001f ? std::clamp(((mouse.x - a.x) * dx + (mouse.y - a.y) * dy) / length2, 0.0f, 1.0f) : 0.0f;
	const float ex = mouse.x - (a.x + dx * t), ey = mouse.y - (a.y + dy * t);
	distanceSquared = ex * ex + ey * ey;
	const float denominator = wb * (1.0f - t) + wa * t;
	const float visibleT = denominator > 0.0001f ? (wa * t) / denominator : 0.0f;
	worldT = first + (last - first) * visibleT;
	return true;
}

// 画面上でMouseに近く、Playerから離れすぎていない危険Lightを注目対象として選びます。
bool Stage::SelectHazardForFocus(const Matrix4x4& vp, const Vector2& origin, const Vector2& size, const Vector2& mouse)
{
	const std::vector<LaserSegment>* groups[] = {
		&hazardLights_.GetCeilingSweepSegments(), &hazardLights_.GetHorizontalMoveSegments(),
		&hazardLights_.GetBottomPulseSegments(), &hazardLights_.GetOrbitSegments(), &hazardLights_.GetStaticSegments(),
	};
	float best = (std::numeric_limits<float>::max)();
	bool found = false;
	for (int type = 0; type < static_cast<int>(std::size(groups)); ++type) {
		const auto& segments = *groups[type];
		size_t source = 0, part = 0;
		Vector3 sourcePosition{};
		for (size_t i = 0; i < segments.size(); ++i) {
			if (i > 0) {
				const bool continuation = segments[i - 1].hitMirror && Length(Subtract(segments[i].start, segments[i - 1].end)) <= 0.02f;
				if (continuation) { ++part; } else { ++source; part = 0; }
			}
			if (part == 0) { sourcePosition = segments[i].start; }
			// クリック位置に近い光線を選び、注目先はその光源のままにします。
			float distance2 = 0.0f, worldT = 0.0f;
			if (!ProjectHazardForFocus(segments[i], vp, origin, size, mouse, distance2, worldT)) { continue; }
			const Vector3 position = sourcePosition;
			if (distance2 < best && Length(Subtract(position, player_->GetPosition())) <= 30.0f) {
				best = distance2; focusedHazardType_ = type; focusedHazardSource_ = source;
				focusedHazardPart_ = 0; focusedHazardT_ = 0.0f; found = true;
			}
		}
	}
	return found;
}

// 危険Lightの表示線分を画面へ投影し、カーソルに最も近い線分を注目対象にします。
bool Stage::UpdateHazardFocus(Vector3& outPosition, bool verticalGuard)
{
	if (!player_ || !mainCamera_) { focusedHazardType_ = -1; return false; }
	Engine::Input* input = Engine::Input::GetInstance();
	const bool carried = carryableMirror_ && carryableMirror_->IsCarried();
	const bool horizontal = carryableMirror_ && carryableMirror_->IsHorizontalHeld();
	// 鏡を置く・横にすると注目を解除し、Cameraの現在角度は変更しません。
	if ((wasFocusMirrorCarried_ && !carried) || horizontal) {
		focusedHazardType_ = -1;
	}
	wasFocusMirrorCarried_ = carried;
	wasVerticalGuard_ = verticalGuard;
	const std::vector<LaserSegment>* groups[] = {
		&hazardLights_.GetCeilingSweepSegments(), &hazardLights_.GetHorizontalMoveSegments(),
		&hazardLights_.GetBottomPulseSegments(), &hazardLights_.GetOrbitSegments(), &hazardLights_.GetStaticSegments(),
	};
	const Vector2 mouse = input->GetMouseScreen();
	float x = 0.0f, y = 0.0f, width = 0.0f, height = 0.0f;
	if (!ImGuiManager::GetInstance()->GetGameViewRect(x, y, width, height)) {
		width = static_cast<float>(Engine::DirectXCommon::GetInstance()->GetClientWidth());
		height = static_cast<float>(Engine::DirectXCommon::GetInstance()->GetClientHeight());
	}
	// 縦に持っている間だけ、構えていなくても注目を開始・解除できます。
	const bool click = carried && !horizontal && ImGuiManager::GetInstance()->IsMouseOverGameView(mouse.x, mouse.y) &&
		input->TriggerMouseButton(2) && width > 1.0f && height > 1.0f;
	if (click && focusedHazardType_ >= 0) { focusedHazardType_ = -1; return false; }
	const Engine::Camera* visibleCamera = cameraManager_ ? cameraManager_->GetActiveCamera() : nullptr;
	const Matrix4x4& vp = (visibleCamera ? visibleCamera : mainCamera_.get())->GetViewProjectionMatrix();
	// Clickした時だけ候補を選び、以後は同じ発射元を追跡します。
	if (click && !SelectHazardForFocus(vp, { x, y }, { width, height }, mouse)) { return false; }
	bool foundFocus = false;
	const LaserSegment* originalSegment = nullptr;
	for (int type = 0; type < static_cast<int>(std::size(groups)); ++type) {
		const auto& segments = *groups[type];
		size_t source = 0, part = 0;
		for (size_t i = 0; i < segments.size(); ++i) {
			if (i > 0) {
				const bool continuation = segments[i - 1].hitMirror && Length(Subtract(segments[i].start, segments[i - 1].end)) <= 0.02f;
				if (continuation) { ++part; } else { ++source; part = 0; }
			}
			const LaserSegment& segment = segments[i];
			// 注目した反射線分が消えても、元のLightが残るなら同じ発射元へ戻せます。
			if (!click && focusedHazardType_ == type && focusedHazardSource_ == source && part == 0) {
				originalSegment = &segment;
			}

			if (focusedHazardType_ == type && focusedHazardSource_ == source && focusedHazardPart_ == part) {
				outPosition = segment.start;
				foundFocus = true;
			}
		}
	}
	if (!foundFocus && originalSegment) {
		// 反射が変わっても元の光源を注目し続けます。
		focusedHazardT_ = 0.0f;
		focusedHazardPart_ = 0;
		outPosition = originalSegment->start;
		foundFocus = true;
	}
	// 点滅Lightの消灯中は最後の位置を保ち、再点灯後も同じLightを追います。
	if (!foundFocus && focusedHazardType_ == 2 && hazardLights_.GetBottomPulseSegments().empty()) {
		outPosition = focusedHazardLastPosition_;
		foundFocus = true;
	}
	if (!foundFocus || Length(Subtract(outPosition, player_->GetPosition())) > 35.0f) {
		focusedHazardType_ = -1;
		return false;
	}
	focusedHazardLastPosition_ = outPosition;
	return focusedHazardType_ >= 0;
}
// 近くの鏡またはその復帰地点を選び、JSON名と中間地点も同じ鏡へ対応させます。
void Stage::SelectCarryableMirrorForInteraction()
{
	if (!player_ || !carryableMirror_ || carryableMirror_->IsCarried() ||
		carryableMirror_->CanBePickedUp(player_->GetPosition())) {
		return;
	}
	for (size_t index = 0; index < additionalCarryableMirrors_.size(); ++index) {
		CarryableMirror* candidate = additionalCarryableMirrors_[index].get();
		if (candidate && (candidate->CanBePickedUp(player_->GetPosition()) ||
			(!carryableMirror_->CanBePickedUp(player_->GetPosition()) &&
			 !carryableMirror_->CanReturnToStart(player_->GetPosition()) &&
			 candidate->CanReturnToStart(player_->GetPosition())))) {
			std::swap(carryableMirror_, additionalCarryableMirrors_[index]);
			if (index < additionalCarryableMirrorNames_.size()) {
				std::swap(carryableMirrorName_, additionalCarryableMirrorNames_[index]);
			}
			if (index < additionalCheckpointMirrorPositions_.size()) {
				std::swap(checkpointMirrorPosition_, additionalCheckpointMirrorPositions_[index]);
			}
			break;
		}
	}
}
// Eを押し始めた時の状況で操作を決め、長押し中は一度だけワープします。
bool Stage::UpdateMirrorInteraction(bool pressed, bool held, float deltaTime)
{
	if (!player_ || !carryableMirror_) {
		return false;
	}
	const bool canRecall = carryableMirror_->CanReturnToStart(player_->GetPosition());
	const CarryableMirror* warpTarget = lastDroppedMirror_ ? lastDroppedMirror_ : carryableMirror_.get();
	if (pressed) {
		// 拾う・置く・開始位置からの呼び戻しを始めた長押しではワープしません。
		mirrorWarpHoldSeconds_ = 0.0f;
		mirrorWarpHoldEligible_ = !carryableMirror_->IsCarried() && !warpTarget->IsCarried() &&
			!carryableMirror_->CanBePickedUp(player_->GetPosition()) && !canRecall;
	}
	if (!held) {
		mirrorWarpHoldSeconds_ = 0.0f;
		mirrorWarpHoldEligible_ = false;
	} else if (mirrorWarpHoldEligible_) {
		constexpr float kWarpHoldSeconds = 1.0f;
		mirrorWarpHoldSeconds_ += (std::max)(0.0f, deltaTime);
		if (mirrorWarpHoldSeconds_ >= kWarpHoldSeconds) {
			// 安全な移動先がない時だけ、Playerの頭上に禁止案内を出します。
			if (!TryWarpToMirror() && stagePauseOverlay_) {
				stagePauseOverlay_->ShowNoWarpPrompt();
			}
			mirrorWarpHoldEligible_ = false;
		}
	}
	if (pressed && canRecall) {
		// 所持・反射面・Colliderを同時に初期位置へ戻し、同じEで拾わないようにします。
		carryableMirror_->ResetForRespawn();
	}
	return pressed && !canRecall;
}

// 鏡の正面から周囲へ候補を広げ、壁や鏡に重ならず床に立てる場所だけを採用します。
bool Stage::TryWarpToMirror()
{
	const CarryableMirror* target = lastDroppedMirror_ ? lastDroppedMirror_ : carryableMirror_.get();
	if (!player_ || !carryableMirror_ || carryableMirror_->IsCarried() || !target || target->IsCarried() ||
		!target->IsActive() || !target->HasBeenCarried() || target->IsPlacedHorizontally()) {
		return false;
	}
	Vector3 position{};
	if (!FindMirrorWarpPosition(collisionWorld_.GetSolidObbs(), position, target)) {
		return false;
	}
	player_->SetPosition(position);
	// ワープ直後は移動を許可し、危険Light・Goal判定を0.8秒止めて点滅させます。
	playerInvulnerabilityRemaining_ = 0.8f;
	blinkDuringPlayerInvulnerability_ = true;
	return true;
}

// 鏡の方向・Playerの球・床と壁から、安全に立てる候補を移動せず探します。
bool Stage::FindMirrorWarpPosition(const std::vector<MyMath::OBB>& solids, Vector3& result, const CarryableMirror* target) const
{
	if (!target) { target = carryableMirror_.get(); }
	if (!player_ || !target) {
		return false;
	}
	const Vector3 center = target->GetMirror().GetCenter();
	const Vector3 normal = target->GetMirror().GetNormal();
	const float baseAngle = std::atan2(normal.x, normal.z);
	const Vector3 offset = Subtract(player_->GetSphere().center, player_->GetPosition());
	const float baseY = center.y + GetStagePlayerStartPosition().y - target->GetStartPosition().y;
	constexpr std::array<float, 8> kAngles{ 0.0f, 0.78539816f, -0.78539816f, 1.57079633f,
		-1.57079633f, 2.35619449f, -2.35619449f, 3.14159265f };
	constexpr std::array<float, 3> kDistances{ 2.5f, 3.0f, 3.5f };
	for (float distance : kDistances) {
		for (float angle : kAngles) {
			// 開始地点と床の高さが違う場合も、基準高さの上下を交互に探します。
			for (int heightIndex = 0; heightIndex <= 50; ++heightIndex) {
				const int heightStep = (heightIndex + 1) / 2 * (heightIndex % 2 == 0 ? 1 : -1);
				const Vector3 position{ center.x + std::sin(baseAngle + angle) * distance,
					baseY + static_cast<float>(heightStep) * 0.1f,
					center.z + std::cos(baseAngle + angle) * distance };
				// 移動しても鏡を拾える距離に届かない候補は採用しません。
				if (Length(Subtract(position, center)) > 3.95f) {
					continue;
				}
				MyMath::Sphere sphere{ Add(position, offset), player_->GetSphere().radius };
				bool blocked = false;
				bool supported = false;
				for (const MyMath::OBB& solid : solids) {
					// 鏡自身を除き、鏡と候補地点の間の壁を通り抜けないようにします。
					const MyMath::OBB& mirrorObb = target->GetObb();
					const auto sameVector = [](const Vector3& a, const Vector3& b) {
						return Length(Subtract(a, b)) < 0.0001f;
					};
					const bool isMirror = sameVector(solid.center, mirrorObb.center) &&
						sameVector(solid.size, mirrorObb.size) &&
						sameVector(solid.orientations[0], mirrorObb.orientations[0]) &&
						sameVector(solid.orientations[1], mirrorObb.orientations[1]) &&
						sameVector(solid.orientations[2], mirrorObb.orientations[2]);
					const Vector3 mirrorProbe{ center.x, sphere.center.y, center.z };
					if (!isMirror && Collision::SegmentOBB(mirrorProbe, sphere.center, solid).isHit) {
						blocked = true;
						break;
					}
					const Collision::CollisionInfo hit = Collision::SphereOBB(sphere, solid);
					if (hit.isCollision && hit.penetrationDepth > 0.02f) {
						blocked = true;
						break;
					}
					MyMath::Sphere footProbe = sphere;
					footProbe.center.y -= 0.20f;
					const Collision::CollisionInfo ground = Collision::SphereOBB(footProbe, solid);
					if (ground.isCollision && ground.normal.y > 0.5f) {
						supported = true;
					}
				}
				if (!blocked && supported) {
					result = position;
					return true;
				}
			}
		}
	}
	// 安全な床が見つからない場合、壁の中へ強制移動しません。
	return false;
}

// 固定鏡・鏡床・携帯鏡を、Laser経路計算で使うMirror一覧へまとめます。
std::vector<const Mirror*> Stage::GetLaserReflectors() const
{
	std::vector<const Mirror*> mirrors;
	mirrors.reserve(fixedMirrors_.size() + 2);
	// 鏡の種類を問わず、共通契約からLaser用の反射面を集めます。
	const auto appendSurface = [&mirrors](const MirrorSurface* surface)
	{
		if (surface) {
			mirrors.push_back(&surface->GetMirror());
		}
	};
	for (const auto& fixedMirror : fixedMirrors_) {
		appendSurface(fixedMirror.get());
	}
	appendSurface(mirrorFloor_.get());
	if (carryableMirror_ && carryableMirror_->IsActive()) { appendSurface(carryableMirror_.get()); }
	// 追加の鏡も一枚ずつLaserの反射対象へ加えます。
	for (const auto& mirror : additionalCarryableMirrors_) {
		if (mirror && mirror->IsActive()) { appendSurface(mirror.get()); }
	}
	return mirrors;
}

// 危険Lightの各線分をLaserとして再計算し、Mirror反射後の経路を返します。
std::vector<LaserSegment> Stage::ReflectHazardLightSegments(
	const std::vector<LaserSegment>& sourceSegments) const
{
	std::vector<LaserSegment> reflectedSegments;
	const std::vector<const Mirror*> mirrors = GetLaserReflectors();
	for (const LaserSegment& sourceSegment : sourceSegments) {
		const Vector3 direction{
			sourceSegment.end.x - sourceSegment.start.x,
			sourceSegment.end.y - sourceSegment.start.y,
			sourceSegment.end.z - sourceSegment.start.z,
		};
		const float distance = Length(direction);
		if (distance <= 0.0001f) {
			continue;
		}

		// 危険Lightも通常Laserと同じ経路計算を使い、最大3回まで反射させます。
		Laser reflectedLight;
		reflectedLight.SetOrigin(sourceSegment.start);
		reflectedLight.SetDirection(direction);
		reflectedLight.SetMaxDistance(distance);
		// Stage1の開始位置から最初の中間地点付近まで届く距離に抑え、壁では途中で止めます。
		constexpr float kReflectedRange = 13.0f;
		reflectedLight.SetReflectedMaxDistance(kReflectedRange);
		reflectedLight.SetMaxReflectionCount(3);
		// 各横鏡は持っている時も置いた後も、鏡自身が保存した送り先を使います。
		bool hasHorizontalAim = false;
		const auto addHorizontalAim = [&](const CarryableMirror* mirror) {
			Vector3 direction{};
			if (mirror && player_ && mirror->GetHorizontalReflectionAim(player_->GetPosition(), direction)) {
				reflectedLight.AddHorizontalMirrorAim(&mirror->GetMirror(), direction);
				hasHorizontalAim = true;
			}
		};
		addHorizontalAim(carryableMirror_.get());
		for (const auto& mirror : additionalCarryableMirrors_) { addHorizontalAim(mirror.get()); }
		// 存在するSwitchだけを対象にし、置く前後で同じ照準補助を使います。
		if (hasHorizontalAim && GetPuzzleMirror() && chargeSwitch_ && doorSwitch_ && lightDoor_) {
			const auto& settings = lightPuzzle_.GetSettings();
			reflectedLight.SetAimAssistTargets({ { settings.chargeSwitchPosition, settings.chargeSwitchRadius },
				{ settings.doorSwitchPosition, settings.doorSwitchRadius } });
		}
		// 危険Lightも、反射先を求める前に床・壁・Doorで遮られます。
		reflectedLight.Update(mirrors, collisionWorld_.GetLightBlockingObbs(), 0.06f);
		std::vector<LaserSegment> segments = reflectedLight.GetSegments();
		// 実際に到達した携帯鏡だけを記録し、壁や固定鏡には接触光を出しません。
		for (LaserSegment& segment : segments) {
			// 反射後も同じ光源の減速・色・太さを引き継ぎます。
			segment.sourceIndex = sourceSegment.sourceIndex;
			segment.slowAmount = sourceSegment.slowAmount;
			segment.widthScale = sourceSegment.widthScale;
			if (!segment.touchedMirror || segment.mirrorIndex >= mirrors.size()) { continue; }
			const Mirror* hitMirror = mirrors[segment.mirrorIndex];
			if (carryableMirror_ && carryableMirror_->IsActive() && hitMirror == &carryableMirror_->GetMirror()) {
				segment.impactMirrorSlot = 0;
				segment.horizontalMirrorImpact = carryableMirror_->IsHorizontalReflectionMode() || carryableMirror_->IsPlacedHorizontally();
				continue;
			}
			for (size_t index = 0; index < additionalCarryableMirrors_.size(); ++index) {
				const auto& mirror = additionalCarryableMirrors_[index];
				if (mirror && mirror->IsActive() && hitMirror == &mirror->GetMirror()) {
					segment.impactMirrorSlot = static_cast<int>(index) + 1;
					segment.horizontalMirrorImpact = mirror->IsHorizontalReflectionMode() || mirror->IsPlacedHorizontally();
					break;
				}
			}
		}
		// 横向き携帯鏡から先の光だけ、濃い接触跡として描画に渡します。
		bool horizontalReflection = false;
		bool heldMirrorReflection = false;
		for (LaserSegment& segment : segments) {
			segment.horizontalReflection = horizontalReflection;
			segment.heldMirrorReflection = heldMirrorReflection;
			if (!segment.hitMirror) { continue; }
			horizontalReflection = segment.horizontalMirrorImpact;
			heldMirrorReflection = segment.impactMirrorSlot == 0 && carryableMirror_ && carryableMirror_->IsCarried();
			if (segment.impactMirrorSlot > 0) {
				const size_t index = static_cast<size_t>(segment.impactMirrorSlot - 1);
				heldMirrorReflection = index < additionalCarryableMirrors_.size() &&
					additionalCarryableMirrors_[index] && additionalCarryableMirrors_[index]->IsCarried();
			}
		}
		reflectedSegments.insert(reflectedSegments.end(), segments.begin(), segments.end());
	}
	return reflectedSegments;
}

// 光線の候補がPlayerに触れた時だけ、置いた携帯鏡が間にあるかを調べます。
bool Stage::IsPlayerHitByHazard() const
{
	if (!player_ || !hazardLights_.IsPlayerHit()) { return false; }
	std::vector<const Mirror*> placedMirrors;
	const auto appendPlaced = [&](const CarryableMirror* mirror) {
		if (mirror && mirror->IsActive() && !mirror->IsCarried() && mirror->GetCollider().IsEnabled() && !mirror->GetCollider().IsTrigger()) {
			placedMirrors.push_back(&mirror->GetMirror());
		}
	};
	appendPlaced(carryableMirror_.get());
	for (const auto& mirror : additionalCarryableMirrors_) { appendPlaced(mirror.get()); }
	if (placedMirrors.empty()) { return true; }
	return hazardLights_.IsPlayerHitThroughPlacedMirrors(player_->GetSphere(), placedMirrors);
}
