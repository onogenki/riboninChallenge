#pragma once

#include "Laser.h"
#include "Matrix4x4.h"
#include "Vector4.h"
#include <cstddef>
#include <cstdint>
#include <d3d12.h>
#include <vector>
#include <wrl.h>

namespace Engine { class Camera; }
namespace Engine { class DirectXCommon; }

// Laserが計算した線分を、ゲーム本体の3D空間へ描画します。
class LaserRenderer
{
public:
	bool Initialize(Engine::DirectXCommon* dxCommon, size_t maximumSegmentCount = 32);
	void Draw(const std::vector<LaserSegment>& segments, const Engine::Camera& camera);
	// 反射区間を床へ投影し、可視範囲と距離を示す点線を描きます。
	void DrawFloorGuide(const std::vector<LaserSegment>& segments, const std::vector<MyMath::OBB>& groundObbs, const Engine::Camera& camera);
	// 床上へ投影できた区間だけを返し、床外や床下には案内を作りません。
	static bool ProjectBeamToFloor(const LaserSegment& segment, const MyMath::OBB& floor, Vector3& start, Vector3& end);
	// 記録した照射位置へ、光の色を保った淡い表面の跡を描きます。
	void DrawSurfaceTrails(const std::vector<LaserSurfaceTrail>& trails, const Engine::Camera& camera);
	// 接触点と空中の終点を同じ描画処理で示し、他の攻撃にも再利用できます。
	void DrawEndEffects(const std::vector<LaserSegment>& segments, const Engine::Camera& camera);
	// 光が近い位置と実際の接触点を鏡の見える面に描き、反射や当たり判定は変更しません。
	void DrawMirrorImpacts(const std::vector<LaserSegment>& segments, const Mirror& mirror,
		const Vector3& playerPosition, int mirrorSlot, const Engine::Camera& camera);
	// 3D空間における光線の幅を設定する。
	void SetBeamWidth(float width) { beamWidth_ = width; }
	// 発射方向を見分ける必要がある光だけ、先端の描画幅を変えます。
	void SetEndWidthRatio(float ratio) { endWidthRatio_ = ratio; }
	// 危険Lightの発射元だけに光の核を表示します。
	void SetSourceMarkerEnabled(bool enabled) { sourceMarkerEnabled_ = enabled; }
	// 発射元モデルのサイズに合わせて、周囲の光も広さを変えます。
	void SetSourceMarkerScale(float scale) { sourceMarkerScale_ = scale; }
	// 発射元の電撃をLightと同じ時間で変化させます。
	void SetSourceMarkerTime(float time) { sourceMarkerTime_ = time; }
	// 背景と区別しやすい色へ、Laser全体の描画色を設定する。
	void SetColor(const Vector4& color) { color_ = color; }
	// Playerの残光だけを柔らかい面として描き、通常のLaserは従来の二枚の板を保ちます。
	void SetSoftGlowMode(bool enabled) { softGlowMode_ = enabled; }

private:
	// DirectXCommonの二枚のSwapChainと、鏡・通常画面の二回描画に対応します。
	static constexpr size_t kFrameSlotCount = 2;
	static constexpr size_t kInitialDrawSlotsPerFrame = 2;
	struct Vertex
	{
		Vector4 position;
		// 光の帯の左右端を0と1で渡し、PixelShaderで中心と縁の透明度を変えます。
		float texcoordX = 0.0f;
		float texcoordY = 0.0f;
	};

	struct ConstantData
	{
		Matrix4x4 viewProjection;
		Vector4 color;
		float softGlowMode = 0.0f;
		float sourceMarkerTime = 0.0f;
	};
	// 一回のDraw専用のUpload領域です。鏡と通常画面が同じ値を上書きしないようにします。
	struct DrawResources
	{
		Microsoft::WRL::ComPtr<ID3D12Resource> vertexResource;
		Microsoft::WRL::ComPtr<ID3D12Resource> constantResource;
		Vertex* mappedVertices = nullptr;
		ConstantData* mappedConstantData = nullptr;
		D3D12_VERTEX_BUFFER_VIEW vertexBufferView{};
	};
	// 同じSwapChain枠のFenceが終わるまで、前のフレームの描画データを保持します。
	struct FrameResources
	{
		uint64_t serial = 0;
		size_t nextDraw = 0;
		std::vector<DrawResources> draws;
	};

	bool CreateDrawResources(DrawResources& resources);
	bool CreateRootSignature();
	bool CreateGraphicsPipeline();

	Engine::DirectXCommon* dxCommon_ = nullptr;
	size_t maximumSegmentCount_ = 32;
	Microsoft::WRL::ComPtr<ID3D12RootSignature> rootSignature_;
	Microsoft::WRL::ComPtr<ID3D12PipelineState> graphicsPipelineState_;
	Microsoft::WRL::ComPtr<ID3D12PipelineState> slowDarkPipelineState_;
	FrameResources frameResources_[kFrameSlotCount]{};
	Vector4 color_{ 1.0f, 0.05f, 0.02f, 1.0f };
	float beamWidth_ = 0.12f;
	float endWidthRatio_ = 1.0f;
	bool softGlowMode_ = false;
	bool sourceMarkerEnabled_ = false;
	float sourceMarkerScale_ = 1.0f;
	float sourceMarkerTime_ = 0.0f;
};
