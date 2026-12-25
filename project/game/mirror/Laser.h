#pragma once

#include "Mirror.h"
#include "Vector3.h"
#include <algorithm>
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
	// 反射後に実際の表面へ届いた位置だけ、照射跡の記録へ渡します。
	bool isReflected = false;
	// 横向き携帯鏡から反射された光の着地点を識別します。
	bool horizontalReflection = false;
	// 所持中の鏡から反射した区間だけ、床の方向案内を出します。
	bool heldMirrorReflection = false;
	// 床や壁で光が遮られた終点を、描画の接触演出へ渡します。
	bool stoppedBySurface = false;
	bool hasSurfaceImpact = false;
	Vector3 surfaceImpactPosition{};
	Vector3 surfaceImpactNormal{};
	// 反射しない鏡面の停止点は、反射済みの光でも強い火花にしません。
	bool HasBrightEndEffect() const { return touchedMirror ? hitMirror : isReflected; }
};

// 反射光が触れた表面に残す描画専用の履歴です。
struct LaserSurfaceTrail
{
	Vector3 position{};
	Vector3 normal{};
	float age = 0.0f;
	bool strong = false;
	// 横鏡の色は最初の0.3秒を保ち、その後1.2秒まで滑らかに消します。
	float GetOpacity() const {
		const float fade = strong ? std::clamp((1.2f - age) / 0.9f, 0.0f, 1.0f) :
			std::clamp(1.0f - age / 1.2f, 0.0f, 1.0f);
		return fade * fade * (3.0f - 2.0f * fade);
	}
};

// 複数の鏡へ順番に当て、反射後の経路を計算するクラスです。
class Laser
{
public:
	void SetOrigin(const Vector3& origin) { origin_ = origin; }
	void SetDirection(const Vector3& direction) { direction_ = MyMath::Normalize(direction); }
	void SetMaxDistance(float distance) { maxDistance_ = distance; }
	// 光源の元の長さは変えず、反射後だけ別の飛距離を使います。
	void SetReflectedMaxDistance(float distance) { reflectedMaxDistance_ = distance; }
	void SetMaxReflectionCount(size_t count) { maxReflectionCount_ = count; }
	// 指定した鏡の反射方向を設定し、従来の一枚用APIとして先の設定を置き換えます。
	void SetHorizontalMirrorAim(const Mirror* mirror, const Vector3& direction);
	// 複数の置き鏡も、それぞれ置く時の方向へ反射を補助します。
	void AddHorizontalMirrorAim(const Mirror* mirror, const Vector3& direction);
	// 横鏡からの反射だけを近くの対象へ補助し、敵なども同じ球の一覧で指定できます。
	void SetAimAssistTargets(const std::vector<MyMath::Sphere>& targets) { aimAssistTargets_ = targets; }
	// 障害物の後ろや範囲外は選ばず、近い光だけを控えめに対象へ寄せます。
	static Vector3 AssistReflectedDirection(const Vector3& origin, const Vector3& direction,
		const std::vector<MyMath::Sphere>& targets, const std::vector<MyMath::OBB>& blockingObbs,
		float maxDistance, const Vector3& safeForward);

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
	// 計算済みの反射光について、球の接触位置を描画用に記録します。
	void RecordTargetSurfaceImpacts();

	Vector3 origin_{ 0.0f, 0.0f, 0.0f };
	Vector3 direction_{ 0.0f, 0.0f, 1.0f };
	float maxDistance_ = 50.0f;
	float reflectedMaxDistance_ = 0.0f;
	size_t maxReflectionCount_ = 8;
	struct HorizontalMirrorAim { const Mirror* mirror = nullptr; Vector3 direction{}; };
	std::vector<HorizontalMirrorAim> horizontalMirrorAims_;
	std::vector<MyMath::Sphere> aimAssistTargets_;
	std::vector<LaserSegment> segments_;
};
