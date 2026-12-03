#include "CarryableMirror.h"

#include "Collision.h"
#include "MyMath.h"
#include "Object3dCommon.h"
#include "Object3dFactory.h"
#include "Object3dRenderContext.h"
#include <algorithm>
#include <cmath>

using namespace MyMath;

// 描画用の設定だけを所有モデルへ渡し、鏡の座標とColliderを守ります。
void CarryableMirror::PrepareRender(const Object3dRenderContext& context)
{
	context.UpdateObject(object_);
}

// 通常Cameraと反射Cameraの描画順をRendererが切り替えられるようにします。
void CarryableMirror::UpdateCameraForDraw(Engine::Camera* camera)
{
	object_.UpdateCameraForDraw(camera);
}

// 手持ち鏡の通常モデルを、所有権を渡さず描画します。
void CarryableMirror::Draw()
{
	if (isActive_) { object_.Draw(); }
}

// Modelと白い板画像をそろえ、欠損時は代替画像の鏡をStageへ渡さないようにします。
bool CarryableMirror::Initialize(
	Engine::Object3dCommon* object3dCommon,
	const std::string& modelName,
	const Vector3& startPosition,
	float width,
	float height)
{
	width_ = (std::max)(width, 0.1f);
	height_ = (std::max)(height, 0.1f);
	startPosition_ = startPosition;
	hasBeenCarried_ = false;
	// 値として所有するMirrorモデルも、Factoryの共通初期化経路を使います。
	if (!Engine::Object3dFactory::InitializeObject(object_, object3dCommon, modelName)) {
		return false;
	}
	// 持てるMirrorは景色を映さないLaser用の鏡です。白画像が欠けたままUVチェッカーで代用せず、生成失敗を伝えます。
	if (!object_.SetTextureOverride("resources/debug/white.png")) {
		return false;
	}
	// Laserを反射しない裏側だけを少し暗くし、持ち方にかかわらず表裏を区別します。
	object_.SetBackFaceBrightness(0.35f);
	// 小型Mirrorも表側だけLaserを反射します。
	mirror_.SetReflectBackface(false);
	// 薄い鏡板と同じ形をColliderにも使い、見た目と当たり判定を一致させます。
	collider_.SetLocalShape({}, { 1.0f, 1.0f, 0.05f });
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
	float verticalAimInput)
{
	if (interactPressed) {
		if (isCarried_) {
			// 置く直前の縦・横・傾きと向きを保持し、見た目と反射面を一致させます。
			isCarried_ = false;
			isHorizontalHoldMode_ = false;
			isHorizontalFacingUp_ = false;
			horizontalTilt_ = 0.0f;
			wasRightMouseHeld_ = false;
			rightMouseHoldTime_ = 0.0f;
		} else {
			if (CanBePickedUp(playerPosition)) {
				isCarried_ = true;
				hasBeenCarried_ = true;
				aimYawOffset_ = 0.0f;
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
		if (isRightMouseHeld) {
			rightMouseHoldTime_ += (std::max)(deltaTime, 0.0f);
			if (isHorizontalHoldMode_) {
				// Mouseを下へ動かすと、下から来たLightをPlayer前方へ返す向きへ傾きます。
				horizontalTilt_ -= verticalAimInput * horizontalTiltMouseSensitivity_;
				horizontalTilt_ = std::clamp(horizontalTilt_, -maxHorizontalTilt_, maxHorizontalTilt_);
			}
		} else if (wasRightMouseHeld_ && rightMouseHoldTime_ <= rightMouseClickThreshold_) {
			// 短い右クリックを離した時だけ、上向き・下向きの水平Mirrorを切り替えます。
			isHorizontalHoldMode_ = true;
			isHorizontalFacingUp_ = !isHorizontalFacingUp_;
			horizontalTilt_ = 0.0f;
		}
		if (!isRightMouseHeld) {
			rightMouseHoldTime_ = 0.0f;
		}
		wasRightMouseHeld_ = isRightMouseHeld;

		const bool isRotatingHeldMirror = isAiming || isRightMouseHeld;
		if (isRotatingHeldMirror) {
			// Mouseを右へ動かすと、縦向き・水平MirrorともPlayerの右前方へ動きます。
			aimYawOffset_ += horizontalAimInput * aimSensitivity_;
			aimYawOffset_ = std::clamp(aimYawOffset_, -maxAimYawOffset_, maxAimYawOffset_);
		} else {
			// 構える操作を終えると、MirrorはPlayerの正面へ滑らかに戻ります。
			const float returnRate = 1.0f - std::exp(-holdTurnFollowSpeed_ * (std::max)(deltaTime, 0.0f));
			aimYawOffset_ += (0.0f - aimYawOffset_) * returnRate;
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
		const float heldDistance = isHorizontalHoldMode_
			? holdSettings_.horizontalDistance : holdSettings_.verticalDistance;
		const float heldHeight = isHorizontalHoldMode_
			? holdSettings_.horizontalHeight : holdSettings_.verticalHeight;
		const float heldSideOffset = isHorizontalHoldMode_ ? 0.0f : holdSettings_.verticalSide;
		const Vector3 heldPosition{
			playerPosition.x + playerForward.x * heldDistance + playerRight.x * heldSideOffset,
			playerPosition.y + heldHeight,
			playerPosition.z + playerForward.z * heldDistance + playerRight.z * heldSideOffset,
		};
		// 同じheldYawをLaser面・見た目・Colliderへ渡し、持ち替え中も三者をそろえます。
		const float horizontalBasePitch = isHorizontalFacingUp_ ? -1.57079633f : 1.57079633f;
		const float targetPitch = isHorizontalHoldMode_ ? horizontalBasePitch + horizontalTilt_ : 0.0f;
		ApplyTransform(heldPosition, targetPitch, heldYaw);
	} else {
		// 落とした後もColliderを現在のTransformへ追従させます。
		wasRightMouseHeld_ = false;
		rightMouseHoldTime_ = 0.0f;
		collider_.SyncTransform(object_.GetTransform());
	}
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
		Length(Subtract(mirror_.GetCenter(), startPosition_)) > 0.1f;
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
	aimYawOffset_ = 0.0f;
	isHorizontalHoldMode_ = false;
	isHorizontalFacingUp_ = false;
	horizontalTilt_ = 0.0f;
	rightMouseHoldTime_ = 0.0f;
	wasRightMouseHeld_ = false;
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

void CarryableMirror::SetCarried(bool isCarried)
{
	isCarried_ = isCarried;
	// 持ち直す時は、前回の構え・傾きを残さず通常の縦向きMirrorから始めます。
	if (isCarried_) {
		hasBeenCarried_ = true;
		aimYawOffset_ = 0.0f;
		isHorizontalHoldMode_ = false;
		horizontalTilt_ = 0.0f;
	}
}

void CarryableMirror::ApplyTransform(const Vector3& position, float pitch, float yaw)
{
	// 引数で受け取った向きを保持し、見た目・Laser用Mirror・Colliderを同じ向きへそろえます。
	yaw_ = yaw;
	object_.SetTranslate(position);
	object_.SetRotate({ pitch, yaw_, 0.0f });
	// plane.objは幅・高さが2.0なので、半分のScaleで指定サイズへそろえます。
	object_.SetScale({ width_ * 0.5f, height_ * 0.5f, 1.0f });

	mirror_.SetCenter(position);
	mirror_.SetSize(width_, height_);
	const Matrix4x4 rotationMatrix = MakeAffineMatrix(
		{ 1.0f, 1.0f, 1.0f },
		{ pitch, yaw_, 0.0f },
		{ 0.0f, 0.0f, 0.0f });
	mirror_.SetNormal({
		rotationMatrix.m[2][0],
		rotationMatrix.m[2][1],
		rotationMatrix.m[2][2],
	});
	collider_.SyncTransform(object_.GetTransform());
}
