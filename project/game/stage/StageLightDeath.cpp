#include "StageLightDeath.h"

#include "Player.h"
#include "StageLightWarning.h"
#include <algorithm>

// 死亡回数からGame Overの判定に使う残りHPを求めます。
int StageLightDeath::GetRemainingHp() const
{
	return std::clamp(kMaximumHp - deathCount_, 0, kMaximumHp);
}

// 上昇中は接触前の数字を保ち、三回目もScene切替まで1を表示します。
int StageLightDeath::GetDisplayedHp() const
{
	return std::clamp(GetRemainingHp() + (isPlaying_ ? 1 : 0), 1, kMaximumHp);
}

// 別Stageの死亡回数や途中の透明化を、新しいStageへ引き継がないようにします。
void StageLightDeath::Reset()
{
	deathCount_ = 0;
	isPlaying_ = false;
	elapsedTime_ = 0.0f;
	startPosition_ = {};
}

// 接触した位置と回数を確定してから、予兆とPlayerの状態を消失演出へ渡します。
void StageLightDeath::Begin(Player& player, StageLightWarning& warning)
{
	if (isPlaying_) {
		return;
	}
	++deathCount_;
	isPlaying_ = true;
	elapsedTime_ = 0.0f;
	startPosition_ = player.GetPosition();
	warning.BeginDeath();
	player.SetMirrorGuardMode(false);
}

// 床や壁を通り抜けて落下した場合も、通常と同じHP・復帰処理へ渡します。
bool StageLightDeath::BeginIfFallen(Player& player, StageLightWarning& warning)
{
	constexpr float kFallDeathY = -10.0f;
	if (isPlaying_ || player.GetPosition().y > kFallDeathY) { return false; }
	Begin(player, warning);
	return true;
}

// 従来と同じ一秒の間に上昇・透明化・反射光を更新し、復帰判断はStageへ返します。
bool StageLightDeath::Update(Player& player, StageLightWarning& warning, float deltaTime)
{
	if (!isPlaying_) {
		return false;
	}
	constexpr float kDeathDuration = 1.0f;
	constexpr float kFadeDuration = 0.4f;
	constexpr float kRiseDuration = 0.55f;
	constexpr float kDeathRiseHeight = 4.0f;
	elapsedTime_ = (std::min)(elapsedTime_ + deltaTime, kDeathDuration);
	const float progress = elapsedTime_ / kDeathDuration;
	const float riseProgress = (std::min)(elapsedTime_ / kRiseDuration, 1.0f);
	const float fadeProgress = (std::min)(elapsedTime_ / kFadeDuration, 1.0f);
	player.SetPosition({
		startPosition_.x,
		startPosition_.y + kDeathRiseHeight * riseProgress,
		startPosition_.z,
	});
	player.SetVisualOpacity(1.0f - fadeProgress);
	// 透明化と同時に鏡面反射を強め、青白い光は消え切る前だけ最大になります。
	player.SetVisualSpecularGlow(
		1.0f + 10.0f * fadeProgress,
		12.0f * fadeProgress * (1.0f - fadeProgress));
	warning.UpdateDeath(player, fadeProgress);
	return progress >= 1.0f;
}

// StageがPlayerとCameraを復帰させた後だけ、次の接触を受けられるようにします。
void StageLightDeath::CompleteRespawn()
{
	isPlaying_ = false;
}

// 消失開始時の影を残し、Playerが透明になる途中で床影も自然に消します。
float StageLightDeath::GetShadowVisibility() const
{
	return isPlaying_ ? 1.0f - std::clamp(elapsedTime_ / 0.30f, 0.0f, 1.0f) : 1.0f;
}
