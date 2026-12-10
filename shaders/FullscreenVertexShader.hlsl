float4 main(uint vertexId : SV_VertexID) : SV_POSITION
{
    // 뷰포트 전체를 덮도록 두 꼭짓점을 클립 사각형 밖에 둔다.
    const float2 positions[3] = {
        float2(-1.0, -1.0), float2(-1.0, 3.0), float2(3.0, -1.0)
    };
    return float4(positions[vertexId], 0.0, 1.0);
}
