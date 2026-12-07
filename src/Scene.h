#pragma once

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
