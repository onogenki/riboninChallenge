#include "Object3d.h"
#include "DirectXCommon.h"
#include "Object3dCommon.h"
#include "Object3dGpuData.h"
#include "Logger.h"
#include "ModelManager.h"
#include "SrvManager.h"
#include "TextureManager.h"
#include <cassert>
#include <algorithm>
#include "MyMath.h"
using namespace MyMath;

namespace Engine
{
Object3d::Object3d() = default;

Object3d::~Object3d()
{
	ReleaseSkinClusterDescriptors();
}

// 一体分の行列・Camera・輪郭用Bufferが完成してから、このObjectを使用可能にします。
bool Object3d::Initialize(Engine::Object3dCommon* object3dCommon)
{
	if (!object3dCommon || !object3dCommon->GetDxCommon()) {
		Logger::Log("Object3d initialization failed: shared drawing resources are unavailable.");
		return false;
	}

	// 共通描画設定とCameraは所有せず、Objectの生存中だけ参照します。
	object3dCommon_ = object3dCommon;

	//デフォルトカメラを自分にセット
	camera_ = object3dCommon->GetDefaultCamera();

	// 描画用の行列・Light・Camera Constant Bufferは、専用のGPUデータ部品へまとめます。
	gpuData_ = std::make_unique<Object3dGpuData>();
	if (!gpuData_->Initialize(object3dCommon->GetDxCommon())) {
		gpuData_.reset();
		object3dCommon_ = nullptr;
		camera_ = nullptr;
		return false;
	}
	//Transform変数を作る
	transform_ = { {1.0f,1.0f,1.0f},{0.0f,0.0f,0.0f},{0.0f,0.0f,0.0f} };
	transformPlayback_.Reset();
	animationReturnState_.Reset();
	opacity_ = 1.0f;
	transparentSelfOcclusion_ = true;
	contactShadowMask_ = false;
	return true;
}

// 一体のTransform履歴・Animation・描画行列を、フレームの経過時間で順に更新します。
void Object3d::Update()
{
	const float deltaTime = Engine::DirectXCommon::GetInstance()->GetDeltaTime();
	transformPlayback_.Update(transform_, deltaTime);

	if (model_ && isAnimating_ && currentAnimation_.duration > 0.0f)
	{
		// 固定の1/60秒ではなく、今回のフレームで測った時間だけ再生位置を進めます。
		if (animationReturnState_.IsReturning()) {
			animationTime_ -= deltaTime;
			if (animationTime_ <= 0.0f) {
				animationTime_ = 0.0f;
				animationReturnState_.Reset();
			}
		} else {
			animationTime_ += deltaTime;
		}

		// ループOFFなら、自動的にアニメーションの1本分の長さ（duration)にする
		if (!isLoop_ && maxPlayTime_ == 0.0f) {
			maxPlayTime_ = currentAnimation_.duration;
		}

		//時間指定されてる場合の止まる処理
		if (!animationReturnState_.IsReturning() && maxPlayTime_ > 0.0f)
		{
			if (animationTime_ >= maxPlayTime_)
			{
				animationTime_ = maxPlayTime_;//指定時間でタイマー固定
			}
		}

		// 実際にモデルを動かすループ時間を計算
		float finalRenderTime = std::fmod(animationTime_, currentAnimation_.duration);

		// もし制限時間に達して止まったなら、最後のポーズで固定する
		if (maxPlayTime_ > 0.0f && animationTime_ >= maxPlayTime_) {
			finalRenderTime = std::fmod(maxPlayTime_, currentAnimation_.duration);
		}
		//アニメーションを骨に適用して行列をアップデート
		model_->ApplyAnimation(skeleton_, currentAnimation_, finalRenderTime);
		//親子関係を計算してskeletonSpaceMatrixを更新
		model_->Update(skeleton_);
		model_->Update(skinCluster_, skeleton_);
	}
	//TransformからWorldMatrixを作る
	Matrix4x4 worldMatrix = MakeAffineMatrix(transform_.scale, transform_.rotate, transform_.translate);
	if (hasParentWorldMatrix_)
	{
		worldMatrix = Multiply(worldMatrix, parentWorldMatrix_);
	}

	if (gpuData_) {
		gpuData_->UpdateTransform(worldMatrix, camera_);
	}
}

// 指定名のJointが存在すれば、現在のモデルWorldを含むJoint行列を返します。
bool Object3d::GetJointWorldMatrix(const std::string& jointName, Matrix4x4& worldMatrix) const
{
	if (!isSkeletal_)
	{
		return false;
	}

	const auto jointIterator = skeleton_.jointMap.find(jointName);
	if (jointIterator == skeleton_.jointMap.end())
	{
		return false;
	}

	const Matrix4x4 modelWorldMatrix = MakeAffineMatrix(transform_.scale, transform_.rotate, transform_.translate);
	worldMatrix = Multiply(skeleton_.joints[jointIterator->second].skeletonSpaceMatrix, modelWorldMatrix);
	return true;
}

// このObject3dのWorld行列へ親のWorld行列を掛け、手持ちWeaponなどを追従させます。
void Object3d::SetParentWorldMatrix(const Matrix4x4& parentWorldMatrix)
{
	parentWorldMatrix_ = parentWorldMatrix;
	hasParentWorldMatrix_ = true;
}

// 親子付けを解除し、Object自身のTransformだけでWorld行列を作る状態へ戻します。
void Object3d::ClearParentWorldMatrix()
{
	parentWorldMatrix_ = MakeIdentity4x4();
	hasParentWorldMatrix_ = false;
}

// 一フレーム前のTransformを、現在のTransformへ戻す履歴として記録します。
void Object3d::RecordTransformEdit(const Transform& before)
{
	RecordTransformEdit(before, Engine::DirectXCommon::GetInstance()->GetDeltaTime());
}

// 指定秒数を使い、Transform編集の履歴を記録します。
void Object3d::RecordTransformEdit(const Transform& before, float elapsedSeconds)
{
	transformPlayback_.RecordEdit(before, transform_, elapsedSeconds);
}

// Animation時間を進めず、反射Cameraなど指定Camera用のWVPだけを更新します。
void Object3d::UpdateCameraForDraw(Engine::Camera* drawCamera)
{
	if (!drawCamera) {
		return;
	}
	camera_ = drawCamera;
	Matrix4x4 worldMatrix = MakeAffineMatrix(transform_.scale, transform_.rotate, transform_.translate);
	if (hasParentWorldMatrix_) {
		worldMatrix = Multiply(worldMatrix, parentWorldMatrix_);
	}
	if (gpuData_) {
		gpuData_->UpdateTransform(worldMatrix, camera_);
	}
}

// 自分の頂点形式に合う描画設定を選び、直前のモデルの種類に依存せず描画します。
void Object3d::Draw()
{
	if (!model_ || opacity_ <= 0.0f) {
		return;
	}

	ID3D12GraphicsCommandList* commandList = object3dCommon_->GetDxCommon()->GetCommandList();

	// 共通定数と環境Textureを各Pipelineへ渡し、別形式の直後でも正しい設定を使います。
	const auto bindObject = [&]() {
		if (!gpuData_ || !gpuData_->BindForObjectDraw(commandList)) { return false; }
		const std::string& environmentTexturePath = object3dCommon_->GetEnvironmentTexturePath();
		if (!environmentTexturePath.empty() && GetEnvironmentCoefficient() > 0.0f) {
			commandList->SetGraphicsRootDescriptorTable(
				isSkeletal_ ? 8 : 7, Engine::TextureManager::GetInstance()->GetSrvHandleGPU(environmentTexturePath));
		}
		return true;
	};
	const auto drawModel = [&]() {
		if (isSkeletal_) { model_->Draw(skinCluster_, textureSrvIndexOverride_); }
		else { model_->Draw(textureSrvIndexOverride_, textureOverrideMaterialName_.empty() ? nullptr : &textureOverrideMaterialName_); }
	};
	const bool transparent = opacity_ < 1.0f;
	Engine::DirectXCommon* directXCommon = object3dCommon_->GetDxCommon();
	const bool needsSelfOcclusion = transparent && transparentSelfOcclusion_ && !contactShadowMask_;
	const bool savedDepth = needsSelfOcclusion && directXCommon->SaveDepthForTransparentObject();
	if (needsSelfOcclusion && !savedDepth) {
		Logger::Log("Object3d: transparent depth backup failed; object was not drawn.");
		return;
	}
	if (savedDepth) {
		// 一番手前の面を先に深度へ記録し、体の奥側にある顔を透かしません。
		if (isSkeletal_) { object3dCommon_->SetSkinningTransparentDepthDrawSetting(); }
		else { object3dCommon_->SetTransparentDepthDrawSetting(); }
		if (!bindObject()) {
			directXCommon->RestoreDepthAfterTransparentObject();
			return;
		}
		drawModel();
	}
	if (isSkeletal_) {
		if (transparent) { object3dCommon_->SetSkinningTransparentDrawSetting(); }
		else { object3dCommon_->SetSkinningCommonDrawSetting(); }
	} else if (transparent) { object3dCommon_->SetTransparentDrawSetting(); }
	else { object3dCommon_->SetCommonDrawSetting(); }
	if (bindObject()) {
		drawModel();
	}
	if (savedDepth) {
		// 後続のLightやParticleは、Playerを描く前の背景深度と比較します。
		directXCommon->RestoreDepthAfterTransparentObject();
	}
}

// 通常の深度値より奥にある面だけを描き、壁に隠れたObjectの形だけを見せます。
void Object3d::DrawOccludedSilhouette(const Vector4& color)
{
	if (!model_ || !object3dCommon_ || !gpuData_) {
		return;
	}

	ID3D12GraphicsCommandList* commandList = object3dCommon_->GetDxCommon()->GetCommandList();
	if (isSkeletal_) {
		// 骨ありModelも通常描画と同じ変形済み頂点を使うため、Animationの形がそのまま残ります。
		object3dCommon_->SetSkinningComputeSetting();
		model_->DispatchSkinning(skinCluster_);
	}

	object3dCommon_->SetOccludedSilhouetteDrawSetting();
	gpuData_->BindForOccludedSilhouetteDraw(commandList, color);
	if (isSkeletal_) {
		model_->DrawSkinned(skinCluster_, textureSrvIndexOverride_);
		return;
	}
	model_->Draw(textureSrvIndexOverride_, textureOverrideMaterialName_.empty() ? nullptr : &textureOverrideMaterialName_);
}
// 反射Textureを鏡面用Pipelineで描画し、行列と反射情報を固定できなければ描画しません。
void Object3d::DrawMirror(
	uint32_t reflectionTextureSrvIndex,
	const Matrix4x4& reflectionViewProjection)
{
	if (!model_ || reflectionTextureSrvIndex == UINT32_MAX || !gpuData_) {
		return;
	}

	ID3D12GraphicsCommandList* commandList = object3dCommon_->GetDxCommon()->GetCommandList();
	object3dCommon_->SetMirrorDrawSetting();
	if (!gpuData_->BindForMirrorDraw(
		commandList,
		reflectionViewProjection,
		{ 0.96f, 0.98f, 1.0f, 1.0f })) {
		return;
	}
	commandList->SetGraphicsRootDescriptorTable(
		2,
		Engine::SrvManager::GetInstance()->GetGPUDescriptorHandle(reflectionTextureSrvIndex));
	model_->DrawGeometry();
}

// Factoryなどが読込み済みモデルを名前で探し、このObject3dの見た目として設定します。
void Object3d::SetModel(const std::string& filePath)
{
	// モデルマネージャからモデルを検索してセットする
	model_ = Engine::ModelManager::GetInstance()->FindModel(filePath);
	modelName_ = filePath;
}

// Playerの左右切替で未登録モデルを選ばないよう、存在を確認してから見た目だけ変更します。
bool Object3d::SetLoadedModel(const std::string& filePath)
{
	if (isSkeletal_ || !Engine::ModelManager::GetInstance()->FindModel(filePath)) {
		return false;
	}
	SetModel(filePath);
	return true;
}

// 読込成功した画像だけを適用し、生成側が欠損を見逃さないよう成否を返します。
bool Object3d::SetTextureOverride(const std::string& texturePath)
{
	Engine::TextureManager* textureManager = Engine::TextureManager::GetInstance();
	if (!textureManager->LoadTexture(texturePath)) {
		Logger::Log("Object3d: texture override load failed: " + texturePath);
		return false;
	}
	textureSrvIndexOverride_ = textureManager->GetSrvIndex(texturePath);
	textureOverrideMaterialName_.clear();
	return true;
}

// 指定材質の存在と画像読込を確認し、共有モデルや他の材質を変更しません。
bool Object3d::SetTextureOverrideForMaterial(const std::string& materialName, const std::string& texturePath)
{
	if (!model_ || isSkeletal_ || materialName.empty()) {
		return false;
	}
	const auto& materials = model_->GetModelData().materials;
	const auto found = std::find_if(materials.begin(), materials.end(),
		[&materialName](const Engine::Model::MaterialData& material) { return material.name == materialName; });
	if (found == materials.end()) {
		Logger::Log("Object3d: material not found for texture override: " + materialName);
		return false;
	}
	Engine::TextureManager* textureManager = Engine::TextureManager::GetInstance();
	if (!textureManager->LoadTexture(texturePath)) {
		Logger::Log("Object3d: material texture override load failed: " + texturePath);
		return false;
	}
	textureSrvIndexOverride_ = textureManager->GetSrvIndex(texturePath);
	textureOverrideMaterialName_ = materialName;
	return true;
}

// Debugの手持ち球が従来行っていた共有Modelの変更を明示し、他のModel編集経路は公開しません。
void Object3d::SetSharedModelTexture(const std::string& texturePath)
{
	if (model_) {
		model_->SetTexture(texturePath);
	}
}

// 共用の材質ではなくObject専用の値を変更し、他のplane.objへ影響させません。
void Object3d::SetBackFaceBrightness(float brightness)
{
	if (gpuData_) {
		gpuData_->SetBackFaceBrightness(std::clamp(brightness, 0.0f, 1.0f));
	}
}

// 共有ModelのMaterialを触らず、このObjectだけの透明度とPipeline選択をそろえます。
void Object3d::SetOpacity(float opacity)
{
	opacity_ = std::clamp(opacity, 0.0f, 1.0f);
	if (gpuData_) {
		gpuData_->SetOpacity(opacity_);
	}
}

// 影用の板だけを白黒マスクとして描き、通常モデルのLight計算を維持します。
void Object3d::SetContactShadowMask(bool enabled)
{
	contactShadowMask_ = enabled;
	if (gpuData_) {
		gpuData_->SetContactShadowMask(enabled);
	}
}

// 個体ごとの反射を弱める・強めるため、共有材質ではなくObject専用Constant Bufferを変更します。
void Object3d::SetSpecularGlow(float specularBoost, float glowIntensity)
{
	if (gpuData_) {
		gpuData_->SetSpecularGlow(
			std::clamp(specularBoost, 0.0f, 16.0f),
			std::clamp(glowIntensity, 0.0f, 4.0f));
	}
}

// 共有材質を変えず、Player個体だけの輪郭光とリボンの縁の白さをGPUへ渡します。
void Object3d::SetGhostRim(float intensity, float ribbonRimScale)
{
	if (gpuData_) {
		gpuData_->SetGhostRim(
			std::clamp(intensity, 0.0f, 2.0f),
			std::clamp(ribbonRimScale, 0.0f, 1.0f));
	}
}

// モデルのローカル向きでなく世界方向を渡し、Playerが振り向いても光源側を固定します。
void Object3d::SetLightWarning(const Vector3& worldDirection, float strength)
{
	if (gpuData_) {
		const Vector3 direction = Length(worldDirection) > 0.0001f
			? Normalize(worldDirection) : Vector3{ 0.0f, 0.0f, 1.0f };
		gpuData_->SetLightWarning(direction, std::clamp(strength, 0.0f, 1.0f));
	}
}

// Sceneから渡された平行光を、このObject3dのGPU描画データへ設定します。
void Object3d::SetDirectionalLight(const DirectionalLight& light)
{
	if (gpuData_) {
		gpuData_->SetDirectionalLight(light);
	}
}

// Sceneから渡された点光源を、このObject3dのGPU描画データへ設定します。
void Object3d::SetPointLight(const PointLight& light)
{
	if (gpuData_) {
		gpuData_->SetPointLight(light);
	}
}

// Sceneから渡されたSpotLight一灯を、このObject3dのGPU描画データへ設定します。
void Object3d::SetSpotLight(const SpotLight& light)
{
	if (gpuData_) {
		gpuData_->SetSpotLight(light);
	}
}

// Sceneから渡された複数のSpotLightを、このObject3dのGPU描画データへ設定します。
void Object3d::SetSpotLights(const std::array<SpotLight, kMaximumSpotLightCount>& lights)
{
	if (gpuData_) {
		gpuData_->SetSpotLights(lights);
	}
}

// Inspectorなどが現在の平行光設定を読むため、GPU描画データから取得します。
const Object3d::DirectionalLight& Object3d::GetDirectionalLight() const
{
	static const DirectionalLight kDefaultLight{};
	return gpuData_ ? gpuData_->GetDirectionalLight() : kDefaultLight;
}

// SkeletalモデルだけにSkinClusterを作り、未完成ならFactoryへ失敗を返します。
bool Object3d::InitializeAnimation()
{
	// モデルが未設定なら骨を作れないため、既存のAnimation状態を触らずに戻ります。
	if (!model_) {
		return false;
	}
	const Engine::Model::ModelData& modelData = model_->GetModelData();
	ReleaseSkinClusterDescriptors();
	if (modelData.skinClusterData.empty()) {
		skeleton_ = {};
		skinCluster_ = {};
		isSkeletal_ = false;
		isAnimating_ = false;
		return true;
	}

	//モデルの階層構造からスケルトンを生成
	skeleton_ = model_->CreateSkeleton(modelData.rootNode);
	//ジョイントがあればスケルトンモデルとして扱う
	isSkeletal_ = !skeleton_.joints.empty();

	if (isSkeletal_) {
		constexpr uint32_t kSkinClusterDescriptorCount = 4;
		if (!Engine::SrvManager::GetInstance()->CanAllocate(kSkinClusterDescriptorCount)) {
			skeleton_ = {};
			skinCluster_ = {};
			isSkeletal_ = false;
			isAnimating_ = false;
			Logger::Log("Object3d: no descriptors available for SkinCluster.");
			return false;
		}
		//スケルトンがあるならSkinClusterも作成する
		// （引数の descriptorHeap や device は DxCommon 等から引っ張ってくる）
		auto device = object3dCommon_->GetDxCommon()->GetDevice();
		if (!device) {
			Logger::Log("Object3d: DirectX device is unavailable for SkinCluster.");
			skeleton_ = {};
			isSkeletal_ = false;
			isAnimating_ = false;
			return false;
		}
		auto srvHeap = Engine::SrvManager::GetInstance()->GetDescriptorHeap();
		uint32_t descriptorSize = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

		if (!model_->CreateSkinCluster(device, skeleton_, modelData, srvHeap, descriptorSize, skinCluster_)) {
			skeleton_ = {};
			isSkeletal_ = false;
			isAnimating_ = false;
			return false;
		}
		model_->Update(skeleton_);
		model_->Update(skinCluster_, skeleton_);
	}
	else
	{
		isSkeletal_ = false;//アニメーションしないモデルはfalse
	}
	return true;
}

// SkinClusterが確保したSRV/UAVの番号を返却し、再初期化や破棄後に残さないようにします。
void Object3d::ReleaseSkinClusterDescriptors()
{
	auto freeIndex = [](uint32_t& index) {
		if (index != UINT32_MAX) {
			Engine::SrvManager::GetInstance()->Free(index);
			index = UINT32_MAX;
		}
	};

	freeIndex(skinCluster_.paletteSrvIndex);
	freeIndex(skinCluster_.inputVertexSrvIndex);
	freeIndex(skinCluster_.influenceSrvIndex);
	freeIndex(skinCluster_.outputVertexUavIndex);
	skinCluster_ = {};
}

// 指定AnimationをこのObjectへ設定し、再生時間を先頭へ戻します。
void Object3d::PlayAnimation(const Engine::Model::Animation& animation)
{
	currentAnimation_ = animation;
	animationTime_ = 0.0f;
	animationReturnState_.Reset();
	isAnimating_ = true;
	if (model_ && isSkeletal_) {
		model_->BuildAnimationMapping(skeleton_, currentAnimation_);
	}
}

// 借りている共有Modelの環境反射率を変更します。同じModelの別Objectにも及ぶため区別します。
void Object3d::SetEnvironmentCoefficient(float coefficient) {
	if (model_) {
		model_->SetEnvironmentCoefficient(coefficient);
	}
}

// 借りている共有Modelの環境反射率を返し、個体専用の値とは誤認しないようにします。
float Object3d::GetEnvironmentCoefficient() const {
	if (model_) {
		return model_->GetEnvironmentCoefficient();
	}
	return 0.0f;
}
} // namespace Engine
