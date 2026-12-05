#include "FixedMirror.h"

#include "Collision.h"
#include "DirectXCommon.h"
#include "MyMath.h"
#include "Object3dCommon.h"
#include "Object3dFactory.h"
#include "Object3dRenderContext.h"
#include "SrvManager.h"
#include <algorithm>
#include <cmath>

using namespace MyMath;

// 描画用のCameraとLightを所有モデルへ渡し、反射面やColliderは変更しません。
void FixedMirror::PrepareRender(const Object3dRenderContext& context)
{
	context.UpdateObject(object_);
}

// 反射描画の後に通常Cameraの行列へ戻すために使います。
void FixedMirror::UpdateCameraForDraw(Engine::Camera* camera)
{
	object_.UpdateCameraForDraw(camera);
}

// Model・白い板画像・反射先を準備し、いずれかが欠けた鏡をStageへ渡さないようにします。
bool FixedMirror::Initialize(
	Engine::Object3dCommon* object3dCommon,
	Engine::DirectXCommon* dxCommon,
	Engine::SrvManager* srvManager,
	const std::string& modelName,
	const Vector3& center,
	float yaw,
	float width,
	float height,
	uint32_t reflectionTextureSize)
{
	if (!object3dCommon || !dxCommon || !srvManager) {
		return false;
	}

	const float safeWidth = (std::max)(width, 0.1f);
	const float safeHeight = (std::max)(height, 0.1f);
	yaw_ = yaw;
	mirror_ = Mirror(center, { std::sin(yaw_), 0.0f, std::cos(yaw_) }, safeWidth, safeHeight);
	// 大型Mirrorの裏面は反射せず、通常の板として扱います。
	mirror_.SetReflectBackface(false);

	// 値として所有するMirrorモデルも、Factoryの共通初期化経路を使います。
	if (!Engine::Object3dFactory::InitializeObject(object_, object3dCommon, modelName)) {
		return false;
	}
	// 反射Textureが未生成の時や裏面でもUVチェッカーに戻さないため、白画像が欠けたら生成を止めます。
	if (!object_.SetTextureOverride("resources/debug/white.png")) {
		return false;
	}
	// plane.objの板に厚みを持たせ、Playerが鏡をすり抜けないようにします。
	collider_.SetLocalShape({}, { 1.0f, 1.0f, 0.05f });
	SyncVisualAndCollider();

	const uint32_t safeTextureSize = (std::max)(reflectionTextureSize, 64u);
	return reflectionTarget_.Initialize(
		dxCommon,
		srvManager,
		safeTextureSize,
		safeTextureSize);
}

// 本編Cameraを鏡面で反転し、画角と描画境界を合わせた反射Cameraを作ります。
void FixedMirror::UpdateReflectionCamera(const Engine::Camera& sourceCamera, const Vector3& sourceForward)
{
	// 通常Cameraの位置と正面方向を鏡面で反転します。
	const Vector3 reflectionPosition = mirror_.ReflectPoint(sourceCamera.GetTranslate());
	const Vector3 reflectionForward = Normalize(mirror_.ReflectDirection(sourceForward));
	const float clampedY = std::clamp(reflectionForward.y, -1.0f, 1.0f);
	const float reflectionPitch = -std::asin(clampedY);
	const float reflectionYaw = std::atan2(reflectionForward.x, reflectionForward.z);

	reflectionCamera_.SetTranslate(reflectionPosition);
	reflectionCamera_.SetRotate({ reflectionPitch, reflectionYaw, 0.0f });
	// 通常Cameraの画角と一致させ、画面内の鏡が反射画像の範囲外にならないようにします。
	const float projectionY = sourceCamera.GetProjectionMatrix().m[1][1];
	if (projectionY > 0.0f) { reflectionCamera_.SetFovY(2.0f * std::atan(1.0f / projectionY)); }
	reflectionCamera_.SetAspectRatio(
		static_cast<float>(reflectionTarget_.GetWidth()) /
		static_cast<float>(reflectionTarget_.GetHeight()));
	reflectionCamera_.Update();
	// 鏡の向こうにある壁や床を除き、見ている側の景色だけを反射Textureに描きます。
	const Vector3 cameraOffset = Subtract(sourceCamera.GetTranslate(), mirror_.GetCenter());
	const Vector3 clipNormal = Dot(cameraOffset, mirror_.GetNormal()) >= 0.0f
		? mirror_.GetNormal() : Multiply(-1.0f, mirror_.GetNormal());
	reflectionCamera_.SetObliqueNearPlane(mirror_.GetCenter(), clipNormal);
}

void FixedMirror::SyncVisualAndCollider()
{
	// plane.objは-1から+1の板なので、幅と高さの半分をScaleへ設定します。
	object_.SetTranslate(mirror_.GetCenter());
	object_.SetScale({ mirror_.GetWidth() * 0.5f, mirror_.GetHeight() * 0.5f, 1.0f });
	object_.SetRotate({ pitch_, yaw_, 0.0f });
	// 3D回転後のローカル+Zを取り出し、Laserと反射Cameraで使う鏡面法線にします。
	const Matrix4x4 rotationMatrix = MakeAffineMatrix(
		{ 1.0f, 1.0f, 1.0f },
		{ pitch_, yaw_, 0.0f },
		{ 0.0f, 0.0f, 0.0f });
	mirror_.SetNormal({
		rotationMatrix.m[2][0],
		rotationMatrix.m[2][1],
		rotationMatrix.m[2][2],
	});
	collider_.SyncTransform(object_.GetTransform());
}

// 編集後の面の値をFixedMirrorへ確定し、板・反射法線・Colliderを同時に更新します。
void FixedMirror::SetSurface(const Vector3& center, float yaw, float width, float height)
{
	mirror_.SetCenter(center);
	mirror_.SetSize(width, height);
	yaw_ = yaw;
	SyncVisualAndCollider();
}

// 回転角の変更を反射面とColliderへ同じフレームで反映します。
void FixedMirror::SetOrientation(float pitch, float yaw)
{
	pitch_ = pitch;
	yaw_ = yaw;
	SyncVisualAndCollider();
}

void FixedMirror::SetColliderShape(const Vector3& localCenter, const Vector3& localHalfSize)
{
	const Vector3 safeLocalHalfSize{
		(std::max)(std::abs(localHalfSize.x), 0.001f),
		(std::max)(std::abs(localHalfSize.y), 0.001f),
		(std::max)(std::abs(localHalfSize.z), 0.001f),
	};
	collider_.SetLocalShape(localCenter, safeLocalHalfSize);
	SyncVisualAndCollider();
}

// 画面端に一部だけ見える鏡も残し、四隅すべてが同じ画面外にある時だけ除外します。
bool FixedMirror::IsPotentiallyVisible(const Engine::Camera& camera) const
{
	const auto& transform = object_.GetTransform();
	const Matrix4x4 world = MakeAffineMatrix(transform.scale, transform.rotate, transform.translate);
	const Matrix4x4 clip = Multiply(world, camera.GetViewProjectionMatrix());
	bool outside[6]{ true, true, true, true, true, true };
	for (float x : { -1.1f, 1.1f }) {
		for (float y : { -1.1f, 1.1f }) {
			const float cx = x * clip.m[0][0] + y * clip.m[1][0] + clip.m[3][0];
			const float cy = x * clip.m[0][1] + y * clip.m[1][1] + clip.m[3][1];
			const float cz = x * clip.m[0][2] + y * clip.m[1][2] + clip.m[3][2];
			const float cw = x * clip.m[0][3] + y * clip.m[1][3] + clip.m[3][3];
			if (!std::isfinite(cx) || !std::isfinite(cy) || !std::isfinite(cz) || !std::isfinite(cw)) { return true; }
			outside[0] &= cx < -cw;
			outside[1] &= cx > cw;
			outside[2] &= cy < -cw;
			outside[3] &= cy > cw;
			outside[4] &= cz < 0.0f;
			outside[5] &= cz > cw;
		}
	}
	return !std::any_of(std::begin(outside), std::end(outside), [](bool value) { return value; });
}

void FixedMirror::BeginReflection()
{
	reflectionTarget_.Begin();
}

void FixedMirror::EndReflection()
{
	reflectionTarget_.End();
	// Textureを作ったCamera行列も一緒に保存し、次の更新まで同じ組み合わせで表示します。
	capturedViewProjection_ = reflectionCamera_.GetViewProjectionMatrix();
	hasReflectionCapture_ = true;
}

void FixedMirror::DrawSurface()
{
	if (!reflectionTarget_.IsInitialized() || !hasReflectionCapture_) {
		object_.Draw();
		return;
	}
	object_.DrawMirror(
		reflectionTarget_.GetSrvIndex(),
		capturedViewProjection_);
}

void FixedMirror::DrawSurface(const Engine::Camera& camera)
{
	const Vector3 cameraFromMirror{
		camera.GetTranslate().x - mirror_.GetCenter().x,
		camera.GetTranslate().y - mirror_.GetCenter().y,
		camera.GetTranslate().z - mirror_.GetCenter().z,
	};
	// 裏面から見た大型Mirrorは、反射Textureではなく元の板モデルを描画します。
	if (Dot(cameraFromMirror, mirror_.GetNormal()) <= 0.0f) {
		object_.Draw();
		return;
	}
	if (!reflectionTarget_.IsInitialized() || !hasReflectionCapture_) {
		object_.Draw();
		return;
	}

	object_.DrawMirror(
		reflectionTarget_.GetSrvIndex(),
		capturedViewProjection_);
}
