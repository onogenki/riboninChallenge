struct LaserData
{
    float32_t4x4 viewProjection;
    float32_t4 color;
    float32_t softGlowMode;
    float32_t sourceMarkerTime;
};

ConstantBuffer<LaserData> gLaser : register(b0);

struct PixelShaderInput
{
    float32_t4 position : SV_POSITION;
    float32_t2 texcoord : TEXCOORD0;
    float32_t intensity : TEXCOORD1;
};

// 時間ごとに形と発生時刻を変え、発射元の短い電撃を作ります。
float HashSpark(float value)
{
    return frac(sin(value * 127.1f + 13.7f) * 43758.5453f);
}

float SourceElectricity(float2 centered, float time)
{
    const float interval = 0.85f;
    float cycle = floor(time / interval);
    float phase = time - cycle * interval;
    float start = 0.08f + HashSpark(cycle + 3.0f) * 0.58f;
    float pulse = smoothstep(start, start + 0.025f, phase) *
        (1.0f - smoothstep(start + 0.10f, start + 0.16f, phase));
    float electricity = 0.0f;
    for (int index = 0; index < 3; ++index)
    {
        float seed = cycle * 7.0f + float(index) * 19.0f;
        float angle = HashSpark(seed + 1.0f) * 6.2831853f;
        float2 direction = float2(cos(angle), sin(angle));
        float along = dot(centered, direction);
        float across = dot(centered, float2(-direction.y, direction.x));
        float tip = 0.77f + HashSpark(seed + 2.0f) * 0.19f;
        float stepPosition = (along - 0.49f) * 11.0f;
        float cell = floor(stepPosition);
        float offset0 = (HashSpark(seed + cell * 3.0f + 4.0f) - 0.5f) * 0.10f;
        float offset1 = (HashSpark(seed + (cell + 1.0f) * 3.0f + 4.0f) - 0.5f) * 0.10f;
        float zigzag = lerp(offset0, offset1, frac(stepPosition));
        float shape = 1.0f - smoothstep(0.008f, 0.024f, abs(across - zigzag));
        float ends = smoothstep(0.48f, 0.54f, along) * (1.0f - smoothstep(tip - 0.08f, tip, along));
        electricity = max(electricity, shape * ends);
    }
    return electricity * pulse;
}
float32_t4 main(PixelShaderInput input) : SV_TARGET0
{
    // 光線から少し離れた場所を、白い風が先端から光源へゆっくり流れます。
    if (gLaser.softGlowMode > 2.5f)
    {
        // 光源からの距離を使うため、鏡から外れても風の位置が跳びません。
        float signedX = input.texcoord.x * 2.0f - 1.0f;
        float sway = 0.025f * sin(input.texcoord.y * 2.0f + gLaser.sourceMarkerTime * 0.25f);
        float across = 1.0f - smoothstep(0.012f, 0.042f, abs(abs(signedX - sway) - 0.65f));
        // 小さな風を光源へ向けてゆっくり流し、線の長さが変わっても位相を保ちます。
        float distanceY = abs(frac((input.texcoord.y + gLaser.sourceMarkerTime * 0.20f) / 8.0f) - 0.5f) * 8.0f;
        float along = 1.0f - smoothstep(0.20f, 0.45f, distanceY);
        return float4(1.0f, 1.0f, 1.0f, saturate(across * along * (1.0f - saturate(input.intensity)) * 0.020f));
    }
    // 減速中は背景の上へ暗い元の色を重ね、細くなっただけに見えないようにします。
    if (gLaser.softGlowMode > 1.5f)
    {
        if (input.texcoord.y >= 2.0f) { return float4(0.0f, 0.0f, 0.0f, 0.0f); }
        float edge = abs(input.texcoord.x * 2.0f - 1.0f);
        float shape = 1.0f - smoothstep(0.20f, 0.55f, edge);
        float ends = smoothstep(0.0f, 0.08f, input.texcoord.y) *
            (1.0f - smoothstep(0.92f, 1.0f, input.texcoord.y));
        float amount = 1.0f - saturate(input.intensity);
        return float4(gLaser.color.rgb * 0.25f, shape * ends * amount * gLaser.color.a * 0.62f);
    }
    // 接近は淡いLight色、接触した中心はLight本来の色で表示します。
    if (input.texcoord.y >= 4.0f)
    {
        float encodedY = input.texcoord.y - 4.0f;
        int direction = min((int)floor(encodedY), 3);
        float2 centered = float2(input.texcoord.x, frac(encodedY)) * 2.0f - 1.0f;
        if (input.intensity < 0.0f)
        {
            float impact = 1.0f - smoothstep(0.25f, 1.0f, length(centered));
            return float4(gLaser.color.rgb, saturate(impact * gLaser.color.a * -input.intensity));
        }
        // 鏡面上の進行方向を使い、Lightの先端に向かうほど帯を広げます。
        bool vertical = direction < 2;
        float along = vertical ? centered.y : centered.x;
        if (direction == 0 || direction == 2) { along = -along; }
        float across = vertical ? centered.x : centered.y;
        float width = lerp(0.30f, 0.90f, saturate(along * 0.5f + 0.5f));
        float shape = (1.0f - smoothstep(width * 0.25f, width, abs(across))) *
            (1.0f - smoothstep(0.6f, 1.0f, abs(along)));
        float3 paleColor = lerp(gLaser.color.rgb, float3(1.0f, 1.0f, 1.0f), 0.20f);
        return float4(paleColor, saturate(shape * 0.42f * gLaser.color.a * input.intensity));
    }    // 発射元はモデルが中心になるため、周囲にだけ控えめな白い光を残します。
    if (input.texcoord.y >= 2.0f)
    {
        float2 uv = float2(input.texcoord.x, input.texcoord.y - 2.0f);
        float radius = length(uv * 2.0f - 1.0f);
        float halo = smoothstep(0.30f, 0.55f, radius) * (1.0f - smoothstep(0.55f, 1.0f, radius));
        float electricity = SourceElectricity(uv * 2.0f - 1.0f, gLaser.sourceMarkerTime);
        float alpha = saturate((halo * 0.18f + electricity * 0.80f) * gLaser.color.a);
        float3 sparkColor = lerp(float3(0.92f, 0.97f, 1.0f), float3(1.0f, 0.98f, 0.73f), electricity);
        return float4(sparkColor, alpha);
    }
    if (gLaser.softGlowMode > 0.5f)
    {
        // Playerの体の近くも淡い青白さに抑え、モデルの輪郭と背景を見分けられるようにします。
        float32_t2 centered = input.texcoord * 2.0f - 1.0f;
        float32_t distanceFromCenter = length(centered);
        float32_t whiteGlow = 1.0f - smoothstep(0.60f, 0.92f, distanceFromCenter);
        float32_t blueGlow = 1.0f - smoothstep(0.70f, 1.0f, distanceFromCenter);
        float32_t3 glowColor = lerp(float32_t3(0.42f, 0.64f, 1.0f), gLaser.color.rgb, whiteGlow);
        float32_t glowAlpha = (whiteGlow * 0.55f + blueGlow * 0.45f) * gLaser.color.a;
        return float32_t4(glowColor, saturate(glowAlpha));
    }
    // 0が帯の中心、1が縁です。縁を徐々に透明にして光の体積感を作ります。
    float edgeDistance = abs(input.texcoord.x * 2.0f - 1.0f);
    float outerGlow = 1.0f - smoothstep(0.20f, 1.0f, edgeDistance);
    float coreGlow = 1.0f - smoothstep(0.0f, 0.24f, edgeDistance);

    // 線分の端を少し弱め、直方体ではなく発光している帯に見せます。
    float endFade = smoothstep(0.0f, 0.08f, input.texcoord.y) *
        (1.0f - smoothstep(0.92f, 1.0f, input.texcoord.y));
    float brightness = (outerGlow * 0.35f + coreGlow * 1.20f) * endFade;
    float alpha = (outerGlow * 0.22f + coreGlow * 0.68f) * endFade * gLaser.color.a;

    // 加算合成へ半透明の色を渡し、背景の形を残したまま明るい中心線を重ねます。
    // 減速中は色相を保ったまま暗くし、速度の復帰と一緒に明るさを戻します。
    float32_t3 slowedColor = gLaser.color.rgb * (1.0f - (1.0f - saturate(input.intensity)) * 0.22f);
    return float32_t4(slowedColor * brightness, saturate(alpha));
}
