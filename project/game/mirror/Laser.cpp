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
	horizontalMirrorAims_.clear();
	AddHorizontalMirrorAim(mirror, direction);
}

// 鏡ごとの送り先を追加し、同じ鏡の再登録では最新の方向に更新します。
void Laser::AddHorizontalMirrorAim(const Mirror* mirror, const Vector3& direction)
{
	const Vector3 horizontal{ direction.x, 0.0f, direction.z };
	if (!mirror || Length(horizontal) <= 0.0001f) { return; }
	const Vector3 normalized = Normalize(horizontal);
	for (auto& aim : horizontalMirrorAims_) {
		if (aim.mirror == mirror) { aim.direction = normalized; return; }
	}
	horizontalMirrorAims_.push_back({ mirror, normalized });
}

// 反射方向が対象の近くを通る時だけ補正し、遮蔽物の向こうには吸い寄せません。
Vector3 Laser::AssistReflectedDirection(const Vector3& origin, const Vector3& direction,
	const std::vector<Sphere>& targets, const std::vector<OBB>& blockingObbs,
	float maxDistance, const Vector3& safeForward)
{
	const Vector3 original = Normalize(direction);
	if (Length(original) < 0.0001f) { return original; }
	const Vector3 safe = Normalize(Vector3{ safeForward.x, 0.0f, safeForward.z });
	constexpr float kAssistAngle = 0.12f;
	float bestGap = kAssistAngle;
	Vector3 result = original;
	for (const Sphere& target : targets) {
		const Vector3 offset = Subtract(target.center, origin);
		const float distance = Length(offset);
		if (target.radius <= 0.0f || distance <= target.radius || distance > maxDistance) { continue; }
		const Vector3 toward = Multiply(1.0f / distance, offset);
		if (Length(safe) > 0.0001f && Dot(toward, safe) <= 0.0f) { continue; }
		const float angle = std::acos(std::clamp(Dot(original, toward), -1.0f, 1.0f));
		const float radiusAngle = std::asin(std::clamp(target.radius / distance, 0.0f, 1.0f));
		const float gap = angle - radiusAngle;
		if (gap <= 0.0f || gap >= bestGap || angle < 0.0001f) { continue; }
		bool blocked = false;
		for (const OBB& obb : blockingObbs) {
			const Collision::SegmentHit hit = Collision::SegmentOBB(origin, target.center, obb, 0.0f);
			if (hit.isHit && hit.t > 0.0001f && hit.t * distance < distance - target.radius) { blocked = true; break; }
		}
		if (blocked) { continue; }
		// 対象が近いほど滑らかに補正を強め、中心への急な吸着を避けます。
		const float proximity = 1.0f - gap / kAssistAngle;
		const float eased = proximity * proximity * (3.0f - 2.0f * proximity);
		const float fraction = std::clamp((gap + 0.015f) / angle, 0.0f, 1.0f) * eased;
		result = Normalize(Lerp(original, toward, fraction));
		bestGap = gap;
	}
	return result;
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
		const OBB* nearestBlockingObb = nullptr;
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
			if (paddedDistance < nearestBlockingDistance) {
				nearestBlockingDistance = paddedDistance;
				nearestBlockingObb = &blockingObb;
			}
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
			LaserSegment& stopped = segments_.back();
			stopped.stoppedBySurface = true;
			stopped.isReflected = reflectionCount > 0;
			if (stopped.isReflected && nearestBlockingObb) {
				// 太さ用paddingではなく実際の面を調べ、跡を空中に残しません。
				const Collision::SegmentHit surface = Collision::SegmentOBB(rayOrigin, rayEnd, *nearestBlockingObb, 0.0f);
				if (surface.isHit && surface.t > 0.0001f) {
					stopped.hasSurfaceImpact = true;
					stopped.surfaceImpactPosition = Lerp(rayOrigin, rayEnd, surface.t);
					const Vector3 local = Subtract(stopped.surfaceImpactPosition, nearestBlockingObb->center);
					const float sizes[3]{ nearestBlockingObb->size.x, nearestBlockingObb->size.y, nearestBlockingObb->size.z };
					float nearestFace = (std::numeric_limits<float>::max)();
					for (int axis = 0; axis < 3; ++axis) {
						const float coordinate = Dot(local, nearestBlockingObb->orientations[axis]);
						const float gap = std::abs(std::abs(coordinate) - sizes[axis]);
						if (gap < nearestFace) {
							nearestFace = gap;
							stopped.surfaceImpactNormal = Multiply(coordinate < 0.0f ? -1.0f : 1.0f, nearestBlockingObb->orientations[axis]);
						}
					}
				}
			}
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
			segments_.back().isReflected = reflectionCount > 0;
			break;
		}

		segments_.push_back({
			rayOrigin,
			nearestHit.position,
			nearestHit.canReflect,
			nearestMirrorIndex,
			true,
		});
		// 二枚目以降の鏡面も、反射光が届いた表面として記録します。
		segments_.back().isReflected = reflectionCount > 0;
		if (reflectionCount > 0) {
			segments_.back().hasSurfaceImpact = true;
			segments_.back().surfaceImpactPosition = nearestHit.position;
			segments_.back().surfaceImpactNormal = nearestHit.normal;
		}
		// 裏面は反射しない板です。Lightをこの位置で止め、PlayerやSwitchへ抜けさせません。
		if (!nearestHit.canReflect) {
			break;
		}
		remainingDistance -= nearestDistance;
		// 設定がある場合だけ、鏡から先の距離を更新し、元の光源長は保ちます。
		if (reflectedMaxDistance_ > 0.0f) { remainingDistance = reflectedMaxDistance_; }
		rayDirection = Normalize(mirrors[nearestMirrorIndex]->ReflectDirection(rayDirection));
		// 各横鏡に保存された送り先を選び、上下角を保ったまま水平の向きをそろえます。
		const auto aim = std::find_if(horizontalMirrorAims_.begin(), horizontalMirrorAims_.end(),
			[&](const HorizontalMirrorAim& item) { return item.mirror == mirrors[nearestMirrorIndex]; });
		if (aim != horizontalMirrorAims_.end()) {
			const Vector3& horizontalAimDirection_ = aim->direction;
			const float originalHorizontalLength = std::sqrt(rayDirection.x * rayDirection.x + rayDirection.z * rayDirection.z);
			// 真上・真下に近い光にも少し前進を加え、水平な初期姿勢でもPlayer側へ戻りにくくします。
			const float horizontalLength = (std::max)(originalHorizontalLength, 0.30f);
			if (horizontalLength > originalHorizontalLength) {
				rayDirection.y = std::copysign(std::sqrt((std::max)(0.0f, 1.0f - horizontalLength * horizontalLength)), rayDirection.y);
			}
			rayDirection.x = horizontalAimDirection_.x * horizontalLength;
			rayDirection.z = horizontalAimDirection_.z * horizontalLength;
			// 目標が近い時だけ補助し、実際の反射経路とSwitch判定へ同じ方向を渡します。
			rayDirection = AssistReflectedDirection(nearestHit.position, rayDirection, aimAssistTargets_,
				blockingObbs, remainingDistance, horizontalAimDirection_);
		}
		rayOrigin = {
			nearestHit.position.x + rayDirection.x * kSurfaceOffset,
			nearestHit.position.y + rayDirection.y * kSurfaceOffset,
			nearestHit.position.z + rayDirection.z * kSurfaceOffset,
		};
		remainingDistance -= kSurfaceOffset;
	}
	RecordTargetSurfaceImpacts();
}

// 遮られない球への接触は経路確定後に記録し、反射経路自体は変えません。
void Laser::RecordTargetSurfaceImpacts()
{
	// Switchなど光を受ける球は光を遮らないため、同じ線分で表面への接触だけを別に記録します。
	for (LaserSegment& segment : segments_) {
		if (!segment.isReflected) { continue; }
		float best = segment.hasSurfaceImpact ? Length(Subtract(segment.surfaceImpactPosition, segment.start)) : (std::numeric_limits<float>::max)();
		for (const Sphere& target : aimAssistTargets_) {
			const auto hit = Collision::SegmentSphere(segment.start, segment.end, target, 0.0f);
			if (!hit.isHit) { continue; }
			const Vector3 point = Lerp(segment.start, segment.end, hit.t);
			const float distance = Length(Subtract(point, segment.start));
			if (distance >= best) { continue; }
			best = distance;
			segment.hasSurfaceImpact = true;
			segment.surfaceImpactPosition = point;
			segment.surfaceImpactNormal = Normalize(Subtract(point, target.center));
		}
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
		segment.stoppedBySurface = true;
		segment.mirrorIndex = 0;
		segment.touchedMirror = false;
		segment.impactMirrorSlot = -1;
		// 後から遮蔽された時は、遮蔽物の奥にあった照射跡も破棄します。
		segment.hasSurfaceImpact = false;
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
