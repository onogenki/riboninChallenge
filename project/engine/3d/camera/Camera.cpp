#include "Camera.h"
#include "MyMath.h"
#include "DirectXCommon.h"
#include <cmath>

using namespace MyMath;

namespace Engine
{
// メンバ宣言順にCamera設定を先に確定し、有効な値から最初の投影行列を作ります。
// エンジンが持つCameraの初期値は従来と同じにし、Sceneの見た目を変えません。
Camera::Camera()
	: transform_({ 1.0f,1.0f,1.0f }, { 0.0f,0.0f,0.0f }, { 0.0f,0.0f,0.0f })
	, fovY_(0.45f)
	, aspectRatio_(float(Engine::DirectXCommon::GetInstance()->GetClientWidth()) / float(Engine::DirectXCommon::GetInstance()->GetClientHeight()))
	, nearClip_(0.1f)
	, farClip_(100.0f)
	, worldMatrix_(MakeAffineMatrix(transform_.scale, transform_.rotate, transform_.translate))
	, viewMatrix_(Inverse(worldMatrix_))
	, projectionMatrix_(MakePerspectiveFovMatrix(fovY_, aspectRatio_, nearClip_, farClip_))
	, viewProjectionMatrix_(Multiply(viewMatrix_, projectionMatrix_))
{}

// Windowの縦横比を先に確定し、位置・向きからビュー行列、画角から投影行列を作り直します。
// 型の所属を移しても、毎フレームの行列更新順と設定値は維持します。
void Camera::Update()
{
	const uint32_t clientWidth = Engine::DirectXCommon::GetInstance()->GetClientWidth();
	const uint32_t clientHeight = Engine::DirectXCommon::GetInstance()->GetClientHeight();
	if (clientHeight != 0) {
		aspectRatio_ = static_cast<float>(clientWidth) / static_cast<float>(clientHeight);
	}
	//カメラのワールド行列
	worldMatrix_ = MakeAffineMatrix(transform_.scale, transform_.rotate, transform_.translate);
	//ビュー行列行列
	viewMatrix_ = Inverse(worldMatrix_);
	//プロジェクション行列
	projectionMatrix_ = MakePerspectiveFovMatrix(fovY_, aspectRatio_, nearClip_, farClip_);
	//合成行列
	viewProjectionMatrix_ = Multiply(viewMatrix_, projectionMatrix_);
}

// 反射Cameraだけの手前クリップ面を鏡面に合わせ、裏側の壁が反射画像を塞ぐのを防ぎます。
bool Camera::SetObliqueNearPlane(const Vector3& point, const Vector3& normal)
{
	const float normalLength = std::sqrt(normal.x * normal.x + normal.y * normal.y + normal.z * normal.z);
	if (!std::isfinite(normalLength) || normalLength < 0.00001f) { return false; }
	const Vector3 n{ normal.x / normalLength, normal.y / normalLength, normal.z / normalLength };
	const float worldPlane[4]{ n.x, n.y, n.z, -(n.x * point.x + n.y * point.y + n.z * point.z) - 0.001f };
	float viewPlane[4]{};
	for (int row = 0; row < 4; ++row) {
		for (int column = 0; column < 4; ++column) {
			viewPlane[row] += worldMatrix_.m[row][column] * worldPlane[column];
		}
	}

	// DirectXのz=0が鏡面になり、遠いクリップ面の反対側の角を保つよう投影行列を作ります。
	const Matrix4x4 inverseProjection = Inverse(projectionMatrix_);
	const float corner[4]{ viewPlane[0] >= 0.0f ? 1.0f : -1.0f, viewPlane[1] >= 0.0f ? 1.0f : -1.0f, 1.0f, 1.0f };
	float q[4]{};
	for (int column = 0; column < 4; ++column) {
		for (int row = 0; row < 4; ++row) { q[column] += corner[row] * inverseProjection.m[row][column]; }
	}
	float denominator = 0.0f;
	for (int index = 0; index < 4; ++index) { denominator += q[index] * viewPlane[index]; }
	if (!std::isfinite(denominator) || denominator <= 0.00001f) { return false; }
	for (int row = 0; row < 4; ++row) { projectionMatrix_.m[row][2] = viewPlane[row] / denominator; }
	viewProjectionMatrix_ = Multiply(viewMatrix_, projectionMatrix_);
	return true;
}

}
