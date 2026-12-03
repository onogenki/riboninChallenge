#include "Stage.h"

#include "CarryableMirror.h"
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
	// 左クリックは縦向きの盾、右クリックの短押しは水平Mirrorの表裏切替に使用します。
	const bool isMirrorAiming =
		isMouseOverGameView &&
		carryableMirror_->IsCarried() &&
		input->IsMouseButtonPressed(0);
	const bool isHorizontalMirrorHeld =
		isMouseOverGameView &&
		carryableMirror_->IsCarried() &&
		input->IsMouseButtonPressed(1);
	const float mirrorAimMouseX = (isMirrorAiming || isHorizontalMirrorHeld)
		? static_cast<float>(input->GetMouseX())
		: 0.0f;
	// 右クリック中はMouse横移動で左右へ向け、Mouse縦移動で水平Mirrorを前後へ傾けます。
	const float mirrorAimMouseY = isHorizontalMirrorHeld
		? static_cast<float>(input->GetMouseY())
		: 0.0f;
	// Cameraが別の方向を向いていても、鏡はPlayerが向く正面へ追従させます。
	carryableMirror_->Update(
		Engine::DirectXCommon::GetInstance()->GetDeltaTime(),
		player_->GetPosition(),
		player_->GetFacingYaw(),
		mirrorInteract,
		isMirrorAiming,
		mirrorAimMouseX,
		isHorizontalMirrorHeld,
		mirrorAimMouseY);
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
	// 着地直後は操作と危険Light・Goal判定を一秒間止めます。
	mirrorWarpLockRemaining_ = 1.0f;
	return true;
}

// 停止時間はGame ViewのFrameだけ進め、最後のFrameも移動と接触判定を止めます。
bool Stage::AdvanceMirrorWarpLock(float deltaTime)
{
	const bool locked = mirrorWarpLockRemaining_ > 0.0f;
	if (locked) {
		mirrorWarpLockRemaining_ = (std::max)(0.0f, mirrorWarpLockRemaining_ - (std::max)(0.0f, deltaTime));
	}
	return locked;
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
		reflectedLight.SetMaxReflectionCount(3);
		// 危険Lightも、反射先を求める前に床・壁・Doorで遮られます。
		reflectedLight.Update(mirrors, collisionWorld_.GetLightBlockingObbs(), 0.06f);
		const std::vector<LaserSegment>& segments = reflectedLight.GetSegments();
		reflectedSegments.insert(reflectedSegments.end(), segments.begin(), segments.end());
	}
	return reflectedSegments;
}
