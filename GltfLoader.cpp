// GltfLoader.cpp
#include "stdafx.h"

#include "GltfLoader.h"

#include "MyDx12Utils.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <exception>
#include <filesystem>
#include <functional>
#include <mutex>
#include <thread>
#include <tiny_gltf.h>
#include <cstdio>
#include <nlohmann/json.hpp>
#include "Scene/ConvexVolumeBounds.h"
#include "Scene/PathTracingTangents.h"
#include <span>

static const unsigned char* GetAccessorData(const tinygltf::Model& model, const tinygltf::Accessor& accessor)
{
    const auto& view = model.bufferViews[accessor.bufferView];
    const auto& buffer = model.buffers[view.buffer];

    return buffer.data.data() + view.byteOffset + accessor.byteOffset;
}

static DirectX::XMFLOAT3 ConvertGltfVectorToEngineLH(float x, float y, float z)
{
    return {x, y, -z};
}

static DirectX::XMFLOAT4 ConvertGltfTangentToEngineLH(float x, float y, float z, float w)
{
    return {x, y, -z, -w};
}

static DirectX::XMMATRIX GetNodeLocalTransform(const tinygltf::Node& node)
{
    using namespace DirectX;

    if (node.matrix.size() == 16)
    {
        XMFLOAT4X4 m = {};
        for (int row = 0; row < 4; row++)
        {
            for (int col = 0; col < 4; col++)
            {
                m.m[row][col] = static_cast<float>(node.matrix[row * 4 + col]);
            }
        }
        return XMLoadFloat4x4(&m);
    }

    XMVECTOR scale = XMVectorSet(1.0f, 1.0f, 1.0f, 0.0f);
    XMVECTOR rotation = XMQuaternionIdentity();
    XMVECTOR translation = XMVectorZero();

    if (node.scale.size() == 3)
    {
        scale = XMVectorSet(static_cast<float>(node.scale[0]),
                            static_cast<float>(node.scale[1]),
                            static_cast<float>(node.scale[2]),
                            0.0f);
    }

    if (node.rotation.size() == 4)
    {
        rotation = XMVectorSet(static_cast<float>(node.rotation[0]),
                               static_cast<float>(node.rotation[1]),
                               static_cast<float>(node.rotation[2]),
                               static_cast<float>(node.rotation[3]));
    }

    if (node.translation.size() == 3)
    {
        translation = XMVectorSet(static_cast<float>(node.translation[0]),
                                  static_cast<float>(node.translation[1]),
                                  static_cast<float>(node.translation[2]),
                                  0.0f);
    }

    return XMMatrixScalingFromVector(scale) * XMMatrixRotationQuaternion(rotation) *
           XMMatrixTranslationFromVector(translation);
}

static bool AppendPrimitive(const tinygltf::Model& model,
                            const tinygltf::Primitive& prim,
                            const DirectX::XMMATRIX& nodeTransform,
                            GltfMeshData& outMesh,
                            int& firstMaterialIndex)
{
    using namespace DirectX;

    auto posIt = prim.attributes.find("POSITION");
    auto normalIt = prim.attributes.find("NORMAL");
    auto uvIt = prim.attributes.find("TEXCOORD_0");
    auto tangentIt = prim.attributes.find("TANGENT");

    if (posIt == prim.attributes.end())
        return false;

    const auto& posAccessor = model.accessors[posIt->second];
    const float* positions = reinterpret_cast<const float*>(GetAccessorData(model, posAccessor));

    const float* normals = nullptr;
    if (normalIt != prim.attributes.end())
    {
        const auto& normalAccessor = model.accessors[normalIt->second];
        normals = reinterpret_cast<const float*>(GetAccessorData(model, normalAccessor));
    }

    const float* uvs = nullptr;
    if (uvIt != prim.attributes.end())
    {
        const auto& uvAccessor = model.accessors[uvIt->second];
        uvs = reinterpret_cast<const float*>(GetAccessorData(model, uvAccessor));
    }

    const float* tangents = nullptr;
    if (tangentIt != prim.attributes.end())
    {
        const auto& tangentAccessor = model.accessors[tangentIt->second];
        tangents = reinterpret_cast<const float*>(GetAccessorData(model, tangentAccessor));
        DBG_PRINT("glTF TANGENT attribute found.\n");
    }
    else
    {
        DBG_PRINT("glTF TANGENT attribute not found. Shader fallback tangent frame will be used.\n");
    }

    XMMATRIX normalTransform = nodeTransform;
    normalTransform.r[3] = XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f);

    XMVECTOR det = XMMatrixDeterminant(normalTransform);
    const float transformHandedness = XMVectorGetX(det) < 0.0f ? -1.0f : 1.0f;
    if (std::abs(XMVectorGetX(det)) > 0.000001f)
    {
        normalTransform = XMMatrixTranspose(XMMatrixInverse(&det, normalTransform));
    }
    else
    {
        normalTransform = XMMatrixIdentity();
    }

    const uint32_t baseVertex = static_cast<uint32_t>(outMesh.vertices.size());
    outMesh.vertices.resize(outMesh.vertices.size() + posAccessor.count);

    for (size_t i = 0; i < posAccessor.count; ++i)
    {
        GltfVertex v = {};

        XMVECTOR position = XMVectorSet(positions[i * 3 + 0], positions[i * 3 + 1], positions[i * 3 + 2], 1.0f);
        position = XMVector3TransformCoord(position, nodeTransform);
        XMFLOAT3 p = {};
        XMStoreFloat3(&p, position);
        v.position = ConvertGltfVectorToEngineLH(p.x, p.y, p.z);

        if (normals)
        {
            XMVECTOR normal = XMVectorSet(normals[i * 3 + 0], normals[i * 3 + 1], normals[i * 3 + 2], 0.0f);
            normal = XMVector3Normalize(XMVector3TransformNormal(normal, normalTransform));
            XMFLOAT3 n = {};
            XMStoreFloat3(&n, normal);
            v.normal = ConvertGltfVectorToEngineLH(n.x, n.y, n.z);
        }
        else
        {
            v.normal = {0.0f, 1.0f, 0.0f};
        }

        if (uvs)
        {
            v.uv = {uvs[i * 2 + 0], uvs[i * 2 + 1]};
        }
        else
        {
            v.uv = {0.0f, 0.0f};
        }

        if (tangents)
        {
            XMVECTOR tangent = XMVectorSet(tangents[i * 4 + 0], tangents[i * 4 + 1], tangents[i * 4 + 2], 0.0f);
            tangent = XMVector3Normalize(XMVector3TransformNormal(tangent, nodeTransform));
            XMFLOAT3 t = {};
            XMStoreFloat3(&t, tangent);
            v.tangent = ConvertGltfTangentToEngineLH(
                t.x, t.y, t.z, static_cast<float>(tangents[i * 4 + 3]) * transformHandedness);
        }

        if (prim.material >= 0)
        {
            v.materialId = static_cast<uint32_t>(prim.material);
        }

        outMesh.vertices[baseVertex + i] = v;
    }

    if (prim.indices < 0)
        return false;

    const auto& indexAccessor = model.accessors[prim.indices];
    const auto* indexData = GetAccessorData(model, indexAccessor);
    const size_t baseIndex = outMesh.indices.size();
    outMesh.indices.resize(outMesh.indices.size() + indexAccessor.count);

    if (indexAccessor.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT)
    {
        const uint16_t* src = reinterpret_cast<const uint16_t*>(indexData);
        for (size_t i = 0; i < indexAccessor.count; ++i)
            outMesh.indices[baseIndex + i] = baseVertex + src[i];
    }
    else if (indexAccessor.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT)
    {
        const uint32_t* src = reinterpret_cast<const uint32_t*>(indexData);
        for (size_t i = 0; i < indexAccessor.count; ++i)
            outMesh.indices[baseIndex + i] = baseVertex + src[i];
    }
    else if (indexAccessor.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE)
    {
        const uint8_t* src = reinterpret_cast<const uint8_t*>(indexData);
        for (size_t i = 0; i < indexAccessor.count; ++i)
            outMesh.indices[baseIndex + i] = baseVertex + src[i];
    }
    else
    {
        return false;
    }

    const bool generatePtTangents = tangents == nullptr && normals != nullptr && uvs != nullptr &&
        prim.material >= 0 && prim.material < static_cast<int>(model.materials.size()) &&
        model.materials[prim.material].normalTexture.index >= 0;
    if (generatePtTangents)
    {
        std::vector<GltfVertex> sourceVertices(posAccessor.count);
        for (size_t i = 0; i < sourceVertices.size(); ++i)
        {
            sourceVertices[i].position = {positions[i * 3], positions[i * 3 + 1], positions[i * 3 + 2]};
            sourceVertices[i].normal = {normals[i * 3], normals[i * 3 + 1], normals[i * 3 + 2]};
            sourceVertices[i].uv = {uvs[i * 2], uvs[i * 2 + 1]};
        }
        std::vector<uint32_t> sourceIndices(indexAccessor.count);
        for (size_t i = 0; i < sourceIndices.size(); ++i)
        {
            sourceIndices[i] = outMesh.indices[baseIndex + i] - baseVertex;
        }
        std::vector<XMFLOAT4> generated;
        size_t unavailableCorners = 0;
        try
        {
            generated = Engine::GeneratePathTracingCornerTangents(sourceVertices, sourceIndices, &unavailableCorners);
        }
        catch (const std::exception& error)
        {
            std::fprintf(stderr, "[glTF][ERROR][PtTangents] %s\n", error.what());
            return false;
        }
        if (unavailableCorners > 0)
        {
            std::fprintf(stderr, "[glTF][WARNING][DegeneratePtTangents] %zu corners retain base normals.\n",
                         unavailableCorners);
        }
        outMesh.pathTracingCornerTangents.resize(outMesh.indices.size());
        for (size_t i = 0; i < generated.size(); ++i)
        {
            if (generated[i].w == 0.0f)
            {
                continue;
            }
            XMVECTOR tangent = XMVectorSet(generated[i].x, generated[i].y, generated[i].z, 0.0f);
            tangent = XMVector3Normalize(XMVector3TransformNormal(tangent, nodeTransform));
            XMFLOAT3 t = {};
            XMStoreFloat3(&t, tangent);
            outMesh.pathTracingCornerTangents[baseIndex + i] =
                ConvertGltfTangentToEngineLH(t.x, t.y, t.z, generated[i].w * transformHandedness);
        }
    }
    else if (!outMesh.pathTracingCornerTangents.empty())
    {
        outMesh.pathTracingCornerTangents.resize(outMesh.indices.size());
    }

    // RH-to-LH conversion flips winding unless the baked node transform already mirrors it.
    for (size_t i = baseIndex; transformHandedness > 0.0f && i + 2 < outMesh.indices.size(); i += 3)
    {
        std::swap(outMesh.indices[i + 1], outMesh.indices[i + 2]);
        if (!outMesh.pathTracingCornerTangents.empty())
        {
            std::swap(outMesh.pathTracingCornerTangents[i + 1], outMesh.pathTracingCornerTangents[i + 2]);
        }
    }

    if (firstMaterialIndex < 0)
    {
        firstMaterialIndex = prim.material;
    }
    else if (prim.material != firstMaterialIndex)
    {
        DBG_PRINT(
            "glTF primitive material differs from first material. Current mesh path uses one material per instance.\n");
    }

    return true;
}

static std::string ResolveGltfPath(const std::string& path)
{
    const std::filesystem::path requestedPath(path);
    if (requestedPath.is_absolute() || std::filesystem::exists(requestedPath))
    {
        return requestedPath.string();
    }

    WCHAR executablePath[MAX_PATH] = {};
    const DWORD pathLength = GetModuleFileNameW(nullptr, executablePath, _countof(executablePath));
    if (pathLength == 0 || pathLength >= _countof(executablePath))
    {
        return path;
    }

    const std::filesystem::path runtimePath =
        std::filesystem::path(executablePath).parent_path() / requestedPath;
    return std::filesystem::exists(runtimePath) ? runtimePath.string() : path;
}

static std::string ValidateSampledMaterialTexture(const tinygltf::Model& model, int index)
{
    if (index == -1)
    {
        return {};
    }
    if (index < 0 || index >= static_cast<int>(model.textures.size()))
    {
        return "Material texture index is outside the asset.";
    }
    const int source = model.textures[index].source;
    if (source < 0 || source >= static_cast<int>(model.images.size()))
    {
        return "Material texture has no decoded core image.";
    }
    const auto& image = model.images[source];
    if (image.width <= 0 || image.height <= 0 || image.component != 4 || image.bits != 8 ||
        image.pixel_type != TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE ||
        image.image.size() != static_cast<size_t>(image.width) * static_cast<size_t>(image.height) * 4)
    {
        return "Material textures require decoded RGBA8 images.";
    }
    return {};
}

static constexpr const char* kSpecularGlossinessExtension = "KHR_materials_pbrSpecularGlossiness";

static std::string ParseSpecularGlossinessMaterial(const tinygltf::Model& model, const tinygltf::Material& material,
                                                   GltfMaterial& output)
{
    if (!material.extensions.contains(kSpecularGlossinessExtension))
    {
        return {};
    }
    const auto extensions = nlohmann::json::parse(material.extensions_json_string, nullptr, false);
    if (!extensions.is_object() || !extensions.contains(kSpecularGlossinessExtension) ||
        !extensions[kSpecularGlossinessExtension].is_object())
    {
        return "Specular-glossiness must be an object.";
    }
    const auto& extension = extensions[kSpecularGlossinessExtension];
    const auto readUnitValue = [](const nlohmann::json& value, float& result)
    {
        if (!value.is_number() || !(value.get<double>() >= 0.0 && value.get<double>() <= 1.0))
        {
            return false;
        }
        result = value.get<float>();
        return true;
    };
    const auto readFactor = [&](const char* field, std::span<float> result)
    {
        const auto value = extension.find(field);
        if (value == extension.end())
        {
            return true;
        }
        if (!value->is_array() || value->size() != result.size())
        {
            return false;
        }
        for (size_t i = 0; i < result.size(); ++i)
        {
            if (!readUnitValue((*value)[i], result[i]))
            {
                return false;
            }
        }
        return true;
    };
    const auto readTexture = [&](const char* field, int& index) -> std::string
    {
        index = -1;
        const auto texture = extension.find(field);
        if (texture == extension.end())
        {
            return {};
        }
        if (!texture->is_object() || !texture->contains("index") || !(*texture)["index"].is_number_integer())
        {
            return "Specular-glossiness texture requires an integer index.";
        }
        const double value = (*texture)["index"].get<double>();
        if (value < 0.0 || value >= static_cast<double>(model.textures.size()))
        {
            return "Specular-glossiness texture index is outside the asset.";
        }
        if ((texture->contains("texCoord") && (*texture)["texCoord"] != 0) ||
            (texture->contains("extensions") && !(*texture)["extensions"].empty()))
        {
            return "Specular-glossiness requires TEXCOORD_0 without texture-info extensions.";
        }
        index = static_cast<int>(value);
        return ValidateSampledMaterialTexture(model, index);
    };

    for (float& color : output.baseColorFactor)
    {
        color = 1.0f;
    }
    float specularFactor[3] = {1.0f, 1.0f, 1.0f};
    const auto glossiness = extension.find("glossinessFactor");
    if (!readFactor("diffuseFactor", output.baseColorFactor) || !readFactor("specularFactor", specularFactor) ||
        (glossiness != extension.end() && !readUnitValue(*glossiness, output.glossinessFactor)))
    {
        return "Specular-glossiness factors must have the expected dimensions and values in [0, 1].";
    }
    const std::string diffuseError = readTexture("diffuseTexture", output.albedoTexIndex);
    if (!diffuseError.empty())
    {
        return diffuseError;
    }
    const std::string specularError = readTexture("specularGlossinessTexture", output.specularGlossinessTexIndex);
    if (!specularError.empty())
    {
        return specularError;
    }
    output.specularGlossiness = true;
    output.specularFactor = {specularFactor[0], specularFactor[1], specularFactor[2]};
    output.metallicFactor = 0.0f;
    if (output.metallicRoughnessTexIndex < 0)
    {
        output.roughnessFactor = 1.0f - output.glossinessFactor;
    }
    return {};
}

static std::string ValidateAlphaMaskMaterial(const tinygltf::Model& model, const tinygltf::Material& material)
{
    if (material.alphaMode != "MASK")
    {
        return {};
    }
    if (!std::isfinite(material.alphaCutoff) || material.alphaCutoff < 0.0 ||
        !std::isfinite(static_cast<float>(material.alphaCutoff)))
    {
        return "Alpha MASK cutoff must be nonnegative and representable as a finite float.";
    }
    const auto& pbr = material.pbrMetallicRoughness;
    if (pbr.baseColorFactor.size() != 4 || !std::isfinite(pbr.baseColorFactor[3]) ||
        pbr.baseColorFactor[3] < 0.0 || pbr.baseColorFactor[3] > 1.0)
    {
        return "Alpha MASK requires base color alpha in [0, 1].";
    }
    if (pbr.baseColorTexture.index >= 0 &&
        (pbr.baseColorTexture.texCoord != 0 || !pbr.baseColorTexture.extensions.empty()))
    {
        return "Alpha MASK requires TEXCOORD_0 without texture-info extensions.";
    }
    return ValidateSampledMaterialTexture(model, pbr.baseColorTexture.index);
}

static std::string ParseThinTransmissionMaterial(const tinygltf::Model& model, const tinygltf::Material& material, GltfMaterial& output)
{
    if (material.extensions_json_string.empty())
    {
        return {};
    }
    const auto extensions = nlohmann::json::parse(material.extensions_json_string, nullptr, false);
    if (!extensions.is_object())
    {
        return "Material extensions must be a JSON object.";
    }
    const auto transmission = extensions.find("KHR_materials_transmission");
    const auto iorExtension = extensions.find("KHR_materials_ior");
    const auto volume = extensions.find("KHR_materials_volume");
    if (transmission == extensions.end() && iorExtension == extensions.end() && volume == extensions.end())
    {
        return {};
    }
    if (extensions.contains("KHR_materials_unlit"))
    {
        return "Transmission/IOR must not be combined with Unlit.";
    }
    double factor = 0.0;
    double ior = 1.5;
    double thickness = 0.0;
    int transmissionTexture = -1;
    const auto readNumber = [](const nlohmann::json& extension, const char* field, double& value)
    {
        if (!extension.is_object())
        {
            return false;
        }
        if (extension.contains(field))
        {
            const nlohmann::json& number = extension.at(field);
            if (!number.is_number())
            {
                return false;
            }
            value = number.get<double>();
        }
        return std::isfinite(value) && std::isfinite(static_cast<float>(value));
    };
    if (volume != extensions.end())
    {
        if (!readNumber(*volume, "thicknessFactor", thickness) || thickness < 0.0)
        {
            return "Volume thicknessFactor must be finite and nonnegative.";
        }
        if (volume->contains("attenuationDistance"))
        {
            double distance = 0.0;
            if (!readNumber(*volume, "attenuationDistance", distance) || distance <= 0.0 ||
                static_cast<float>(distance) <= 0.0f)
            {
                return "Volume attenuationDistance must be finite and positive when specified; omit it for infinity.";
            }
            output.volumeAbsorption.attenuationDistance = static_cast<float>(distance);
        }
        if (volume->contains("attenuationColor"))
        {
            const auto& color = volume->at("attenuationColor");
            if (!color.is_array() || color.size() != 3)
            {
                return "Volume attenuationColor must contain three linear RGB numbers in [0, 1].";
            }
            for (const auto& channel : color)
            {
                if (!channel.is_number() || !std::isfinite(channel.get<double>()) ||
                    channel.get<double>() < 0.0 || channel.get<double>() > 1.0)
                {
                    return "Volume attenuationColor must contain three linear RGB numbers in [0, 1].";
                }
            }
            for (size_t channel = 0; channel < 3; ++channel)
            {
                output.volumeAbsorption.attenuationColor[channel] = color[channel].get<float>();
            }
        }
        for (const auto& field : volume->items())
        {
            if (field.key() != "thicknessFactor" && field.key() != "attenuationDistance" &&
                field.key() != "attenuationColor" && field.key() != "extras")
            {
                return "Volume thickness textures and additional extension fields are not supported yet.";
            }
        }
    }
    if (transmission != extensions.end())
    {
        if (!readNumber(*transmission, "transmissionFactor", factor) || factor < 0.0 || factor > 1.0)
        {
            return "transmissionFactor must be a finite number in [0, 1].";
        }
        for (const auto& field : transmission->items())
        {
            if (field.key() != "transmissionFactor" && field.key() != "transmissionTexture" && field.key() != "extras")
            {
                return "Unsupported transmission extension field.";
            }
        }
        if (transmission->contains("transmissionTexture"))
        {
            const auto& texture = transmission->at("transmissionTexture");
            if (!texture.is_object() || !texture.contains("index") || !texture.at("index").is_number_integer() ||
                texture.at("index").get<double>() < 0 ||
                texture.at("index").get<double>() >= static_cast<double>(model.textures.size()))
            {
                return "transmissionTexture requires a valid nonnegative integer texture index.";
            }
            transmissionTexture = texture.at("index").get<int>();
            if (texture.contains("texCoord") &&
                (!texture.at("texCoord").is_number_integer() || texture.at("texCoord") != 0))
            {
                return "Transmission textures require TEXCOORD_0.";
            }
            for (const auto& field : texture.items())
            {
                if (field.key() == "extensions" && field.value().is_object() && field.value().empty())
                {
                    continue;
                }
                if (field.key() != "index" && field.key() != "texCoord" && field.key() != "extras")
                {
                    return "Transmission texture transforms and other texture-info extensions are not implemented.";
                }
            }
        }
    }
    if (iorExtension != extensions.end())
    {
        if (!readNumber(*iorExtension, "ior", ior) || ior < 1.0)
        {
            return "IOR must be finite and >= 1; the special IOR=0 mode is not supported.";
        }
        for (const auto& field : iorExtension->items())
        {
            if (field.key() != "ior" && field.key() != "extras")
            {
                return "Only a constant IOR is supported.";
            }
        }
    }
    if (ior != 1.5 && (factor != 1.0 || transmissionTexture >= 0))
    {
        return "Non-default IOR requires constant full transmission; opaque/mixed IOR shading is not implemented.";
    }
    const auto& pbr = material.pbrMetallicRoughness;
    if (factor > 0.0)
    {
        if (!std::isfinite(pbr.roughnessFactor) || pbr.roughnessFactor < 0.0 || pbr.roughnessFactor > 1.0 ||
            !std::isfinite(pbr.metallicFactor) || pbr.metallicFactor < 0.0 || pbr.metallicFactor > 1.0)
        {
            return "Active transmission requires finite roughness and metallic factors in [0, 1].";
        }
        if (material.normalTexture.index >= 0)
        {
            return "Active transmission currently excludes normal textures.";
        }
        if (pbr.metallicRoughnessTexture.index >= 0 &&
            (pbr.metallicRoughnessTexture.texCoord != 0 || !pbr.metallicRoughnessTexture.extensions.empty()))
        {
            return "Transmission roughness requires TEXCOORD_0 without texture-info extensions.";
        }
        if (pbr.baseColorTexture.index >= 0 &&
            (pbr.baseColorTexture.texCoord != 0 || !pbr.baseColorTexture.extensions.empty()))
        {
            return "Transmission base color requires TEXCOORD_0 without texture-info extensions.";
        }
        if ((material.alphaMode != "OPAQUE" && material.alphaMode != "MASK") || pbr.baseColorFactor.size() != 4)
        {
            return "Active transmission supports OPAQUE or MASK coverage, not alpha BLEND.";
        }
        for (double color : pbr.baseColorFactor)
        {
            if (!std::isfinite(color) || color < 0.0 || color > 1.0)
            {
                return "Transmission base color must be finite and in [0, 1].";
            }
        }
        for (const auto& extension : extensions.items())
        {
            if (extension.key() != "KHR_materials_transmission" && extension.key() != "KHR_materials_ior" &&
                extension.key() != "KHR_materials_volume")
            {
                return "Active transmission cannot be combined with unsupported material extensions (including volume).";
            }
        }
    }
    for (int index : {transmissionTexture, factor > 0.0 ? pbr.baseColorTexture.index : -1,
                     factor > 0.0 ? pbr.metallicRoughnessTexture.index : -1})
    {
        const std::string error = ValidateSampledMaterialTexture(model, index);
        if (!error.empty())
        {
            return error;
        }
    }
    if (thickness > 0.0)
    {
        if (factor != 1.0 || ior > 4.0 || transmissionTexture >= 0 || pbr.baseColorTexture.index >= 0 ||
            pbr.metallicFactor != 0.0 ||
            pbr.baseColorFactor != std::vector<double>({1.0, 1.0, 1.0, 1.0}) || material.alphaMode != "OPAQUE" ||
            material.emissiveTexture.index >= 0 || material.emissiveFactor != std::vector<double>({0.0, 0.0, 0.0}))
        {
            return "Solid volume requires white full dielectric transmission, IOR <= 4, no color/transmission textures or emission.";
        }
        output.volumeTransmission = true;
    }
    output.thinTransmission = transmission != extensions.end() && !output.volumeTransmission;
    output.transmissionFactor = static_cast<float>(factor);
    output.transmissionIor = static_cast<float>(ior);
    output.transmissionTexIndex = transmissionTexture;
    output.transmissionTintTexIndex = factor > 0.0 ? pbr.baseColorTexture.index : -1;
    for (int channel = 0; channel < 3; ++channel)
    {
        output.transmissionTint[channel] = factor > 0.0 ? static_cast<float>(pbr.baseColorFactor[channel]) : 1.0f;
    }
    return {};
}

static bool ValidateGltfImport(const tinygltf::Model& model, std::vector<GltfImportDiagnostic>& diagnostics)
{
    bool valid = true;
    const auto report = [&](GltfDiagnosticSeverity severity, const char* code,
                            const std::string& location, const char* message)
    {
        diagnostics.push_back({severity, code, location, message});
        valid = valid && severity != GltfDiagnosticSeverity::Error;
    };
    const auto warning = [&](const char* code, const std::string& location, const char* message)
    {
        report(GltfDiagnosticSeverity::Warning, code, location, message);
    };
    const auto error = [&](const char* code, const std::string& location, const char* message)
    {
        report(GltfDiagnosticSeverity::Error, code, location, message);
    };
    const auto accessorValid = [&](int index, int type, int componentType, size_t count,
                                    const std::string& location)
    {
        if (index < 0 || index >= static_cast<int>(model.accessors.size()))
        {
            error("InvalidAccessor", location, "Accessor index is outside the asset.");
            return false;
        }
        const tinygltf::Accessor& accessor = model.accessors[index];
        if (accessor.type != type || accessor.componentType != componentType || accessor.normalized ||
            accessor.sparse.isSparse || (count != 0 && accessor.count != count))
        {
            error("UnsupportedAccessor", location, "Expected dense, unnormalized attributes with matching counts and supported types.");
            return false;
        }
        if (accessor.bufferView < 0 || accessor.bufferView >= static_cast<int>(model.bufferViews.size()))
        {
            error("InvalidBufferView", location, "Accessor has no valid dense buffer view.");
            return false;
        }
        const tinygltf::BufferView& view = model.bufferViews[accessor.bufferView];
        const size_t elementSize = static_cast<size_t>(tinygltf::GetComponentSizeInBytes(componentType)) *
                                   static_cast<size_t>(tinygltf::GetNumComponentsInType(type));
        if (view.byteStride != 0 && view.byteStride != elementSize)
        {
            error("UnsupportedStride", location, "Interleaved attributes are not supported by the packed-data importer.");
            return false;
        }
        if (view.buffer < 0 || view.buffer >= static_cast<int>(model.buffers.size()))
        {
            error("InvalidBuffer", location, "Buffer view references an invalid buffer.");
            return false;
        }
        const size_t size = model.buffers[view.buffer].data.size();
        if (view.byteOffset > size || view.byteLength > size - view.byteOffset ||
            accessor.byteOffset > view.byteLength || accessor.count == 0 ||
            accessor.count > (view.byteLength - accessor.byteOffset) / elementSize ||
            (view.byteOffset + accessor.byteOffset) % tinygltf::GetComponentSizeInBytes(componentType) != 0)
        {
            error("InvalidAccessorBounds", location, "Accessor data is empty, unaligned or outside its buffer view.");
            return false;
        }
        if (componentType == TINYGLTF_COMPONENT_TYPE_FLOAT)
        {
            const unsigned char* data = GetAccessorData(model, accessor);
            for (size_t offset = 0; offset < accessor.count * elementSize; offset += sizeof(float))
            {
                float value = 0.0f;
                std::memcpy(&value, data + offset, sizeof(float));
                if (!std::isfinite(value))
                {
                    error("NonfiniteAttribute", location, "Float attributes must contain finite values.");
                    return false;
                }
            }
        }
        return true;
    };
    for (const std::string& extension : model.extensionsUsed)
    {
        if (extension == "KHR_materials_unlit" || extension == "KHR_materials_transmission" || extension == "KHR_materials_ior" ||
            extension == "KHR_materials_volume" || extension == kSpecularGlossinessExtension)
        {
            continue;
        }
        warning("UnsupportedExtension", "extensionsUsed." + extension, "Extension behavior is not implemented; only core data will be imported.");
    }
    for (const std::string& extension : model.extensionsRequired)
    {
        if (extension == "KHR_materials_unlit" || extension == "KHR_materials_transmission" || extension == "KHR_materials_ior" ||
            extension == "KHR_materials_volume")
        {
            continue;
        }
        error("RequiredExtension", "extensionsRequired." + extension, "Required extensions are not supported.");
    }
    if (!model.animations.empty())
    {
        warning("AnimationIgnored", "animations", "Animations are ignored; the static node pose is imported.");
    }
    for (size_t i = 0; i < model.materials.size(); ++i)
    {
        const tinygltf::Material& material = model.materials[i];
        const std::string location = "materials[" + std::to_string(i) + "]";
        GltfMaterial specularMaterial;
        const std::string specularError = ParseSpecularGlossinessMaterial(model, material, specularMaterial);
        if (!specularError.empty())
        {
            error("SpecularGlossinessMaterial", location, specularError.c_str());
        }
        GltfMaterial thinMaterial;
        const std::string transmissionError = ParseThinTransmissionMaterial(model, material, thinMaterial);
        if (!transmissionError.empty())
        {
            report(GltfDiagnosticSeverity::Error, "TransmissionMaterial", location, transmissionError.c_str());
        }
        else if (thinMaterial.volumeTransmission)
        {
            warning("VolumeNativePtOnly", location,
                "Convex solid volume uses Native PT only; scene placement and camera must pass the imported-volume guard.");
        }
        else if (thinMaterial.transmissionFactor > 0.0f)
        {
            warning("ThinTransmissionApproximation", location,
                   "Native PT uses an effective thin surface with GGX rough transmission, no volume refraction or colored shadows; other rendering paths remain opaque.");
        }
        const std::string alphaError = ValidateAlphaMaskMaterial(model, material);
        if (!alphaError.empty())
        {
            report(GltfDiagnosticSeverity::Error, "AlphaMaskMaterial", location, alphaError.c_str());
        }
        if (material.alphaMode == "MASK")
        {
            warning("AlphaMaskNativePtOnly", location, "Alpha MASK coverage is evaluated by Native PT; other rendering paths remain opaque.");
        }
        else if (material.alphaMode != "OPAQUE")
        {
            warning("AlphaModeIgnored", location, "Alpha MASK/BLEND is rendered as opaque; cutoff and blending are ignored.");
        }
        if (material.doubleSided)
        {
            warning("DoubleSidedNativePtOnly", location, "Material doubleSided is evaluated by Native PT; other rendering paths retain their culling policy.");
        }
        for (const auto& extension : material.extensions)
        {
            if (extension.first == "KHR_materials_unlit" || extension.first == "KHR_materials_transmission" ||
                extension.first == "KHR_materials_ior" || extension.first == "KHR_materials_volume" ||
                extension.first == kSpecularGlossinessExtension)
            {
                continue;
            }
            warning("MaterialExtensionIgnored", location + ".extensions." + extension.first,
                    "Material extension behavior is not implemented; core material fields are used.");
        }
        const auto checkTexture = [&](int index, int texCoord, const tinygltf::ExtensionMap& extensions, const char* name)
        {
            if (index >= static_cast<int>(model.textures.size()) || index < -1)
            {
                error("InvalidTexture", location + "." + name, "Texture index is outside the asset.");
            }
            if (index >= 0 && texCoord != 0)
            {
                warning("TextureCoordinateIgnored", location + "." + name, "Only TEXCOORD_0 is used; the requested coordinate set is ignored.");
            }
            if (!extensions.empty())
            {
                warning("TextureExtensionIgnored", location + "." + name, "Texture-info extensions, including texture transforms, are ignored.");
            }
        };
        checkTexture(material.pbrMetallicRoughness.baseColorTexture.index, material.pbrMetallicRoughness.baseColorTexture.texCoord,
                     material.pbrMetallicRoughness.baseColorTexture.extensions, "baseColorTexture");
        checkTexture(material.pbrMetallicRoughness.metallicRoughnessTexture.index, material.pbrMetallicRoughness.metallicRoughnessTexture.texCoord,
                     material.pbrMetallicRoughness.metallicRoughnessTexture.extensions, "metallicRoughnessTexture");
        checkTexture(material.normalTexture.index, material.normalTexture.texCoord, material.normalTexture.extensions, "normalTexture");
        checkTexture(material.emissiveTexture.index, material.emissiveTexture.texCoord, material.emissiveTexture.extensions, "emissiveTexture");
        checkTexture(material.occlusionTexture.index, material.occlusionTexture.texCoord, material.occlusionTexture.extensions, "occlusionTexture");
    }
    for (size_t i = 0; i < model.textures.size(); ++i)
    {
        const tinygltf::Texture& texture = model.textures[i];
        const std::string location = "textures[" + std::to_string(i) + "]";
        if (texture.source < 0 || texture.source >= static_cast<int>(model.images.size()))
        {
            error("InvalidTextureSource", location, "Texture source must reference a decoded core image.");
        }
        if (texture.sampler >= 0)
        {
            warning("SamplerIgnored", location, "Per-texture sampler settings are ignored; the renderer's shared sampler is used.");
        }
    }
    for (size_t meshIndex = 0; meshIndex < model.meshes.size(); ++meshIndex)
    {
        const tinygltf::Mesh& mesh = model.meshes[meshIndex];
        for (size_t primitiveIndex = 0; primitiveIndex < mesh.primitives.size(); ++primitiveIndex)
        {
            const tinygltf::Primitive& primitive = mesh.primitives[primitiveIndex];
            const std::string location = "meshes[" + std::to_string(meshIndex) + "].primitives[" + std::to_string(primitiveIndex) + "]";
            if (primitive.mode != TINYGLTF_MODE_TRIANGLES && primitive.mode != -1)
            {
                error("UnsupportedPrimitiveMode", location, "Only indexed TRIANGLES primitives are supported.");
            }
            if (primitive.material < -1 || primitive.material >= static_cast<int>(model.materials.size()))
            {
                error("InvalidMaterial", location, "Primitive material index is outside the asset.");
            }
            if (!primitive.targets.empty())
            {
                warning("MorphTargetsIgnored", location, "Morph targets are ignored; base vertex data is imported.");
            }
            const auto position = primitive.attributes.find("POSITION");
            if (position == primitive.attributes.end() ||
                !accessorValid(position->second, TINYGLTF_TYPE_VEC3, TINYGLTF_COMPONENT_TYPE_FLOAT, 0, location + ".POSITION"))
            {
                error("MissingOrInvalidPosition", location, "A supported POSITION accessor is required.");
                continue;
            }
            const size_t vertexCount = model.accessors[position->second].count;
            for (const auto& attribute : primitive.attributes)
            {
                int type = 0;
                if (attribute.first == "NORMAL")
                {
                    type = TINYGLTF_TYPE_VEC3;
                }
                if (attribute.first == "TANGENT")
                {
                    type = TINYGLTF_TYPE_VEC4;
                }
                if (attribute.first == "TEXCOORD_0")
                {
                    type = TINYGLTF_TYPE_VEC2;
                }
                if (type != 0)
                {
                    accessorValid(attribute.second, type, TINYGLTF_COMPONENT_TYPE_FLOAT, vertexCount, location + "." + attribute.first);
                }
                else if (attribute.first != "POSITION")
                {
                    warning("AttributeIgnored", location + "." + attribute.first, "Vertex attribute is not consumed by the renderer.");
                }
            }
            if (!primitive.attributes.contains("NORMAL"))
            {
                warning("MissingNormals", location, "Missing normals use a fixed fallback, not generated smooth normals.");
            }
            if (primitive.material >= 0 && primitive.material < static_cast<int>(model.materials.size()) &&
                model.materials[primitive.material].normalTexture.index >= 0 &&
                !primitive.attributes.contains("TANGENT"))
            {
                warning("MissingTangents", location, "Native PT generates missing UV tangents when normals and TEXCOORD_0 are valid; GBuffer retains its fallback frame.");
            }
            if (primitive.material >= 0 && primitive.material < static_cast<int>(model.materials.size()) &&
                !primitive.attributes.contains("TEXCOORD_0"))
            {
                const tinygltf::Material& material = model.materials[primitive.material];
                if (material.alphaMode == "MASK" && material.pbrMetallicRoughness.baseColorTexture.index >= 0)
                {
                    error("MissingAlphaMaskTexcoords", location, "Textured alpha MASK requires TEXCOORD_0.");
                }
                GltfMaterial transmission;
                if (ParseThinTransmissionMaterial(model, material, transmission).empty() &&
                    transmission.transmissionFactor > 0.0f &&
                    (transmission.transmissionTexIndex >= 0 || transmission.transmissionTintTexIndex >= 0 ||
                     material.pbrMetallicRoughness.metallicRoughnessTexture.index >= 0))
                {
                    error("MissingTransmissionTexcoords", location,
                          "Textured transmission requires a valid TEXCOORD_0 attribute.");
                }
                if (material.pbrMetallicRoughness.baseColorTexture.index >= 0 ||
                    material.pbrMetallicRoughness.metallicRoughnessTexture.index >= 0 ||
                    material.normalTexture.index >= 0 || material.emissiveTexture.index >= 0 || material.occlusionTexture.index >= 0)
                {
                    warning("MissingTexcoords", location, "Textured material has no TEXCOORD_0; a constant zero UV is used.");
                }
            }
            if (primitive.indices < 0 || primitive.indices >= static_cast<int>(model.accessors.size()))
            {
                error("MissingIndices", location, "A supported index accessor is required.");
                continue;
            }
            const tinygltf::Accessor& indices = model.accessors[primitive.indices];
            const int component = indices.componentType;
            if (component != TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE && component != TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT &&
                component != TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT)
            {
                error("UnsupportedIndices", location, "Indices must be unsigned 8-, 16-, or 32-bit values.");
                continue;
            }
            if (!accessorValid(primitive.indices, TINYGLTF_TYPE_SCALAR, component, 0, location + ".indices"))
            {
                continue;
            }
            if (indices.count % 3 != 0)
            {
                error("InvalidTriangleCount", location, "Triangle index count must be a multiple of three.");
            }
            const unsigned char* data = GetAccessorData(model, indices);
            const size_t bytes = tinygltf::GetComponentSizeInBytes(component);
            for (size_t i = 0; i < indices.count; ++i)
            {
                uint32_t index = 0;
                std::memcpy(&index, data + i * bytes, bytes);
                if (index >= vertexCount)
                {
                    error("IndexOutOfRange", location, "Triangle index references a vertex outside POSITION.");
                    break;
                }
            }
        }
    }
    for (size_t i = 0; i < model.nodes.size(); ++i)
    {
        const tinygltf::Node& node = model.nodes[i];
        if (node.mesh < -1 || node.mesh >= static_cast<int>(model.meshes.size()))
        {
            error("InvalidMesh", "nodes[" + std::to_string(i) + "]", "Node mesh index is outside the asset.");
        }
        if (node.skin >= 0)
        {
            warning("SkinIgnored", "nodes[" + std::to_string(i) + "]", "Skinning is ignored; undeformed vertices are imported.");
        }
    }
    std::vector<uint8_t> nodeState(model.nodes.size(), 0);
    std::function<void(int)> visitNode;
    visitNode = [&](int index)
    {
        if (index < 0 || index >= static_cast<int>(model.nodes.size()))
        {
            error("InvalidNode", "nodes", "Scene or child node index is outside the asset.");
            return;
        }
        if (nodeState[index] == 1)
        {
            error("NodeCycle", "nodes[" + std::to_string(index) + "]", "Cyclic node hierarchies cannot be imported.");
            return;
        }
        if (nodeState[index] == 2)
        {
            return;
        }
        nodeState[index] = 1;
        for (int child : model.nodes[index].children)
        {
            visitNode(child);
        }
        nodeState[index] = 2;
    };
    for (size_t i = 0; i < model.nodes.size(); ++i)
    {
        visitNode(static_cast<int>(i));
    }
    for (const tinygltf::Scene& scene : model.scenes)
    {
        for (int root : scene.nodes)
        {
            visitNode(root);
        }
    }
    if (model.defaultScene < -1 || model.defaultScene >= static_cast<int>(model.scenes.size()))
    {
        error("InvalidScene", "scene", "Default scene index is outside the asset.");
    }
    if (valid)
    {
        bool hasVolume = false;
        for (const auto& material : model.materials)
        {
            GltfMaterial parsed;
            ParseThinTransmissionMaterial(model, material, parsed);
            hasVolume = hasVolume || parsed.volumeTransmission;
        }
        if (hasVolume)
        {
            size_t meshNodes = 0;
            for (const auto& node : model.nodes)
            {
                meshNodes += node.mesh >= 0 ? 1 : 0;
            }
            if (model.meshes.size() != 1 || model.materials.size() != 1 ||
                model.meshes[0].primitives.size() != 1 || model.meshes[0].primitives[0].material != 0 || meshNodes != 1)
            {
                error("VolumeMesh", "meshes", "Volume asset requires one mesh node, one primitive and one material.");
            }
            else
            {
                GltfMeshData mesh;
                int material = -1;
                if (!AppendPrimitive(model, model.meshes[0].primitives[0], DirectX::XMMatrixIdentity(), mesh, material))
                {
                    error("VolumeMesh", "meshes[0]", "Volume mesh conversion failed.");
                }
                else
                {
                    std::vector<RtPbrSurvey::ConvexVolumeBounds::Position> positions;
                    for (const auto& vertex : mesh.vertices)
                    {
                        positions.push_back({vertex.position.x, vertex.position.y, vertex.position.z});
                    }
                    std::string reason;
                    if (!RtPbrSurvey::ConvexVolumeBounds::Build(positions, mesh.indices, &reason))
                    {
                        error("VolumeMesh", "meshes[0]", reason.c_str());
                    }
                }
            }
        }
    }
    return valid;
}

struct PendingGltfImage
{
    int index;
    int width;
    int height;
    std::string error;
    std::string warning;
    std::exception_ptr exception;
};

static bool DecodeGltfImages(tinygltf::Model& model,
                             std::vector<PendingGltfImage>& pendingImages,
                             const std::function<void(int)>& reportProgress,
                             std::string& error,
                             std::string& warning)
{
    if (pendingImages.empty())
    {
        return true;
    }

    // Bound the number of simultaneous decoder allocations and leave CPUs
    // available for the render thread and the window message loop.
    const unsigned int hardwareThreads = std::thread::hardware_concurrency();
    const size_t workerCount = (std::min)(pendingImages.size(),
        static_cast<size_t>(std::clamp(hardwareThreads / 2, 1u, 8u)));
    std::atomic<size_t> nextImage{0};
    std::atomic<size_t> completed{0};
    std::atomic<bool> stopped{false};
    std::mutex progressMutex;
    const auto decode = [&](std::stop_token stopToken)
    {
        while (!stopToken.stop_requested() && !stopped.load(std::memory_order_relaxed))
        {
            const size_t pos = nextImage.fetch_add(1, std::memory_order_relaxed);
            if (pos >= pendingImages.size())
            {
                return;
            }

            auto& request = pendingImages[pos];
            try
            {
                if (reportProgress)
                {
                    const std::lock_guard lock(progressMutex);
                    if (stopped.load(std::memory_order_relaxed))
                    {
                        return;
                    }
                    reportProgress(15 + static_cast<int>(30 * completed.load(std::memory_order_relaxed) /
                                                        pendingImages.size()));
                }

                auto& image = model.images[static_cast<size_t>(request.index)];
                // Keep the encoded bytes separate while the decoder writes into image.image.
                auto encoded = std::move(image.image);
                if (!tinygltf::LoadImageData(&image, request.index, &request.error, &request.warning,
                                            request.width, request.height, encoded.data(),
                                            static_cast<int>(encoded.size()), nullptr))
                {
                    stopped.store(true, std::memory_order_relaxed);
                    return;
                }
                completed.fetch_add(1, std::memory_order_relaxed);
            }
            catch (...)
            {
                request.exception = std::current_exception();
                stopped.store(true, std::memory_order_relaxed);
                return;
            }
        }
    };

    std::vector<std::jthread> workers;
    workers.reserve(workerCount - 1);
    for (size_t i = 1; i < workerCount; ++i)
    {
        workers.emplace_back(decode);
    }
    decode(std::stop_token{});
    for (auto& worker : workers)
    {
        worker.join();
    }

    for (const auto& request : pendingImages)
    {
        if (request.exception)
        {
            std::rethrow_exception(request.exception);
        }
        error += request.error;
        warning += request.warning;
    }
    return !stopped.load(std::memory_order_relaxed);
}

static bool LoadGltfModel(const std::string& path, tinygltf::Model& model, std::string& message,
                          std::vector<GltfImportDiagnostic>& diagnostics,
                          const std::function<void(int)>& reportProgress = {})
{
    tinygltf::TinyGLTF loader;
    loader.SetStoreOriginalJSONForExtrasAndExtensions(true);
    std::vector<PendingGltfImage> pendingImages;
    loader.SetImageLoader(
        [&](tinygltf::Image* image, int index, std::string* error, std::string*,
            int width, int height, const unsigned char* bytes, int size, void*)
        {
            if (reportProgress)
            {
                reportProgress(10);
            }
            if (size <= 0)
            {
                if (error)
                {
                    *error += "Empty glTF image data for image[" + std::to_string(index) + "].\n";
                }
                return false;
            }
            // The parser can invalidate the byte pointer after this callback.
            image->image.assign(bytes, bytes + size);
            pendingImages.push_back({index, width, height});
            return true;
        },
        nullptr);
    std::string warn;
    std::string error;
    const std::string resolvedPath = ResolveGltfPath(path);
    const bool isGlb = resolvedPath.size() >= 4 && resolvedPath.substr(resolvedPath.size() - 4) == ".glb";
    const bool loaded = (isGlb ? loader.LoadBinaryFromFile(&model, &error, &warn, resolvedPath)
                               : loader.LoadASCIIFromFile(&model, &error, &warn, resolvedPath)) &&
                        DecodeGltfImages(model, pendingImages, reportProgress, error, warn);

    if (!warn.empty())
    {
        OutputDebugStringA(("glTF warning: " + warn + "\n").c_str());
    }
    if (!error.empty())
    {
        OutputDebugStringA(("glTF error: " + error + "\n").c_str());
    }

    message = !error.empty() ? error : warn;
    if (!loaded)
    {
        return false;
    }
    const bool valid = ValidateGltfImport(model, diagnostics);
    for (const GltfImportDiagnostic& diagnostic : diagnostics)
    {
        const std::string text = "[glTF][" + std::string(diagnostic.severity == GltfDiagnosticSeverity::Error ? "ERROR" : "WARNING") +
                                 "][" + diagnostic.code + "] " + path + " " + diagnostic.location + ": " + diagnostic.message + "\n";
        OutputDebugStringA(text.c_str());
        std::fputs(text.c_str(), stderr);
        if (diagnostic.severity == GltfDiagnosticSeverity::Error && valid == false)
        {
            message = diagnostic.code + ": " + diagnostic.location + ": " + diagnostic.message;
        }
    }
    return valid;
}

static void CopyMaterialsAndTextures(const tinygltf::Model& model, GltfMeshData& outMesh)
{
    outMesh.materials.resize(model.materials.size());
    for (size_t materialIndex = 0; materialIndex < model.materials.size(); materialIndex++)
    {
        const auto& material = model.materials[materialIndex];
        const auto& pbr = material.pbrMetallicRoughness;
        GltfMaterial& destination = outMesh.materials[materialIndex];
        destination.alphaMask = material.alphaMode == "MASK";
        destination.alphaCutoff = destination.alphaMask ? static_cast<float>(material.alphaCutoff) : 0.5f;
        destination.doubleSided = material.doubleSided;
        ParseThinTransmissionMaterial(model, material, destination);
        destination.unlit = material.extensions.find("KHR_materials_unlit") != material.extensions.end();
        destination.albedoTexIndex = pbr.baseColorTexture.index;
        destination.metallicRoughnessTexIndex = pbr.metallicRoughnessTexture.index;
        destination.emissiveTexIndex = material.emissiveTexture.index;
        destination.occlusionTexIndex = material.occlusionTexture.index;
        destination.normalTexIndex = material.normalTexture.index;
        destination.normalTextureScale = static_cast<float>(material.normalTexture.scale);
        for (int channel = 0; channel < 3; ++channel)
        {
            destination.emissiveFactor[channel] = static_cast<float>(material.emissiveFactor[channel]);
        }
        destination.roughnessFactor = static_cast<float>(pbr.roughnessFactor);
        destination.metallicFactor = static_cast<float>(pbr.metallicFactor);
        destination.occlusionStrength = static_cast<float>(material.occlusionTexture.strength);
        destination.name = material.name;
        DBG_PRINT("model.materials[%zu].name = %s\n", materialIndex, material.name.c_str());
        DBG_PRINT("baseColorTexture.index: %d\n", destination.albedoTexIndex);
        DBG_PRINT("metallicRoughnessTexture.index: %d\n", destination.metallicRoughnessTexIndex);
        DBG_PRINT("emissiveTexture.index: %d\n", destination.emissiveTexIndex);
        DBG_PRINT("occlusionTexture.index: %d\n", destination.occlusionTexIndex);
        DBG_PRINT("normalTexture.index: %d\n", destination.normalTexIndex);
        for (int factorIndex = 0; factorIndex < 4; factorIndex++)
        {
            destination.baseColorFactor[factorIndex] = static_cast<float>(pbr.baseColorFactor[factorIndex]);
            DBG_PRINT("baseColorFactor[%d]: %f\n", factorIndex, destination.baseColorFactor[factorIndex]);
        }
        ParseSpecularGlossinessMaterial(model, material, destination);
        DBG_PRINT("roughnessFactor: %f\n", destination.roughnessFactor);
        DBG_PRINT("metallicFactor: %f\n", destination.metallicFactor);
        DBG_PRINT("occlusionStrength: %f\n", destination.occlusionStrength);
    }

    outMesh.textures.reserve(model.textures.size());
    for (const tinygltf::Texture& texture : model.textures)
    {
        if (texture.source < 0 || texture.source >= static_cast<int>(model.images.size()))
        {
            continue;
        }

        const tinygltf::Image& image = model.images[texture.source];
        GltfTextureData destination = {};
        DBG_PRINT("image.name = %s\n", image.name.c_str());
        destination.width = image.width;
        destination.height = image.height;
        destination.component = image.component;
        destination.pixels = image.image;
        outMesh.textures.push_back(std::move(destination));
    }
    int whiteEmissiveTexture = -1;
    for (GltfMaterial& material : outMesh.materials)
    {
        if (material.emissiveTexIndex < 0 &&
            (material.emissiveFactor[0] > 0.0f || material.emissiveFactor[1] > 0.0f || material.emissiveFactor[2] > 0.0f))
        {
            if (whiteEmissiveTexture < 0)
            {
                whiteEmissiveTexture = static_cast<int>(outMesh.textures.size());
                GltfTextureData texture = {};
                texture.width = texture.height = 1;
                texture.component = 4;
                texture.pixels = {255, 255, 255, 255};
                outMesh.textures.push_back(std::move(texture));
            }
            material.emissiveTexIndex = whiteEmissiveTexture;
        }
    }
}

bool LoadGltfMesh(const std::string& path, GltfMeshData& outMesh,
                  std::vector<GltfImportDiagnostic>* diagnostics, const std::function<void(int)>& reportProgress)
{
    if (reportProgress)
    {
        reportProgress(5);
    }
    outMesh = {};
    tinygltf::Model model;
    std::string message;
    std::vector<GltfImportDiagnostic> importDiagnostics;
    const bool loaded = LoadGltfModel(path, model, message, importDiagnostics, reportProgress);
    if (diagnostics != nullptr)
    {
        *diagnostics = importDiagnostics;
    }
    if (!loaded)
        return false;

    if (model.meshes.empty())
        return false;

    if (reportProgress)
    {
        reportProgress(45);
    }
    size_t visitedNodes = 0;
    int matIndex = -1;
    std::function<bool(int, DirectX::XMMATRIX)> appendNode;
    appendNode = [&](int nodeIndex, DirectX::XMMATRIX parentTransform)
    {
        if (nodeIndex < 0 || nodeIndex >= static_cast<int>(model.nodes.size()))
            return false;

        if (reportProgress)
        {
            ++visitedNodes;
            reportProgress(45 + static_cast<int>(25 * (std::min)(visitedNodes, model.nodes.size()) /
                                                 model.nodes.size()));
        }
        const tinygltf::Node& node = model.nodes[nodeIndex];
        const DirectX::XMMATRIX nodeTransform = GetNodeLocalTransform(node) * parentTransform;

        if (node.mesh >= 0)
        {
            const tinygltf::Mesh& mesh = model.meshes[node.mesh];
            for (const tinygltf::Primitive& primitive : mesh.primitives)
            {
                if (!AppendPrimitive(model, primitive, nodeTransform, outMesh, matIndex))
                    return false;
            }
        }

        for (const int childIndex : node.children)
        {
            if (!appendNode(childIndex, nodeTransform))
                return false;
        }

        return true;
    };

    const int sceneIndex = model.defaultScene >= 0 ? model.defaultScene : 0;
    if (!model.scenes.empty() && sceneIndex >= 0 && sceneIndex < static_cast<int>(model.scenes.size()))
    {
        for (const int nodeIndex : model.scenes[sceneIndex].nodes)
        {
            if (!appendNode(nodeIndex, DirectX::XMMatrixIdentity()))
                return false;
        }
    }
    else
    {
        for (const tinygltf::Mesh& mesh : model.meshes)
        {
            for (const tinygltf::Primitive& primitive : mesh.primitives)
            {
                if (reportProgress)
                {
                    reportProgress(45);
                }
                if (!AppendPrimitive(model, primitive, DirectX::XMMatrixIdentity(), outMesh, matIndex))
                    return false;
            }
        }
    }

    if (outMesh.vertices.empty() || outMesh.indices.empty())
        return false;

    outMesh.materialIndex = matIndex;

    DBG_PRINT("Material index: %d\n", matIndex);

    if (reportProgress)
    {
        reportProgress(75);
    }
    CopyMaterialsAndTextures(model, outMesh);
    if (reportProgress)
    {
        reportProgress(85);
    }

    return true;
}

struct Engine::GltfSceneAsset::Impl
{
    tinygltf::Model model;
};

static std::vector<int> GetGltfSceneRootNodes(const tinygltf::Model& model)
{
    const int sceneIndex = model.defaultScene >= 0 ? model.defaultScene : 0;
    if (!model.scenes.empty() && sceneIndex >= 0 && sceneIndex < static_cast<int>(model.scenes.size()))
    {
        return model.scenes[sceneIndex].nodes;
    }

    std::vector<bool> isChild(model.nodes.size(), false);
    for (const tinygltf::Node& node : model.nodes)
    {
        for (int childIndex : node.children)
        {
            if (childIndex >= 0 && childIndex < static_cast<int>(isChild.size()))
            {
                isChild[childIndex] = true;
            }
        }
    }

    std::vector<int> roots;
    for (size_t nodeIndex = 0; nodeIndex < model.nodes.size(); nodeIndex++)
    {
        if (!isChild[nodeIndex])
        {
            roots.push_back(static_cast<int>(nodeIndex));
        }
    }
    return roots;
}

Engine::GltfSceneAsset::GltfSceneAsset(std::shared_ptr<const Impl> impl) : m_impl(std::move(impl)) {}

bool Engine::GltfSceneAsset::IsValid() const
{
    return m_impl != nullptr;
}

Engine::GltfSceneAssetLoadResult Engine::LoadGltfSceneAsset(const std::string& path)
{
    GltfSceneAssetLoadResult result = {};
    auto impl = std::make_shared<GltfSceneAsset::Impl>();
    if (!LoadGltfModel(path, impl->model, result.message, result.diagnostics))
    {
        result.status = GltfSceneAssetLoadStatus::FileLoadFailed;
        for (const GltfImportDiagnostic& diagnostic : result.diagnostics)
        {
            if (diagnostic.severity == GltfDiagnosticSeverity::Error)
            {
                result.status = GltfSceneAssetLoadStatus::UnsupportedData;
                break;
            }
        }
        return result;
    }
    if (impl->model.meshes.empty())
    {
        result.status = GltfSceneAssetLoadStatus::NoMeshes;
        result.message = "The glTF asset contains no meshes.";
        return result;
    }

    result.status = GltfSceneAssetLoadStatus::Success;
    result.asset = GltfSceneAsset(std::move(impl));
    return result;
}

std::vector<std::string> Engine::GetGltfMeshNodeNames(const GltfSceneAsset& asset)
{
    std::vector<std::string> names;
    if (!asset.m_impl)
    {
        return names;
    }

    const tinygltf::Model& model = asset.m_impl->model;
    std::function<void(int)> appendNames;
    appendNames = [&](int nodeIndex)
    {
        if (nodeIndex < 0 || nodeIndex >= static_cast<int>(model.nodes.size()))
        {
            return;
        }

        const tinygltf::Node& node = model.nodes[nodeIndex];
        if (node.mesh >= 0 && !node.name.empty())
        {
            names.push_back(node.name);
        }
        for (int childIndex : node.children)
        {
            appendNames(childIndex);
        }
    };

    for (int rootNodeIndex : GetGltfSceneRootNodes(model))
    {
        appendNames(rootNodeIndex);
    }
    return names;
}

Engine::GltfNodeMeshStatus
Engine::GltfSceneAsset::ExtractNodeMesh(const std::string& nodeName, GltfMeshData& outMesh, std::string& message) const
{
    outMesh = {};
    message.clear();
    if (!m_impl)
    {
        message = "The glTF scene asset is invalid.";
        return GltfNodeMeshStatus::InvalidAsset;
    }

    const tinygltf::Model& model = m_impl->model;
    int matchCount = 0;
    bool conversionSucceeded = true;
    int firstMaterialIndex = -1;
    std::function<void(int, DirectX::XMMATRIX)> findNode;
    findNode = [&](int nodeIndex, DirectX::XMMATRIX parentTransform)
    {
        if (nodeIndex < 0 || nodeIndex >= static_cast<int>(model.nodes.size()))
        {
            conversionSucceeded = false;
            return;
        }

        const tinygltf::Node& node = model.nodes[nodeIndex];
        const DirectX::XMMATRIX nodeTransform = GetNodeLocalTransform(node) * parentTransform;
        if (node.mesh >= 0 && node.name == nodeName)
        {
            matchCount++;
            if (matchCount == 1 && node.mesh < static_cast<int>(model.meshes.size()))
            {
                const tinygltf::Mesh& mesh = model.meshes[node.mesh];
                for (const tinygltf::Primitive& primitive : mesh.primitives)
                {
                    if (!AppendPrimitive(model, primitive, nodeTransform, outMesh, firstMaterialIndex))
                    {
                        conversionSucceeded = false;
                        break;
                    }
                }
            }
        }

        for (int childIndex : node.children)
        {
            findNode(childIndex, nodeTransform);
        }
    };

    for (int rootNodeIndex : GetGltfSceneRootNodes(model))
    {
        findNode(rootNodeIndex, DirectX::XMMatrixIdentity());
    }

    if (matchCount == 0)
    {
        message = "No mesh node named '" + nodeName + "' exists in the default glTF scene.";
        return GltfNodeMeshStatus::NodeNotFound;
    }
    if (matchCount > 1)
    {
        outMesh = {};
        message = "More than one mesh node is named '" + nodeName + "' in the default glTF scene.";
        return GltfNodeMeshStatus::DuplicateNodeName;
    }
    if (!conversionSucceeded || outMesh.vertices.empty() || outMesh.indices.empty())
    {
        outMesh = {};
        message = "The mesh node named '" + nodeName + "' could not be converted.";
        return GltfNodeMeshStatus::MeshConversionFailed;
    }

    outMesh.materialIndex = firstMaterialIndex;
    CopyMaterialsAndTextures(model, outMesh);
    return GltfNodeMeshStatus::Success;
}

Engine::GltfNodeMeshStatus
Engine::GltfSceneAsset::ExtractNodeMesh(uint32_t requestedNodeIndex, GltfMeshData& outMesh, std::string& message) const
{
    outMesh = {};
    message.clear();
    if (!m_impl)
    {
        message = "The glTF scene asset is invalid.";
        return GltfNodeMeshStatus::InvalidAsset;
    }

    const tinygltf::Model& model = m_impl->model;
    if (requestedNodeIndex >= model.nodes.size())
    {
        message = "The glTF node index is outside the asset.";
        return GltfNodeMeshStatus::NodeNotFound;
    }

    bool found = false;
    bool conversionSucceeded = true;
    int firstMaterialIndex = -1;
    std::function<void(int, DirectX::XMMATRIX)> findNode;
    findNode = [&](int nodeIndex, DirectX::XMMATRIX parentTransform)
    {
        if (nodeIndex < 0 || nodeIndex >= static_cast<int>(model.nodes.size()))
        {
            conversionSucceeded = false;
            return;
        }
        const tinygltf::Node& node = model.nodes[nodeIndex];
        const DirectX::XMMATRIX nodeTransform = GetNodeLocalTransform(node) * parentTransform;
        if (static_cast<uint32_t>(nodeIndex) == requestedNodeIndex)
        {
            found = true;
            if (node.mesh < 0 || node.mesh >= static_cast<int>(model.meshes.size()))
            {
                conversionSucceeded = false;
                return;
            }
            for (const tinygltf::Primitive& primitive : model.meshes[node.mesh].primitives)
            {
                if (!AppendPrimitive(model, primitive, nodeTransform, outMesh, firstMaterialIndex))
                {
                    conversionSucceeded = false;
                    break;
                }
            }
            return;
        }
        for (int childIndex : node.children)
        {
            findNode(childIndex, nodeTransform);
        }
    };
    for (int rootNodeIndex : GetGltfSceneRootNodes(model))
    {
        findNode(rootNodeIndex, DirectX::XMMatrixIdentity());
    }
    if (!found)
    {
        message = "The glTF node is not reachable from the default scene.";
        return GltfNodeMeshStatus::NodeNotFound;
    }
    if (!conversionSucceeded || outMesh.vertices.empty() || outMesh.indices.empty())
    {
        outMesh = {};
        message = "The glTF node mesh could not be converted.";
        return GltfNodeMeshStatus::MeshConversionFailed;
    }
    outMesh.materialIndex = firstMaterialIndex;
    CopyMaterialsAndTextures(model, outMesh);
    return GltfNodeMeshStatus::Success;
}
