#include "DirectXCommon.h"

#include <stdexcept>

namespace Engine
{
// 反射描画中は専用の深度を借り、終了時に通常画面の深度へ戻します。
void DirectXCommon::SetTransparentDepthTarget(ID3D12Resource* depth, ID3D12Resource* backup)
{
	transparentDepthTarget_ = depth;
	transparentDepthTargetBackup_ = backup;
}

// 描画先ごとの深度を退避して半透明の自己遮蔽を維持します。
bool DirectXCommon::SaveDepthForTransparentObject()
{
	ID3D12Resource* depth = transparentDepthTarget_ ? transparentDepthTarget_ : depthStencilResource_.Get();
	ID3D12Resource* backup = transparentDepthTarget_ ? transparentDepthTargetBackup_ : transparentDepthBackup_.Get();
	if (!commandList_ || !depth || !backup || (!transparentDepthTarget_ && isDepthStencilShaderResource_)) {
		return false;
	}
	D3D12_RESOURCE_BARRIER barrier{};
	barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
	barrier.Transition.pResource = depth;
	barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
	barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
	barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
	commandList_->ResourceBarrier(1, &barrier);
	commandList_->CopyResource(backup, depth);
	barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
	barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_WRITE;
	commandList_->ResourceBarrier(1, &barrier);
	return true;
}

// 描画前の深度へ戻し、後続のLaserやParticleがPlayerの仮深度に隠れないようにします。
void DirectXCommon::RestoreDepthAfterTransparentObject()
{
	ID3D12Resource* depth = transparentDepthTarget_ ? transparentDepthTarget_ : depthStencilResource_.Get();
	ID3D12Resource* backup = transparentDepthTarget_ ? transparentDepthTargetBackup_ : transparentDepthBackup_.Get();
	if (!commandList_ || !depth || !backup) { return; }
	D3D12_RESOURCE_BARRIER barriers[2]{};
	barriers[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
	barriers[0].Transition.pResource = depth;
	barriers[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
	barriers[0].Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
	barriers[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
	barriers[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
	barriers[1].Transition.pResource = backup;
	barriers[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
	barriers[1].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
	barriers[1].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
	commandList_->ResourceBarrier(_countof(barriers), barriers);
	commandList_->CopyResource(depth, backup);
	barriers[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
	barriers[0].Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_WRITE;
	barriers[1].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
	barriers[1].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
	commandList_->ResourceBarrier(_countof(barriers), barriers);
}

// Scene、PostEffect、SwapChainを切り替えるフレーム描画処理をまとめる。
// Device初期化やTexture Resource作成から分離し、描画順を追いやすくする。
void DirectXCommon::PreDraw(const Vector4* clearColorOverride)
{
	if (isDepthStencilShaderResource_)
	{
		D3D12_RESOURCE_BARRIER depthStencilBarrier{};
		depthStencilBarrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
		depthStencilBarrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
		depthStencilBarrier.Transition.pResource = depthStencilResource_.Get();
		depthStencilBarrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
		depthStencilBarrier.Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_WRITE;
		depthStencilBarrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
		commandList_->ResourceBarrier(1, &depthStencilBarrier);
		isDepthStencilShaderResource_ = false;
	}

	// 2フレーム目以降は、読み取り状態からSceneを描ける状態へ戻す
	if (isRenderTextureShaderResource_)
	{

	//TransitionBarrierの設定
	D3D12_RESOURCE_BARRIER barrier{};
	//今回のバリアはTransition
	barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
	//Noneにしておく
	barrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
	//バリアを張る対象のリソース。現在のバックバッファに対して行う
	barrier.Transition.pResource = renderTextureResource_.Get();
	//遷移前(現在)のResourceState
	barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
	//遷移後のResourceState
	barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;

	//TransitionBarrierを張る
	commandList_->ResourceBarrier(1, &barrier);
		isRenderTextureShaderResource_ = false;
	}

	// Sceneの描画先をRenderTextureにする。Sceneでは深度も使用する
	commandList_->OMSetRenderTargets(1, &renderTextureRtvHandle_, false, &dsvHandle_);

	// Loadingだけは白を使い、それ以外は従来の消去色でRenderTextureをクリアします。
	const Vector4& sceneClearColor = clearColorOverride ? *clearColorOverride : renderTextureClearColor_;
	const float clearColor[] = {
		sceneClearColor.x,
		sceneClearColor.y,
		sceneClearColor.z,
		sceneClearColor.w
	};
	commandList_->ClearRenderTargetView(renderTextureRtvHandle_, clearColor, 0, nullptr);

	//指定した深度で画面全体をクリアする
	commandList_->ClearDepthStencilView(dsvHandle_, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);

	commandList_->RSSetViewports(1, &sceneViewport_);

	commandList_->RSSetScissorRects(1, &sceneScissorRect_);//scirssorを設定

}

void DirectXCommon::PreDrawForPostEffectTexture()
{
	if (!isRenderTextureShaderResource_)
	{
		D3D12_RESOURCE_BARRIER renderTextureBarrier{};
		renderTextureBarrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
		renderTextureBarrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
		renderTextureBarrier.Transition.pResource = renderTextureResource_.Get();
		renderTextureBarrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
		renderTextureBarrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
		renderTextureBarrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
		commandList_->ResourceBarrier(1, &renderTextureBarrier);
		isRenderTextureShaderResource_ = true;
	}

	if (isPostEffectTextureShaderResource_)
	{
		D3D12_RESOURCE_BARRIER postEffectTextureBarrier{};
		postEffectTextureBarrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
		postEffectTextureBarrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
		postEffectTextureBarrier.Transition.pResource = postEffectTextureResource_.Get();
		postEffectTextureBarrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
		postEffectTextureBarrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
		postEffectTextureBarrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
		commandList_->ResourceBarrier(1, &postEffectTextureBarrier);
		isPostEffectTextureShaderResource_ = false;
	}

	commandList_->OMSetRenderTargets(1, &postEffectTextureRtvHandle_, false, nullptr);

	const float clearColor[] = {
		renderTextureClearColor_.x,
		renderTextureClearColor_.y,
		renderTextureClearColor_.z,
		renderTextureClearColor_.w
	};
	commandList_->ClearRenderTargetView(postEffectTextureRtvHandle_, clearColor, 0, nullptr);

	commandList_->RSSetViewports(1, &sceneViewport_);
	commandList_->RSSetScissorRects(1, &sceneScissorRect_);
}

void DirectXCommon::PreDrawForDepthBasedOutlineTexture()
{
	PreDrawForPostEffectTexture();

	if (!isDepthStencilShaderResource_)
	{
		D3D12_RESOURCE_BARRIER depthStencilBarrier{};
		depthStencilBarrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
		depthStencilBarrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
		depthStencilBarrier.Transition.pResource = depthStencilResource_.Get();
		depthStencilBarrier.Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
		depthStencilBarrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
		depthStencilBarrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
		commandList_->ResourceBarrier(1, &depthStencilBarrier);
		isDepthStencilShaderResource_ = true;
	}
}

void DirectXCommon::PreDrawForGaussianHorizontalTexture()
{
	if (!isRenderTextureShaderResource_)
	{
		D3D12_RESOURCE_BARRIER renderTextureBarrier{};
		renderTextureBarrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
		renderTextureBarrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
		renderTextureBarrier.Transition.pResource = renderTextureResource_.Get();
		renderTextureBarrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
		renderTextureBarrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
		renderTextureBarrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
		commandList_->ResourceBarrier(1, &renderTextureBarrier);
		isRenderTextureShaderResource_ = true;
	}

	if (isGaussianBlurTextureShaderResource_)
	{
		D3D12_RESOURCE_BARRIER gaussianBlurTextureBarrier{};
		gaussianBlurTextureBarrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
		gaussianBlurTextureBarrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
		gaussianBlurTextureBarrier.Transition.pResource = gaussianBlurTextureResource_.Get();
		gaussianBlurTextureBarrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
		gaussianBlurTextureBarrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
		gaussianBlurTextureBarrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
		commandList_->ResourceBarrier(1, &gaussianBlurTextureBarrier);
		isGaussianBlurTextureShaderResource_ = false;
	}

	commandList_->OMSetRenderTargets(1, &gaussianBlurTextureRtvHandle_, false, nullptr);

	const float clearColor[] = {
		renderTextureClearColor_.x,
		renderTextureClearColor_.y,
		renderTextureClearColor_.z,
		renderTextureClearColor_.w
	};
	commandList_->ClearRenderTargetView(gaussianBlurTextureRtvHandle_, clearColor, 0, nullptr);

	commandList_->RSSetViewports(1, &sceneViewport_);
	commandList_->RSSetScissorRects(1, &sceneScissorRect_);
}

void DirectXCommon::PreDrawForGaussianVerticalTexture()
{
	if (!isGaussianBlurTextureShaderResource_)
	{
		D3D12_RESOURCE_BARRIER gaussianBlurTextureBarrier{};
		gaussianBlurTextureBarrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
		gaussianBlurTextureBarrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
		gaussianBlurTextureBarrier.Transition.pResource = gaussianBlurTextureResource_.Get();
		gaussianBlurTextureBarrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
		gaussianBlurTextureBarrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
		gaussianBlurTextureBarrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
		commandList_->ResourceBarrier(1, &gaussianBlurTextureBarrier);
		isGaussianBlurTextureShaderResource_ = true;
	}

	if (isPostEffectTextureShaderResource_)
	{
		D3D12_RESOURCE_BARRIER postEffectTextureBarrier{};
		postEffectTextureBarrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
		postEffectTextureBarrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
		postEffectTextureBarrier.Transition.pResource = postEffectTextureResource_.Get();
		postEffectTextureBarrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
		postEffectTextureBarrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
		postEffectTextureBarrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
		commandList_->ResourceBarrier(1, &postEffectTextureBarrier);
		isPostEffectTextureShaderResource_ = false;
	}

	commandList_->OMSetRenderTargets(1, &postEffectTextureRtvHandle_, false, nullptr);

	const float clearColor[] = {
		renderTextureClearColor_.x,
		renderTextureClearColor_.y,
		renderTextureClearColor_.z,
		renderTextureClearColor_.w
	};
	commandList_->ClearRenderTargetView(postEffectTextureRtvHandle_, clearColor, 0, nullptr);

	commandList_->RSSetViewports(1, &sceneViewport_);
	commandList_->RSSetScissorRects(1, &sceneScissorRect_);
}

// Scene描画先を読み取り状態へ戻し、ImGui用SwapChainを描画状態へ切り替えます。
void DirectXCommon::PreDrawForSwapChain(bool usePostEffectTexture)
{
	// Sceneの描画結果を後でSRVから読めるよう、RenderTextureを書き込み状態から読み取り状態へ変更する
	if (!isRenderTextureShaderResource_)
	{
		D3D12_RESOURCE_BARRIER renderTextureBarrier{};
		renderTextureBarrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
		renderTextureBarrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
		renderTextureBarrier.Transition.pResource = renderTextureResource_.Get();
		renderTextureBarrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
		renderTextureBarrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
		renderTextureBarrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
		commandList_->ResourceBarrier(1, &renderTextureBarrier);
		isRenderTextureShaderResource_ = true;
	}

	if (usePostEffectTexture && !isPostEffectTextureShaderResource_)
	{
		D3D12_RESOURCE_BARRIER postEffectTextureBarrier{};
		postEffectTextureBarrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
		postEffectTextureBarrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
		postEffectTextureBarrier.Transition.pResource = postEffectTextureResource_.Get();
		postEffectTextureBarrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
		postEffectTextureBarrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
		postEffectTextureBarrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
		commandList_->ResourceBarrier(1, &postEffectTextureBarrier);
		isPostEffectTextureShaderResource_ = true;
	}

	// ImGuiを表示するため、SwapChainを描画可能な状態へ変更する
	const UINT backBufferIndex = swapChain_->GetCurrentBackBufferIndex();
	D3D12_RESOURCE_BARRIER swapChainBarrier{};
	swapChainBarrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
	swapChainBarrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
	swapChainBarrier.Transition.pResource = swapChainResources_[backBufferIndex].Get();
	swapChainBarrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
	swapChainBarrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
	swapChainBarrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
	commandList_->ResourceBarrier(1, &swapChainBarrier);

	// SwapChainにはImGuiだけを描画する。Scene用の深度は不要なのでDSVはnullptrにする
	commandList_->OMSetRenderTargets(1, &rtvHandle_[backBufferIndex], false, nullptr);

	// ImGuiの背景となるSwapChainを青色でクリアする
	const float clearColor[] = { 0.0f, 0.0f, 0.0f, 1.0f };
	commandList_->ClearRenderTargetView(rtvHandle_[backBufferIndex], clearColor, 0, nullptr);

	commandList_->RSSetViewports(1, &viewport_);
	commandList_->RSSetScissorRects(1, &scissorRect_);
}

// 描画命令をGPUへ渡してPresentし、Fenceで次のバックバッファの安全な再利用を待ちます。
// GPU送信や次フレームの準備に失敗した時は、壊れたCommand Listを再利用しないよう中断します。
void DirectXCommon::PostDraw()
{
	//バックバッファの番号取得
	UINT backBufferIndex = swapChain_->GetCurrentBackBufferIndex();

	//TransitionBarrierの設定
	D3D12_RESOURCE_BARRIER barrier{};
	//今回のバリアはTransition
	barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
	//Noneにしておく
	barrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
	//バリアを張る対象のリソース。現在のバックバッファに対して行う
	barrier.Transition.pResource = swapChainResources_[backBufferIndex].Get();
	//遷移前(現在)のResourceState
	barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
	//遷移後のResourceState
	barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
	
	//TransitionBarrierを張る
	commandList_->ResourceBarrier(1, &barrier);

	// このフレームのコマンド結果だけを保持し、次の描画へ共有しません。
	HRESULT hr = GetCommandList()->Close();
	if (FAILED(hr)) {
		throw std::runtime_error("DirectXCommon: frame command list Close failed.");
	}

	//GPUにコマンドリストの実行を行わせる
	Microsoft::WRL::ComPtr < ID3D12CommandList> commandLists[] = { GetCommandList() };
	commandQueue_->ExecuteCommandLists(1, commandLists->GetAddressOf());
	//GPUとOSに画面の交渉を行うように通知する
	hr = swapChain_->Present(1, 0);
	if (FAILED(hr)) {
		throw std::runtime_error("DirectXCommon: frame Present failed.");
	}

	//Fenceの値を更新
	const UINT64 signalValue = ++signaledFenceValue_;
	//GPUがここまでたどり着いたときに、Fenceの値を指定した値に代入するようにSignalを送る
	hr = commandQueue_->Signal(fence_.Get(), signalValue);
	if (FAILED(hr)) {
		throw std::runtime_error("DirectXCommon: frame fence Signal failed.");
	}
	frameFenceValues_[frameIndex_] = signalValue;
	//Fenceの値が指定したSignal値にたどり着いているか確認する
	//GetCompletedValueの初期値はFence作成時に渡した初期値
	frameIndex_ = swapChain_->GetCurrentBackBufferIndex();
	if (frameFenceValues_[frameIndex_] != 0 && fence_->GetCompletedValue() < frameFenceValues_[frameIndex_])
	{
		//指定したSignalにたどり着いていないので、たどり着くまで待つようにイベントを設定する
		hr = fence_->SetEventOnCompletion(frameFenceValues_[frameIndex_], fenceEvent_);
		if (FAILED(hr)) {
			throw std::runtime_error("DirectXCommon: frame fence event setup failed.");
		}
		//イベント待つ
		if (WaitForSingleObject(fenceEvent_, INFINITE) != WAIT_OBJECT_0) {
			throw std::runtime_error("DirectXCommon: frame fence wait failed.");
		}
	}

	//次のフレーム用のコマンドリストを準備
	hr = commandAllocators_[frameIndex_]->Reset();
	if (FAILED(hr)) {
		throw std::runtime_error("DirectXCommon: frame command allocator Reset failed.");
	}
	hr = GetCommandList()->Reset(commandAllocators_[frameIndex_].Get(), nullptr);
	if (FAILED(hr)) {
		throw std::runtime_error("DirectXCommon: frame command list Reset failed.");
	}
	// 次のUpdate/Drawは新しいフレームとして扱い、描画回ごとのUpload領域を先頭から使います。
	++frameSerial_;

	//FPS固定
	UpdateFixFPS();

}
}


