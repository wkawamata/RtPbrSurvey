#pragma once

#include "../GltfLoader.h"

#include <cstdint>
#include <vector>
#include "../Shared/VolumeAbsorptionParameters.h"

namespace Engine
{

using SceneMeshId = uint32_t;

enum class CylinderCapMode
{
    None,
    Both,
};

enum class CameraProjection
{
    Perspective,
    Orthographic,
};

struct CameraState
{
    DirectX::XMFLOAT3 pos = {0.0f, 0.0f, -5.0f};
    DirectX::XMFLOAT3 rot = {0.0f, 0.0f, 0.0f};
    DirectX::XMFLOAT3 gazePoint = {0.0f, 0.0f, 0.0f};
    DirectX::XMFLOAT3 up = {0.0f, 1.0f, 0.0f};
    CameraProjection projection = CameraProjection::Perspective;
    // Vertical field of view in degrees. Kept as "fov" for source compatibility.
    float fov = 60.0f;
    // Offset of the perspective projection centre, in half-frustum units.
    // Zero preserves a symmetric perspective projection.
    float lensShiftX = 0.0f;
    float lensShiftY = 0.0f;
    float orthographicHeight = 10.0f;
    float nearZ = 0.1f;
    float farZ = 10000.0f;
};

struct alignas(16) InstanceData
{
    DirectX::XMFLOAT4X4 world;
    DirectX::XMFLOAT4X4 prevWorld;
    uint32_t materialId;
    SceneMeshId meshId;
};

// A fully collapsed basis is the scene convention for a hidden instance.
// Translation and the homogeneous component do not affect this test.
inline bool HasRenderableTransform(const InstanceData& instance)
{
    const auto& w = instance.world;
    return w._11 != 0 || w._12 != 0 || w._13 != 0 ||
        w._21 != 0 || w._22 != 0 || w._23 != 0 ||
        w._31 != 0 || w._32 != 0 || w._33 != 0;
}

using SceneVertex = GltfVertex;

enum class TextureColorSpace
{
    Linear,
    Srgb,
};

struct SceneTextureOptions
{
    bool generateMipmaps = true;
    TextureColorSpace colorSpace = TextureColorSpace::Srgb;
};

struct SceneTexture
{
    int width = 0;
    int height = 0;
    int component = 0;
    bool generateMipmaps = false;
    TextureColorSpace colorSpace = TextureColorSpace::Srgb;
    std::vector<unsigned char> pixels;
};

struct SceneMaterial
{
    int albedoTexIndex = -1;
    int metallicRoughnessTexIndex = -1;
    int emissiveTexIndex = -1;
    int occlusionTexIndex = -1;
    int normalTexIndex = -1;
    float roughnessFactor = 1.0f;
    float metallicFactor = 1.0f;
    float occlusionStrength = 1.0f;
    float ambientOcclusionFactor = 1.0f;
    float emissiveScale = 1.0f;
    DirectX::XMFLOAT4 baseColorFactor = {1.0f, 1.0f, 1.0f, 1.0f};
    DirectX::XMFLOAT3 emissiveFactor = {1.0f, 1.0f, 1.0f};
    float normalTextureScale = 1.0f;
    DirectX::XMFLOAT2 uvScale = {1.0f, 1.0f};
    DirectX::XMFLOAT2 uvOffset = {0.0f, 0.0f};
    bool unlit = false;
    bool thinTransmission = false;
    bool volumeTransmission = false;
    bool importedVolumeTransmission = false;
    VolumeAbsorptionParameters volumeAbsorption;
    float transmissionFactor = 0.0f;
    DirectX::XMFLOAT3 transmissionTint = {1.0f, 1.0f, 1.0f};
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
};

struct SceneMesh
{
    struct Range
    {
        uint32_t firstVertex = 0;
        uint32_t vertexCount = 0;
        uint32_t firstIndex = 0;
        uint32_t indexCount = 0;
    };

    std::vector<SceneVertex> vertices;
    std::vector<uint32_t> indices;
    // Optional PT-only frames aligned with index slots; zero means no override.
    std::vector<DirectX::XMFLOAT4> pathTracingCornerTangents;
    std::vector<Range> ranges;
    std::vector<SceneMaterial> materials;
    // Parallel to materials; empty for sources without material names.
    std::vector<std::string> materialNames;
    int materialIndex = 0;
    std::vector<SceneTexture> textures;
};

class Scene
{
public:
    CameraState camera;
    std::vector<InstanceData> instances;
    const SceneMesh* mesh = nullptr;
};

} // namespace Engine
