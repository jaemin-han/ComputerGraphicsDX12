#pragma once

#include <d3d12.h>

#include <cstddef>
#include <vector>

#include "ConstantBuffers.h"
#include "Mesh.h"

struct SceneItem {
    std::size_t meshIndex;
    DirectX::XMFLOAT4X4 world;
    Material material;
};

// 같은 메시를 여러 장면 항목이 공유한다.
struct Scene {
    std::vector<Mesh> meshes;
    std::vector<SceneItem> items;
};

// 기본 데모 장면(재질 구 10개 격자와 바닥)을 만든다.
Scene CreateDemoScene(ID3D12Device *device);
