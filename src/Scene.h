#pragma once

#include <d3d12.h>
#include <wrl/client.h>

#include <cstddef>
#include <vector>

#include "ConstantBuffers.h"
#include "Mesh.h"
#include "Texture.h"

inline constexpr std::size_t kNoTexture = ~std::size_t(0);

struct MaterialTextures {
    // Scene::textures의 인덱스다. kNoTexture면 흰색 SRV를 쓴다.
    std::size_t baseColor = kNoTexture;
    std::size_t metallicRoughness = kNoTexture;
    std::size_t emissive = kNoTexture;
    std::size_t occlusion = kNoTexture;
    std::size_t normal = kNoTexture;
};

struct SceneItem {
    std::size_t meshIndex = 0;
    DirectX::XMFLOAT4X4 world = {};
    Material material = {};
    MaterialTextures textures;
};

// 같은 메시와 텍스처를 여러 장면 항목이 공유한다.
struct Scene {
    std::vector<Mesh> meshes;
    std::vector<Texture> textures;
    std::vector<SceneItem> items;
};

// 기본 데모 장면(재질 구 10개 격자와 바닥)을 만든다.
Scene CreateDemoScene(
    ID3D12Device *device, ID3D12GraphicsCommandList *commandList,
    std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> &uploadBuffers);
