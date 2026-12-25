#pragma once

#include "MyMath.h"

// 反射描画とレーザーの当たり判定で使用する、平面鏡の情報です。
// このクラスは鏡の形と反射計算だけを持ち、画面への描画はFixedMirrorなどの利用側が担当します。
class Mirror {
public:
	struct RayHit {
		bool isHit = false;
		// trueの時だけ、この面でRayを反射できます。falseなら裏面へ当たった停止点です。
		bool canReflect = false;
		float distance = 0.0f;
		Vector3 position{};
		Vector3 normal{};
	};

	Mirror() = default;
	Mirror(const Vector3& center, const Vector3& normal, float width, float height) {
		SetCenter(center);
		SetNormal(normal);
		SetSize(width, height);
	}

	void SetCenter(const Vector3& center) { center_ = center; }
	void SetNormal(const Vector3& normal) {
		const Vector3 normalized = MyMath::Normalize(normal);
		// 長さが 0 の法線には向きがないため、最後に設定した正常な向きを保ちます。
		if (MyMath::Length(normalized) > 0.0f) {
			normal_ = normalized;
		}
	}
	void SetSize(float width, float height) {
		width_ = (width > 0.01f) ? width : 0.01f;
		height_ = (height > 0.01f) ? height : 0.01f;
	}
	// falseにすると、法線が向いている表側から来たRayだけを反射します。
	void SetReflectBackface(bool isReflectBackface) { isReflectBackface_ = isReflectBackface; }

	const Vector3& GetCenter() const { return center_; }
	const Vector3& GetNormal() const { return normal_; }
	float GetWidth() const { return width_; }
	float GetHeight() const { return height_; }
	// モデルの回転に沿った鏡面の軸を渡し、傾けた四角い鏡の判定を形に合わせます。
	void SetSurfaceAxes(const Vector3& right, const Vector3& up) {
		const Vector3 r = MyMath::Normalize(right), u = MyMath::Normalize(up);
		if (MyMath::Length(r) > 0.0001f && MyMath::Length(u) > 0.0001f) {
			surfaceRight_ = r;
			surfaceUp_ = u;
			hasSurfaceAxes_ = true;
		}
	}
	// 軸が指定されない固定鏡は、従来の法線から求める向きを使います。
	Vector3 GetSurfaceRight() const {
		if (hasSurfaceAxes_) { return surfaceRight_; }
		const Vector3 worldUp{ 0.0f, 1.0f, 0.0f };
		const Vector3 reference = std::abs(MyMath::Dot(normal_, worldUp)) > 0.99f ? Vector3{ 1.0f, 0.0f, 0.0f } : worldUp;
		return MyMath::Normalize(MyMath::Cross(reference, normal_));
	}
	Vector3 GetSurfaceUp() const {
		return hasSurfaceAxes_ ? surfaceUp_ : MyMath::Normalize(MyMath::Cross(normal_, GetSurfaceRight()));
	}
	// 裏側の表示面までの距離を保持し、反射判定自体は表面を使います。
	void SetBackSurfaceDepth(float depth) { backSurfaceDepth_ = depth > 0.0f ? depth : 0.0f; }
	float GetBackSurfaceDepth() const { return backSurfaceDepth_; }

	// この鏡の面を基準に反転した位置を返し、FixedMirrorが反射Cameraの位置に使います。
	Vector3 ReflectPoint(const Vector3& point) const {
		const Vector3 fromCenter{
			point.x - center_.x,
			point.y - center_.y,
			point.z - center_.z,
		};
		const float distanceToPlane = MyMath::Dot(fromCenter, normal_);
		const Vector3 correction = MyMath::Multiply(2.0f * distanceToPlane, normal_);
		return {
			point.x - correction.x,
			point.y - correction.y,
			point.z - correction.z,
		};
	}

	// この鏡の面で反射した方向を返し、反射CameraとLaserの両方で使います。
	Vector3 ReflectDirection(const Vector3& direction) const {
		const float towardNormal = MyMath::Dot(direction, normal_);
		const Vector3 correction = MyMath::Multiply(2.0f * towardNormal, normal_);
		return {
			direction.x - correction.x,
			direction.y - correction.y,
			direction.z - correction.z,
		};
	}

	// 無限に続く平面ではなく、幅と高さを持つ鏡の板へRayが当たるか調べます。
	RayHit IntersectRay(
		const Vector3& origin,
		const Vector3& direction,
		float maxDistance) const {
		const Vector3 normalizedDirection = MyMath::Normalize(direction);
		if (MyMath::Length(normalizedDirection) <= 0.0001f || maxDistance <= 0.0f) {
			return {};
		}

		const float denominator = MyMath::Dot(normalizedDirection, normal_);
		if (std::abs(denominator) <= 0.0001f) {
			return {};
		}
		const Vector3 fromOriginToCenter{
			center_.x - origin.x,
			center_.y - origin.y,
			center_.z - origin.z,
		};
		const float hitDistance = MyMath::Dot(fromOriginToCenter, normal_) / denominator;
		if (hitDistance <= 0.001f || hitDistance > maxDistance) {
			return {};
		}

		const Vector3 hitPosition{
			origin.x + normalizedDirection.x * hitDistance,
			origin.y + normalizedDirection.y * hitDistance,
			origin.z + normalizedDirection.z * hitDistance,
		};
		const Vector3 fromCenter{
			hitPosition.x - center_.x,
			hitPosition.y - center_.y,
			hitPosition.z - center_.z,
		};

		// モデルと共有する軸を使い、回転した鏡の角でも見た目どおりに判定します。
		const Vector3 right = GetSurfaceRight();
		const Vector3 up = GetSurfaceUp();
		const float localX = MyMath::Dot(fromCenter, right);
		const float localY = MyMath::Dot(fromCenter, up);
		if (std::abs(localX) > width_ * 0.5f || std::abs(localY) > height_ * 0.5f) {
			return {};
		}

		RayHit result{};
		result.isHit = true;
		// 裏面はRayを通過させず、反射しない停止面として扱います。
		result.canReflect = isReflectBackface_ || denominator < -0.0001f;
		result.distance = hitDistance;
		result.position = hitPosition;
		// Rayが裏側から来た場合も、Ray側を向く法線を返します。
		result.normal = denominator < 0.0f ? normal_ : MyMath::Multiply(-1.0f, normal_);
		return result;
	}

private:
	Vector3 center_{ 0.0f, 0.0f, 0.0f };
	Vector3 normal_{ 0.0f, 0.0f, 1.0f };
	Vector3 surfaceRight_{};
	Vector3 surfaceUp_{};
	bool hasSurfaceAxes_ = false;
	float width_ = 4.0f;
	float height_ = 4.0f;
	float backSurfaceDepth_ = 0.0f;
	bool isReflectBackface_ = true;
};

class ObbCollider;

// 固定鏡と手持ち鏡に共通する反射面と当たり判定だけを借りるための契約です。
class MirrorSurface
{
public:
	virtual ~MirrorSurface() = default;
	virtual const Mirror& GetMirror() const = 0;
	virtual const ObbCollider& GetCollider() const = 0;
};
