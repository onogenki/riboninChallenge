#include "Laser.h"

#include "Collision.h"
#include <algorithm>
#include <cmath>
#include "MyMath.h"
#include <limits>

using namespace MyMath;

// 横持ち鏡で使う水平な送り先を保持し、無効な方向なら補助を使いません。
void Laser::SetHorizontalMirrorAim(const Mirror* mirror, const Vector3& direction)
{
	const Vector3 horizontal{ direction.x, 0.0f, direction.z };
	horizontalAimDirection_ = Normalize(horizontal);
	horizontalAimMirror_ = Length(horizontalAimDirection_) > 0.0001f ? mirror : nullptr;
}

void Laser::Update(const std::vector<const Mirror*>& mirrors)
{
	Update(mirrors, {}, 0.0f);
}

void Laser::Update(
	const std::vector<const Mirror*>& mirrors,
	const std::vector<OBB>& blockingObbs,
	float blockingPadding)
{
	segments_.clear();
	Vector3 rayOrigin = origin_;
	Vector3 rayDirection = Normalize(direction_);
	float remainingDistance = maxDistance_;
	constexpr float kSurfaceOffset = 0.01f;

	for (size_t reflectionCount = 0;
		reflectionCount <= maxReflectionCount_ && remainingDistance > 0.0f;
		++reflectionCount) {
		float nearestDistance = (std::numeric_limits<float>::max)();
		Mirror::RayHit nearestHit{};
		size_t nearestMirrorIndex = 0;

		for (size_t mirrorIndex = 0; mirrorIndex < mirrors.size(); ++mirrorIndex) {
			if (!mirrors[mirrorIndex]) {
				continue;
			}
			const Mirror::RayHit hit = mirrors[mirrorIndex]->IntersectRay(
				rayOrigin,
				rayDirection,
				remainingDistance);
			if (hit.isHit && hit.distance < nearestDistance) {
				nearestDistance = hit.distance;
				nearestHit = hit;
				nearestMirrorIndex = mirrorIndex;
			}
		}

		// Mirrorを調べるだけでは、壁の後ろにあるMirrorを先に反射してしまう。
		// 同じ線分上の床・壁・Doorも調べ、最も手前の遮蔽物を優先する。
		float nearestBlockingDistance = (std::numeric_limits<float>::max)();
		const Vector3 rayEnd{
			rayOrigin.x + rayDirection.x * remainingDistance,
			rayOrigin.y + rayDirection.y * remainingDistance,
			rayOrigin.z + rayDirection.z * remainingDistance,
		};
		for (const OBB& blockingObb : blockingObbs) {
			const Collision::SegmentHit hit = Collision::SegmentOBB(
				rayOrigin,
				rayEnd,
				blockingObb,
				blockingPadding);
			// 発射装置が床の表面に置かれた場合のt=0は、外側へ発射できるよう無視する。
			if (!hit.isHit || hit.t <= 0.0001f) {
				continue;
			}
			// 床のすぐ上の鏡では、光の太さ用paddingだけが鏡より先に床へ触れる場合があります。
			// 実際の床面が鏡より奥なら鏡を優先し、床自体が手前なら従来どおり遮ります。
			const float paddedDistance = hit.t * remainingDistance;
			if (nearestHit.isHit && blockingPadding > 0.0f && paddedDistance <= nearestDistance) {
				const Collision::SegmentHit surfaceHit =
					Collision::SegmentOBB(rayOrigin, rayEnd, blockingObb, 0.0f);
				if (surfaceHit.isHit && surfaceHit.t * remainingDistance >= nearestDistance - 0.0001f) {
					continue;
				}
			}
			nearestBlockingDistance = (std::min)(
				nearestBlockingDistance,
				paddedDistance);
		}

		const bool isBlockingHit = nearestBlockingDistance <= remainingDistance;
		const bool isBlockingBeforeMirror =
			isBlockingHit && nearestBlockingDistance <= nearestDistance + 0.0001f;
		if (isBlockingBeforeMirror) {
			segments_.push_back({
				rayOrigin,
				{
					rayOrigin.x + rayDirection.x * nearestBlockingDistance,
					rayOrigin.y + rayDirection.y * nearestBlockingDistance,
					rayOrigin.z + rayDirection.z * nearestBlockingDistance,
				},
				false,
				0,
			});
			break;
		}

		if (!nearestHit.isHit) {
			segments_.push_back({
				rayOrigin,
				{
					rayOrigin.x + rayDirection.x * remainingDistance,
					rayOrigin.y + rayDirection.y * remainingDistance,
					rayOrigin.z + rayDirection.z * remainingDistance,
				},
				false,
				0,
			});
			break;
		}

		segments_.push_back({
			rayOrigin,
			nearestHit.position,
			nearestHit.canReflect,
			nearestMirrorIndex,
			true,
		});
		// 裏面は反射しない板です。Lightをこの位置で止め、PlayerやSwitchへ抜けさせません。
		if (!nearestHit.canReflect) {
			break;
		}
		remainingDistance -= nearestDistance;
		rayDirection = Normalize(mirrors[nearestMirrorIndex]->ReflectDirection(rayDirection));
		// 横持ちの対象鏡では上下の反射角を残し、水平だけをPlayerの反対方向へそろえます。
		if (mirrors[nearestMirrorIndex] == horizontalAimMirror_) {
			const float originalHorizontalLength = std::sqrt(rayDirection.x * rayDirection.x + rayDirection.z * rayDirection.z);
			// 真上・真下に近い光にも少し前進を加え、水平な初期姿勢でもPlayer側へ戻りにくくします。
			const float horizontalLength = (std::max)(originalHorizontalLength, 0.30f);
			if (horizontalLength > originalHorizontalLength) {
				rayDirection.y = std::copysign(std::sqrt((std::max)(0.0f, 1.0f - horizontalLength * horizontalLength)), rayDirection.y);
			}
			rayDirection.x = horizontalAimDirection_.x * horizontalLength;
			rayDirection.z = horizontalAimDirection_.z * horizontalLength;
		}
		rayOrigin = {
			nearestHit.position.x + rayDirection.x * kSurfaceOffset,
			nearestHit.position.y + rayDirection.y * kSurfaceOffset,
			nearestHit.position.z + rayDirection.z * kSurfaceOffset,
		};
		remainingDistance -= kSurfaceOffset;
	}
}

void Laser::ClipByObbs(const std::vector<OBB>& blockingObbs, float padding)
{
	for (size_t segmentIndex = 0; segmentIndex < segments_.size(); ++segmentIndex) {
		LaserSegment& segment = segments_[segmentIndex];
		float nearestT = 1.0f;
		for (const OBB& blockingObb : blockingObbs) {
			const Collision::SegmentHit hit = Collision::SegmentOBB(
				segment.start,
				segment.end,
				blockingObb,
				padding);
			if (hit.isHit && hit.t < nearestT) {
				nearestT = hit.t;
			}
		}
		if (nearestT >= 0.9999f) {
			continue;
		}

		// 鏡へ届く前に床・壁へ当たったため、反射せずその位置でLightを止めます。
		segment.end = {
			segment.start.x + (segment.end.x - segment.start.x) * nearestT,
			segment.start.y + (segment.end.y - segment.start.y) * nearestT,
			segment.start.z + (segment.end.z - segment.start.z) * nearestT,
		};
		segment.hitMirror = false;
		segment.mirrorIndex = 0;
		segment.touchedMirror = false;
		segment.impactMirrorSlot = -1;
		segments_.erase(segments_.begin() + static_cast<std::ptrdiff_t>(segmentIndex + 1), segments_.end());
		return;
	}
}

// このLaserが計算した全線分について、指定球との接触を一度だけ調べます。
bool Laser::IsHitSphere(const Sphere& sphere, float padding) const
{
	return IsAnySegmentHitSphere(segments_, sphere, padding);
}

// 任意のLaser線分一覧と球の接触を調べ、一本でも当たればtrueを返します。
bool Laser::IsAnySegmentHitSphere(
	const std::vector<LaserSegment>& segments,
	const Sphere& sphere,
	float padding)
{
	return std::any_of(
		segments.begin(),
		segments.end(),
		[&sphere, padding](const LaserSegment& segment)
		{
			return Collision::SegmentSphere(
				segment.start,
				segment.end,
				sphere,
				padding).isHit;
		});
}
