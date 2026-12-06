// GltfLoader.h
#pragma once

#include <DirectXMath.h>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "Shared/VolumeAbsorptionParameters.h"

static constexpr uint32_t kGltfVertexMaterialFromInstance = 0xffffffffu;

struct GltfVertex
{
    DirectX::XMFLOAT3 position;
    DirectX::XMFLOAT2 uv;
    DirectX::XMFLOAT3 normal;
    DirectX::XMFLOAT4 tangent = {0.0f, 0.0f, 0.0f, 0.0f};
    uint32_t materialId = kGltfVertexMaterialFromInstance;
};

struct GltfMaterial
{
    int albedoTexIndex = -1;
    int metallicRoughnessTexIndex = -1;
    int emissiveTexIndex = -1;
    int occlusionTexIndex = -1;
    int normalTexIndex = -1;
    float baseColorFactor[4] = {1, 1, 1, 1};
    float roughnessFactor = 1.0f;
    float metallicFactor = 1.0f;
    float occlusionStrength = 1.0f;
    float emissiveFactor[3] = {0, 0, 0};
    float normalTextureScale = 1.0f;
    bool unlit = false;
    bool thinTransmission = false;
    bool volumeTransmission = false;
    Engine::VolumeAbsorptionParameters volumeAbsorption;
    float transmissionFactor = 0.0f;
    float transmissionTint[3] = {1.0f, 1.0f, 1.0f};
    float transmissionIor = 1.5f;
    int transmissionTexIndex = -1;
    int transmissionTintTexIndex = -1;
    bool alphaMask = false;
    bool doubleSided = false;
    float alphaCutoff = 0.5f;
    bool specularGlossiness = false;
    DirectX::XMFLOAT3 specularFactor = {1.0f, 1.0f, 1.0f};
    float glossinessFactor = 1.0f;
    int specularGlossinessTexIndex = -1;
    std::string name;
};

struct GltfTextureData
{
    int width = 0;
    int height = 0;
    int component = 0;
    std::vector<unsigned char> pixels; // RGBA8
};

struct GltfMeshData
{
    std::vector<GltfVertex> vertices;
    std::vector<uint32_t> indices;
    // Optional PT-only frames aligned with index slots; zero means no override.
    std::vector<DirectX::XMFLOAT4> pathTracingCornerTangents;

    std::vector<GltfMaterial> materials; // interim
    int materialIndex = 0;

    std::vector<GltfTextureData> textures; // interim
};

enum class GltfDiagnosticSeverity
{
    Warning,
    Error,
};

struct GltfImportDiagnostic
{
    GltfDiagnosticSeverity severity;
    std::string code;
    std::string location;
    std::string message;
};

bool LoadGltfMesh(const std::string& path, GltfMeshData& outMesh,
                  std::vector<GltfImportDiagnostic>* diagnostics = nullptr,
                  const std::function<void(int)>& reportProgress = {});

namespace Engine
{

struct GltfSceneAssetLoadResult;
class SceneBuilder;

enum class GltfNodeMeshStatus
{
    Success,
    InvalidAsset,
    NodeNotFound,
    DuplicateNodeName,
    MeshConversionFailed,
};

class GltfSceneAsset
{
public:
    GltfSceneAsset() = default;

    bool IsValid() const;

private:
    struct Impl;
    explicit GltfSceneAsset(std::shared_ptr<const Impl> impl);
    GltfNodeMeshStatus ExtractNodeMesh(const std::string& nodeName, GltfMeshData& outMesh, std::string& message) const;
    GltfNodeMeshStatus ExtractNodeMesh(uint32_t nodeIndex, GltfMeshData& outMesh, std::string& message) const;

    std::shared_ptr<const Impl> m_impl;

    friend GltfSceneAssetLoadResult LoadGltfSceneAsset(const std::string& path);
    friend std::vector<std::string> GetGltfMeshNodeNames(const GltfSceneAsset& asset);
    friend class SceneBuilder;
};

enum class GltfSceneAssetLoadStatus
{
    Success,
    FileLoadFailed,
    NoMeshes,
    UnsupportedData,
};

struct GltfSceneAssetLoadResult
{
    GltfSceneAssetLoadStatus status = GltfSceneAssetLoadStatus::FileLoadFailed;
    GltfSceneAsset asset;
    std::string message;
    std::vector<GltfImportDiagnostic> diagnostics;

    explicit operator bool() const
    {
        return status == GltfSceneAssetLoadStatus::Success;
    }
};

GltfSceneAssetLoadResult LoadGltfSceneAsset(const std::string& path);
std::vector<std::string> GetGltfMeshNodeNames(const GltfSceneAsset& asset);

} // namespace Engine
