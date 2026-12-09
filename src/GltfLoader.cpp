#define _CRT_SECURE_NO_WARNINGS
#define CGLTF_IMPLEMENTATION

#include "GltfLoader.h"

#include <DirectXMath.h>
#include <cgltf.h>

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

using namespace DirectX;

namespace {

struct GltfDocument {
    cgltf_data *data = nullptr;

    ~GltfDocument() {
        if (data)
            cgltf_free(data);
    }
};

struct PrimitiveEntry {
    std::size_t meshIndex = 0;
    Material material = {};
    std::size_t baseColorTextureIndex = kNoTexture;
};

// 이후 선형 텍스처(노멀·MR·AO)가 추가될 때 같은 이미지를 다른 색 공간으로
// 참조하더라도 포맷이 섞이지 않도록 이미지 포인터와 sRGB 여부를 함께 묶는다.
// 예를 들어 한 PNG를 baseColor와 emissive(둘 다 sRGB)로 쓰면 텍스처 한 장을
// 공유하고, baseColor와 occlusion(선형)으로 쓰면 포맷이 다른 두 장을 만든다.
// 이미지만 키로 쓰면 먼저 올라간 _SRGB 텍스처를 선형 슬롯이 그대로 받아
// 값이 어긋난다.
struct TextureCacheKey {
    const cgltf_image *image = nullptr;
    bool srgb = false;

    bool operator==(const TextureCacheKey &other) const {
        return image == other.image && srgb == other.srgb;
    }
};

struct TextureCacheKeyHash {
    std::size_t operator()(const TextureCacheKey &key) const {
        const std::size_t imageHash =
            std::hash<const cgltf_image *>{}(key.image);
        const std::size_t srgbHash = std::hash<bool>{}(key.srgb);
        // boost::hash_combine과 같은 식으로 두 해시를 섞는다. 0x9e3779b9는
        // 황금비에서 나온 상수로 비트를 고르게 흩뜨린다.
        return imageHash ^
               (srgbHash + 0x9e3779b9 + (imageHash << 6) + (imageHash >> 2));
    }
};

using TextureCache =
    std::unordered_map<TextureCacheKey, std::size_t, TextureCacheKeyHash>;

const char *ResultToString(cgltf_result result) {
    switch (result) {
    case cgltf_result_success:
        return "success";
    case cgltf_result_data_too_short:
        return "data_too_short";
    case cgltf_result_unknown_format:
        return "unknown_format";
    case cgltf_result_invalid_json:
        return "invalid_json";
    case cgltf_result_invalid_gltf:
        return "invalid_gltf";
    case cgltf_result_invalid_options:
        return "invalid_options";
    case cgltf_result_file_not_found:
        return "file_not_found";
    case cgltf_result_io_error:
        return "io_error";
    case cgltf_result_out_of_memory:
        return "out_of_memory";
    case cgltf_result_legacy_gltf:
        return "legacy_gltf";
    default:
        return "unknown";
    }
}

const cgltf_accessor *FindAttribute(const cgltf_primitive &primitive,
                                    cgltf_attribute_type type,
                                    cgltf_int index = 0) {
    for (cgltf_size i = 0; i < primitive.attributes_count; ++i) {
        const cgltf_attribute &attribute = primitive.attributes[i];
        if (attribute.type == type && attribute.index == index)
            return attribute.data;
    }
    return nullptr;
}

MeshData ReadPrimitiveMeshData(const cgltf_primitive &primitive) {
    if (primitive.type != cgltf_primitive_type_triangles)
        throw std::runtime_error(
            "Only triangle list glTF primitives are supported.");

    const cgltf_accessor *positionAccessor =
        FindAttribute(primitive, cgltf_attribute_type_position);
    if (!positionAccessor)
        throw std::runtime_error("glTF primitive is missing POSITION.");

    const cgltf_accessor *normalAccessor =
        FindAttribute(primitive, cgltf_attribute_type_normal);
    const cgltf_accessor *texcoordAccessor =
        FindAttribute(primitive, cgltf_attribute_type_texcoord, 0);

    const cgltf_size vertexCount = positionAccessor->count;
    MeshData meshData;
    meshData.vertices.resize(vertexCount);

    for (cgltf_size i = 0; i < vertexCount; ++i) {
        Vertex &vertex = meshData.vertices[i];

        float position[3] = {0.0f, 0.0f, 0.0f};
        cgltf_accessor_read_float(positionAccessor, i, position, 3);
        vertex.position = {position[0], position[1], position[2]};

        if (normalAccessor) {
            float normal[3] = {0.0f, 1.0f, 0.0f};
            cgltf_accessor_read_float(normalAccessor, i, normal, 3);
            vertex.normal = {normal[0], normal[1], normal[2]};
        } else {
            vertex.normal = {0.0f, 1.0f, 0.0f};
        }

        if (texcoordAccessor) {
            float texcoord[2] = {0.0f, 0.0f};
            cgltf_accessor_read_float(texcoordAccessor, i, texcoord, 2);
            vertex.texcoord = {texcoord[0], texcoord[1]};
        } else {
            vertex.texcoord = {0.0f, 0.0f};
        }
    }

    if (primitive.indices) {
        const cgltf_size indexCount = primitive.indices->count;
        meshData.indices.resize(indexCount);
        for (cgltf_size i = 0; i < indexCount; ++i) {
            meshData.indices[i] = static_cast<uint32_t>(
                cgltf_accessor_read_index(primitive.indices, i));
        }
    } else {
        meshData.indices.resize(vertexCount);
        for (cgltf_size i = 0; i < vertexCount; ++i)
            meshData.indices[i] = static_cast<uint32_t>(i);
    }

    if (meshData.indices.size() % 3 != 0)
        throw std::runtime_error("glTF triangle index count is not a multiple "
                                 "of 3.");

    return meshData;
}

Material ReadPrimitiveMaterial(const cgltf_material *gltfMaterial) {
    // pbrMetallicRoughness 블록이 있는 재질은 cgltf가 채운 glTF 2.0 규격
    // 기본값(baseColor 1, metallic 1, roughness 1)을 그대로 따른다. 재질이나
    // PBR 블록 자체가 생략된 메시만 IBL 도입 전 직접광에서도 형태가 보이도록
    // 비금속 회색 기본값을 쓴다. 규격은 이 경우에도 같은 기본값(metallic 1,
    // roughness 1)을 쓰라고 하므로 이 분기만 의도적으로 규격과 다르다.
    Material material = {};
    material.albedo = {0.8f, 0.8f, 0.8f};
    material.metallic = 0.0f;
    material.roughness = 0.8f;

    if (gltfMaterial && gltfMaterial->has_pbr_metallic_roughness) {
        const cgltf_pbr_metallic_roughness &pbr =
            gltfMaterial->pbr_metallic_roughness;
        material.albedo = {pbr.base_color_factor[0], pbr.base_color_factor[1],
                           pbr.base_color_factor[2]};
        material.metallic = pbr.metallic_factor;
        material.roughness = pbr.roughness_factor;
    }
    return material;
}

// 슬롯과 무관한 공통 로딩 단계다. ① 지원하지 않는 glTF 기능
// (TEXCOORD_1 이상, KHR_texture_transform) 경고, ② 내장 이미지 거르기,
// ③ (이미지, sRGB) 캐시 조회, ④ URI 디코딩 후 로딩 순이다. 예외
// 대신 경고만 남기는 이유는 대체 동작(TEXCOORD_0, 흰색 기본 텍스처)으로
// 일단 그리되, 기준 뷰어와 화면이 다를 때 원인을 로그에서 바로 찾게 하기
// 위해서다.
std::size_t LoadTextureView(
    ID3D12Device *device, ID3D12GraphicsCommandList *commandList,
    const std::filesystem::path &gltfDirectory,
    const cgltf_texture_view &textureView, bool srgb,
    std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> &uploadBuffers,
    TextureCache &cache, Scene &scene) {
    const cgltf_texture *texture = textureView.texture;
    if (!texture || !texture->image)
        return kNoTexture;

    if (textureView.texcoord != 0) {
        std::cerr << "Warning: glTF TEXCOORD_" << textureView.texcoord
                  << " is not supported; falling back to TEXCOORD_0."
                  << std::endl;
    }
    if (textureView.has_transform) {
        std::cerr << "Warning: KHR_texture_transform is not supported; "
                     "ignoring UV transform."
                  << std::endl;
    }

    const cgltf_image *image = texture->image;
    // 최소 로더는 외부 이미지 파일만 읽는다. GLB bufferView나 data: 내장
    // 이미지는 조용히 흰색으로 빠지지 않도록 경고를 남긴다. uri가 없으면
    // bufferView 이미지이고, rfind(접두사, 0) == 0은 C++17에 없는
    // starts_with 대용이다.
    if (!image->uri || std::string_view(image->uri).rfind("data:", 0) == 0) {
        std::cerr << "Warning: embedded glTF image is not supported; using "
                     "fallback texture."
                  << std::endl;
        return kNoTexture;
    }

    const TextureCacheKey key{image, srgb};
    const auto found = cache.find(key);
    if (found != cache.end())
        return found->second;

    // glTF URI는 퍼센트 인코딩(%20 등)된 UTF-8 문자열일 수 있으므로 복사본을
    // 디코딩한 뒤 파일 경로로 바꾼다. cgltf_decode_uri는 문자열을 제자리에서
    // 줄이고 새 길이를 돌려준다. u8path는 바이트를 UTF-8로 해석하지만
    // path(std::string)는 Windows에서 ANSI 코드 페이지로 해석해 한글 같은
    // 비ASCII 파일 이름이 깨진다.
    std::string decodedUri(image->uri);
    const cgltf_size decodedLength = cgltf_decode_uri(decodedUri.data());
    decodedUri.resize(decodedLength);

    const std::filesystem::path imagePath =
        gltfDirectory / std::filesystem::u8path(decodedUri);
    const std::size_t textureIndex = scene.textures.size();
    scene.textures.push_back(Texture::Load(device, commandList, imagePath,
                                           uploadBuffers,
                                           {srgb, /*generateMips=*/true}));
    cache.emplace(key, textureIndex);
    return textureIndex;
}

// 색 공간은 이미지 파일이 아니라 재질 슬롯이 정한다.
// glTF 규격상 baseColor·emissive 텍스처는 sRGB 색이고 normal·
// metallicRoughness·occlusion은 선형 데이터다. 그래서 슬롯별 함수가 srgb
// 값만 정하고 실제 로딩은 공통 LoadTextureView에 맡긴다. 이후 노멀·MR·AO
// 로더도 같은 모양으로 붙인다.
std::size_t LoadBaseColorTexture(
    ID3D12Device *device, ID3D12GraphicsCommandList *commandList,
    const std::filesystem::path &gltfDirectory,
    const cgltf_material *gltfMaterial,
    std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> &uploadBuffers,
    TextureCache &cache, Scene &scene) {
    if (!gltfMaterial || !gltfMaterial->has_pbr_metallic_roughness)
        return kNoTexture;

    return LoadTextureView(
        device, commandList, gltfDirectory,
        gltfMaterial->pbr_metallic_roughness.base_color_texture,
        /*srgb=*/true, uploadBuffers, cache, scene);
}

// glTF 정점(위치·법선)과 삼각형 인덱스를 LH + CW 규약으로 정규화한다.
void ConvertPrimitiveToLeftHanded(MeshData &meshData) {
    for (Vertex &vertex : meshData.vertices) {
        vertex.position.z = -vertex.position.z;
        vertex.normal.z = -vertex.normal.z;
    }

    auto &indices = meshData.indices;
    for (std::size_t i = 0; i < indices.size(); i += 3)
        std::swap(indices[i + 1], indices[i + 2]);
}

// glTF 노드의 matrix 또는 TRS를 DirectXMath(행 우선, RH) 로컬 행렬로 만든다.
XMMATRIX MakeNodeLocalMatrix(const cgltf_node &node) {
    if (node.has_matrix) {
        // glTF의 열 우선 배열을 행 우선 구조체에 그대로 적재하면 열 벡터용
        // 행렬이 행 벡터용 전치 행렬로 바로 대응된다.
        XMFLOAT4X4 matrix(node.matrix);
        return XMLoadFloat4x4(&matrix);
    }

    const XMVECTOR scale =
        XMVectorSet(node.scale[0], node.scale[1], node.scale[2], 0.0f);
    const XMVECTOR rotation =
        XMVectorSet(node.rotation[0], node.rotation[1], node.rotation[2],
                    node.rotation[3]);
    const XMVECTOR translation = XMVectorSet(
        node.translation[0], node.translation[1], node.translation[2], 0.0f);

    const XMMATRIX scaleMatrix = XMMatrixScalingFromVector(scale);
    const XMMATRIX rotationMatrix =
        XMMatrixRotationQuaternion(XMQuaternionNormalize(rotation));
    const XMMATRIX translationMatrix = XMMatrixTranslationFromVector(translation);
    return scaleMatrix * rotationMatrix * translationMatrix;
}

// RH 변환 행렬을 Z 반전 기저 변환(C * M * C)으로 LH 변환 행렬로 바꾼다.
XMMATRIX ConvertMatrixRightToLeftHanded(FXMMATRIX matrix) {
    const XMMATRIX reverseZ = XMMatrixScaling(1.0f, 1.0f, -1.0f);
    return reverseZ * matrix * reverseZ;
}

// 노드 계층을 깊이 우선 순회하며 변환을 누적해 평탄한 SceneItem으로 펼친다.
void AppendNodeItems(
    const cgltf_node &node, FXMMATRIX parentWorld, const cgltf_mesh *meshesBase,
    const std::vector<std::vector<PrimitiveEntry>> &meshPrimitives,
    std::vector<SceneItem> &items) {
    const XMMATRIX local = MakeNodeLocalMatrix(node);
    const XMMATRIX worldRh = local * parentWorld;
    const XMMATRIX worldLh = ConvertMatrixRightToLeftHanded(worldRh);

    if (node.mesh) {
        // 프리미티브 인덱스를 로딩 시 LH + CW로 고정 정규화하므로, 홀수 축
        // 음수 스케일(det < 0) 노드는 월드 변환 뒤 앞면 와인딩이 CCW로
        // 뒤집힌다. 현재는 단일 CW PSO만 쓰므로 경고를 남겨 바로 알 수 있게
        // 한다. worldLh = C * worldRh * C의 행렬식은 det(C)² * det(worldRh)
        // = det(worldRh)라서 RH→LH 변환 자체는 부호를 바꾸지 않는다. 음수가
        // 나오면 원본 glTF 노드 계층에 반사가 들어 있다는 뜻이다.
        if (XMVectorGetX(XMMatrixDeterminant(worldLh)) < 0.0f) {
            std::cerr << "Warning: glTF node has negative-determinant "
                         "transform; triangle winding will be inverted."
                      << std::endl;
        }

        const std::size_t gltfMeshIndex =
            static_cast<std::size_t>(node.mesh - meshesBase);
        for (const PrimitiveEntry &entry : meshPrimitives[gltfMeshIndex]) {
            SceneItem item = {};
            item.meshIndex = entry.meshIndex;
            XMStoreFloat4x4(&item.world, worldLh);
            item.material = entry.material;
            item.baseColorTextureIndex = entry.baseColorTextureIndex;
            items.push_back(item);
        }
    }

    for (cgltf_size i = 0; i < node.children_count; ++i) {
        AppendNodeItems(*node.children[i], worldRh, meshesBase, meshPrimitives,
                        items);
    }
}

} // namespace

Scene LoadGltfScene(
    ID3D12Device *device, ID3D12GraphicsCommandList *commandList,
    const std::filesystem::path &path,
    std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> &uploadBuffers) {
    const std::string pathString = path.string();
    const cgltf_options options = {};

    GltfDocument document;
    cgltf_result result =
        cgltf_parse_file(&options, pathString.c_str(), &document.data);
    if (result != cgltf_result_success) {
        throw std::runtime_error("cgltf_parse_file failed (" +
                                 std::string(ResultToString(result)) + "): " +
                                 pathString);
    }

    result = cgltf_load_buffers(&options, document.data, pathString.c_str());
    if (result != cgltf_result_success) {
        throw std::runtime_error("cgltf_load_buffers failed (" +
                                 std::string(ResultToString(result)) + "): " +
                                 pathString);
    }

    result = cgltf_validate(document.data);
    if (result != cgltf_result_success) {
        throw std::runtime_error("cgltf_validate failed (" +
                                 std::string(ResultToString(result)) + "): " +
                                 pathString);
    }

    Scene scene;
    const std::filesystem::path gltfDirectory = path.parent_path();
    TextureCache textureCache;
    std::vector<std::vector<PrimitiveEntry>> meshPrimitives(
        document.data->meshes_count);
    bool hasFirstVertex = false;
    Vertex firstVertex = {};

    for (cgltf_size meshIndex = 0; meshIndex < document.data->meshes_count;
         ++meshIndex) {
        const cgltf_mesh &gltfMesh = document.data->meshes[meshIndex];
        for (cgltf_size primIndex = 0; primIndex < gltfMesh.primitives_count;
             ++primIndex) {
            const cgltf_primitive &primitive = gltfMesh.primitives[primIndex];
            MeshData meshData = ReadPrimitiveMeshData(primitive);
            ConvertPrimitiveToLeftHanded(meshData);

            if (!hasFirstVertex && !meshData.vertices.empty()) {
                firstVertex = meshData.vertices[0];
                hasFirstVertex = true;
            }

            PrimitiveEntry entry;
            entry.meshIndex = scene.meshes.size();
            entry.material = ReadPrimitiveMaterial(primitive.material);
            entry.baseColorTextureIndex = LoadBaseColorTexture(
                device, commandList, gltfDirectory, primitive.material,
                uploadBuffers, textureCache, scene);
            scene.meshes.push_back(
                Mesh::Create(device, commandList, meshData, uploadBuffers));
            meshPrimitives[meshIndex].push_back(entry);
        }
    }

    const cgltf_scene *gltfScene = document.data->scene;
    if (!gltfScene && document.data->scenes_count > 0)
        gltfScene = &document.data->scenes[0];
    if (!gltfScene)
        throw std::runtime_error("glTF file has no scene: " + pathString);

    for (cgltf_size i = 0; i < gltfScene->nodes_count; ++i) {
        AppendNodeItems(*gltfScene->nodes[i], XMMatrixIdentity(),
                        document.data->meshes, meshPrimitives, scene.items);
    }

    std::cout << "Loaded glTF: " << path.filename().string() << " ("
              << scene.meshes.size() << " meshes, " << scene.textures.size()
              << " textures, " << scene.items.size() << " items)" << std::endl;
    if (hasFirstVertex && !scene.items.empty()) {
        const XMMATRIX world = XMLoadFloat4x4(&scene.items[0].world);
        const XMMATRIX invTranspose =
            XMMatrixTranspose(XMMatrixInverse(nullptr, world));
        XMFLOAT3 worldPos = {};
        XMFLOAT3 worldNormal = {};
        XMStoreFloat3(&worldPos,
                      XMVector3TransformCoord(
                          XMLoadFloat3(&firstVertex.position), world));
        XMStoreFloat3(
            &worldNormal,
            XMVector3Normalize(XMVector3TransformNormal(
                XMLoadFloat3(&firstVertex.normal), invTranspose)));
        const float determinant = XMVectorGetX(XMMatrixDeterminant(world));
        std::cout << "  first item: det=" << determinant << ", v0=("
                  << worldPos.x << ", " << worldPos.y << ", " << worldPos.z
                  << "), n0=(" << worldNormal.x << ", " << worldNormal.y << ", "
                  << worldNormal.z << ")" << std::endl;
    }

    return scene;
}
