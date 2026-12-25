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
    // 接触点は細い光が不規則に瞬き、空中終点は控えめな光で距離を示します。
    if (gLaser.softGlowMode > 5.5f)
    {
        float2 p = input.texcoord * 2.0f - 1.0f;
        float radius = length(p);
        float flashy = step(1.5f, input.intensity);
        float impact = saturate(input.intensity - flashy * 2.0f);
        float core = 1.0f - smoothstep(0.0f, 0.18f, radius);
        float halo = 1.0f - smoothstep(0.05f, 0.85f, radius);
        // 鏡にも反射にも関係しない終点は、以前の控えめな表示を保ちます。
        if (flashy < 0.5f)
        {
            float cycle = floor(gLaser.sourceMarkerTime * 9.0f);
            float rays = 0.0f;
            for (int i = 0; i < 5; ++i)
            {
                float seed = cycle * 17.0f + float(i) * 13.0f;
                float angle = HashSpark(seed) * 6.2831853f;
                float2 direction = float2(cos(angle), sin(angle));
                float along = dot(p, direction);
                float across = abs(dot(p, float2(-direction.y, direction.x)));
                float rayLength = 0.35f + 0.48f * HashSpark(seed + 3.0f);
                float ray = (1.0f - smoothstep(0.012f, 0.045f, across)) *
                    smoothstep(0.05f, 0.18f, along) * (1.0f - smoothstep(rayLength - 0.15f, rayLength, along));
                rays = max(rays, ray);
            }
            float alpha = impact * (core * 0.85f + halo * 0.17f + rays * 0.75f) +
                (1.0f - impact) * (core * 0.32f + halo * 0.12f);
            float3 tint = lerp(gLaser.color.rgb, float3(1.0f, 1.0f, 1.0f), 0.35f + core * 0.45f);
            return float4(tint, saturate(alpha * gLaser.color.a));
        }
        // 接触点と反射後の先端は、複数の短い火花が外へ走ります。
        float clock = gLaser.sourceMarkerTime * 3.2f;
        float rays = 0.0f;
        float sparks = 0.0f;
        for (int i = 0; i < 10; ++i)
        {
            float lane = float(i);
            float cycle = floor(clock + lane * 0.37f);
            float age = frac(clock + lane * 0.37f);
            float seed = cycle * 19.0f + lane * 17.0f;
            float angle = HashSpark(seed) * 6.2831853f;
            float2 direction = float2(cos(angle), sin(angle));
            float along = dot(p, direction);
            float across = abs(dot(p, float2(-direction.y, direction.x)));
            float distance = lerp(0.20f, 0.86f, age);
            float life = smoothstep(0.0f, 0.12f, age) * (1.0f - smoothstep(0.72f, 1.0f, age));
            float streak = (1.0f - smoothstep(0.018f, 0.048f, across)) *
                (1.0f - smoothstep(0.04f, 0.16f, abs(along - distance))) * life;
            float2 sparkPosition = direction * distance;
            float dotGlow = (1.0f - smoothstep(0.015f, 0.065f, length(p - sparkPosition))) * life;
            rays = max(rays, streak);
            sparks = max(sparks, dotGlow);
        }
        // 空中終点は明るい十字ときらめきで、途切れる位置を示します。
        float crossX = (1.0f - smoothstep(0.02f, 0.11f, abs(p.y))) * (1.0f - smoothstep(0.14f, 0.68f, abs(p.x)));
        float crossY = (1.0f - smoothstep(0.02f, 0.11f, abs(p.x))) * (1.0f - smoothstep(0.14f, 0.68f, abs(p.y)));
        float alpha = impact * (core * 0.90f + halo * 0.13f + rays * 1.2f + sparks) +
            (1.0f - impact) * (core * 0.85f + halo * 0.30f + max(crossX, crossY) * 0.70f + rays * 0.38f + sparks * 0.28f);
        float3 tint = lerp(gLaser.color.rgb, float3(1.0f, 1.0f, 1.0f), saturate(0.40f + core * 0.45f + impact * (rays + sparks) * 0.35f));
        return float4(tint, saturate(alpha * gLaser.color.a));
    }
    // 床上の淡い連続線は反射光の真下を示し、光が実際に床へ当たった印とは分けます。
    if (gLaser.softGlowMode > 4.5f)
    {
        float edge = 1.0f - smoothstep(0.45f, 1.0f, abs(input.texcoord.x * 2.0f - 1.0f));
        float3 guideColor = lerp(gLaser.color.rgb, float3(1.0f, 1.0f, 1.0f), 0.25f);
        return float4(guideColor, saturate(edge * gLaser.color.a * 0.25f));
    }
    // 記録された照射位置は、光線の色を保ちつつ周囲へ滑らかに消えます。
    if (gLaser.softGlowMode > 3.5f)
    {
        float2 centered = input.texcoord * 2.0f - 1.0f;
        float falloff = 1.0f - smoothstep(0.0f, 1.0f, length(centered));
        float strong = step(1.5f, input.intensity);
        float intensity = input.intensity - strong * 2.0f;
        return float4(gLaser.color.rgb, saturate(falloff * intensity * gLaser.color.a * lerp(0.16f, 0.80f, strong)));
    }
    // 光線から少し離れた場所を、白い風が先端から光源へゆっくり流れます。
    if (gLaser.softGlowMode > 2.5f)
    {
        // 光源からの距離で流すため、鏡から外れても風の位置が跳びません。
        float signedX = input.texcoord.x * 2.0f - 1.0f;
        float wind = 0.0f;
        for (int side = 0; side < 2; ++side)
        {
            // 左右と区間ごとに位置を変え、短い風が同じ高さに並ばないようにします。
            float lane = float(side);
            float progress = input.texcoord.y + gLaser.sourceMarkerTime * 0.28f + lane * 1.7f;
            float cell = floor(progress / 6.0f);
            float seed = cell * 13.0f + lane * 31.0f;
            float center = 2.1f + HashSpark(seed + 4.0f) * 1.8f;
            float distanceY = abs(progress - cell * 6.0f - center);
            float along = 1.0f - smoothstep(0.0f, 0.65f, distanceY);
            // sinの緩急を使い、風ごとに違う位相で左右へゆったり揺らします。
            float phase = HashSpark(seed + 7.0f) * 6.2831853f;
            float sway = 0.10f * sin(gLaser.sourceMarkerTime * 0.38f + phase + distanceY * 1.5f);
            float laneCenter = lerp(-0.65f, 0.65f, lane) + sway;
            // 風の端をぼかし、くっきりした線ではなく薄い霧にします。
            float across = 1.0f - smoothstep(0.0f, 0.13f, abs(signedX - laneCenter));
            wind = max(wind, across * along);
        }
        return float4(1.0f, 1.0f, 1.0f, saturate(wind * (1.0f - saturate(input.intensity)) * 0.020f));
    }
    // 減速中は背景の上へ暗い元の色を重ね、細くなっただけに見えないようにします。
    if (gLaser.softGlowMode > 1.5f)
    {
        if (input.texcoord.y >= 2.0f) { return float4(0.0f, 0.0f, 0.0f, 0.0f); }
        float edge = abs(input.texcoord.x * 2.0f - 1.0f);
        float shape = 1.0f - smoothstep(0.20f, 0.55f, edge);
        float ends = input.texcoord.y < 0.0f ? 1.0f : smoothstep(0.0f, 0.08f, input.texcoord.y) *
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
            // 反射しない接触は従来の色だけにし、強い火花を重ねません。
            bool reflects = input.intensity > -1.5f;
            float spark = reflects ? SourceElectricity(centered, gLaser.sourceMarkerTime) : 0.0f;
            float3 impactColor = lerp(gLaser.color.rgb, float3(1.0f, 1.0f, 1.0f), spark * 0.6f);
            return float4(impactColor, saturate((impact + spark * 0.75f) * gLaser.color.a * saturate(-input.intensity)));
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
    // 反射光の距離に沿って淡い光を流し、向けた先と進行方向を示します。
    if (input.texcoord.y < 0.0f)
    {
        float distanceFromMirror = -input.texcoord.y;
        float edge = abs(input.texcoord.x * 2.0f - 1.0f);
        float outer = 1.0f - smoothstep(0.2f, 1.0f, edge);
        float core = 1.0f - smoothstep(0.0f, 0.24f, edge);
        float flow = pow(saturate(0.5f + 0.5f * cos(distanceFromMirror * 2.1f - gLaser.sourceMarkerTime * 3.0f)), 5.0f);
        float strength = 0.78f + flow * 0.35f;
        float3 color = gLaser.color.rgb * (1.0f - (1.0f - saturate(input.intensity)) * 0.22f);
        return float4(color * (outer * 0.35f + core * 1.20f) * strength,
            saturate((outer * 0.22f + core * 0.68f) * strength * gLaser.color.a));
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
