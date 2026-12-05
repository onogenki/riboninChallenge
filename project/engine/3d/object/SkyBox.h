#pragma once
#include <d3d12.h>
#include <wrl.h>
#include <string>
#include "Matrix4x4.h"
#include "Vector4.h"
#include "Vector2.h"
#include "Vector3.h"

namespace Engine { class DirectXCommon; }
namespace Engine { class Camera; }
namespace Engine { class Object3dCommon; }

namespace Engine
{

// キューブマップを背景として描画し、Cameraの向きに合わせて見える面を更新します。
class SkyBox {
public:
    struct VertexData {
        Vector4 position;
        Vector2 texcoord;
        Vector3 normal;
    };

    struct TransformationMatrix {
        Matrix4x4 WVP;
        Matrix4x4 World;
        Matrix4x4 WorldInverseTranspose;
    };

    struct Material {
        Vector4 color;
        int32_t enableLighting;
        Matrix4x4 uvTransform;
        float shininess;
    };

    // 四つのGPU Bufferを準備できた場合だけ、Factoryへ成功を返します。
    bool Initialize(Engine::DirectXCommon* dxCommon, Engine::Camera* camera);
    void Update();
    void Draw();
    // 通常画面の行列を変えず、指定Cameraから背景を反射Textureへ描きます。
    void DrawForCamera(const Engine::Camera& camera);
    void SetTexture(const std::string& filePath) { texture_ = filePath; }//キューブマップのDDSのパスを指定
    void CreateRootSignature();

private:
    // 初期化途中で失敗した時に、自分のBufferと借用先を外します。
    void ResetResources();
    // Cameraごとに確定した行列を使い、共通の描画処理を行います。
    void DrawWithTransform(D3D12_GPU_VIRTUAL_ADDRESS transformAddress);

    Engine::DirectXCommon* dxCommon_ = nullptr;
    Engine::Camera* camera_ = nullptr;
    Engine::Object3dCommon* object3dCommon_ = nullptr;

    // SkyBox専用の頂点・インデックスリソース
    Microsoft::WRL::ComPtr<ID3D12Resource> vertexBuffer_;
    D3D12_VERTEX_BUFFER_VIEW vertexBufferView_{};
    Microsoft::WRL::ComPtr<ID3D12Resource> indexBuffer_;
    D3D12_INDEX_BUFFER_VIEW indexBufferView_{};
    Microsoft::WRL::ComPtr<ID3D12Resource> transformationResource_;
    TransformationMatrix* transformationData_ = nullptr;
    static constexpr UINT kReflectionFrameCount = 2;
    // 反射描画は一フレーム一回なので、実行中のGPUと行列を共有しないようフレームごとに持ちます。
    Microsoft::WRL::ComPtr<ID3D12Resource> reflectionTransformationResources_[kReflectionFrameCount];
    TransformationMatrix* reflectionTransformationData_[kReflectionFrameCount]{};
    // 座標変換用のリソース（WVP行列用）
    Microsoft::WRL::ComPtr<ID3D12Resource> materialResource_;
    Material* materialData_ = nullptr;

    std::string texture_;
};

}
