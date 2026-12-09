#pragma once

#include "Mirror.h"
#include "Vector3.h"
#include <cstddef>
#include <vector>

namespace MyMath
{
	struct Sphere;
}

// レーザーの一本分です。反射するたびにSegmentが一つ増えます。
struct LaserSegment
{
	Vector3 start{};
	Vector3 end{};
	bool hitMirror = false;
	size_t mirrorIndex = 0;
	// 反射しない裏面も含め、鏡に到達したかを描画へ伝えます。
	bool touchedMirror = false;
	// 接触した携帯鏡の番号です。0は主鏡、1以降は追加鏡、-1は対象外です。
	int impactMirrorSlot = -1;
	// 同じ光源の反射線と複数の発射線を、減速と色の状態へ対応させます。
	size_t sourceIndex = 0;
	float slowAmount = 0.0f;
	float widthScale = 1.0f;
	bool horizontalMirrorImpact = false;
	// 色と風だけを減速開始時に滑らかに表示します。
	float slowVisualAmount = 0.0f;
};

// 複数の鏡へ順番に当て、反射後の経路を計算するクラスです。
class Laser
{
public:
	void SetOrigin(const Vector3& origin) { origin_ = origin; }
	void SetDirection(const Vector3& direction) { direction_ = MyMath::Normalize(direction); }
	void SetMaxDistance(float distance) { maxDistance_ = distance; }
	void SetMaxReflectionCount(size_t count) { maxReflectionCount_ = count; }
	// 指定した横持ち鏡だけ、反射光の水平向きをPlayerから離れる方向へ補助します。
	void SetHorizontalMirrorAim(const Mirror* mirror, const Vector3& direction);

	// fixedMirrorとcarryableMirrorを同じ一覧で受け取り、最も近い鏡から反射します。
	void Update(const std::vector<const Mirror*>& mirrors);
	// 鏡だけでなく、床・壁・Doorも含めて最初に当たった面でLightを止めます。
	// blockingObbsはMirrorより優先されるため、壁の向こう側のMirrorへ反射しません。
	void Update(
		const std::vector<const Mirror*>& mirrors,
		const std::vector<MyMath::OBB>& blockingObbs,
		float blockingPadding = 0.0f);
	// 床・壁などのOBBへ先に当たった場合、そこから先のLaser線分を消します。
	void ClipByObbs(const std::vector<MyMath::OBB>& blockingObbs, float padding = 0.0f);

	const std::vector<LaserSegment>& GetSegments() const { return segments_; }
	// このLaserの反射後を含む線分が、指定した球へ当たるかを返します。
	bool IsHitSphere(const MyMath::Sphere& sphere, float padding = 0.0f) const;
	// 危険Lightなど、Laser以外が持つ線分一覧にも同じ球判定を使えるようにします。
	static bool IsAnySegmentHitSphere(
		const std::vector<LaserSegment>& segments,
		const MyMath::Sphere& sphere,
		float padding = 0.0f);

private:
	Vector3 origin_{ 0.0f, 0.0f, 0.0f };
	Vector3 direction_{ 0.0f, 0.0f, 1.0f };
	float maxDistance_ = 50.0f;
	size_t maxReflectionCount_ = 8;
	const Mirror* horizontalAimMirror_ = nullptr;
	Vector3 horizontalAimDirection_{};
	std::vector<LaserSegment> segments_;
};
