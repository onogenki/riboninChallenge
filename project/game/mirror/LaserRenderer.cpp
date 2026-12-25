#include "LaserRenderer.h"

#include "Camera.h"
#include "DirectXCommon.h"
#include "MyMath.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

using namespace MyMath;

namespace
{
	// Lightの先端から有限の鏡面までの距離を求め、先端に近い位置を予告します。
	float FindMirrorGap(const LaserSegment& segment, const Vector3& center,
		const Vector3& right, const Vector3& up, float halfWidth, float halfHeight,
		float maximumGap, float& mirrorX, float& mirrorY)
	{
		const Vector3 offset = Subtract(segment.end, center);
		mirrorX = std::clamp(Dot(offset, right), -halfWidth, halfWidth);
		mirrorY = std::clamp(Dot(offset, up), -halfHeight, halfHeight);
		const Vector3 closest = Add(Multiply(mirrorX, right), Multiply(mirrorY, up));
		const float gap = Length(Subtract(offset, closest));
		return (std::min)(gap, maximumGap + 1.0f);
	}
}

bool LaserRenderer::Initialize(Engine::DirectXCommon* dxCommon, size_t maximumSegmentCount)
{
	if (!dxCommon) {
		return false;
	}
	dxCommon_ = dxCommon;
	maximumSegmentCount_ = (std::max)(maximumSegmentCount, size_t{ 1 });
	// 通常画面と鏡画面の二回分を、二つのSwapChain枠へ先に用意します。
	for (FrameResources& frame : frameResources_) {
		frame.draws.resize(kInitialDrawSlotsPerFrame);
		for (DrawResources& resources : frame.draws) {
			if (!CreateDrawResources(resources)) {
				return false;
			}
		}
	}
	return CreateRootSignature() && CreateGraphicsPipeline();
}

// 頂点とCamera定数を一回のDrawだけが書くUpload領域として準備します。
bool LaserRenderer::CreateDrawResources(DrawResources& resources)
{
	resources.vertexResource = dxCommon_->CreateBufferResource(
		// 一本のLightを二枚の板で交差させ、どの方向から見ても円柱に近い太さに見せます。
		sizeof(Vertex) * maximumSegmentCount_ * 18);
	resources.constantResource = dxCommon_->CreateBufferResource(sizeof(ConstantData));
	if (!resources.vertexResource || !resources.constantResource) {
		return false;
	}

	if (FAILED(resources.vertexResource->Map(0, nullptr, reinterpret_cast<void**>(&resources.mappedVertices))) ||
		FAILED(resources.constantResource->Map(0, nullptr, reinterpret_cast<void**>(&resources.mappedConstantData)))) {
		return false;
	}

	resources.vertexBufferView.BufferLocation = resources.vertexResource->GetGPUVirtualAddress();
	resources.vertexBufferView.SizeInBytes = static_cast<UINT>(sizeof(Vertex) * maximumSegmentCount_ * 18);
	resources.vertexBufferView.StrideInBytes = sizeof(Vertex);
	return true;
}

// 鏡と通常画面を別領域へ記録し、GPUが先の描画データを読む前の上書きを防ぎます。
void LaserRenderer::Draw(const std::vector<LaserSegment>& segments, const Engine::Camera& camera)
{
	if (!dxCommon_ || segments.empty()) {
		return;
	}
	const UINT frameIndex = dxCommon_->GetFrameIndex();
	if (frameIndex >= kFrameSlotCount) {
		return;
	}
	FrameResources& frame = frameResources_[frameIndex];
	if (frame.serial != dxCommon_->GetFrameSerial()) {
		frame.serial = dxCommon_->GetFrameSerial();
		frame.nextDraw = 0;
	}
	if (frame.nextDraw == frame.draws.size()) {
		// 将来Passが増えても、同じフレーム内の描画値を上書きしません。
		frame.draws.emplace_back();
		if (!CreateDrawResources(frame.draws.back())) {
			frame.draws.pop_back();
			return;
		}
	}
	DrawResources& resources = frame.draws[frame.nextDraw++];
	if (!resources.mappedVertices || !resources.mappedConstantData) {
		return;
	}

	const size_t drawSegmentCount = (std::min)(segments.size(), maximumSegmentCount_);
	size_t drawVertexCount = 0;
	for (size_t index = 0; index < drawSegmentCount; ++index) {
		const LaserSegment& segment = segments[index];
		const Vector3 beamVector{
			segment.end.x - segment.start.x,
			segment.end.y - segment.start.y,
			segment.end.z - segment.start.z,
		};
		if (Length(beamVector) <= 0.0001f) {
			continue;
		}
		const Vector3 beamDirection = Normalize(beamVector);
		const Vector3 center{
			(segment.start.x + segment.end.x) * 0.5f,
			(segment.start.y + segment.end.y) * 0.5f,
			(segment.start.z + segment.end.z) * 0.5f,
		};
		Vector3 cameraDirection{
			camera.GetTranslate().x - center.x,
			camera.GetTranslate().y - center.y,
			camera.GetTranslate().z - center.z,
		};
		Vector3 side = Cross(beamDirection, cameraDirection);
		if (Length(side) <= 0.0001f) {
			side = Cross(beamDirection, { 0.0f, 1.0f, 0.0f });
		}
		if (Length(side) <= 0.0001f) {
			side = { 1.0f, 0.0f, 0.0f };
		} else {
			side = Normalize(side);
		}
		const float halfWidth = (std::max)(beamWidth_ * segment.widthScale, 0.001f) * 0.5f;
		side = Multiply(halfWidth, side);

		// 反射点では細い幅を引き継ぎ、鏡を光源と見間違えないようにします。
		const float ratio = std::clamp(endWidthRatio_, 0.05f, 1.0f);
		const bool reflected = index > 0 && segments[index - 1].hitMirror &&
			Length(Subtract(segment.start, segments[index - 1].end)) <= 0.02f;
		// 速度が元へ戻るにつれて光線の色も元に戻せるよう、強さを頂点ごとに渡します。
		const float colorStrength = 1.0f - std::clamp(segment.slowVisualAmount, 0.0f, 1.0f);
		auto appendQuad = [&](const Vector3& quadSide) {
			// 始点の幅は保ち、必要な光だけ先端を細くして発射方向を示します。
			const Vector3 startSide = Multiply(reflected ? ratio : 1.0f, quadSide);
			const Vector3 endSide = Multiply(ratio, quadSide);
			const Vector3 startLeft{
				segment.start.x - startSide.x,
				segment.start.y - startSide.y,
				segment.start.z - startSide.z,
			};
			const Vector3 startRight{
				segment.start.x + startSide.x,
				segment.start.y + startSide.y,
				segment.start.z + startSide.z,
			};
			const Vector3 endLeft{
				segment.end.x - endSide.x,
				segment.end.y - endSide.y,
				segment.end.z - endSide.z,
			};
			const Vector3 endRight{
				segment.end.x + endSide.x,
				segment.end.y + endSide.y,
				segment.end.z + endSide.z,
			};
			// 反射後だけ距離を渡し、光が進む方向に沿った流れを表示します。
			const float startV = segment.isReflected ? -0.001f : 0.0f;
			const float endV = segment.isReflected ? -(Length(beamVector) + 0.001f) : 1.0f;
			const Vertex quadVertices[6]{
				{ { startLeft.x, startLeft.y, startLeft.z, colorStrength }, 0.0f, startV },
				{ { startRight.x, startRight.y, startRight.z, colorStrength }, 1.0f, startV },
				{ { endRight.x, endRight.y, endRight.z, colorStrength }, 1.0f, endV },
				{ { startLeft.x, startLeft.y, startLeft.z, colorStrength }, 0.0f, startV },
				{ { endRight.x, endRight.y, endRight.z, colorStrength }, 1.0f, endV },
				{ { endLeft.x, endLeft.y, endLeft.z, colorStrength }, 0.0f, endV },
			};
			for (const Vertex& vertex : quadVertices) {
				resources.mappedVertices[drawVertexCount++] = vertex;
			}
		};
		appendQuad(side);
		// 発射元にカメラを向いた円形のにじみを描き、反射点は発射元として扱いません。
		if (sourceMarkerEnabled_ && !reflected) {
			// 光線中央ではなく発射元からCameraを見ることで、近くでも円が傾かないようにします。
			Vector3 towardCamera = Subtract(camera.GetTranslate(), segment.start);
			if (Length(towardCamera) <= 0.0001f) { towardCamera = { 0.0f, 0.0f, 1.0f }; }
			towardCamera = Normalize(towardCamera);
			Vector3 markerRight = Cross({ 0.0f, 1.0f, 0.0f }, towardCamera);
			if (Length(markerRight) <= 0.0001f) { markerRight = { 1.0f, 0.0f, 0.0f }; }
			markerRight = Multiply(beamWidth_ * 1.35f * sourceMarkerScale_, Normalize(markerRight));
			const Vector3 markerUp = Multiply(beamWidth_ * 1.35f * sourceMarkerScale_, Normalize(Cross(towardCamera, markerRight)));
			const Vector3 bottomLeft = Subtract(Subtract(segment.start, markerRight), markerUp);
			const Vector3 bottomRight = Subtract(Add(segment.start, markerRight), markerUp);
			const Vector3 topLeft = Add(Subtract(segment.start, markerRight), markerUp);
			const Vector3 topRight = Add(Add(segment.start, markerRight), markerUp);
			// texcoordYの2以上は発射元の円形表示としてPixelShaderへ伝えます。
			const Vertex markerVertices[6]{
				{ { bottomLeft.x, bottomLeft.y, bottomLeft.z, 1.0f }, 0.0f, 2.0f },
				{ { bottomRight.x, bottomRight.y, bottomRight.z, 1.0f }, 1.0f, 2.0f },
				{ { topRight.x, topRight.y, topRight.z, 1.0f }, 1.0f, 3.0f },
				{ { bottomLeft.x, bottomLeft.y, bottomLeft.z, 1.0f }, 0.0f, 2.0f },
				{ { topRight.x, topRight.y, topRight.z, 1.0f }, 1.0f, 3.0f },
				{ { topLeft.x, topLeft.y, topLeft.z, 1.0f }, 0.0f, 3.0f },
			};
			for (const Vertex& vertex : markerVertices) { resources.mappedVertices[drawVertexCount++] = vertex; }
		}
		if (!softGlowMode_) {
			// 通常Laserは直角の板を足し、どの方向からも線の太さを見せます。
			Vector3 crossSide = Cross(beamDirection, side);
			if (Length(crossSide) > 0.0001f) {
				crossSide = Multiply(halfWidth, Normalize(crossSide));
				appendQuad(crossSide);
			}
		}
	}
	resources.mappedConstantData->viewProjection = camera.GetViewProjectionMatrix();
	resources.mappedConstantData->color = color_;
	resources.mappedConstantData->softGlowMode = softGlowMode_ ? 1.0f : 0.0f;
	resources.mappedConstantData->sourceMarkerTime = sourceMarkerTime_;

	ID3D12GraphicsCommandList* commandList = dxCommon_->GetCommandList();
	commandList->SetGraphicsRootSignature(rootSignature_.Get());
	commandList->SetPipelineState(graphicsPipelineState_.Get());
	commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	commandList->IASetVertexBuffers(0, 1, &resources.vertexBufferView);
	commandList->SetGraphicsRootConstantBufferView(0, resources.constantResource->GetGPUVirtualAddress());
	commandList->DrawInstanced(static_cast<UINT>(drawVertexCount), 1, 0, 0);

	// 減速した光だけに暗い色を重ね、加算合成では表現できない濃さを出します。
	const bool hasSlowBeam = !softGlowMode_ && std::any_of(segments.begin(), segments.begin() + drawSegmentCount,
		[](const LaserSegment& segment) { return segment.slowVisualAmount > 0.0f; });
	if (hasSlowBeam && slowDarkPipelineState_) {
		const D3D12_VERTEX_BUFFER_VIEW beamView = resources.vertexBufferView;
		if (frame.nextDraw == frame.draws.size()) {
			frame.draws.emplace_back();
			if (!CreateDrawResources(frame.draws.back())) { frame.draws.pop_back(); return; }
		}
		DrawResources& overlay = frame.draws[frame.nextDraw++];
		if (!overlay.mappedConstantData) { return; }
		overlay.mappedConstantData->viewProjection = camera.GetViewProjectionMatrix();
		overlay.mappedConstantData->color = color_;
		overlay.mappedConstantData->softGlowMode = 2.0f;
		overlay.mappedConstantData->sourceMarkerTime = sourceMarkerTime_;
		commandList->SetPipelineState(slowDarkPipelineState_.Get());
		commandList->IASetVertexBuffers(0, 1, &beamView);
		commandList->SetGraphicsRootConstantBufferView(0, overlay.constantResource->GetGPUVirtualAddress());
		commandList->DrawInstanced(static_cast<UINT>(drawVertexCount), 1, 0, 0);

		// 光線より広いCamera向きの面に、光から離れた白い風だけを描きます。
		if (frame.nextDraw == frame.draws.size()) {
			frame.draws.emplace_back();
			if (!CreateDrawResources(frame.draws.back())) { frame.draws.pop_back(); return; }
		}
		DrawResources& wind = frame.draws[frame.nextDraw++];
		if (!wind.mappedVertices || !wind.mappedConstantData) { return; }
		size_t windCount = 0;
		for (size_t index = 0; index < drawSegmentCount; ++index) {
			const LaserSegment& segment = segments[index];
			if (segment.slowVisualAmount <= 0.0f) { continue; }
			const Vector3 direction = Subtract(segment.end, segment.start);
			if (Length(direction) <= 0.0001f) { continue; }
			const Vector3 center = Multiply(0.5f, Add(segment.start, segment.end));
			Vector3 side = Cross(Normalize(direction), Subtract(camera.GetTranslate(), center));
			if (Length(side) <= 0.0001f) { side = Cross(Normalize(direction), { 0.0f, 1.0f, 0.0f }); }
			if (Length(side) <= 0.0001f) { side = { 1.0f, 0.0f, 0.0f }; }
			side = Multiply((std::max)(beamWidth_ * segment.widthScale, 0.001f) * 1.6f, Normalize(side));
			const Vector3 a = Subtract(segment.start, side), b = Add(segment.start, side);
			const Vector3 c = Add(segment.end, side), d = Subtract(segment.end, side);
			const float strength = 1.0f - std::clamp(segment.slowVisualAmount, 0.0f, 1.0f);
			// 終点が鏡で切られても、風は光源からの距離で同じ位置に保ちます。
			const float windLength = Length(direction);
			const Vertex vertices[6]{
				{ {a.x,a.y,a.z,strength},0.0f,0.0f }, { {b.x,b.y,b.z,strength},1.0f,0.0f },
				{ {c.x,c.y,c.z,strength},1.0f,windLength }, { {a.x,a.y,a.z,strength},0.0f,0.0f },
				{ {c.x,c.y,c.z,strength},1.0f,windLength }, { {d.x,d.y,d.z,strength},0.0f,windLength },
			};
			for (const Vertex& vertex : vertices) { wind.mappedVertices[windCount++] = vertex; }
		}
		wind.mappedConstantData->viewProjection = camera.GetViewProjectionMatrix();
		wind.mappedConstantData->color = color_;
		wind.mappedConstantData->softGlowMode = 3.0f;
		wind.mappedConstantData->sourceMarkerTime = sourceMarkerTime_;
		commandList->SetPipelineState(graphicsPipelineState_.Get());
		commandList->IASetVertexBuffers(0, 1, &wind.vertexBufferView);
		commandList->SetGraphicsRootConstantBufferView(0, wind.constantResource->GetGPUVirtualAddress());
		commandList->DrawInstanced(static_cast<UINT>(windCount), 1, 0, 0);
	}
}


// 実際の反射区間を床面へ垂直に投影し、床の外と床下を切り落とします。
bool LaserRenderer::ProjectBeamToFloor(const LaserSegment& segment, const MyMath::OBB& floor, Vector3& start, Vector3& end)
{
	if (!segment.heldMirrorReflection || floor.orientations[1].y <= 0.1f || floor.size.x <= 0.0f || floor.size.z <= 0.0f) { return false; }
	const Vector3 normal = floor.orientations[1];
	const Vector3 top = Add(floor.center, Multiply(floor.size.y, normal));
	const auto project = [&](const Vector3& point) {
		return Subtract(point, Vector3{ 0.0f, Dot(Subtract(point, top), normal) / normal.y, 0.0f });
	};
	const Vector3 projectedStart = project(segment.start);
	const Vector3 projectedEnd = project(segment.end);
	float first = 0.0f;
	float last = 1.0f;
	// 線分を床の四辺と上面で切り、床から外れた案内を表示しません。
	const auto clip = [&](float a, float b, float minimum, float maximum) {
		const float delta = b - a;
		if (std::abs(delta) < 0.00001f) { return a >= minimum && a <= maximum; }
		float enter = (minimum - a) / delta;
		float exit = (maximum - a) / delta;
		if (enter > exit) { std::swap(enter, exit); }
		first = (std::max)(first, enter);
		last = (std::min)(last, exit);
		return first <= last;
	};
	const Vector3 a = Subtract(projectedStart, floor.center);
	const Vector3 b = Subtract(projectedEnd, floor.center);
	const float startHeight = Dot(Subtract(segment.start, top), normal);
	const float endHeight = Dot(Subtract(segment.end, top), normal);
	if (!clip(Dot(a, floor.orientations[0]), Dot(b, floor.orientations[0]), -floor.size.x, floor.size.x) ||
		!clip(Dot(a, floor.orientations[2]), Dot(b, floor.orientations[2]), -floor.size.z, floor.size.z) ||
		!clip(startHeight, endHeight, -0.001f, (std::numeric_limits<float>::max)())) { return false; }
	const Vector3 offset = Multiply(0.025f, normal);
	start = Add(Lerp(projectedStart, projectedEnd, first), offset);
	end = Add(Lerp(projectedStart, projectedEnd, last), offset);
	return Length(Subtract(end, start)) > 0.15f;
}

// 床に沿った控えめな破線で、手持ち鏡から進む光の方向と距離を示します。
void LaserRenderer::DrawFloorGuide(const std::vector<LaserSegment>& segments, const std::vector<MyMath::OBB>& groundObbs, const Engine::Camera& camera)
{
	if (!dxCommon_ || std::none_of(segments.begin(), segments.end(),
		[](const LaserSegment& segment) { return segment.heldMirrorReflection; })) { return; }
	const UINT frameIndex = dxCommon_->GetFrameIndex();
	if (frameIndex >= kFrameSlotCount) { return; }
	FrameResources& frame = frameResources_[frameIndex];
	if (frame.serial != dxCommon_->GetFrameSerial()) { frame.serial = dxCommon_->GetFrameSerial(); frame.nextDraw = 0; }
	if (frame.nextDraw == frame.draws.size()) {
		frame.draws.emplace_back();
		if (!CreateDrawResources(frame.draws.back())) { frame.draws.pop_back(); return; }
	}
	DrawResources& resources = frame.draws[frame.nextDraw++];
	if (!resources.mappedVertices || !resources.mappedConstantData) { return; }
	size_t count = 0;
	std::vector<std::pair<Vector3, Vector3>> drawnRanges;
	for (const LaserSegment& segment : segments) {
		if (!segment.heldMirrorReflection) { continue; }
		drawnRanges.clear();
		for (const MyMath::OBB& floor : groundObbs) {
			if (count / 6 >= maximumSegmentCount_ * 3) { break; }
			Vector3 start{}, end{};
			if (floor.orientations[1].y < 0.8f || !ProjectBeamToFloor(segment, floor, start, end)) { continue; }
			// 同じ位置に重なった床Colliderは一度だけ描き、線を過剰に明るくしません。
			const bool duplicate = std::any_of(drawnRanges.begin(), drawnRanges.end(), [&](const auto& range) {
				return Length(Subtract(range.first, start)) < 0.02f && Length(Subtract(range.second, end)) < 0.02f;
			});
			if (duplicate) { continue; }
			drawnRanges.emplace_back(start, end);
			const Vector3 direction = Subtract(end, start);
			const float length = Length(direction);
			// 足場ごとの線の座標を反射点からの距離にそろえ、床の境界でも連続させます。
			const Vector3 normal = floor.orientations[1];
			const float height = Dot(Subtract(segment.start, floor.center), normal) - floor.size.y;
			const Vector3 projectedOrigin = Subtract(segment.start, Vector3{ 0.0f, height / normal.y, 0.0f });
			const float phaseStart = Dot(Subtract(start, projectedOrigin), Normalize(direction));
			const Vector3 side = Multiply(0.10f, Normalize(Cross(normal, direction)));
			const Vector3 a = Subtract(start, side), b = Add(start, side);
			const Vector3 c = Add(end, side), d = Subtract(end, side);
			const Vertex vertices[6]{
				{ { a.x, a.y, a.z, 1.0f }, 0.0f, phaseStart }, { { b.x, b.y, b.z, 1.0f }, 1.0f, phaseStart },
				{ { c.x, c.y, c.z, 1.0f }, 1.0f, phaseStart + length }, { { a.x, a.y, a.z, 1.0f }, 0.0f, phaseStart },
				{ { c.x, c.y, c.z, 1.0f }, 1.0f, phaseStart + length }, { { d.x, d.y, d.z, 1.0f }, 0.0f, phaseStart + length },
			};
			for (const Vertex& vertex : vertices) { resources.mappedVertices[count++] = vertex; }
		}
	}
	if (count == 0) { return; }
	resources.mappedConstantData->viewProjection = camera.GetViewProjectionMatrix();
	resources.mappedConstantData->color = color_;
	resources.mappedConstantData->softGlowMode = 5.0f;
	resources.mappedConstantData->sourceMarkerTime = sourceMarkerTime_;
	ID3D12GraphicsCommandList* commandList = dxCommon_->GetCommandList();
	commandList->SetGraphicsRootSignature(rootSignature_.Get());
	commandList->SetPipelineState(graphicsPipelineState_.Get());
	commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	commandList->IASetVertexBuffers(0, 1, &resources.vertexBufferView);
	commandList->SetGraphicsRootConstantBufferView(0, resources.constantResource->GetGPUVirtualAddress());
	commandList->DrawInstanced(static_cast<UINT>(count), 1, 0, 0);
}

// 更新済みの接触位置と終点へ、Cameraを向く光を重ねます。判定や光の経路は変更しません。
void LaserRenderer::DrawEndEffects(const std::vector<LaserSegment>& segments, const Engine::Camera& camera)
{
	if (!dxCommon_ || segments.empty()) { return; }
	const UINT frameIndex = dxCommon_->GetFrameIndex();
	if (frameIndex >= kFrameSlotCount) { return; }
	FrameResources& frame = frameResources_[frameIndex];
	if (frame.serial != dxCommon_->GetFrameSerial()) { frame.serial = dxCommon_->GetFrameSerial(); frame.nextDraw = 0; }
	if (frame.nextDraw == frame.draws.size()) {
		frame.draws.emplace_back();
		if (!CreateDrawResources(frame.draws.back())) { frame.draws.pop_back(); return; }
	}
	DrawResources& resources = frame.draws[frame.nextDraw++];
	if (!resources.mappedVertices || !resources.mappedConstantData) { return; }
	size_t count = 0;
	const auto& world = camera.GetWorldMatrix();
	const Vector3 cameraRight = Normalize(Vector3{ world.m[0][0], world.m[0][1], world.m[0][2] });
	const Vector3 cameraUp = Normalize(Vector3{ world.m[1][0], world.m[1][1], world.m[1][2] });
	for (const LaserSegment& segment : segments) {
		if (count / 6 >= maximumSegmentCount_ * 3) { break; }
		if (Length(Subtract(segment.end, segment.start)) < 0.0001f) { continue; }
		const bool impact = segment.touchedMirror || segment.stoppedBySurface;
		// 鏡の接触点と反射後の先端を強め、それ以外は従来の弱い演出にします。
		const bool reflectedEffect = segment.HasBrightEndEffect();
		// 鏡の厚みに埋もれないよう、接触点をCamera側へわずかにずらします。
		Vector3 towardCamera = Subtract(camera.GetTranslate(), segment.end);
		if (Length(towardCamera) > 0.0001f) { towardCamera = Normalize(towardCamera); }
		const Vector3 center = Add(segment.end, Multiply(impact ? 0.08f : 0.0f, towardCamera));
		// 反射に関係する光だけ広く描き、元の光源の終点や非反射の壁は小さく保ちます。
		const float radius = reflectedEffect ? (impact ? 1.4f : 0.9f) : (impact ? 0.55f : 0.24f);
		const Vector3 right = Multiply(radius, cameraRight), up = Multiply(radius, cameraUp);
		const Vector3 a = Subtract(Subtract(center, right), up), b = Add(Subtract(center, up), right);
		const Vector3 c = Add(Add(center, right), up), d = Add(Subtract(center, right), up);
		const float intensity = (reflectedEffect ? 2.0f : 0.0f) + (impact ? 1.0f : 0.0f);
		const Vertex vertices[6]{
			{ { a.x, a.y, a.z, intensity }, 0.0f, 0.0f }, { { b.x, b.y, b.z, intensity }, 1.0f, 0.0f },
			{ { c.x, c.y, c.z, intensity }, 1.0f, 1.0f }, { { a.x, a.y, a.z, intensity }, 0.0f, 0.0f },
			{ { c.x, c.y, c.z, intensity }, 1.0f, 1.0f }, { { d.x, d.y, d.z, intensity }, 0.0f, 1.0f },
		};
		for (const Vertex& vertex : vertices) { resources.mappedVertices[count++] = vertex; }
	}
	if (count == 0) { return; }
	resources.mappedConstantData->viewProjection = camera.GetViewProjectionMatrix();
	resources.mappedConstantData->color = color_;
	resources.mappedConstantData->softGlowMode = 6.0f;
	resources.mappedConstantData->sourceMarkerTime = sourceMarkerTime_;
	ID3D12GraphicsCommandList* commandList = dxCommon_->GetCommandList();
	commandList->SetGraphicsRootSignature(rootSignature_.Get());
	commandList->SetPipelineState(graphicsPipelineState_.Get());
	commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	commandList->IASetVertexBuffers(0, 1, &resources.vertexBufferView);
	commandList->SetGraphicsRootConstantBufferView(0, resources.constantResource->GetGPUVirtualAddress());
	commandList->DrawInstanced(static_cast<UINT>(count), 1, 0, 0);
}

// 表面の法線に沿って淡い跡を描き、消えるまで1.2秒の履歴を見せます。
void LaserRenderer::DrawSurfaceTrails(const std::vector<LaserSurfaceTrail>& trails, const Engine::Camera& camera)
{
	if (!dxCommon_ || trails.empty()) { return; }
	const UINT frameIndex = dxCommon_->GetFrameIndex();
	if (frameIndex >= kFrameSlotCount) { return; }
	FrameResources& frame = frameResources_[frameIndex];
	if (frame.serial != dxCommon_->GetFrameSerial()) {
		frame.serial = dxCommon_->GetFrameSerial();
		frame.nextDraw = 0;
	}
	if (frame.nextDraw == frame.draws.size()) {
		frame.draws.emplace_back();
		if (!CreateDrawResources(frame.draws.back())) { frame.draws.pop_back(); return; }
	}
	DrawResources& resources = frame.draws[frame.nextDraw++];
	if (!resources.mappedVertices || !resources.mappedConstantData) { return; }
	size_t count = 0;
	const size_t capacity = maximumSegmentCount_ * 3;
	for (const LaserSurfaceTrail& trail : trails) {
		if (count / 6 >= capacity || trail.age >= 1.2f) { break; }
		const Vector3 normal = Normalize(trail.normal);
		if (Length(normal) < 0.0001f) { continue; }
		const Vector3 reference = std::abs(normal.y) < 0.9f ? Vector3{ 0.0f, 1.0f, 0.0f } : Vector3{ 1.0f, 0.0f, 0.0f };
		// 横鏡の直接照射は床の照明に埋もれないよう、履歴より少し大きく描きます。
		const float radius = trail.strong ? 0.32f : 0.22f;
		const Vector3 right = Multiply(radius, Normalize(Cross(reference, normal)));
		const Vector3 up = Multiply(radius, Normalize(Cross(normal, right)));
		const Vector3 center = Add(trail.position, Multiply(0.015f, normal));
		const Vector3 a = Subtract(Subtract(center, right), up);
		const Vector3 b = Add(Subtract(center, up), right);
		const Vector3 c = Add(Add(center, right), up);
		const Vector3 d = Add(Subtract(center, right), up);
		// 接触跡の寿命を共通計算し、横鏡の色だけ最初の0.3秒は濃く保ちます。
		const float alpha = trail.GetOpacity();
		const float intensity = trail.strong ? 2.0f + alpha : alpha;
		const Vertex vertices[6]{
			{ { a.x, a.y, a.z, intensity }, 0.0f, 0.0f }, { { b.x, b.y, b.z, intensity }, 1.0f, 0.0f },
			{ { c.x, c.y, c.z, intensity }, 1.0f, 1.0f }, { { a.x, a.y, a.z, intensity }, 0.0f, 0.0f },
			{ { c.x, c.y, c.z, intensity }, 1.0f, 1.0f }, { { d.x, d.y, d.z, intensity }, 0.0f, 1.0f },
		};
		for (const Vertex& vertex : vertices) { resources.mappedVertices[count++] = vertex; }
	}
	if (count == 0) { return; }
	resources.mappedConstantData->viewProjection = camera.GetViewProjectionMatrix();
	resources.mappedConstantData->color = color_;
	resources.mappedConstantData->softGlowMode = 4.0f;
	resources.mappedConstantData->sourceMarkerTime = sourceMarkerTime_;
	ID3D12GraphicsCommandList* commandList = dxCommon_->GetCommandList();
	commandList->SetGraphicsRootSignature(rootSignature_.Get());
	commandList->SetPipelineState(graphicsPipelineState_.Get());
	commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	commandList->IASetVertexBuffers(0, 1, &resources.vertexBufferView);
	commandList->SetGraphicsRootConstantBufferView(0, resources.constantResource->GetGPUVirtualAddress());
	commandList->DrawInstanced(static_cast<UINT>(count), 1, 0, 0);
}
// 近づいた光と接触点を鏡面に描き、鏡の端では光が外にはみ出さないよう切り取ります。
void LaserRenderer::DrawMirrorImpacts(
	const std::vector<LaserSegment>& segments,
	const Mirror& mirror,
	const Vector3& playerPosition,
	int mirrorSlot,
	const Engine::Camera& camera)
{
	if (!dxCommon_ || segments.empty()) { return; }
	const UINT frameIndex = dxCommon_->GetFrameIndex();
	if (frameIndex >= kFrameSlotCount) { return; }
	FrameResources& frame = frameResources_[frameIndex];
	if (frame.serial != dxCommon_->GetFrameSerial()) {
		frame.serial = dxCommon_->GetFrameSerial();
		frame.nextDraw = 0;
	}
	if (frame.nextDraw == frame.draws.size()) {
		frame.draws.emplace_back();
		if (!CreateDrawResources(frame.draws.back())) { return; }
	}
	DrawResources& resources = frame.draws[frame.nextDraw];
	if (!resources.mappedVertices || !resources.mappedConstantData) { return; }

	const Vector3 center = mirror.GetCenter();
	const Vector3 normal = mirror.GetNormal();
	// 予兆と接触光も反射判定と同じ鏡面の軸へ置きます。
	const Vector3 right = mirror.GetSurfaceRight();
	const Vector3 up = mirror.GetSurfaceUp();
	// PlayerとCameraが反対側でも鏡本体に隠れないよう、見えている面へ同じ位置を描きます。
	const float cameraSide = Dot(Subtract(camera.GetTranslate(), center), normal);
	const float playerSide = Dot(Subtract(playerPosition, center), normal);
	const float side = (std::abs(cameraSide) > 0.0001f ? cameraSide : playerSide) >= 0.0f ? 1.0f : -1.0f;
	// 裏側はモデルの厚み分も移動し、背面の外へ光を重ねます。
	const float surfaceOffset = side > 0.0f ? 0.025f : -(mirror.GetBackSurfaceDepth() + 0.025f);
	const Vector3 surfaceCenter = Add(center, Multiply(surfaceOffset, normal));
	const float halfWidth = mirror.GetWidth() * 0.5f;
	const float halfHeight = mirror.GetHeight() * 0.5f;
	// Playerの予兆距離3.0より短くし、鏡に近づいた時だけ表示します。
	constexpr float warningDistance = 2.0f;
	size_t count = 0;
	for (size_t index = 0; index < segments.size() && index < maximumSegmentCount_; ++index) {
		const LaserSegment& segment = segments[index];
		// 反射後の線は接触点から始まるため、同じ光を二重に表示しません。
		if (index > 0 && segments[index - 1].impactMirrorSlot == mirrorSlot &&
			Length(Subtract(segment.start, segments[index - 1].end)) <= 0.02f) { continue; }
		float hitX = 0.0f, hitY = 0.0f, strength = 1.0f;
		if (segment.impactMirrorSlot == mirrorSlot) {
			const Vector3 offset = Subtract(segment.end, center);
			hitX = Dot(offset, right);
			hitY = Dot(offset, up);
		} else {
			const float gap = FindMirrorGap(segment, center, right, up, halfWidth, halfHeight, warningDistance, hitX, hitY);
			strength = std::clamp(1.0f - gap / warningDistance, 0.0f, 1.0f);
			strength = strength * strength * (3.0f - 2.0f * strength);
			if (strength <= 0.001f) { continue; }
		}
		// 淡いLight色の予兆を先に描き、接触中はその上にLight色の点を重ねます。
		const bool isImpact = segment.impactMirrorSlot == mirrorSlot;
		// 鏡面に投影したLightが縦・横のどちらに長いかで、予兆の楕円の向きを選びます。
		const Vector3 beam = Subtract(segment.end, segment.start);
		const bool verticalBeam = std::abs(Dot(beam, up)) >= std::abs(Dot(beam, right));
		// 先端側へ向かって予兆を広げるため、鏡面上の進行方向を渡します。
		const int glowDirection = verticalBeam ? (Dot(beam, up) >= 0.0f ? 1 : 0) : (Dot(beam, right) >= 0.0f ? 3 : 2);
		for (int layer = 0; layer < (isImpact ? 2 : 1); ++layer) {
			const float shortRadius = layer == 0 ? 0.85f + 0.65f * strength : 0.32f;
			const float longRadius = layer == 0 ? 1.35f + 1.0f * strength : 0.32f;
			const float radiusX = verticalBeam ? shortRadius : longRadius;
			const float radiusY = verticalBeam ? longRadius : shortRadius;
			const float x0 = (std::max)(-halfWidth, hitX - radiusX);
			const float x1 = (std::min)(halfWidth, hitX + radiusX);
			const float y0 = (std::max)(-halfHeight, hitY - radiusY);
			const float y1 = (std::min)(halfHeight, hitY + radiusY);
			if (x0 >= x1 || y0 >= y1) { continue; }
			const auto point = [&](float x, float y) {
				return Add(Add(surfaceCenter, Multiply(x, right)), Multiply(y, up));
			};
			const Vector3 bl = point(x0, y0);
			const Vector3 br = point(x1, y0);
			const Vector3 tr = point(x1, y1);
			const Vector3 tl = point(x0, y1);
			const float u0 = 0.5f + (x0 - hitX) / (2.0f * radiusX);
			const float u1 = 0.5f + (x1 - hitX) / (2.0f * radiusX);
			const float v0 = 4.5f + static_cast<float>(glowDirection) + (y0 - hitY) / (2.0f * radiusY);
			const float v1 = 4.5f + static_cast<float>(glowDirection) + (y1 - hitY) / (2.0f * radiusY);
			// 反射しない接触は別の値を渡し、強い鏡面火花を出さないようにします。
			const float visualIntensity = layer == 0 ? strength : (segment.hitMirror ? -strength : -1.0f - strength);
			const Vertex vertices[6]{
				{ { bl.x, bl.y, bl.z, visualIntensity }, u0, v0 },
				{ { br.x, br.y, br.z, visualIntensity }, u1, v0 },
				{ { tr.x, tr.y, tr.z, visualIntensity }, u1, v1 },
				{ { bl.x, bl.y, bl.z, visualIntensity }, u0, v0 },
				{ { tr.x, tr.y, tr.z, visualIntensity }, u1, v1 },
				{ { tl.x, tl.y, tl.z, visualIntensity }, u0, v1 },
			};
			for (size_t vertexIndex = 0; vertexIndex < 6; ++vertexIndex) {
				resources.mappedVertices[count * 6 + vertexIndex] = vertices[vertexIndex];
			}
			++count;
		}
	}
	if (count == 0) { return; }
	++frame.nextDraw;
	resources.mappedConstantData->viewProjection = camera.GetViewProjectionMatrix();
	resources.mappedConstantData->color = color_;
	resources.mappedConstantData->softGlowMode = 0.0f;
	// 鏡面上の接触火花も、同じLightの時間で変化させます。
	resources.mappedConstantData->sourceMarkerTime = sourceMarkerTime_;
	ID3D12GraphicsCommandList* commandList = dxCommon_->GetCommandList();
	commandList->SetGraphicsRootSignature(rootSignature_.Get());
	commandList->SetPipelineState(graphicsPipelineState_.Get());
	commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	commandList->IASetVertexBuffers(0, 1, &resources.vertexBufferView);
	commandList->SetGraphicsRootConstantBufferView(0, resources.constantResource->GetGPUVirtualAddress());
	commandList->DrawInstanced(static_cast<UINT>(count * 6), 1, 0, 0);

	// 実際の接触点を見える鏡面へ移し、鏡の裏側からも周囲へ散る火花を見せます。
	std::vector<LaserSegment> visibleImpacts;
	for (const LaserSegment& segment : segments) {
		if (!segment.touchedMirror || segment.impactMirrorSlot != mirrorSlot) { continue; }
		const Vector3 offset = Subtract(segment.end, center);
		LaserSegment visible = segment;
		visible.end = Add(Add(surfaceCenter, Multiply(Dot(offset, right), right)), Multiply(Dot(offset, up), up));
		visibleImpacts.push_back(visible);
	}
	DrawEndEffects(visibleImpacts, camera);
}

bool LaserRenderer::CreateRootSignature()
{
	D3D12_ROOT_PARAMETER rootParameter{};
	rootParameter.ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
	rootParameter.Descriptor.ShaderRegister = 0;
	rootParameter.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

	D3D12_ROOT_SIGNATURE_DESC rootSignatureDesc{};
	rootSignatureDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
	rootSignatureDesc.pParameters = &rootParameter;
	rootSignatureDesc.NumParameters = 1;

	Microsoft::WRL::ComPtr<ID3DBlob> signatureBlob;
	Microsoft::WRL::ComPtr<ID3DBlob> errorBlob;
	HRESULT result = D3D12SerializeRootSignature(
		&rootSignatureDesc,
		D3D_ROOT_SIGNATURE_VERSION_1,
		&signatureBlob,
		&errorBlob);
	if (FAILED(result)) {
		return false;
	}

	result = dxCommon_->GetDevice()->CreateRootSignature(
		0,
		signatureBlob->GetBufferPointer(),
		signatureBlob->GetBufferSize(),
		IID_PPV_ARGS(&rootSignature_));
	return SUCCEEDED(result);
}

bool LaserRenderer::CreateGraphicsPipeline()
{
	D3D12_INPUT_ELEMENT_DESC inputElement{};
	inputElement.SemanticName = "POSITION";
	inputElement.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
	inputElement.AlignedByteOffset = D3D12_APPEND_ALIGNED_ELEMENT;
	D3D12_INPUT_ELEMENT_DESC inputElements[2]{};
	inputElements[0] = inputElement;
	inputElements[1].SemanticName = "TEXCOORD";
	inputElements[1].SemanticIndex = 0;
	inputElements[1].Format = DXGI_FORMAT_R32G32_FLOAT;
	inputElements[1].AlignedByteOffset = D3D12_APPEND_ALIGNED_ELEMENT;
	const D3D12_INPUT_LAYOUT_DESC inputLayout{ inputElements, _countof(inputElements) };

	Microsoft::WRL::ComPtr<IDxcBlob> vertexShader = dxCommon_->CompileShader(
		L"resources/shaders/Laser.VS.hlsl", L"vs_6_0");
	Microsoft::WRL::ComPtr<IDxcBlob> pixelShader = dxCommon_->CompileShader(
		L"resources/shaders/Laser.PS.hlsl", L"ps_6_0");
	if (!vertexShader || !pixelShader) {
		return false;
	}

	D3D12_BLEND_DESC blendDesc{};
	blendDesc.RenderTarget[0].BlendEnable = TRUE;
	blendDesc.RenderTarget[0].SrcBlend = D3D12_BLEND_SRC_ALPHA;
	blendDesc.RenderTarget[0].DestBlend = D3D12_BLEND_ONE;
	blendDesc.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
	blendDesc.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
	blendDesc.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_ONE;
	blendDesc.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
	blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

	D3D12_RASTERIZER_DESC rasterizerDesc{};
	rasterizerDesc.FillMode = D3D12_FILL_MODE_SOLID;
	rasterizerDesc.CullMode = D3D12_CULL_MODE_NONE;
	rasterizerDesc.DepthClipEnable = true;

	D3D12_DEPTH_STENCIL_DESC depthStencilDesc{};
	depthStencilDesc.DepthEnable = true;
	depthStencilDesc.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
	depthStencilDesc.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;

	D3D12_GRAPHICS_PIPELINE_STATE_DESC pipelineDesc{};
	pipelineDesc.pRootSignature = rootSignature_.Get();
	pipelineDesc.InputLayout = inputLayout;
	pipelineDesc.VS = { vertexShader->GetBufferPointer(), vertexShader->GetBufferSize() };
	pipelineDesc.PS = { pixelShader->GetBufferPointer(), pixelShader->GetBufferSize() };
	pipelineDesc.BlendState = blendDesc;
	pipelineDesc.RasterizerState = rasterizerDesc;
	pipelineDesc.DepthStencilState = depthStencilDesc;
	pipelineDesc.DSVFormat = DXGI_FORMAT_D24_UNORM_S8_UINT;
	pipelineDesc.NumRenderTargets = 1;
	pipelineDesc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
	pipelineDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
	pipelineDesc.SampleDesc.Count = 1;
	pipelineDesc.SampleMask = D3D12_DEFAULT_SAMPLE_MASK;

	const HRESULT result = dxCommon_->GetDevice()->CreateGraphicsPipelineState(
		&pipelineDesc,
		IID_PPV_ARGS(&graphicsPipelineState_));
	if (FAILED(result)) { return false; }
	// 減速中の色だけ背景に重ねるため、通常の加算描画とは合成方法を分けます。
	pipelineDesc.BlendState.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
	pipelineDesc.BlendState.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
	return SUCCEEDED(dxCommon_->GetDevice()->CreateGraphicsPipelineState(
		&pipelineDesc, IID_PPV_ARGS(&slowDarkPipelineState_)));
}
