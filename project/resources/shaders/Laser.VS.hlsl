struct LaserData
{
    float32_t4x4 viewProjection;
    float32_t4 color;
    float32_t softGlowMode;
    float32_t sourceMarkerTime;
};

ConstantBuffer<LaserData> gLaser : register(b0);

struct VertexShaderInput
{
    float32_t4 position : POSITION0;
    float32_t2 texcoord : TEXCOORD0;
};

struct VertexShaderOutput
{
    float32_t4 position : SV_POSITION;
    float32_t2 texcoord : TEXCOORD0;
    float32_t intensity : TEXCOORD1;
};

VertexShaderOutput main(VertexShaderInput input)
{
    VertexShaderOutput output;
    // wは鏡の予兆の強さとして使うため、位置計算には常に1を渡します。
    output.position = mul(float32_t4(input.position.xyz, 1.0f), gLaser.viewProjection);
    // 帯の左右端と長さ方向の位置をPixelShaderへ渡し、透明な縁を計算できるようにします。
    output.texcoord = input.texcoord;
    output.intensity = input.position.w;
    return output;
}
