#include "StagePauseOverlay.h"

#include "Camera.h"
#include "CarryableMirror.h"
#include "DirectXCommon.h"
#include "RuleOverlayLayout.h"
#include "Sprite.h"
#include "SpriteCommon.h"
#include "TextureManager.h"
#include <algorithm>
#include <cmath>
#include <utility>

namespace
{
	constexpr const char* kTabTexture = "resources/font/tab.png";
	constexpr const char* kPauseTexture = "resources/font/pause.png";
	constexpr const char* kRuleGuideTexture = "resources/font/p.png";
	constexpr const char* kRuleTexture = "resources/font/rule.png";
	constexpr const char* kWhiteTexture = "resources/debug/white.png";
	constexpr const char* kPauseOptionTextures[] = {
		"resources/font/resume.png",
		"resources/font/RetryStart.png",
		"resources/font/ReturnStageSelect.png",
	};
	constexpr const char* kCheckpointRetryTexture = "resources/font/RetryChuukan.png";
	constexpr const char* kPauseGuideTexture = "resources/font/pauseSelect.png";
	constexpr const char* kFocusTexture = "resources/debug/circle.png";
	constexpr const char* kPickupTexture = "resources/font/E.png";
	constexpr const char* kNoWarpTexture = "resources/font/NoE.png";
	constexpr const char* kHpIconTexture = "resources/UI/riboninHP.png";
	constexpr const char* kHpNumberTextures[] = {
		"resources/Number/playerHP1.png",
		"resources/Number/playerHP2.png",
		"resources/Number/playerHP3.png",
	};
	constexpr float kScreenMargin = 24.0f;
	constexpr float kHintMaximumAlpha = 0.40f;
	constexpr float kHintFadeSeconds = 0.8f;
	// 入力移動が止まってから、再びTab案内を表示するまでの時間です。
	constexpr float kHintIdleDelaySeconds = 3.0f;
}

// 前方宣言したSpriteを、この実装ファイルで安全に生成します。
StagePauseOverlay::StagePauseOverlay() = default;

// 所有するSpriteを、完全な型を知る場所で解放します。
StagePauseOverlay::~StagePauseOverlay() = default;

// 本編開始前にHPと案内の画像を読み、欠けた表示を成功扱いしません。
bool StagePauseOverlay::Initialize(Engine::SpriteCommon* spriteCommon, Engine::DirectXCommon* directXCommon)
{
	Finalize();
	if (!spriteCommon || !directXCommon || !spriteCommon->Initialize(directXCommon)) {
		return false;
	}
	Engine::TextureManager* textureManager = Engine::TextureManager::GetInstance();
	if (!textureManager->LoadTexture(kTabTexture) ||
		!textureManager->LoadTexture(kPauseTexture) ||
		!textureManager->LoadTexture(kRuleGuideTexture) ||
		!textureManager->LoadTexture(kRuleTexture) ||
		!textureManager->LoadTexture(kWhiteTexture) ||
		!textureManager->LoadTexture(kPauseGuideTexture) ||
		!textureManager->LoadTexture(kCheckpointRetryTexture) ||
		!textureManager->LoadTexture(kFocusTexture) ||
		!textureManager->LoadTexture(kPickupTexture) ||
		!textureManager->LoadTexture(kNoWarpTexture) ||
		!textureManager->LoadTexture(kHpIconTexture)) {
		return false;
	}
	for (const char* texture : kPauseOptionTextures) {
		if (!textureManager->LoadTexture(texture)) { return false; }
	}
	for (const char* texture : kHpNumberTextures) {
		if (!textureManager->LoadTexture(texture)) {
			return false;
		}
	}

	auto tabSprite = std::make_unique<Engine::Sprite>();
	if (!tabSprite->Initialize(spriteCommon, kTabTexture)) {
		return false;
	}
	tabSprite->SetTextureLeftTop({ 157.0f, 834.0f });
	tabSprite->SetTextureSize({ 1669.0f, 390.0f });

	auto pauseSprite = std::make_unique<Engine::Sprite>();
	if (!pauseSprite->Initialize(spriteCommon, kPauseTexture)) {
		return false;
	}
	pauseSprite->SetTextureLeftTop({ 309.0f, 825.0f });
	pauseSprite->SetTextureSize({ 1352.0f, 420.0f });

	std::vector<std::unique_ptr<Engine::Sprite>> optionSprites;
	for (const char* texture : kPauseOptionTextures) {
		auto option = std::make_unique<Engine::Sprite>();
		if (!option->Initialize(spriteCommon, texture)) { return false; }
		optionSprites.push_back(std::move(option));
	}
	// 選択肢画像は透明余白が広いため、文字を切り出して縦横比を保ちます。
	optionSprites[0]->SetTextureLeftTop({ 315.0f, 654.0f });
	optionSprites[0]->SetTextureSize({ 846.0f, 246.0f });
	optionSprites[1]->SetTextureLeftTop({ 339.0f, 477.0f });
	optionSprites[1]->SetTextureSize({ 858.0f, 573.0f });
	optionSprites[2]->SetTextureLeftTop({ 78.0f, 537.0f });
	optionSprites[2]->SetTextureSize({ 1380.0f, 450.0f });
	auto pauseGuide = std::make_unique<Engine::Sprite>();
	if (!pauseGuide->Initialize(spriteCommon, kPauseGuideTexture)) { return false; }
	pauseGuide->SetTextureLeftTop({ 72.0f, 534.0f });
	pauseGuide->SetTextureSize({ 1392.0f, 450.0f });
	// 画像の寸法を変えても古い切り抜き座標で欠けないよう、E.png全体を使います。
	auto focusSprite = std::make_unique<Engine::Sprite>();
	if (!focusSprite->Initialize(spriteCommon, kFocusTexture)) { return false; }
	focusSprite->SetAnchorPoint({ 0.5f, 0.5f });
	focusSprite->SetLuminanceAlpha(true);
	focusSprites_.push_back(std::move(focusSprite));
	auto pickupSprite = std::make_unique<Engine::Sprite>();
	if (!pickupSprite->Initialize(spriteCommon, kPickupTexture)) {
		return false;
	}
	pickupSprite->SetAnchorPoint({ 0.5f, 0.75f });
	auto noWarpSprite = std::make_unique<Engine::Sprite>();
	if (!noWarpSprite->Initialize(spriteCommon, kNoWarpTexture)) {
		return false;
	}
	noWarpSprite->SetAnchorPoint({ 0.5f, 0.75f });

	// 数字画像は周囲の透明部分が広いため、共通の範囲を切り出してアイコンの右に並べます。
	auto hpIcon = std::make_unique<Engine::Sprite>();
	auto hpNumber = std::make_unique<Engine::Sprite>();
	if (!hpIcon->Initialize(spriteCommon, kHpIconTexture) ||
		!hpNumber->Initialize(spriteCommon, kHpNumberTextures[2])) {
		return false;
	}

	tabSprites_.push_back(std::move(tabSprite));
	pauseSprites_.push_back(std::move(pauseSprite));
	for (auto& option : optionSprites) { pauseSprites_.push_back(std::move(option)); }
	pauseSprites_.push_back(std::move(pauseGuide));
	// 黒い画像をゲーム背景でも読めるよう、案内とルールにそれぞれ白い下地を用意します。
	for (const char* texture : { kWhiteTexture, kRuleGuideTexture }) {
		auto sprite = std::make_unique<Engine::Sprite>();
		if (!sprite->Initialize(spriteCommon, texture)) { return false; }
		ruleGuideSprites_.push_back(std::move(sprite));
	}
	ruleGuideSprites_[1]->SetTextureLeftTop({ 108.0f, 366.0f });
	ruleGuideSprites_[1]->SetTextureSize({ 555.0f, 91.0f });
	for (const char* texture : { kWhiteTexture, kRuleTexture }) {
		auto sprite = std::make_unique<Engine::Sprite>();
		if (!sprite->Initialize(spriteCommon, texture)) { return false; }
		ruleSprites_.push_back(std::move(sprite));
	}
	pickupSprites_.push_back(std::move(pickupSprite));
	noWarpSprites_.push_back(std::move(noWarpSprite));
	hpSprites_.push_back(std::move(hpIcon));
	hpSprites_.push_back(std::move(hpNumber));
	if (!SetRemainingHp(3)) {
		return false;
	}
	Update(static_cast<float>(directXCommon->GetClientWidth()),
		static_cast<float>(directXCommon->GetClientHeight()), 0.0f, false);
	return true;
}

// Camera更新後に鏡または開始位置を画面へ投影し、E案内を一枚だけ表示します。
void StagePauseOverlay::UpdatePickupPrompt(
	const Engine::Camera* camera,
	const CarryableMirror* mirror,
	const Vector3& playerPosition,
	bool enabled,
	float clientWidth,
	float clientHeight)
{
	isPickupPromptVisible_ = false;
	if (!enabled || !camera || !mirror || pickupSprites_.size() != 1 ||
		clientWidth <= 0.0f || clientHeight <= 0.0f) {
		return;
	}

	// 拾える鏡を優先し、それ以外は離れて置かれた鏡の呼び戻し先を案内します。
	const bool canPickUp = mirror->CanBePickedUp(playerPosition);
	if (!canPickUp && !mirror->IsAwayFromStart()) {
		return;
	}
	const Vector3 center = canPickUp ? mirror->GetMirror().GetCenter() : mirror->GetStartSurfaceCenter();
	const Vector3 promptPosition{
		center.x,
		center.y + mirror->GetMirror().GetHeight() * 0.5f + 0.45f,
		center.z,
	};
	const Matrix4x4& viewProjection = camera->GetViewProjectionMatrix();
	const float clipX = promptPosition.x * viewProjection.m[0][0] +
		promptPosition.y * viewProjection.m[1][0] + promptPosition.z * viewProjection.m[2][0] + viewProjection.m[3][0];
	const float clipY = promptPosition.x * viewProjection.m[0][1] +
		promptPosition.y * viewProjection.m[1][1] + promptPosition.z * viewProjection.m[2][1] + viewProjection.m[3][1];
	const float clipZ = promptPosition.x * viewProjection.m[0][2] +
		promptPosition.y * viewProjection.m[1][2] + promptPosition.z * viewProjection.m[2][2] + viewProjection.m[3][2];
	const float clipW = promptPosition.x * viewProjection.m[0][3] +
		promptPosition.y * viewProjection.m[1][3] + promptPosition.z * viewProjection.m[2][3] + viewProjection.m[3][3];
	if (!std::isfinite(clipX) || !std::isfinite(clipY) || !std::isfinite(clipZ) ||
		!std::isfinite(clipW) || clipW <= 0.0f || clipZ < 0.0f || clipZ > clipW) {
		return;
	}
	const float screenX = (clipX / clipW + 1.0f) * 0.5f * clientWidth;
	const float screenY = (1.0f - clipY / clipW) * 0.5f * clientHeight;
	if (!std::isfinite(screenX) || !std::isfinite(screenY) ||
		screenX < 0.0f || screenX > clientWidth || screenY < 0.0f || screenY > clientHeight) {
		return;
	}

	Engine::Sprite* sprite = pickupSprites_[0].get();
	// 透明余白を含む画像全体の比率を保ち、E案内を鏡の上へ配置します。
	const float iconHeight = (std::min)(clientHeight * 0.16f, clientWidth * 0.15f);
	const Vector2& textureSize = sprite->GetTextureSize();
	sprite->SetPosition({ screenX, screenY });
	sprite->SetSize({ iconHeight * textureSize.x / textureSize.y, iconHeight });
	sprite->Update();
	isPickupPromptVisible_ = true;
}

// 注目点の上を画面へ投影し、見えている範囲だけに目印を置きます。
void StagePauseOverlay::UpdateFocusMarker(const Engine::Camera* camera, const Vector3& position,
	bool enabled, float width, float height)
{
	isFocusMarkerVisible_ = false;
	if (!enabled || !camera || focusSprites_.empty() || width <= 0.0f || height <= 0.0f) { return; }
	const Matrix4x4& m = camera->GetViewProjectionMatrix();
	const auto project = [&](const Vector3& p, Vector2& screen) {
		const float x = p.x*m.m[0][0] + p.y*m.m[1][0] + p.z*m.m[2][0] + m.m[3][0];
		const float y = p.x*m.m[0][1] + p.y*m.m[1][1] + p.z*m.m[2][1] + m.m[3][1];
		const float z = p.x*m.m[0][2] + p.y*m.m[1][2] + p.z*m.m[2][2] + m.m[3][2];
		const float w = p.x*m.m[0][3] + p.y*m.m[1][3] + p.z*m.m[2][3] + m.m[3][3];
		if (!std::isfinite(w) || w <= 0.0f || z < 0.0f || z > w) { return false; }
		screen = { (x / w + 1.0f) * width * 0.5f, (1.0f - y / w) * height * 0.5f };
		return std::isfinite(screen.x) && std::isfinite(screen.y);
	};
	Vector2 sourceScreen{}, markerScreen{};
	if (!project(position, sourceScreen) || sourceScreen.x < 0.0f || sourceScreen.x > width ||
		sourceScreen.y < 0.0f || sourceScreen.y > height ||
		!project({ position.x, position.y + 0.8f, position.z }, markerScreen)) { return; }
	// 光源が画面内にある時、上へずらした目印が端で切れないようにします。
	constexpr float markerSize = 52.0f;
	const float marginX = (std::min)(markerSize * 0.5f, width * 0.5f);
	const float marginY = (std::min)(markerSize * 0.5f, height * 0.5f);
	auto* sprite = focusSprites_[0].get();
	sprite->SetPosition({ std::clamp(markerScreen.x, marginX, width - marginX),
		std::clamp(markerScreen.y, marginY, height - marginY) });
	sprite->SetSize({ markerSize, markerSize });
	sprite->Update();
	isFocusMarkerVisible_ = true;
}
// ワープできない操作を受けた時だけ、短時間の案内を最初から表示します。
void StagePauseOverlay::ShowNoWarpPrompt()
{
	noWarpRemaining_ = 0.9f;
}

// Playerの頭上へ投影し、最初だけ左右に震わせてから静止・消去します。
void StagePauseOverlay::UpdateNoWarpPrompt(const Engine::Camera* camera, const Vector3& playerHead,
	bool enabled, float clientWidth, float clientHeight)
{
	isNoWarpPromptVisible_ = false;
	if (!enabled || !camera || noWarpRemaining_ <= 0.0f || noWarpSprites_.size() != 1 ||
		clientWidth <= 0.0f || clientHeight <= 0.0f) {
		return;
	}
	const Matrix4x4& m = camera->GetViewProjectionMatrix();
	const float x = playerHead.x * m.m[0][0] + playerHead.y * m.m[1][0] + playerHead.z * m.m[2][0] + m.m[3][0];
	const float y = playerHead.x * m.m[0][1] + playerHead.y * m.m[1][1] + playerHead.z * m.m[2][1] + m.m[3][1];
	const float z = playerHead.x * m.m[0][2] + playerHead.y * m.m[1][2] + playerHead.z * m.m[2][2] + m.m[3][2];
	const float w = playerHead.x * m.m[0][3] + playerHead.y * m.m[1][3] + playerHead.z * m.m[2][3] + m.m[3][3];
	if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) || !std::isfinite(w) ||
		w <= 0.0f || z < 0.0f || z > w) {
		return;
	}
	const float elapsed = 0.9f - noWarpRemaining_;
	const float shake = elapsed < 0.45f ? std::sin(elapsed * 55.0f) * 7.0f : 0.0f;
	const float screenX = (x / w + 1.0f) * 0.5f * clientWidth + shake;
	const float screenY = (1.0f - y / w) * 0.5f * clientHeight;
	if (!std::isfinite(screenX) || !std::isfinite(screenY) || screenX < 0.0f || screenX > clientWidth ||
		screenY < 0.0f || screenY > clientHeight) {
		return;
	}
	Engine::Sprite* sprite = noWarpSprites_[0].get();
	const float height = (std::min)(clientHeight * 0.16f, clientWidth * 0.15f);
	const Vector2& size = sprite->GetTextureSize();
	sprite->SetPosition({ screenX, screenY });
	sprite->SetSize({ height * size.x / size.y, height });
	sprite->Update();
	isNoWarpPromptVisible_ = true;
}
// Pauseの受付状態に合わせてTab案内を更新し、停止画面の画像を配置します。
void StagePauseOverlay::Update(float clientWidth, float clientHeight, float deltaTime, bool hintEnabled)
{
	if (tabSprites_.size() != 1 || pauseSprites_.size() != 5 || hpSprites_.size() != 2 ||
		clientWidth <= 0.0f || clientHeight <= 0.0f) {
		return;
	}

	// 操作時だけ開始した禁止案内を時間経過で終了します。
	noWarpRemaining_ = (std::max)(0.0f, noWarpRemaining_ - (std::max)(deltaTime, 0.0f));
	Engine::Sprite* tabSprite = tabSprites_[0].get();
	const Vector2& tabTextureSize = tabSprite->GetTextureSize();
	const float tabWidth = (std::min)(
		clientWidth * 0.26f,
		clientHeight * 0.085f * tabTextureSize.x / tabTextureSize.y);
	const float tabHeight = tabWidth * tabTextureSize.y / tabTextureSize.x;
	// 移動後は操作可能な状態で一定時間停止すると、再び案内を徐々に表示します。
	const float elapsed = (std::max)(deltaTime, 0.0f);
	float fadeDelta = elapsed;
	if (!hintEnabled) {
		tabHintElapsed_ = 0.0f;
		tabHintIdleSeconds_ = 0.0f;
		fadeDelta = 0.0f;
	} else if (tabHintDismissed_) {
		tabHintIdleSeconds_ += elapsed;
		if (tabHintIdleSeconds_ >= kHintIdleDelaySeconds) {
			fadeDelta = tabHintIdleSeconds_ - kHintIdleDelaySeconds;
			tabHintDismissed_ = false;
			tabHintIdleSeconds_ = 0.0f;
		} else {
			fadeDelta = 0.0f;
		}
	}
	if (hintEnabled && !tabHintDismissed_) {
		tabHintElapsed_ = (std::min)(tabHintElapsed_ + fadeDelta, kHintFadeSeconds);
	}
	const float hintAlpha = kHintMaximumAlpha * tabHintElapsed_ / kHintFadeSeconds;
	tabSprite->SetColor({ 1.0f, 1.0f, 1.0f, hintAlpha });
	tabSprite->SetPosition({ (std::max)(0.0f, clientWidth - kScreenMargin - tabWidth), kScreenMargin });
	tabSprite->SetSize({ tabWidth, tabHeight });
	tabSprite->Update();

	// 左上のPlayerアイコンと数字を、画面サイズが変わっても並べて表示します。
	const float iconSize = (std::min)(clientHeight * 0.115f, clientWidth * 0.10f);
	Engine::Sprite* hpIcon = hpSprites_[0].get();
	hpIcon->SetPosition({ kScreenMargin, kScreenMargin });
	hpIcon->SetSize({ iconSize, iconSize });
	hpIcon->Update();
	Engine::Sprite* hpNumber = hpSprites_[1].get();
	const float numberHeight = iconSize * 0.82f;
	const float numberWidth = numberHeight * (300.0f / 710.0f);
	hpNumber->SetPosition({ kScreenMargin + iconSize + iconSize * 0.12f,
		kScreenMargin + (iconSize - numberHeight) * 0.5f });
	hpNumber->SetSize({ numberWidth, numberHeight });
	hpNumber->Update();

	Engine::Sprite* pauseSprite = pauseSprites_[0].get();
	const Vector2& pauseTextureSize = pauseSprite->GetTextureSize();
	const float pauseWidth = (std::min)(
		clientWidth * 0.50f,
		clientHeight * 0.19f * pauseTextureSize.x / pauseTextureSize.y);
	const float pauseHeight = pauseWidth * pauseTextureSize.y / pauseTextureSize.x;
	pauseSprite->SetPosition({ (clientWidth - pauseWidth) * 0.5f, clientHeight * 0.08f });
	pauseSprite->SetSize({ pauseWidth, pauseHeight });
	pauseSprite->Update();

	// 三項目を上から並べ、選択されていない項目だけを暗くします。
	const float optionMaxWidth = clientWidth * 0.34f;
	const float optionMaxHeight = clientHeight * 0.14f;
	for (size_t index = 0; index < 3; ++index) {
		Engine::Sprite* option = pauseSprites_[index + 1].get();
		const Vector2& textureSize = option->GetTextureSize();
		const float width = (std::min)(optionMaxWidth, optionMaxHeight * textureSize.x / textureSize.y);
		const float height = width * textureSize.y / textureSize.x;
		const float centerY = clientHeight * (0.37f + static_cast<float>(index) * 0.19f);
		option->SetPosition({ clientWidth * 0.37f - width * 0.5f, centerY - height * 0.5f });
		option->SetSize({ width, height });
		const bool selected = static_cast<int>(index) == pauseSelection_;
		option->SetColor(selected ? Vector4{ 1.0f, 1.0f, 1.0f, 1.0f } : Vector4{ 0.40f, 0.40f, 0.40f, 1.0f });
		option->Update();
	}
	// W・SとSpaceの操作説明は、選択肢と重ならない画面右中央に置きます。
	Engine::Sprite* guide = pauseSprites_[4].get();
	const Vector2& guideTextureSize = guide->GetTextureSize();
	const float guideWidth = (std::min)(clientWidth * 0.30f, clientHeight * 0.25f * guideTextureSize.x / guideTextureSize.y);
	const float guideHeight = guideWidth * guideTextureSize.y / guideTextureSize.x;
	guide->SetPosition({ clientWidth * 0.79f - guideWidth * 0.5f, (clientHeight - guideHeight) * 0.5f });
	guide->SetSize({ guideWidth, guideHeight });
	guide->Update();

	// P案内は右上、ルールは画面中央に縦横比を保って配置します。
	if (ruleGuideSprites_.size() == 2 && ruleSprites_.size() == 2) {
		const auto layout = RuleOverlayLayout::Calculate(clientWidth, clientHeight, kScreenMargin);
		ruleGuideSprites_[0]->SetPosition({ layout.guidePosition.x - 8.0f, layout.guidePosition.y - 5.0f });
		ruleGuideSprites_[0]->SetSize({ layout.guideSize.x + 16.0f, layout.guideSize.y + 10.0f });
		ruleGuideSprites_[0]->SetColor({ 1.0f, 1.0f, 1.0f, 0.85f });
		ruleGuideSprites_[1]->SetPosition(layout.guidePosition);
		ruleGuideSprites_[1]->SetSize(layout.guideSize);
		for (auto& sprite : ruleSprites_) { sprite->SetPosition(layout.rulePosition); sprite->SetSize(layout.ruleSize); sprite->Update(); }
		ruleSprites_[0]->SetColor({ 1.0f, 1.0f, 1.0f, 1.0f });
		ruleSprites_[0]->Update();
		for (auto& sprite : ruleGuideSprites_) { sprite->Update(); }
	}
}

// 選択を受けた同じフレームで明るさを更新し、操作と表示のずれを防ぎます。
void StagePauseOverlay::SetPauseSelection(int selection)
{
	pauseSelection_ = selection;
	if (pauseSprites_.size() != 5) { return; }
	for (size_t index = 0; index < 3; ++index) {
		const bool selected = static_cast<int>(index) == pauseSelection_;
		pauseSprites_[index + 1]->SetColor(selected ? Vector4{ 1.0f, 1.0f, 1.0f, 1.0f } : Vector4{ 0.40f, 0.40f, 0.40f, 1.0f });
	}
}

// 中間地点の有無に合わせて、同じメニュー項目の画像だけを切り替えます。
bool StagePauseOverlay::SetCheckpointReached(bool reached)
{
	if (pauseSprites_.size() != 5) { return false; }
	if (shownCheckpointReached_ == reached) { return true; }
	Engine::Sprite* retry = pauseSprites_[2].get();
	if (!retry->SetTexture(reached ? kCheckpointRetryTexture : kPauseOptionTextures[1])) { return false; }
	retry->SetTextureLeftTop(reached ? Vector2{ 351.0f, 477.0f } : Vector2{ 339.0f, 477.0f });
	retry->SetTextureSize(reached ? Vector2{ 846.0f, 573.0f } : Vector2{ 858.0f, 573.0f });
	shownCheckpointReached_ = reached;
	return true;
}

// HP画像は先に読み込み、切り替えに失敗した時は表示済みの数字を成功扱いしません。
bool StagePauseOverlay::SetRemainingHp(int remainingHp)
{
	if (hpSprites_.size() != 2 || remainingHp < 1 || remainingHp > 3) {
		return false;
	}
	if (shownHp_ == remainingHp) {
		return true;
	}
	Engine::Sprite* number = hpSprites_[1].get();
	const Vector2 previousSize = number->GetSize();
	if (!number->SetTexture(kHpNumberTextures[remainingHp - 1])) {
		return false;
	}
	number->SetTextureLeftTop({ 600.0f, 410.0f });
	number->SetTextureSize({ 300.0f, 710.0f });
	number->SetSize(previousSize);
	number->Update();
	shownHp_ = remainingHp;
	return true;
}

// 移動したフレームに案内を消して停止時間をやり直し、Tab操作は維持します。
void StagePauseOverlay::DismissTabHint()
{
	tabHintDismissed_ = true;
	tabHintElapsed_ = 0.0f;
	tabHintIdleSeconds_ = 0.0f;
	if (!tabSprites_.empty()) {
		tabSprites_[0]->SetColor({ 1.0f, 1.0f, 1.0f, 0.0f });
		tabSprites_[0]->Update();
	}
}

// GPU完了を待つScene終了時に、常時・停止中・拾う時の案内をまとめて解放します。
void StagePauseOverlay::Finalize()
{
	tabSprites_.clear();
	hpSprites_.clear();
	pauseSprites_.clear();
	ruleGuideSprites_.clear();
	ruleSprites_.clear();
	ruleVisible_ = false;
	pickupSprites_.clear();
	focusSprites_.clear();
	isFocusMarkerVisible_ = false;
	noWarpSprites_.clear();
	noWarpRemaining_ = 0.0f;
	isNoWarpPromptVisible_ = false;
	isPickupPromptVisible_ = false;
	shownHp_ = -1;
	shownCheckpointReached_ = false;
	tabHintDismissed_ = false;
	tabHintElapsed_ = 0.0f;
	tabHintIdleSeconds_ = 0.0f;
}

// 描画側がTabだけを本編中にも重ねられるよう、常時案内を返します。
const std::vector<std::unique_ptr<Engine::Sprite>>& StagePauseOverlay::GetTabSprites() const
{
	return tabSprites_;
}

// HPは一つのラベルと一つの数字だけを同じ順番で描画します。
const std::vector<std::unique_ptr<Engine::Sprite>>& StagePauseOverlay::GetHpSprites() const
{
	return hpSprites_;
}

// Sceneの停止状態だけで描画できるよう、見出し・選択肢・操作説明を返します。
const std::vector<std::unique_ptr<Engine::Sprite>>& StagePauseOverlay::GetPauseSprites() const
{
	return pauseSprites_;
}

// E案内のSpriteは所有したまま、表示が必要なFrameだけ描画側へ貸します。
const std::vector<std::unique_ptr<Engine::Sprite>>& StagePauseOverlay::GetPickupSprites() const
{
	return pickupSprites_;
}
