// C++의 Vertex와 같은 배치다.
struct VertexShaderInput
{
    float3 position : POSITION;
    float3 normal : NORMAL;
    float2 texcoord : TEXCOORD;
    float4 tangent : TANGENT;
};

// C++의 Material과 같은 배치다.
struct Material
{
    float3 albedo;
    float metallic;
    float roughness;
    float normalScale;
    int hasNormalTexture;
    float occlusionStrength;
    float3 emissiveFactor;
    float padding; // C++과 맞춰 다음 b0 멤버는 176바이트 위치에 둔다.
};

// C++의 MeshConstants와 같은 배치다. 드로우마다 루트 파라미터 0이 이 버퍼의
// 주소를 바꾼다. VS는 행렬을, PS는 자기 표면의 재질을 읽는다.
cbuffer MeshConstants : register(b0)
{
    matrix model;
    matrix invTranspose;
    Material material;
    float modelHandedness;
};

// C++의 SpotLight와 같은 배치다.
struct SpotLight
{
    float3 position;
    float fallOffStart;
    float3 radiance; // 빛을 수직으로 받는 면에 들어오는 irradiance다.
    float fallOffEnd;
    float3 direction; // 광원에서 비추는 쪽으로 가는 단위 벡터다.
    float spotPower;  // 클수록 원뿔이 좁다.
    matrix viewProj;  // 그림자 맵을 그린 광원의 view * projection이다.
};

// C++의 PassConstants와 같은 배치다. 그림자는 광원 행렬을 읽는다.
// 하늘과 메인은 카메라 행렬을 공유하며, 조명은 메인 PS에서 읽는다.
cbuffer PassConstants : register(b1)
{
    matrix view;
    matrix projection;
    float3 eyeWorld;
    int debugView;
    SpotLight spotLight;
    int forceMipZero;
};

// 하늘 패스의 VS 출력이다. 큐브맵을 읽을 방향만 넘긴다.
struct SkyPixelShaderInput
{
    float4 position : SV_POSITION;
    float3 direction : TEXCOORD;
};

struct PixelShaderInput
{
    float4 position : SV_POSITION;
    float3 posWorld : POSITION;
    float3 normalWorld : NORMAL;
    float2 texcoord : TEXCOORD;
    float3 tangentWorld : TANGENT;
    nointerpolation float tangentHandedness : TANGENT1;
};
