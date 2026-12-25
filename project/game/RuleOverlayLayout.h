#pragma once

#include "Vector2.h"
#include <algorithm>

// ルール案内の共通配置だけを計算し、Spriteの所有と描画順は各画面に残します。
namespace RuleOverlayLayout
{
	struct Layout
	{
		Vector2 guidePosition;
		Vector2 guideSize;
		Vector2 rulePosition;
		Vector2 ruleSize;
	};

	// 同じ画像の縦横比と画面余白を両画面でそろえます。
	inline Layout Calculate(float clientWidth, float clientHeight, float margin)
	{
		const float guideWidth = clientWidth * 0.16f;
		const float guideHeight = guideWidth * 91.0f / 555.0f;
		const float ruleWidth = (std::min)(clientWidth * 0.90f, clientHeight * 0.90f * 1280.0f / 720.0f);
		const float ruleHeight = ruleWidth * 720.0f / 1280.0f;
		return {
			{ clientWidth - margin - guideWidth, margin },
			{ guideWidth, guideHeight },
			{ (clientWidth - ruleWidth) * 0.5f, (clientHeight - ruleHeight) * 0.5f },
			{ ruleWidth, ruleHeight }
		};
	}
}
