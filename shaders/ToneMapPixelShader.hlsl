#include "Common.hlsli"

Texture2D<float4> hdrScene : register(t4);

// Copyright 2024 The Khronos Group, Inc. (Apache-2.0)
// PBR_Neutral/pbrNeutral.glsl을 HLSL로 옮겼다.
// https://github.com/KhronosGroup/ToneMapping
// 기준 리비전 180b1a7bddec33f73fe41712a2963cc3ad8e5547
// 라이선스 전문은 docs/licenses/Apache-2.0.txt에 있다.
float3 PbrNeutralToneMap(float3 color)
{
    const float startCompression = 0.8 - 0.04;
    const float desaturation = 0.15;

    const float minChannel = min(color.r, min(color.g, color.b));
    const float offset = minChannel < 0.08
        ? minChannel - 6.25 * minChannel * minChannel
        : 0.04;
    color -= offset;

    const float peak = max(color.r, max(color.g, color.b));
    if (peak >= startCompression)
    {
        const float range = 1.0 - startCompression;
        const float newPeak =
            1.0 - range * range / (peak + range - startCompression);
        color *= newPeak / peak;
        const float blend = 1.0 - 1.0 / (desaturation * (peak - newPeak) + 1.0);
        color = lerp(color, newPeak.xxx, blend);
    }
    return color;
}

float4 main(float4 position : SV_POSITION) : SV_TARGET
{
    // HDR 텍스처와 뷰포트 크기가 같으므로 픽셀 좌표로 텍셀을 읽는다.
    float4 hdr = hdrScene.Load(int3(int2(position.xy), 0));
    if (debugView == 0)
        hdr.rgb = PbrNeutralToneMap(max(hdr.rgb, 0.0));
    return hdr;
}
