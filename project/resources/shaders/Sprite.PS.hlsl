#include "Sprite.hlsli"

// スプライトのUV変換とテクスチャ・マテリアル色の合成を行う。
struct Material
{
    float32_t4 color;
    int32_t enableLighting;
    float32_t luminanceAlpha;
    float32_t2 padding;
    float32_t4x4 uvTransform;
};

ConstantBuffer<Material> gMaterial : register(b0);

Texture2D<float32_t4> gTexture : register(t0);
SamplerState gSampler : register(s0);

struct PixelShaderOutput
{
    float32_t4 color : SV_TARGET0;
};

PixelShaderOutput main(VertexShaderOutput input)
{
    PixelShaderOutput output;
    
    // UVトランスフォームを適用
    float32_t4 transformedUV = mul(float32_t4(input.texcoord, 0.0f, 1.0f), gMaterial.uvTransform);
    // テクスチャの色を取得
    float32_t4 textureColor = gTexture.Sample(gSampler, transformedUV.xy);
    
    //マテリアルカラー × テクスチャカラー を出力（ライティングなし）
	// マテリアル色を乗算することで、テクスチャを差し替えずに色を調整できる。
	output.color = gMaterial.color * textureColor;
    // 黒背景の光画像は明るさを透明度に変え、指定されたSpriteだけ背景を透かす。
    if (gMaterial.luminanceAlpha > 0.5f)
    {
        output.color = float32_t4(gMaterial.color.rgb, textureColor.r * textureColor.a * gMaterial.color.a);
    }

    // アルファが0なら描画しない
    if (output.color.a == 0.0f)
    {
        discard;
    }
    
    return output;
}
