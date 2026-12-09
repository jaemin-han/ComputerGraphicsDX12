// 파일 해석은 DirectXTex에 맡기고, GPU로 올리는 과정(텍스처 생성, 업로드 버퍼,
// 복사, 배리어)은 직접 기록한다.

#include "Texture.h"

// DirectXTex.h는 먼저 포함된 d3d12.h를 보고 D3D12용 선언을 켠다.
#include <DirectXTex.h>

#include <cstring>
#include <cwctype>
#include <iostream>
#include <string>
#include <utility>

#include "Util.h"

using Microsoft::WRL::ComPtr;

namespace {

// 외부 에셋의 .DDS 대문자 확장자도 DDS 로더로 분기되게 소문자로 비교한다.
bool HasDdsExtension(const std::filesystem::path &path) {
    std::wstring extension = path.extension().wstring();
    for (wchar_t &ch : extension)
        ch = static_cast<wchar_t>(std::towlower(ch));
    return extension == L".dds";
}

// DDS와 PNG·JPG가 모두 아래 if (srgb)를 지나므로 호출자가 sRGB로 지정하면
// BC1·BC7 같은 DDS도 _SRGB로 표시된다. MakeSRGB는 짝이 되는 _SRGB가 없는
// 포맷(R16G16B16A16_FLOAT 등)은 그대로 돌려주고, srgb가 false라고 이미
// _SRGB인 파일을 선형으로 바꾸지도 않는다.
DirectX::ScratchImage LoadImageFile(const std::filesystem::path &path,
                                    bool srgb, DirectX::TexMetadata &metadata) {
    DirectX::ScratchImage image;
    if (HasDdsExtension(path)) {
        Check(DirectX::LoadFromDDSFile(path.c_str(), DirectX::DDS_FLAGS_NONE,
                                       &metadata, image),
              ("Load texture " + path.string()).c_str());
    } else {
        // 파일 메타데이터의 sRGB 청크에 의존하지 않도록 항상 UNORM RGBA로
        // 읽고, 호출자가 sRGB 색 공간으로 지정한 텍스처만 아래에서 명시적으로
        // _SRGB로 표시한다(WIC_FLAGS_FORCE_SRGB는 저장 전용 플래그다).
        const DirectX::WIC_FLAGS wicFlags =
            DirectX::WIC_FLAGS_FORCE_RGB | DirectX::WIC_FLAGS_IGNORE_SRGB;
        Check(
            DirectX::LoadFromWICFile(path.c_str(), wicFlags, &metadata, image),
            ("Load texture " + path.string()).c_str());
    }

    if (srgb) {
        image.OverrideFormat(DirectX::MakeSRGB(metadata.format));
        metadata = image.GetMetadata();
    }

    return image;
}

ComPtr<ID3D12Resource>
UploadScratchImage(ID3D12Device *device, ID3D12GraphicsCommandList *commandList,
                   const DirectX::ScratchImage &image,
                   const DirectX::TexMetadata &metadata,
                   std::vector<ComPtr<ID3D12Resource>> &uploadBuffers) {
    // 1. 기본 힙에 텍스처를 만든다. 크기, 면 수, 형식, 밉 수는 메타데이터로 지금
    // 정해지고 메모리도 이때 잡히지만, 내용은 비어 있다. 복사 명령의 목적지로
    // 쓸 것이므로 COPY_DEST 상태로 시작한다. 큐브맵은 면 6장짜리 2D 배열이다.
    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = metadata.width;
    desc.Height = static_cast<UINT>(metadata.height);
    desc.DepthOrArraySize = static_cast<UINT16>(metadata.arraySize);
    desc.MipLevels = static_cast<UINT16>(metadata.mipLevels);
    desc.Format = metadata.format;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;

    D3D12_HEAP_PROPERTIES heap = {};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;

    ComPtr<ID3D12Resource> resource;
    Check(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                          D3D12_RESOURCE_STATE_COPY_DEST,
                                          nullptr, IID_PPV_ARGS(&resource)),
          "CreateCommittedResource");

    // 2. 서브리소스(면 × 밉)마다 업로드 버퍼 안의 위치와 줄 간격을 받는다. GPU
    // 복사는 줄의 시작이 256바이트 배수여야 해서 파일의 줄 간격과 다를 수 있다.
    // DirectXTex의 이미지 순서(면마다 밉 순서)는 D3D12 서브리소스 번호와 같다.
    const UINT subresourceCount = static_cast<UINT>(image.GetImageCount());
    std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> layouts(subresourceCount);
    std::vector<UINT> rowCounts(subresourceCount);
    std::vector<UINT64> rowSizes(subresourceCount);
    UINT64 uploadBytes = 0;
    device->GetCopyableFootprints(&desc, 0, subresourceCount, 0, layouts.data(),
                                  rowCounts.data(), rowSizes.data(),
                                  &uploadBytes);

    const ComPtr<ID3D12Resource> upload =
        CreateUploadBuffer(device, uploadBytes);

    BYTE *mapped = nullptr;
    const D3D12_RANGE noRead = {0, 0};
    Check(upload->Map(0, &noRead, reinterpret_cast<void **>(&mapped)), "Map");
    const DirectX::Image *images = image.GetImages();
    for (UINT i = 0; i < subresourceCount; ++i) {
        BYTE *destination = mapped + layouts[i].Offset;
        for (UINT row = 0; row < rowCounts[i]; ++row) {
            std::memcpy(destination + row * layouts[i].Footprint.RowPitch,
                        images[i].pixels + row * images[i].rowPitch,
                        static_cast<size_t>(rowSizes[i]));
        }
    }
    upload->Unmap(0, nullptr);

    // 3. 서브리소스마다 복사 명령을 기록한다. 실제 복사는 커맨드 리스트를
    // 실행할 때 GPU가 한다.
    for (UINT i = 0; i < subresourceCount; ++i) {
        D3D12_TEXTURE_COPY_LOCATION destination = {};
        destination.pResource = resource.Get();
        destination.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        destination.SubresourceIndex = i;

        D3D12_TEXTURE_COPY_LOCATION source = {};
        source.pResource = upload.Get();
        source.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        source.PlacedFootprint = layouts[i];

        commandList->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
    }

    // 4. 이후로는 픽셀 셰이더가 읽기만 하므로 모든 서브리소스(면 × 밉)의
    // 상태를 한 번에 PIXEL_SHADER_RESOURCE로 바꾼다.
    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = resource.Get();
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    commandList->ResourceBarrier(1, &barrier);

    uploadBuffers.push_back(upload);
    return resource;
}

} // namespace

Texture Texture::Load(ID3D12Device *device,
                      ID3D12GraphicsCommandList *commandList,
                      const std::filesystem::path &path,
                      std::vector<ComPtr<ID3D12Resource>> &uploadBuffers,
                      TextureLoadOptions options) {
    DirectX::TexMetadata metadata;
    DirectX::ScratchImage image = LoadImageFile(path, options.srgb, metadata);

    // 2D 텍스처에 밉이 없고 1×1보다 클 때만 CPU에서 전체 밉 체인을 생성한다.
    // 입력 포맷이 IsSRGB()이면 DirectXTex가 TEX_FILTER_SRGB를 기본으로 켜서
    // 선형 공간으로 풀어 필터링한 뒤 다시 _SRGB로 인코딩한다. sRGB 코드값을
    // 그대로 평균하면 검정(0)과 흰색(255)의 평균이 128, 즉 선형 0.216이 되어
    // 먼 밉일수록 어두워진다. 선형으로 평균하면 0.5(코드값 약 188)가 된다.
    if (options.generateMips && !metadata.IsCubemap() &&
        metadata.mipLevels == 1 &&
        (metadata.width > 1 || metadata.height > 1)) {
        DirectX::ScratchImage mipChain;
        Check(DirectX::GenerateMipMaps(image.GetImages(), image.GetImageCount(),
                                       metadata, DirectX::TEX_FILTER_DEFAULT, 0,
                                       mipChain),
              "GenerateMipMaps");
        image = std::move(mipChain);
        metadata = image.GetMetadata();
    }

    std::cout << "Loaded texture: " << path.filename().string() << " ("
              << metadata.width << "x" << metadata.height
              << ", mips=" << metadata.mipLevels
              << ", srgb=" << (DirectX::IsSRGB(metadata.format) ? "yes" : "no")
              << ")" << std::endl;

    Texture texture;
    texture.m_isCubemap = metadata.IsCubemap();
    texture.m_resource = UploadScratchImage(device, commandList, image,
                                            metadata, uploadBuffers);
    return texture;
}

Texture Texture::CreateSolidColor(
    ID3D12Device *device, ID3D12GraphicsCommandList *commandList, uint8_t r,
    uint8_t g, uint8_t b, uint8_t a,
    std::vector<ComPtr<ID3D12Resource>> &uploadBuffers, bool srgb) {
    const DXGI_FORMAT format =
        srgb ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM;
    DirectX::ScratchImage image;
    Check(image.Initialize2D(format, 1, 1, 1, 1), "Initialize2D");
    uint8_t *pixel = image.GetImages()[0].pixels;
    pixel[0] = r;
    pixel[1] = g;
    pixel[2] = b;
    pixel[3] = a;

    Texture texture;
    texture.m_isCubemap = false;
    texture.m_resource = UploadScratchImage(device, commandList, image,
                                            image.GetMetadata(), uploadBuffers);
    return texture;
}

void Texture::CreateShaderResourceView(
    ID3D12Device *device, D3D12_CPU_DESCRIPTOR_HANDLE destination) const {
    const D3D12_RESOURCE_DESC resourceDesc = m_resource->GetDesc();

    D3D12_SHADER_RESOURCE_VIEW_DESC desc = {};
    desc.Format = resourceDesc.Format;
    desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    if (m_isCubemap) {
        // 면 6장짜리 배열을 셰이더가 방향 벡터로 읽는 큐브로 보게 한다.
        desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
        desc.TextureCube.MipLevels = resourceDesc.MipLevels;
    } else {
        desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        desc.Texture2D.MipLevels = resourceDesc.MipLevels;
    }
    device->CreateShaderResourceView(m_resource.Get(), &desc, destination);
}
