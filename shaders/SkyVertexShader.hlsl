#include "Common.hlsli"

SkyPixelShaderInput main(VertexShaderInput input)
{
    SkyPixelShaderInput output;
    float4 position = mul(float4(input.position, 1.0f), model);
    // 메인 패스와 b1을 공유하고 하늘에는 카메라 회전만 적용한다.
    float4 viewPosition = float4(mul(position.xyz, (float3x3)view), position.w);
    output.position = mul(viewPosition, projection);
    // 구가 카메라 중심에 있으므로 모델 좌표 위치가 곧 카메라에서 그 하늘
    // 점을 보는 방향이다.
    output.direction = input.position;
    return output;
}
