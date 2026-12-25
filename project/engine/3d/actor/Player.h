#pragma once

#include "Collider.h"
#include "Object3d.h"
#include "MyMath.h"
#include "Vector3.h"
#include <string>
#include <vector>

namespace Engine { class Object3dCommon; }
namespace Engine { class Camera; }
class Object3dRenderContext;

//プレイヤーの移動・重力・ジャンプを管理するクラス
class Player
{
public:
	// Keyboard・GamePad・自動テストの入力を、同じ移動処理へ渡すための値です。
	struct ControlInput
	{
		float forward = 0.0f;
		float right = 0.0f;
		bool jumpPressed = false;
		bool leftPressed = false;
		bool rightPressed = false;
	};

	// Playerの通常移動とMirror構え中の移動を調整する値です。
	// StageやCameraは持たず、PlayerのUpdateだけがこの設定を読みます。
	struct MovementSettings
	{
		// WASDで移動する基本の速さです。
		float moveSpeed = 4.0f;
		// 毎秒ごとにY方向へ加える重力です。
		float gravity = -18.0f;
		// ジャンプした瞬間に与える上向きの速さです。
		float jumpSpeed = 7.0f;
		// Mirrorを構えている間の移動倍率です。
		float mirrorGuardMoveSpeedRate = 0.80f;
		// 構え中も通常と同じジャンプ速度にします。
		float mirrorGuardJumpSpeedRate = 1.0f;
	};

	// モデルを元寸法で読み込み、専用球Colliderの半径とモデル原点からの中心ずれを設定します。
	bool Initialize(Engine::Object3dCommon* object3dCommon, const std::string& modelName, const Vector3& startPosition, float radius, const Vector3& colliderCenterOffset = {}, const std::string& leftModelName = {});
	// Cameraの正面方向を基準に入力を読み取り、移動・重力・OBBとの接地判定を更新する
	void Update(
		float deltaTime,
		const std::vector<MyMath::OBB>& solidObbs,
		const Vector3& cameraForward);
	// 入力機器を直接読まず、渡された入力値で同じ移動・重力・衝突処理を行います。
	void UpdateWithControl(
		float deltaTime,
		const std::vector<MyMath::OBB>& solidObbs,
		const Vector3& cameraForward,
		const ControlInput& controlInput);
	// 携帯鏡の実際の向きへ体を少し傾けます。移動方向とColliderの向きは変えません。
	void UpdateMirrorPose(float deltaTime, bool isCarried, float mirrorYaw, float mirrorPitch);
	// 携帯Mirrorを構えている間は、移動中でもPlayerの向きを固定します。
	void SetMirrorGuardMode(bool isMirrorGuardMode) { isMirrorGuardMode_ = isMirrorGuardMode; }
	bool IsMirrorGuardMode() const { return isMirrorGuardMode_; }
	// 構えとは別に鏡の所持状態を受け取ります。所持するだけでは減速しません。
	void SetMirrorCarried(bool carried) { isMirrorCarried_ = carried; }
	// 設定をまとめて受け取り、Playerだけが移動値を保持・更新できるようにします。
	void SetMovementSettings(const MovementSettings& settings);
	// 現在の移動値は読み取り専用で返し、外部からの部分的な書き換えを防ぎます。
	const MovementSettings& GetMovementSettings() const { return movementSettings_; }

	// 演出側が位置やColliderを変更せず、Playerの透明度だけを設定します。
	void SetVisualOpacity(float opacity);
	// 演出側がPlayerの反射と発光だけを設定します。
	void SetVisualSpecularGlow(float specularBoost, float glowIntensity);
	// 通常時の控えめな反射へ戻し、死亡・Goalの強い反射値を引きずらないようにします。
	void ResetVisualSpecularGlow();
	// クリア演出中だけモデルを細くし、ColliderとBlender由来の元寸法は変えません。
	void SetVisualScale(const Vector3& scale);
	// Goal演出で指定地点へ顔を向け、移動の向きとモデルの向きをそろえます。
	void FaceToward(const Vector3& target);
	// 危険Lightの方向と警告の強さをPlayerの見た目へ渡します。
	void SetVisualLightWarning(const Vector3& worldDirection, float strength);

	// 描画設定と描画だけを委譲し、モデル位置の変更はSetPositionへ集約します。
	void PrepareRender(const Object3dRenderContext& context);
	void UpdateCameraForDraw(Engine::Camera* camera);
	void Draw();
	// 開始演出やリスポーン時に、速度を残さずPlayerを指定位置へ移動します。
	void SetPosition(const Vector3& position);
	// 復帰時に速度・向き・構え・見た目を開始時と同じ状態へ戻します。
	void ResetForRespawn(const Vector3& position);
	// Goalの歩ける表面に着いた時だけ、重力・Collider・モデルの高さをそろえます。
	void ApplyWalkableSurface(float surfaceY);
	// Edit Viewで表示範囲を選ぶためだけに借り、位置変更はSetPositionへ戻します。
	Engine::Object3d& GetEditorSelectionObject() { return object_; }
	const Vector3& GetPosition() const { return position_; }
	const Vector3& GetVelocity() const { return velocity_; }
	// 接地影がモデルだけの浮遊量を参照し、床上の影を追従させるために返します。
	float GetVisualFloatOffsetY() const { return floatOffsetY_; }
	// このフレームにPlayerが移動した水平方向です。Cameraの先読みと自動整列に使います。
	const Vector3& GetMoveDirection() const { return moveDirection_; }
	//最後に入力した移動方向へ向く、プレイヤーのY軸回転角です。
	float GetFacingYaw() const { return facingYaw_; }
	bool IsGrounded() const { return isGrounded_; }
	bool IsColliding() const { return isColliding_; }
	// Laserなど形状データを直接必要とする処理へ、球の形だけを渡します。
	const MyMath::Sphere& GetSphere() const { return collider_.GetShape(); }
	// Playerが持つ球Colliderで、壁・Triggerなどの箱Colliderと一行で判定します。
	Collision::CollisionInfo CheckCollision(const ObbCollider& other) const { return collider_.Check(other); }
	// Enemyなど、球Colliderを持つ相手にもPlayer自身から一行で判定します。
	Collision::CollisionInfo CheckCollision(const SphereCollider& other) const { return collider_.Check(other); }
	// Stageが保持する生のOBB一覧に対しても、同じ呼び出し方で判定します。
	Collision::CollisionInfo CheckCollision(const MyMath::OBB& other) const { return collider_.Check(other); }
	// 壁・Triggerなどとの判定を簡単に呼ぶため、Playerが所有する球Colliderを返します。
	const SphereCollider& GetCollider() const { return collider_; }

private:
	class MovementState;
	class GroundMovementState;
	class AirMovementState;
	class GroundGuardState;
	class AirGuardState;
	static const MovementState& GroundMovement();
	static const MovementState& AirMovement();
	static const MovementState& GroundGuard();
	static const MovementState& AirGuard();
	// 通常時の前方移動だけに使う速度を、接地・空中で共通化します。
	float GetNormalMoveSpeed(const Vector3& direction) const;
	// Keyboard入力を、機器に依存しないControlInputへ変換します。
	static ControlInput ReadControlInput();
	// A・Dの同時押しでは右を優先し、切替が必要な時だけ読込済みのOBJを選びます。
	void UpdateFacingModel(const ControlInput& controlInput);
	// 地上・移動・空中の状態から、描画だけに使う上下量を滑らかに更新します。
	void UpdateVisualFloat(float deltaTime, bool canFloat);
	// ColliderとCameraが参照する位置を変えず、モデルだけを上下量の分動かします。
	void SyncVisualPosition();

	// 画面に元寸法で描画するPlayerモデルです。
	Engine::Object3d object_;
	// 右を初期状態とし、Stageで指定した二つの読込済みモデルだけを切り替えます。
	std::string rightModelName_;
	std::string leftModelName_;
	bool isLeftModel_ = false;
	// Blenderのモデル原点に対応し、Cameraや鏡も参照するPlayer位置です。
	Vector3 position_{};
	// モデル原点から体の球Collider中心までのずれです。
	Vector3 colliderCenterOffset_{};
	//プレイヤーが最後に移動した方向を表す、Y軸回転角です。
	float facingYaw_ = 0.0f;
	// 斜め入力を離す瞬間の片キー残りでは、少しの間だけ向きを保ちます。
	bool diagonalFacingPending_ = false;
	bool suppressFacingTurn_ = false;
	float singleAxisAfterDiagonalTime_ = 0.0f;
	//現在の移動速度。今回はY方向の落下・ジャンプに使用する
	Vector3 velocity_{};
	// このフレームに入力された、Camera基準へ変換済みの移動方向です。
	Vector3 moveDirection_{};
	// Playerの位置と半径を保持する、共通の球Colliderです。
	SphereCollider collider_{};
	// Playerの通常・Mirror構え中の移動値を一か所で持ちます。
	MovementSettings movementSettings_{};
	// 状態の固定インスタンスを参照し、接地と鏡構えを同時に表します。
	const MovementState* movementState_ = nullptr;
	// お化けの周期、現在の揺れ幅、モデルへ加える高さです。物理位置には足しません。
	float floatPhase_ = 0.0f;
	float floatAmplitude_ = 0.0f;
	float floatOffsetY_ = 0.0f;
	// 左クリックでMirrorを構えている間だけtrueになり、移動してもPlayerの向きを変えません。
	bool isMirrorGuardMode_ = false;
	// 鏡の所持状態を保持します。移動速度は構え状態で決めます。
	bool isMirrorCarried_ = false;
	//床に立っているかどうか
	bool isGrounded_ = false;
	//床のOBBと重なっているかどうか
	bool isColliding_ = false;
};
