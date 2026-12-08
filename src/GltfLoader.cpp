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

std::size_t LoadBaseColorTexture(
    ID3D12Device *device, ID3D12GraphicsCommandList *commandList,
    const std::filesystem::path &gltfDirectory,
    const cgltf_material *gltfMaterial,
    std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> &uploadBuffers,
    std::unordered_map<const cgltf_image *, std::size_t> &cache, Scene &scene) {
    if (!gltfMaterial || !gltfMaterial->has_pbr_metallic_roughness)
        return kNoTexture;

    const cgltf_texture *texture =
        gltfMaterial->pbr_metallic_roughness.base_color_texture.texture;
    if (!texture || !texture->image || !texture->image->uri)
        return kNoTexture;

    const cgltf_image *image = texture->image;
    const auto found = cache.find(image);
    if (found != cache.end())
        return found->second;

    const std::filesystem::path imagePath = gltfDirectory / image->uri;
    const std::size_t textureIndex = scene.textures.size();
    scene.textures.push_back(
        Texture::Load(device, commandList, imagePath, uploadBuffers,
                      {/*srgb=*/true, /*generateMips=*/true}));
    cache.emplace(image, textureIndex);
    return textureIndex;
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
    std::unordered_map<const cgltf_image *, std::size_t> baseColorCache;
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
                uploadBuffers, baseColorCache, scene);
            scene.meshes.push_back(Mesh::Create(device, meshData));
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
