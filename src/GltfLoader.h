#pragma once

#include <d3d12.h>
#include <wrl/client.h>

#include <filesystem>
#include <vector>

#include "Scene.h"

// glTF 2.0 파일을 읽어 LH + CW 규약의 평탄한 Scene으로 반환한다.
Scene LoadGltfScene(
    ID3D12Device *device, ID3D12GraphicsCommandList *commandList,
    const std::filesystem::path &path,
    std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> &uploadBuffers);
