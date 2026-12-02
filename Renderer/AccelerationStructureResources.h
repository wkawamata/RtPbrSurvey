#pragma once

#include "SimpleDescriptorHeapAllocator.h"

#include <d3d12.h>
#include <span>
#include <vector>
#include <wrl/client.h>

namespace Engine
{

struct InstanceData;
struct Material;
struct SceneMesh;

struct AccelerationStructureGeometry
{
    UINT firstVertex = 0;
    UINT vertexCount = 0;
    UINT firstIndex = 0;
    UINT indexCount = 0;
    UINT primitiveBase = 0;
    bool hasMaskedVertexMaterial = false;
};

struct AccelerationStructureMesh
{
    std::vector<AccelerationStructureGeometry> geometries;
    bool usesInstanceMaterial = false;
};

AccelerationStructureMesh BuildAccelerationStructureMesh(
    const SceneMesh& mesh,
    const AccelerationStructureGeometry& range,
    bool classifyShadows);

struct AccelerationStructureResources
{
    struct BlasResources
    {
        Microsoft::WRL::ComPtr<ID3D12Resource> result;
        Microsoft::WRL::ComPtr<ID3D12Resource> scratch;
    };

    std::vector<BlasResources> blases;
    Microsoft::WRL::ComPtr<ID3D12Resource> tlas;
    Microsoft::WRL::ComPtr<ID3D12Resource> tlasScratch;
    DescriptorAllocation tlasSrv;

    bool Build(
        ID3D12Device* device,
        ID3D12GraphicsCommandList* commandList,
        ID3D12Resource* vertexBuffer,
        ID3D12Resource* indexBuffer,
        UINT totalVertexCount,
        std::span<const AccelerationStructureMesh> meshes,
        const InstanceData* instances,
        std::span<const Material> shadowMaterials,
        UINT instanceCount,
        ID3D12Resource* tlasInstanceBuffer,
        SimpleDescriptorHeapAllocator& descriptorHeapAllocator);

    bool RebuildTlas(
        ID3D12Device* device,
        ID3D12GraphicsCommandList* commandList,
        std::span<const AccelerationStructureMesh> meshes,
        const InstanceData* instances,
        std::span<const Material> shadowMaterials,
        UINT instanceCount,
        ID3D12Resource* tlasInstanceBuffer);

    void Release();
};

} // namespace Engine
