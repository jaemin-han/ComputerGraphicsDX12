#include "Scene.h"

#include <DirectXMath.h>

#include "Geometry.h"

using namespace DirectX;

namespace {

constexpr float kGroundHalfExtent = 5.0f;
const XMFLOAT3 kGroundCenter = {0.0f, 0.0f, 5.0f};

// 재질 구 격자다. 바닥 위에 두 줄로 늘어놓아 구마다 바로 옆 바닥에 그림자가
// 지게 한다. 앞줄은 비금속, 뒷줄은 금속이고, 가로로 갈수록 roughness가
// 0에서 1로 커진다. 반지름은 Part 3 12.1의 구와 같다.
constexpr int kGridColumns = 5;
constexpr float kGridSphereRadius = 0.4f;
constexpr float kGridSpacing = 1.0f;

struct GridRow {
    float z;
    XMFLOAT3 albedo;
    float metallic;
};

const GridRow kGridRows[] = {
    {4.0f, {0.8f, 0.1f, 0.1f}, 0.0f},   // 빨간 플라스틱
    {5.5f, {1.0f, 0.78f, 0.34f}, 1.0f}, // 금
};

} // namespace

Scene CreateDemoScene(ID3D12Device *device) {
    Scene scene;

    const std::size_t sphereMeshIndex = scene.meshes.size();
    scene.meshes.push_back(Mesh::Create(device, MakeSphere(1.0f, 96, 64)));
    const std::size_t groundMeshIndex = scene.meshes.size();
    scene.meshes.push_back(Mesh::Create(device, MakeSquare()));

    for (const GridRow &row : kGridRows) {
        for (int column = 0; column < kGridColumns; ++column) {
            const float x = (column - (kGridColumns - 1) * 0.5f) * kGridSpacing;
            // 구의 중심을 반지름 높이에 둬서 바닥에 닿게 한다.
            const XMMATRIX world =
                XMMatrixScaling(kGridSphereRadius, kGridSphereRadius,
                                kGridSphereRadius) *
                XMMatrixTranslation(x, kGridSphereRadius, row.z);
            SceneItem item = {};
            item.meshIndex = sphereMeshIndex;
            XMStoreFloat4x4(&item.world, world);
            item.material.albedo = row.albedo;
            item.material.metallic = row.metallic;
            item.material.roughness = float(column) / (kGridColumns - 1);
            scene.items.push_back(item);
        }
    }

    // 정사각형은 -z를 향하므로 x축으로 90도 돌려 위를 향하게 눕힌다.
    const XMMATRIX groundWorld =
        XMMatrixScaling(kGroundHalfExtent, kGroundHalfExtent,
                        kGroundHalfExtent) *
        XMMatrixRotationX(XM_PIDIV2) *
        XMMatrixTranslation(kGroundCenter.x, kGroundCenter.y, kGroundCenter.z);
    SceneItem ground = {};
    ground.meshIndex = groundMeshIndex;
    XMStoreFloat4x4(&ground.world, groundWorld);
    ground.material.albedo = {1.0f, 1.0f, 1.0f};
    ground.material.roughness = 1.0f;
    ground.material.useAlbedoTexture = 1;
    scene.items.push_back(ground);

    return scene;
}
