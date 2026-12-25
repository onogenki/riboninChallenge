#pragma once

#include "Collider.h"
#include "Mirror.h"
#include "MyMath.h"
#include "Object3d.h"
#include <string>

namespace Engine { class Object3dCommon; }
namespace Engine { class Camera; }
class Object3dRenderContext;
class StageEditViewport;

// Playerが拾って運べる、小型のレーザー反射用Mirrorです。
class CarryableMirror : public MirrorSurface
{
public:
	// 持った時の位置だけをまとめます。ここに書いた初期値がゲーム開始時の配置です。
	struct HoldSettings
	{
		float verticalDistance = 2.5f;
		float horizontalDistance = 4.0f;
		float verticalSide = 0.0f;
		float verticalHeight = 0.5f;
		float horizontalHeight = 0.35f;
	};
	// Editorの調整値を次のUpdateから使います。鏡の大きさや反射判定は変えません。
	void SetHoldSettings(const HoldSettings& settings) { holdSettings_ = settings; }
	// Editorが現在の持ち位置を読み、画面へ表示します。
	const HoldSettings& GetHoldSettings() const { return holdSettings_; }

	// ModelとColliderの初期化に成功した時だけtrueを返します。
	// falseならStageは鏡なしで続行せず、原因を初期化時に止められます。
	bool Initialize(
		Engine::Object3dCommon* object3dCommon,
		const std::string& modelName,
		const Vector3& startPosition,
		float width,
		float height);
	// interactPressedはEキーなどの「押した瞬間」だけtrueを渡します。
	void Update(
		float deltaTime,
		const Vector3& playerPosition,
		float playerFacingYaw,
		bool interactPressed,
		bool isAiming = false,
		float horizontalAimInput = 0.0f,
		bool isRightMouseHeld = false,
		float verticalAimInput = 0.0f,
		bool isPlayerMoving = false);

	// 通常描画と鏡への映り込みに必要な操作だけを公開します。
	void PrepareRender(const Object3dRenderContext& context);
	void UpdateCameraForDraw(Engine::Camera* camera);
	void Draw();
	const Engine::Object3d& GetObject() const { return object_; }
	const Mirror& GetMirror() const override { return mirror_; }
	// Playerなどが持てる鏡のColliderへ判定を依頼する時に使います。
	const ObbCollider& GetCollider() const override { return collider_; }
	// 床・壁一覧やLaser遮蔽へ渡す、持てる鏡のOBB形状データを返します。
	const MyMath::OBB& GetObb() const { return collider_.GetShape(); }
	bool IsCarried() const { return isCarried_; }
	// 注目解除は横持ちへの切替時にも必要です。
	bool IsHorizontalHeld() const { return isCarried_ && isHorizontalHoldMode_; }
	// 横持ちで置いた鏡は、傾いていても置く前の反射設定を保持します。
	bool IsHorizontalReflectionMode() const { return IsHorizontalHeld() || (!isCarried_ && placedHorizontalMode_); }
	// 持っている間はPlayerからの方向、置いた後は直前に記録した方向を返します。
	bool GetHorizontalReflectionAim(const Vector3& playerPosition, Vector3& direction) const;
	// 横持ちから縦へ戻すだけにし、この操作では構えません。
	void ReturnToVerticalHold() { isHorizontalHoldMode_ = false; horizontalReturnActive_ = false; horizontalTilt_ = 0.0f; }
	// 画面上のマウス位置から求めた縦鏡の角度を、安全な可動域へ収めます。
	void SetVerticalAimOffset(float offset, float pitch);
	float GetMaximumVerticalAimOffset() const { return maxAimYawOffset_; }
	float GetMaximumVerticalAimPitch() const { return maxAimPitch_; }
	// 未出現の鏡を描画・当たり判定・反射に参加させません。
	bool IsActive() const { return isActive_; }
	void SetActive(bool active);
	// 置いた鏡の向きが横向きなら安全なワープ対象にしません。
	bool IsPlacedHorizontally() const;
	// PlayerがEで拾える距離にいるか、鏡の現在位置から判定します。
	bool CanBePickedUp(const Vector3& playerPosition) const;
	// 一度持った鏡を置いた後だけ、開始位置から呼び戻せます。
	bool CanReturnToStart(const Vector3& playerPosition) const;
	// 鏡が置かれたまま初期位置から離れている時、呼び戻し案内に使います。
	bool IsAwayFromStart() const;
	bool HasBeenCarried() const { return hasBeenCarried_; }
	// 復帰地点に縦置きした鏡面の中心を返し、案内表示をモデルの高さへ合わせます。
	Vector3 GetStartSurfaceCenter() const { return { startPosition_.x - mirrorLocalCenter_.x, startPosition_.y + mirrorLocalCenter_.y, startPosition_.z - mirrorLocalCenter_.z }; }
	const Vector3& GetStartPosition() const { return startPosition_; }
	// Stage開始時の装備状態やEventから、鏡を持つ・置く状態へ明示的に切り替えます。
	void SetCarried(bool isCarried);
	// 実行中に置かれているMirrorだけを移動し、Stageの開始位置は変更しません。
	void SetDroppedPosition(const Vector3& position);
	// 読み込んだStageの開始位置を保存し、置かれている時だけ配置も反映します。
	void SetStartPosition(const Vector3& position);
	// 到達時は現在の配置を保ち、死亡・E操作の復帰先だけ更新します。
	void SetRespawnPosition(const Vector3& position) { startPosition_ = position; }
	// 死亡復帰時に所持・構え・傾きを消し、見た目とColliderを開始位置へ戻します。
	void ResetForRespawn();
	// 新しいStageでは所持履歴も初期化します。
	void ResetForStage();

private:
	// ギズモによる編集はStage側でJSON・反射面・Colliderへ反映します。
	friend class StageEditViewport;
	Engine::Object3d& EditObject() { return object_; }
	void ApplyTransform(const Vector3& position, float pitch, float yaw);

	Engine::Object3d object_;
	// モデルの水色部分を鏡面として見せ、位置と回転は機能面へ追従させます。
	Engine::Object3d frameObject_;
	// Blender原点から水色の反射面までの位置です。
	Vector3 mirrorLocalCenter_{};
	Mirror mirror_;
	// 持つ・置くのどちらでも、Object3dのTransformに追従するOBB Colliderです。
	ObbCollider collider_{};
	float width_ = 1.4f;
	float height_ = 1.0f;
	float yaw_ = 0.0f;
	// 横持ちから置いた直後の鏡も、同じ位置から拾い直せる距離です。
	float pickupDistance_ = 4.0f;
	HoldSettings holdSettings_{};
	// 縦持ちの距離は構え中に近付き、離した後は通常距離へ滑らかに戻ります。
	float currentVerticalDistance_ = 2.5f;
	// 構え解除後、移動か横持ちまで直前の縦構えを保ちます。
	bool keepReleasedGuardPose_ = false;
	bool wasVerticalAiming_ = false;
	float releasedGuardDistance_ = 2.5f;
	// Playerが旋回した時に、鏡が目標方向へ追従する速さです。
	float holdTurnFollowSpeed_ = 9.0f;
	// 左クリック中にMouseを動かした時、MirrorをPlayerの前方で横へ回す速さです。
	float aimSensitivity_ = 0.012f;
	// MirrorはPlayerの真横までは回らないよう、前方を中心とした範囲に制限します。
	float maxAimYawOffset_ = 1.00f;
	// Playerの正面から見たMirrorの左右角度です。解除後も停止中は保持します。
	float aimYawOffset_ = 0.0f;
	// 縦構えの上下位置をPlayerの周囲に沿わせます。
	float aimPitch_ = 0.0f;
	float currentAimPitch_ = 0.0f;
	float maxAimPitch_ = 0.70f;
	// 右クリックで寝かせて持つ状態です。左クリック中は通常のガード状態へ戻ります。
	bool isHorizontalHoldMode_ = false;
	// 横持ちで置いた時の反射補助と送り先は、鏡ごとに復帰まで保持します。
	bool placedHorizontalMode_ = false;
	Vector3 horizontalReflectionAim_{};
	// 移動開始で復帰を始め、止まっても初期位置まで補間を続けます。
	bool horizontalReturnActive_ = false;
	// trueなら鏡面の表側を上へ、falseなら下へ向けます。
	// 最初の右クリックでは上向きになるよう、初期値は下向きにします。
	bool isHorizontalFacingUp_ = false;
	// 右クリック中のMouse上下移動で加える、水平Mirrorの傾きです。
	float horizontalTilt_ = 0.0f;
	// 横持ちへ切り替えた時の初期角度です。0なら水平です。
	float horizontalInitialTilt_ = 0.0f;
	// 横持ちは少ないMouse移動でも大きく上下へ振れるようにします。
	float horizontalTiltMouseSensitivity_ = 0.007f;
	float maxHorizontalTilt_ = 1.48f;
	// 横持ちからの短い右クリックだけ、上向き・下向きの切替として扱います。
	float rightMouseHoldTime_ = 0.0f;
	float rightMouseClickThreshold_ = 0.22f;
	bool wasRightMouseHeld_ = false;
	// 縦からの持ち替えを、横持ちの表裏切替と区別します。
	bool rightPressStartedHorizontal_ = false;
	// 短時間でもMouseを動かした時は、表裏の切替ではなく照準操作として扱います。
	float rightMouseMovement_ = 0.0f;
	bool isActive_ = true;
	bool isCarried_ = false;
	bool hasBeenCarried_ = false;
	Vector3 startPosition_{};
};
