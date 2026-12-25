#pragma once

#include <memory>
#include <vector>
#include "Vector3.h"

class CarryableMirror;
namespace Engine { class Camera; }
namespace Engine { class DirectXCommon; }
namespace Engine { class Sprite; }
namespace Engine { class SpriteCommon; }

// Stage1のHP、Tab・Pause案内、拾える鏡のE案内を所有します。
class StagePauseOverlay
{
public:
	StagePauseOverlay();
	~StagePauseOverlay();

	// HPと案内に必要なSpriteと画像がそろった時だけ、表示を使えるようにします。
	bool Initialize(Engine::SpriteCommon* spriteCommon, Engine::DirectXCommon* directXCommon);
	// Tabを受け付ける時だけ案内を右上へ表示します。
	void Update(float clientWidth, float clientHeight, float deltaTime, bool hintEnabled);
	// Playerの移動中は案内を消し、停止後は再表示を待ちます。Tab入力は変えません。
	void DismissTabHint();
	// W・Sで選んだ項目を描画時に強調します。
	void SetPauseSelection(int selection);
	// ポーズ中のP案内とルール画像を管理します。
	void ToggleRule() { ruleVisible_ = !ruleVisible_; }
	void HideRule() { ruleVisible_ = false; }
	bool IsRuleVisible() const { return ruleVisible_; }
	const std::vector<std::unique_ptr<Engine::Sprite>>& GetRuleGuideSprites() const { return ruleGuideSprites_; }
	const std::vector<std::unique_ptr<Engine::Sprite>>& GetRuleSprites() const { return ruleSprites_; }
	// 中間ポイント到達の有無に応じて、やり直し案内を切り替えます。
	bool SetCheckpointReached(bool reached);
	// 生存数に対応する数字へ切り替え、画像が使えない時は失敗を返します。
	bool SetRemainingHp(int remainingHp);
	// 拾える鏡の上にE案内を置き、拾えない時は描画を止めます。
	void UpdatePickupPrompt(
		const Engine::Camera* camera,
		const CarryableMirror* mirror,
		const Vector3& playerPosition,
		bool enabled,
		float clientWidth,
		float clientHeight);
	// 注目している光の位置を画面へ投影し、目印を更新します。
	void UpdateFocusMarker(const Engine::Camera* camera, const Vector3& position, bool enabled, float width, float height);
	const std::vector<std::unique_ptr<Engine::Sprite>>& GetFocusSprites() const { return focusSprites_; }
	bool IsFocusMarkerVisible() const { return isFocusMarkerVisible_; }
	// Scene終了時に、HPと案内のSpriteを解放します。
	void Finalize();
	// 待機時に薄くなるTab案内を描画側へ貸します。
	const std::vector<std::unique_ptr<Engine::Sprite>>& GetTabSprites() const;
	// 左上のPlayerアイコンと現在のHP数字を描画側へ貸します。
	const std::vector<std::unique_ptr<Engine::Sprite>>& GetHpSprites() const;
	// Pause中だけ上から重ねる二枚の案内を貸します。
	const std::vector<std::unique_ptr<Engine::Sprite>>& GetPauseSprites() const;
	// 拾える時だけ、鏡の位置に追従するE案内を描画側へ貸します。
	const std::vector<std::unique_ptr<Engine::Sprite>>& GetPickupSprites() const;
	bool IsPickupPromptVisible() const { return isPickupPromptVisible_; }
	// ワープ失敗時に短い禁止案内を開始します。
	void ShowNoWarpPrompt();
	// Camera更新後、禁止案内をPlayerの頭上へ投影します。
	void UpdateNoWarpPrompt(const Engine::Camera* camera, const Vector3& playerHead,
		bool enabled, float clientWidth, float clientHeight);
	bool IsNoWarpPromptVisible() const { return isNoWarpPromptVisible_; }
	const std::vector<std::unique_ptr<Engine::Sprite>>& GetNoWarpSprites() const { return noWarpSprites_; }

private:
	std::vector<std::unique_ptr<Engine::Sprite>> tabSprites_;
	std::vector<std::unique_ptr<Engine::Sprite>> hpSprites_;
	std::vector<std::unique_ptr<Engine::Sprite>> pauseSprites_;
	std::vector<std::unique_ptr<Engine::Sprite>> ruleGuideSprites_;
	std::vector<std::unique_ptr<Engine::Sprite>> ruleSprites_;
	bool ruleVisible_ = false;
	std::vector<std::unique_ptr<Engine::Sprite>> pickupSprites_;
	std::vector<std::unique_ptr<Engine::Sprite>> focusSprites_;
	bool isFocusMarkerVisible_ = false;
	std::vector<std::unique_ptr<Engine::Sprite>> noWarpSprites_;
	bool isPickupPromptVisible_ = false;
	bool isNoWarpPromptVisible_ = false;
	float noWarpRemaining_ = 0.0f;
	int shownHp_ = -1;
	int pauseSelection_ = 0;
	bool shownCheckpointReached_ = false;
	bool tabHintDismissed_ = false;
	float tabHintElapsed_ = 0.0f;
	// 最後の移動から、Pauseを受け付ける状態で停止していた時間です。
	float tabHintIdleSeconds_ = 0.0f;
};
