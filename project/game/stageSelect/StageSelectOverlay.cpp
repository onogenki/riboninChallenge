#include "StageSelectOverlay.h"

#include "DirectXCommon.h"
#include "RuleOverlayLayout.h"
#include "Sprite.h"
#include "SpriteCommon.h"
#include "TextureManager.h"
#include <algorithm>
#include <utility>

namespace
{
	constexpr const char* kBackToTitleTexture = "resources/font/backSpaceTitle.png";
	constexpr const char* kStageSelectTexture = "resources/font/stageSelect.png";
	constexpr const char* kSpaceTexture = "resources/font/SPACE.png";
	constexpr const char* kRuleGuideTexture = "resources/font/p.png";
	constexpr const char* kRuleTexture = "resources/font/rule.png";
	constexpr const char* kWhiteTexture = "resources/debug/white.png";
	constexpr float kScreenMargin = 24.0f;
}

// 前方宣言したSpriteを、この実装ファイルで安全に生成します。
StageSelectOverlay::StageSelectOverlay() = default;

// 所有するSpriteを、完全な型を知る場所で解放します。
StageSelectOverlay::~StageSelectOverlay() = default;

// 戻る案内と見出しを読み、両方できた時だけSceneへ渡します。
bool StageSelectOverlay::Initialize(Engine::SpriteCommon* spriteCommon, Engine::DirectXCommon* directXCommon)
{
	sprites_.clear();
	if (!spriteCommon || !directXCommon || !spriteCommon->Initialize(directXCommon)) {
		return false;
	}
	Engine::TextureManager* textureManager = Engine::TextureManager::GetInstance();
	if (!textureManager->LoadTexture(kBackToTitleTexture) ||
		!textureManager->LoadTexture(kStageSelectTexture) ||
		!textureManager->LoadTexture(kSpaceTexture) ||
		!textureManager->LoadTexture(kRuleGuideTexture) ||
		!textureManager->LoadTexture(kRuleTexture) ||
		!textureManager->LoadTexture(kWhiteTexture)) {
		return false;
	}

	auto backSprite = std::make_unique<Engine::Sprite>();
	if (!backSprite->Initialize(spriteCommon, kBackToTitleTexture)) {
		return false;
	}
	backSprite->SetTextureLeftTop({ 467.0f, 848.0f });
	backSprite->SetTextureSize({ 1189.0f, 419.0f });

	auto stageSelectSprite = std::make_unique<Engine::Sprite>();
	if (!stageSelectSprite->Initialize(spriteCommon, kStageSelectTexture)) {
		return false;
	}
	stageSelectSprite->SetTextureLeftTop({ 17.0f, 973.0f });
	stageSelectSprite->SetTextureSize({ 1955.0f, 271.0f });

	// Stage1へ進む操作を、タイトルと同じ画像で案内します。
	auto spaceSprite = std::make_unique<Engine::Sprite>();
	if (!spaceSprite->Initialize(spriteCommon, kSpaceTexture)) {
		return false;
	}
	spaceSprite->SetAnchorPoint({ 0.5f, 0.5f });

	sprites_.push_back(std::move(backSprite));
	sprites_.push_back(std::move(stageSelectSprite));
	sprites_.push_back(std::move(spaceSprite));
	// P案内の後にルールの白い背景と画像を登録し、操作方法を最前面に重ねます。
	for (const char* texture : { kWhiteTexture, kRuleGuideTexture, kWhiteTexture, kRuleTexture }) {
		auto sprite = std::make_unique<Engine::Sprite>();
		if (!sprite->Initialize(spriteCommon, texture)) { return false; }
		sprites_.push_back(std::move(sprite));
	}
	sprites_[4]->SetTextureLeftTop({ 108.0f, 366.0f });
	sprites_[4]->SetTextureSize({ 555.0f, 91.0f });
	ruleVisible_ = false;
	Update(static_cast<float>(directXCommon->GetClientWidth()),
		static_cast<float>(directXCommon->GetClientHeight()));
	return true;
}

// 切り抜き後の縦横比を保ち、中央の見出しを左上の案内と同じ高さに置きます。
void StageSelectOverlay::Update(float clientWidth, float clientHeight)
{
	if (sprites_.size() != 7 || clientWidth <= 0.0f || clientHeight <= 0.0f) {
		return;
	}

	Engine::Sprite* backSprite = sprites_[0].get();
	const Vector2& backTextureSize = backSprite->GetTextureSize();
	const float backWidth = (std::min)(
		clientWidth * 0.30f,
		clientHeight * 0.13f * backTextureSize.x / backTextureSize.y);
	const float backHeight = backWidth * backTextureSize.y / backTextureSize.x;
	backSprite->SetPosition({ kScreenMargin, kScreenMargin });
	backSprite->SetSize({ backWidth, backHeight });
	backSprite->Update();

	Engine::Sprite* stageSelectSprite = sprites_[1].get();
	const Vector2& stageSelectTextureSize = stageSelectSprite->GetTextureSize();
	const float stageSelectWidth = backHeight * stageSelectTextureSize.x / stageSelectTextureSize.y;
	stageSelectSprite->SetPosition({ (clientWidth - stageSelectWidth) * 0.5f, kScreenMargin });
	stageSelectSprite->SetSize({ stageSelectWidth, backHeight });
	stageSelectSprite->Update();

	// 透明余白を含めた正方形のまま、画面下中央にSpaceを表示します。
	Engine::Sprite* spaceSprite = sprites_[2].get();
	const float spaceSide = (std::min)(clientWidth, clientHeight) * 0.45f;
	spaceSprite->SetSize({ spaceSide, spaceSide });
	spaceSprite->SetPosition({ clientWidth * 0.5f, clientHeight * 0.86f });
	spaceSprite->Update();

	// P案内は右上、ルールは縦横比を保って中央へ重ねます。
	const auto layout = RuleOverlayLayout::Calculate(clientWidth, clientHeight, kScreenMargin);
	sprites_[3]->SetPosition({ layout.guidePosition.x - 8.0f, layout.guidePosition.y - 5.0f });
	sprites_[3]->SetSize({ layout.guideSize.x + 16.0f, layout.guideSize.y + 10.0f });
	sprites_[3]->SetColor({ 1.0f, 1.0f, 1.0f, 0.85f });
	sprites_[4]->SetPosition(layout.guidePosition);
	sprites_[4]->SetSize(layout.guideSize);
	for (size_t index = 5; index < 7; ++index) {
		sprites_[index]->SetPosition(layout.rulePosition);
		sprites_[index]->SetSize(layout.ruleSize);
		sprites_[index]->SetColor({ 1.0f, 1.0f, 1.0f, ruleVisible_ ? 1.0f : 0.0f });
	}
	for (size_t index = 3; index < 7; ++index) { sprites_[index]->Update(); }

}

// Pキーで表示状態を切り替え、Sceneの操作と表示を同じフレームにそろえます。
void StageSelectOverlay::ToggleRule()
{
	ruleVisible_ = !ruleVisible_;
	if (sprites_.size() != 7) { return; }
	for (size_t index = 5; index < 7; ++index) {
		sprites_[index]->SetColor({ 1.0f, 1.0f, 1.0f, ruleVisible_ ? 1.0f : 0.0f });
		sprites_[index]->Update();
	}
}

// Sceneの切替後に、案内SpriteのGPU資源を通常の所有関係で解放します。
void StageSelectOverlay::Finalize()
{
	sprites_.clear();
}

// SceneRenderPipelineが案内を順に重ねられるよう、読み取り用一覧を返します。
const std::vector<std::unique_ptr<Engine::Sprite>>& StageSelectOverlay::GetSprites() const
{
	return sprites_;
}
