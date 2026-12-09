#pragma once

#include <d3d12.h>
#include <wrl/client.h>

#include <cstdint>
#include <filesystem>
#include <vector>

// 텍스처 로딩 시 색 공간과 밉 체인 생성 여부를 지정한다.
struct TextureLoadOptions {
    bool srgb = false;
    bool generateMips = false;
};

// 기본 힙에 올린 텍스처다. 셰이더가 읽을 view(SRV)는 호출한 쪽이 정한 힙
// 칸에 CreateShaderResourceView()로 만든다.
class Texture {
  public:
    // 텍스처 파일(DDS, PNG, JPG)을 읽어 기본 힙에 텍스처를 만들고, 업로드
    // 버퍼에서 복사하는 명령과 배리어를 commandList에 기록한다. 실제 복사는
    // 커맨드 리스트를 실행할 때 일어나므로, 업로드 버퍼는 uploadBuffers에 넣어
    // 호출한 쪽이 GPU 완료를 기다릴 때까지 살려 둔다.
    static Texture
    Load(ID3D12Device *device, ID3D12GraphicsCommandList *commandList,
         const std::filesystem::path &path,
         std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> &uploadBuffers,
         TextureLoadOptions options = {});

    // 텍스처가 없는 재질용 기본 텍스처처럼 1×1 단색 RGBA 텍스처를 기본 힙에
    // 올린다. 0과 255는 sRGB와 선형 값이 같지만 중간값은 하드웨어 디코딩
    // 여부에 따라 달라진다. 예를 들어 128은 _UNORM이면 0.502, _SRGB면 약
    // 0.216으로 읽힌다. 평평한 기본 노멀 (128, 128, 255)를 _SRGB로 만들면
    // 셰이더의 n * 2 - 1이 (-0.57, -0.57, 1)이 되어 노멀이 크게 기운다.
    // 그래서 노멀처럼 데이터를 담으면 선형(기본값), 알베도처럼 색을 담으면
    // _SRGB를 지정한다.
    static Texture CreateSolidColor(
        ID3D12Device *device, ID3D12GraphicsCommandList *commandList, uint8_t r,
        uint8_t g, uint8_t b, uint8_t a,
        std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> &uploadBuffers,
        bool srgb = false);

    // destination 칸에 이 텍스처를 읽는 SRV를 쓴다. 큐브맵이면 TextureCube로,
    // 아니면 Texture2D로 읽게 한다.
    void
    CreateShaderResourceView(ID3D12Device *device,
                             D3D12_CPU_DESCRIPTOR_HANDLE destination) const;

    ID3D12Resource *Resource() const { return m_resource.Get(); }

  private:
    Microsoft::WRL::ComPtr<ID3D12Resource> m_resource;
    bool m_isCubemap = false;
};
