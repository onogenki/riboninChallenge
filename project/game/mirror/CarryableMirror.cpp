#include "CarryableMirror.h"

#include "Collision.h"
#include "MyMath.h"
#include "ModelManager.h"
#include "Logger.h"
#include "Object3dCommon.h"
#include "Object3dFactory.h"
#include "Object3dRenderContext.h"
#include <algorithm>
#include <cmath>
#include <limits>

using namespace MyMath;

namespace
{
	// 水色部分のUVを持つ面から範囲を求め、Blenderで大きさを変えても判定を合わせます。
	bool ReadHandMirrorSurface(float& width, float& height, Vector3& localCenter, float& backDepth)
	{
		const Engine::Model* model = Engine::ModelManager::GetInstance()->FindModel("mirror/handMirror.obj");
		if (!model) { return false; }
		const auto& data = model->GetModelData();
		const float limit = (std::numeric_limits<float>::max)();
		Vector3 minimum{ limit, limit, limit }, maximum{ -limit, -limit, -limit };
		size_t faceCount = 0;
		float largestBackArea = 0.0f;
		float backX = limit;
		for (size_t i = 0; i + 2 < data.indices.size(); i += 3) {
			// 面の種類にかかわらず三頂点を先に確認し、不正なモデルを参照しません。
			for (size_t corner = 0; corner < 3; ++corner) {
				if (data.indices[i + corner] >= data.vertices.size()) { return false; }
			}
			bool mirrorFace = true;
			for (size_t corner = 0; corner < 3; ++corner) {
				const size_t index = data.indices[i + corner];
				const Vector2& uv = data.vertices[index].texcoord;
				if (uv.x < 0.52f || uv.x > 0.98f || uv.y < 0.54f || uv.y > 1.0f) { mirrorFace = false; break; }
			}
			if (!mirrorFace) {
				// 背面のUVを持つ平らな二枚から、裏側の表示位置を求めます。
				bool backFace = true;
				for (size_t corner = 0; corner < 3; ++corner) {
					const auto& vertex = data.vertices[data.indices[i + corner]];
					if (vertex.texcoord.x < 0.0f || vertex.texcoord.x > 0.515f ||
						vertex.texcoord.y < 0.50f || vertex.texcoord.y > 1.0f) { backFace = false; break; }
				}
				if (backFace) {
					const Vector4& a = data.vertices[data.indices[i]].position;
					const Vector4& b = data.vertices[data.indices[i + 1]].position;
					const Vector4& c = data.vertices[data.indices[i + 2]].position;
					const float area = std::abs((b.y - a.y) * (c.z - a.z) - (c.y - a.y) * (b.z - a.z));
					// 枠の細い面を除き、裏面の大きな平面を選びます。
					if (std::abs(a.x - b.x) < 0.001f && std::abs(a.x - c.x) < 0.001f && area > largestBackArea) {
						largestBackArea = area;
						backX = a.x;
					}
				}
				continue;
			}
			++faceCount;
			for (size_t corner = 0; corner < 3; ++corner) {
				const Vector4& p = data.vertices[data.indices[i + corner]].position;
				minimum.x = (std::min)(minimum.x, p.x); maximum.x = (std::max)(maximum.x, p.x);
				minimum.y = (std::min)(minimum.y, p.y); maximum.y = (std::max)(maximum.y, p.y);
				minimum.z = (std::min)(minimum.z, p.z); maximum.z = (std::max)(maximum.z, p.z);
			}
		}
		if (faceCount != 2 || maximum.x - minimum.x > 0.001f ||
			!std::isfinite(minimum.x) || !std::isfinite(maximum.x)) { return false; }
		width = maximum.z - minimum.z;
		height = maximum.y - minimum.y;
		if (!std::isfinite(width) || !std::isfinite(height) || width <= 0.1f || height <= 0.1f) { return false; }
		if (largestBackArea < width * height * 0.25f || !std::isfinite(backX)) { return false; }
		// 原点から鏡面への位置を残し、Blenderでの高さもゲームへ反映します。
		localCenter = { -(minimum.z + maximum.z) * 0.5f, (minimum.y + maximum.y) * 0.5f,
			(minimum.x + maximum.x) * 0.5f };
		backDepth = (std::max)(0.0f, localCenter.z - backX);
		return true;
	}
}

// 描画用の設定だけを所有モデルへ渡し、鏡の座標とColliderを守ります。
void CarryableMirror::PrepareRender(const Object3dRenderContext& context)
{
	context.UpdateObject(object_);
	context.UpdateObject(frameObject_);
}

// 通常Cameraと反射Cameraの描画順をRendererが切り替えられるようにします。
void CarryableMirror::UpdateCameraForDraw(Engine::Camera* camera)
{
	object_.UpdateCameraForDraw(camera);
	frameObject_.UpdateCameraForDraw(camera);
}

// 手持ち鏡の通常モデルを、所有権を渡さず描画します。
void CarryableMirror::Draw()
{
	if (isActive_) { frameObject_.Draw(); }
}

// Modelと白い板画像をそろえ、欠損時は代替画像の鏡をStageへ渡さないようにします。
bool CarryableMirror::Initialize(
	Engine::Object3dCommon* object3dCommon,
	const std::string& modelName,
	const Vector3& startPosition,
	float width,
	float height)
{
	// Modelは原寸で使い、鏡面と当たり判定の大きさは読み込み後に決めます。
	(void)width;
	(void)height;

	startPosition_ = startPosition;
	hasBeenCarried_ = false;
	// 位置・Collider用の平面は非表示で保ち、見た目はhandMirrorだけを描きます。
	(void)modelName;
	if (!Engine::Object3dFactory::InitializeObject(object_, object3dCommon, "debug/plane.obj") ||
		!Engine::Object3dFactory::InitializeObject(frameObject_, object3dCommon, "mirror/handMirror.obj")) {
		return false;
	}
	// OBJ読込時にXが反転するため、水色の面を前側へ向けて中心を既存鏡面へ合わせます。
	frameObject_.SetScale({ 1.0f, 1.0f, 1.0f });
	frameObject_.SetRotate({ 0.0f, -1.57079633f, 0.0f });
	float backDepth = 0.0f;
	if (!ReadHandMirrorSurface(width_, height_, mirrorLocalCenter_, backDepth)) {
		Logger::Log("CarryableMirror: handMirror surface could not be identified.");
		return false;
	}
	frameObject_.SetTranslate({ 0.0f, 0.0f, 0.0f });
	mirror_.SetBackSurfaceDepth(backDepth);

	// 持てるMirrorは景色を映さないLaser用の鏡です。白画像が欠けたままUVチェッカーで代用せず、生成失敗を伝えます。
	if (!object_.SetTextureOverride("resources/debug/white.png")) {
		return false;
	}
	// Laserを反射しない裏側だけを少し暗くし、持ち方にかかわらず表裏を区別します。
	object_.SetBackFaceBrightness(0.35f);
	// 小型Mirrorも表側だけLaserを反射します。
	mirror_.SetReflectBackface(false);
	// 薄い鏡板と同じ形をColliderにも使い、見た目と当たり判定を一致させます。
	collider_.SetLocalShape({ mirrorLocalCenter_.x / (width_ * 0.5f), mirrorLocalCenter_.y / (height_ * 0.5f), mirrorLocalCenter_.z },
		{ 1.0f, 1.0f, 0.05f });
	ApplyTransform(startPosition, 0.0f, 3.14159265f);
	return true;
}

// 入力で持ち方を切り替え、HoldSettingsの位置へ見た目・Laser面・Colliderを一緒に動かします。
void CarryableMirror::Update(
	float deltaTime,
	const Vector3& playerPosition,
	float playerFacingYaw,
	bool interactPressed,
	bool isAiming,
	float horizontalAimInput,
	bool isRightMouseHeld,
	float verticalAimInput,
	bool isPlayerMoving)
{
	if (interactPressed) {
		if (isCarried_) {
			// 補助方向も置く瞬間の位置で固定し、Playerが移動しても反射先が跳ねません。
			if (isHorizontalHoldMode_) { GetHorizontalReflectionAim(playerPosition, horizontalReflectionAim_); }
			placedHorizontalMode_ = isHorizontalHoldMode_;
			// 置く直前の縦・横・傾きと向きを保持し、見た目と反射面を一致させます。
			isCarried_ = false;
			keepReleasedGuardPose_ = false;
			wasVerticalAiming_ = false;
			isHorizontalHoldMode_ = false;
			isHorizontalFacingUp_ = false;
			horizontalTilt_ = 0.0f;
			wasRightMouseHeld_ = false;
			rightPressStartedHorizontal_ = false;
			rightMouseHoldTime_ = 0.0f;
			rightMouseMovement_ = 0.0f;
		} else {
			if (CanBePickedUp(playerPosition)) {
				isCarried_ = true;
				placedHorizontalMode_ = false;
				horizontalReflectionAim_ = {};
				hasBeenCarried_ = true;
				currentVerticalDistance_ = holdSettings_.verticalDistance;
				aimYawOffset_ = 0.0f;
				aimPitch_ = currentAimPitch_ = 0.0f;
				isHorizontalHoldMode_ = false;
				horizontalTilt_ = 0.0f;
			}
		}
	}

	if (isCarried_) {
		// 左クリックは常にPlayer全体を守る、縦向きの通常Mirrorへ戻します。
		if (isAiming) {
			isHorizontalHoldMode_ = false;
		}
		// 右クリックを押した瞬間に横持ちへ切り替え、長押し中も持ち方を保ちます。
		if (isRightMouseHeld && !wasRightMouseHeld_ && !isAiming) {
			rightPressStartedHorizontal_ = isHorizontalHoldMode_;
			if (!isHorizontalHoldMode_) {
				isHorizontalHoldMode_ = true;
				isHorizontalFacingUp_ = true;
				horizontalTilt_ = horizontalInitialTilt_;
			}
		}
		if (isRightMouseHeld) {
			rightMouseHoldTime_ += (std::max)(deltaTime, 0.0f);
			rightMouseMovement_ += std::abs(horizontalAimInput) + std::abs(verticalAimInput);
			if (isHorizontalHoldMode_) {
				// Mouseを下へ動かすと、下から来たLightをPlayer前方へ返す向きへ傾きます。
				horizontalTilt_ -= verticalAimInput * horizontalTiltMouseSensitivity_;
				horizontalTilt_ = std::clamp(horizontalTilt_, -maxHorizontalTilt_, maxHorizontalTilt_);
			}
		} else if (wasRightMouseHeld_ && rightPressStartedHorizontal_ && isHorizontalHoldMode_ &&
			rightMouseHoldTime_ <= rightMouseClickThreshold_ && rightMouseMovement_ < 3.0f) {
			// 横持ちの短い右クリックだけ、上向き・下向きの表裏を切り替えます。
			isHorizontalHoldMode_ = true;
			isHorizontalFacingUp_ = !isHorizontalFacingUp_;
			// 表裏どちらも、初期状態は水平から始めます。
			horizontalTilt_ = horizontalInitialTilt_;
		}
		if (!isRightMouseHeld) {
			rightPressStartedHorizontal_ = false;
			rightMouseHoldTime_ = 0.0f;
			rightMouseMovement_ = 0.0f;
		}
		wasRightMouseHeld_ = isRightMouseHeld;

		// 一度移動したら、停止後も復帰を続けます。再び操作した時は照準を優先します。
		if (!isHorizontalHoldMode_ || isRightMouseHeld) { horizontalReturnActive_ = false; }
		else if (isPlayerMoving) { horizontalReturnActive_ = true; }

		// 構えを離しても停止中は姿勢を保ち、移動開始か横持ちで通常位置へ戻します。
		if (isAiming && !isHorizontalHoldMode_) {
			keepReleasedGuardPose_ = true;
		} else if (isPlayerMoving || isHorizontalHoldMode_) {
			keepReleasedGuardPose_ = false;
		} else if (wasVerticalAiming_ && keepReleasedGuardPose_) {
			// 補間の途中で離しても、その瞬間に見えていた距離と向きを保ちます。
			releasedGuardDistance_ = currentVerticalDistance_;
			aimYawOffset_ = std::remainder(yaw_ - playerFacingYaw, 2.0f * 3.14159265f);
			aimPitch_ = currentAimPitch_;
		}
		wasVerticalAiming_ = isAiming && !isHorizontalHoldMode_;
		const bool isRotatingHeldMirror = isAiming || isRightMouseHeld;
		if (isRotatingHeldMirror) {
			// Mouseを右へ動かすと、縦向き・水平MirrorともPlayerの右前方へ動きます。
			aimYawOffset_ += horizontalAimInput * aimSensitivity_;
			// 横持ちだけ左右の操作範囲を広げ、縦の盾はこれまでの可動域を保ちます。
			const float yawLimit = isHorizontalHoldMode_ ? 1.40f : maxAimYawOffset_;
			aimYawOffset_ = std::clamp(aimYawOffset_, -yawLimit, yawLimit);
		} else if (!keepReleasedGuardPose_ && (!isHorizontalHoldMode_ || horizontalReturnActive_)) {
			// 移動か横持ちの開始後、MirrorをPlayerの正面へ滑らかに戻します。
			const float returnRate = 1.0f - std::exp(-holdTurnFollowSpeed_ * (std::max)(deltaTime, 0.0f));
			aimYawOffset_ += (0.0f - aimYawOffset_) * returnRate;
		}

		// 横持ちで照準操作を終えて移動したら、上下の傾きも初期角度へ戻します。
		if (isHorizontalHoldMode_ && horizontalReturnActive_) {
			const float returnRate = 1.0f - std::exp(-holdTurnFollowSpeed_ * (std::max)(deltaTime, 0.0f));
			horizontalTilt_ += (horizontalInitialTilt_ - horizontalTilt_) * returnRate;
		}

		const float targetYaw = playerFacingYaw + aimYawOffset_;
		// 位置だけ先に旋回すると板がPlayer正面から横へずれるため、位置と向きを同じ角度で補間します。
		const float yawDifference = std::remainder(targetYaw - yaw_, 2.0f * 3.14159265f);
		const float followSpeed = isRotatingHeldMirror ? holdTurnFollowSpeed_ * 2.5f : holdTurnFollowSpeed_;
		const float followRate = 1.0f - std::exp(-followSpeed * (std::max)(deltaTime, 0.0f));
		const float heldYaw = yaw_ + yawDifference * followRate;
		const Vector3 playerForward{
			std::sin(heldYaw),
			0.0f,
			std::cos(heldYaw),
		};
		// 左右の調整値が0なら、縦向きMirrorもPlayerの正面に置きます。
		const Vector3 playerRight{
			playerForward.z,
			0.0f,
			-playerForward.x,
		};
		// 縦に構えた時だけ近づけ、構えを解くと通常位置へゆっくり戻します。
		const float verticalTarget = isAiming && !isHorizontalHoldMode_
			? (std::min)(holdSettings_.verticalDistance, 1.4f)
			: (keepReleasedGuardPose_ && !isHorizontalHoldMode_ ? releasedGuardDistance_ : holdSettings_.verticalDistance);
		const float distanceSpeed = isAiming && !isHorizontalHoldMode_ ? 10.0f : 4.0f;
		const float distanceRate = 1.0f - std::exp(-distanceSpeed * (std::max)(deltaTime, 0.0f));
		currentVerticalDistance_ += (verticalTarget - currentVerticalDistance_) * distanceRate;
		const float heldDistance = isHorizontalHoldMode_
			? holdSettings_.horizontalDistance : currentVerticalDistance_;
		const float heldHeight = isHorizontalHoldMode_
			? holdSettings_.horizontalHeight : holdSettings_.verticalHeight;
		// 上下入力もPlayerの周囲に沿わせ、解除時は通常の高さへ戻します。
		const float targetAimPitch = keepReleasedGuardPose_ && !isHorizontalHoldMode_ ? aimPitch_ : 0.0f;
		currentAimPitch_ += (targetAimPitch - currentAimPitch_) * followRate;
		const float orbitPitch = isHorizontalHoldMode_ ? 0.0f : currentAimPitch_;
		const float horizontalDistance = heldDistance * std::cos(orbitPitch);
		const float heldSideOffset = isHorizontalHoldMode_ ? 0.0f : holdSettings_.verticalSide;
		Vector3 heldPosition{
			playerPosition.x + playerForward.x * horizontalDistance + playerRight.x * heldSideOffset,
			playerPosition.y + heldHeight + heldDistance * std::sin(orbitPitch),
			playerPosition.z + playerForward.z * horizontalDistance + playerRight.z * heldSideOffset,
		};
		// 横持ちでも水色の鏡面だけで反射し、裏面は光を遮ります。
		mirror_.SetReflectBackface(false);
		// 同じheldYawをLaser面・見た目・Colliderへ渡し、持ち替え中も三者をそろえます。
		const float horizontalBasePitch = isHorizontalFacingUp_ ? -1.57079633f : 1.57079633f;
		const float targetPitch = isHorizontalHoldMode_ ? horizontalBasePitch + horizontalTilt_ : -orbitPitch;
		if (isHorizontalHoldMode_) {
			// モデル原点と鏡面中心が離れていても、表裏や傾きで鏡面が前後にずれないようにします。
			const auto rotatedCenter = [this, heldYaw](float pitch) {
				const Matrix4x4 rotation = MakeAffineMatrix(
					{ 1.0f, 1.0f, 1.0f }, { pitch, heldYaw, 0.0f }, { 0.0f, 0.0f, 0.0f });
				return Vector3{
					mirrorLocalCenter_.x * rotation.m[0][0] + mirrorLocalCenter_.y * rotation.m[1][0] + mirrorLocalCenter_.z * rotation.m[2][0],
					mirrorLocalCenter_.x * rotation.m[0][1] + mirrorLocalCenter_.y * rotation.m[1][1] + mirrorLocalCenter_.z * rotation.m[2][1],
					mirrorLocalCenter_.x * rotation.m[0][2] + mirrorLocalCenter_.y * rotation.m[1][2] + mirrorLocalCenter_.z * rotation.m[2][2],
				};
			};
			heldPosition = Add(heldPosition, Subtract(rotatedCenter(-1.57079633f), rotatedCenter(targetPitch)));
		}
		ApplyTransform(heldPosition, targetPitch, heldYaw);
		// 直接SetCarried(false)された場合も、最後に見えていた方向を保ちます。
		if (isHorizontalHoldMode_) { GetHorizontalReflectionAim(playerPosition, horizontalReflectionAim_); }
	} else {
		// 置いた後も、水色の表面だけで反射し、裏面で光を止めます。
		mirror_.SetReflectBackface(false);
		// 落とした後もColliderを現在のTransformへ追従させます。
		wasRightMouseHeld_ = false;
		rightMouseHoldTime_ = 0.0f;
		collider_.SyncTransform(object_.GetTransform());
	}
}

// 横持ち中の送り先を求め、置いた後は最後の方向を使います。
bool CarryableMirror::GetHorizontalReflectionAim(const Vector3& playerPosition, Vector3& direction) const
{
	if (!isActive_ || !IsHorizontalReflectionMode()) { return false; }
	const Vector3 offset = isCarried_ ? Subtract(mirror_.GetCenter(), playerPosition) : horizontalReflectionAim_;
	const Vector3 horizontal{ offset.x, 0.0f, offset.z };
	if (Length(horizontal) <= 0.0001f) { return false; }
	direction = Normalize(horizontal);
	return true;
}

// 置いた鏡の反射面が水平に近い場合、向きを変えずワープだけを禁止します。
bool CarryableMirror::IsPlacedHorizontally() const
{
	return !isCarried_ && std::abs(mirror_.GetNormal().y) > 0.5f;
}
// E表示と実際の拾う操作がずれないよう、同じ距離条件を一か所で判定します。
bool CarryableMirror::CanBePickedUp(const Vector3& playerPosition) const
{
	if (!isActive_ || isCarried_) {
		return false;
	}
	const Vector3 difference{
		mirror_.GetCenter().x - playerPosition.x,
		mirror_.GetCenter().y - playerPosition.y,
		mirror_.GetCenter().z - playerPosition.z,
	};
	return Length(difference) <= pickupDistance_;
}

// 鏡の現在地での拾い直しを優先し、開始地点と同時に二つの案内を出さないようにします。
bool CarryableMirror::CanReturnToStart(const Vector3& playerPosition) const
{
	if (!IsAwayFromStart() || CanBePickedUp(playerPosition)) {
		return false;
	}
	return Length(Subtract(playerPosition, startPosition_)) <= pickupDistance_;
}

// 距離に関係なく呼び戻し先の案内を出せるよう、鏡が初期位置から離れたかを調べます。
bool CarryableMirror::IsAwayFromStart() const
{
	return isActive_ && hasBeenCarried_ && !isCarried_ &&
		Length(Subtract(object_.GetTransform().translate, startPosition_)) > 0.1f;
}

void CarryableMirror::SetDroppedPosition(const Vector3& position)
{
	if (isCarried_) {
		// 持っている最中のJSON再読込で、手元のMirrorを地面へ戻さないようにします。
		return;
	}

	const Vector3 rotation = object_.GetRotate();
	ApplyTransform(position, rotation.x, rotation.y);
}

// JSONの開始位置を所持中も保存し、次の復帰時には編集後の正しい位置へ戻します。
void CarryableMirror::SetStartPosition(const Vector3& position)
{
	startPosition_ = position;
	SetDroppedPosition(position);
}

// Playerのワープと同じフレームで鏡の操作状態・反射面・Colliderを初期配置へそろえます。
void CarryableMirror::ResetForRespawn()
{
	isCarried_ = false;
	placedHorizontalMode_ = false;
	horizontalReflectionAim_ = {};
	horizontalReturnActive_ = false;
	mirror_.SetReflectBackface(false);
	keepReleasedGuardPose_ = false;
	wasVerticalAiming_ = false;
	currentVerticalDistance_ = holdSettings_.verticalDistance;
	aimYawOffset_ = 0.0f;
	aimPitch_ = currentAimPitch_ = 0.0f;
	isHorizontalHoldMode_ = false;
	isHorizontalFacingUp_ = false;
	horizontalTilt_ = 0.0f;
	rightMouseHoldTime_ = 0.0f;
	rightMouseMovement_ = 0.0f;
	wasRightMouseHeld_ = false;
	rightPressStartedHorizontal_ = false;
	ApplyTransform(startPosition_, 0.0f, 3.14159265f);
}

// 別Stageには前の鏡の所持履歴を引き継がず、配置と操作状態を初期化します。
void CarryableMirror::ResetForStage()
{
	hasBeenCarried_ = false;
	ResetForRespawn();
}
// 開始時の有無を切り替え、見えない鏡のColliderも残さないようにします。
void CarryableMirror::SetActive(bool active)
{
	if (isActive_ == active) { return; }
	isActive_ = active;
	if (!active) { ResetForStage(); }
	collider_.SetEnabled(active);
}

// 表示中の位置から選んだ縦鏡角度だけを反映し、横鏡の相対操作は変えません。
void CarryableMirror::SetVerticalAimOffset(float offset, float pitch)
{
	aimYawOffset_ = std::clamp(offset, -maxAimYawOffset_, maxAimYawOffset_);
	aimPitch_ = std::clamp(pitch, -maxAimPitch_, maxAimPitch_);
}
// 明示的な持ち替えでも、横持ちを離す時は最後の補助方向を保持します。
void CarryableMirror::SetCarried(bool isCarried)
{
	if (isCarried_ && !isCarried) { placedHorizontalMode_ = isHorizontalHoldMode_; }
	if (isCarried && !isCarried_) { placedHorizontalMode_ = false; horizontalReflectionAim_ = {}; }
	isCarried_ = isCarried;
	horizontalReturnActive_ = false;
	keepReleasedGuardPose_ = false;
	wasVerticalAiming_ = false;
	// 持ち直す時は、前回の構え・傾きを残さず通常の縦向きMirrorから始めます。
	if (isCarried_) {
		hasBeenCarried_ = true;
		currentVerticalDistance_ = holdSettings_.verticalDistance;
		aimYawOffset_ = 0.0f;
		aimPitch_ = currentAimPitch_ = 0.0f;
		isHorizontalHoldMode_ = false;
		horizontalTilt_ = 0.0f;
	}
	// 持ち直し時の縦向き初期化後に、反射面の表裏を同じ状態へそろえます。
	mirror_.SetReflectBackface(false);
}

void CarryableMirror::ApplyTransform(const Vector3& position, float pitch, float yaw)
{
	// 引数で受け取った向きを保持し、見た目・Laser用Mirror・Colliderを同じ向きへそろえます。
	yaw_ = yaw;
	object_.SetTranslate(position);
	object_.SetRotate({ pitch, yaw_, 0.0f });
	// 元のモデルの向き補正を保ったまま、鏡全体の姿勢を共有します。
	frameObject_.SetParentWorldMatrix(MakeAffineMatrix(
		{ 1.0f, 1.0f, 1.0f }, { pitch, yaw_, 0.0f }, position));

	// plane.objは幅・高さが2.0なので、半分のScaleで指定サイズへそろえます。
	object_.SetScale({ width_ * 0.5f, height_ * 0.5f, 1.0f });

	mirror_.SetSize(width_, height_);
	const Matrix4x4 rotationMatrix = MakeAffineMatrix(
		{ 1.0f, 1.0f, 1.0f },
		{ pitch, yaw_, 0.0f },
		{ 0.0f, 0.0f, 0.0f });
	// 原点から鏡面までの位置も同じ回転をかけ、見た目と反射位置を一致させます。
	const Vector3 worldOffset{
		mirrorLocalCenter_.x * rotationMatrix.m[0][0] + mirrorLocalCenter_.y * rotationMatrix.m[1][0] + mirrorLocalCenter_.z * rotationMatrix.m[2][0],
		mirrorLocalCenter_.x * rotationMatrix.m[0][1] + mirrorLocalCenter_.y * rotationMatrix.m[1][1] + mirrorLocalCenter_.z * rotationMatrix.m[2][1],
		mirrorLocalCenter_.x * rotationMatrix.m[0][2] + mirrorLocalCenter_.y * rotationMatrix.m[1][2] + mirrorLocalCenter_.z * rotationMatrix.m[2][2],
	};
	mirror_.SetCenter(Add(position, worldOffset));
	mirror_.SetNormal({
		rotationMatrix.m[2][0],
		rotationMatrix.m[2][1],
		rotationMatrix.m[2][2],
	});
	// 水色の矩形と同じ向きで当たり判定と接触位置を求めます。
	mirror_.SetSurfaceAxes(
		{ rotationMatrix.m[0][0], rotationMatrix.m[0][1], rotationMatrix.m[0][2] },
		{ rotationMatrix.m[1][0], rotationMatrix.m[1][1], rotationMatrix.m[1][2] });
	collider_.SyncTransform(object_.GetTransform());
}
