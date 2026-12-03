#include "stdafx.h"

#include "AccelerationStructureResources.h"
#include "Material.h"

#include "../Shared/Error.h"
#include "../Scene/Scene.h"

#include <d3dx12_core.h>
#include <d3dx12_resource_helpers.h>
#include <pix3.h>
#include <stdexcept>

namespace Engine
{
namespace
{

bool QueryDevice5(ID3D12Device* device, Microsoft::WRL::ComPtr<ID3D12Device5>& device5)
{
    if (device == nullptr)
    {
        return false;
    }

    return SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&device5)));
}

D3D12_RAYTRACING_GEOMETRY_DESC CreateTriangleGeometryDesc(
    ID3D12Resource* vertexBuffer,
    ID3D12Resource* indexBuffer,
    UINT totalVertexCount,
    const AccelerationStructureGeometry& geometry)
{
    D3D12_RAYTRACING_GEOMETRY_DESC geometryDesc = {};
    geometryDesc.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
    geometryDesc.Flags = geometry.hasMaskedVertexMaterial
        ? D3D12_RAYTRACING_GEOMETRY_FLAG_NONE
        : D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
    geometryDesc.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
    geometryDesc.Triangles.VertexCount = geometry.indexCount > 0 ? totalVertexCount : geometry.vertexCount;
    geometryDesc.Triangles.VertexBuffer.StartAddress =
        vertexBuffer->GetGPUVirtualAddress() +
        (geometry.indexCount > 0 ? 0 : static_cast<UINT64>(geometry.firstVertex) * sizeof(SceneVertex));
    geometryDesc.Triangles.VertexBuffer.StrideInBytes = sizeof(SceneVertex);

    if (indexBuffer != nullptr && geometry.indexCount > 0)
    {
        geometryDesc.Triangles.IndexFormat = DXGI_FORMAT_R32_UINT;
        geometryDesc.Triangles.IndexCount = geometry.indexCount;
        geometryDesc.Triangles.IndexBuffer =
            indexBuffer->GetGPUVirtualAddress() + static_cast<UINT64>(geometry.firstIndex) * sizeof(uint32_t);
    }
    else
    {
        geometryDesc.Triangles.IndexFormat = DXGI_FORMAT_UNKNOWN;
        geometryDesc.Triangles.IndexCount = 0;
    }

    return geometryDesc;
}

D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS CreateBlasInputs(
    std::span<const D3D12_RAYTRACING_GEOMETRY_DESC> geometries)
{
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs = {};
    inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
    inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
    inputs.NumDescs = static_cast<UINT>(geometries.size());
    inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    inputs.pGeometryDescs = geometries.data();
    return inputs;
}

D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO GetPrebuildInfo(
    ID3D12Device5* device5,
    const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS& inputs)
{
    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO prebuildInfo = {};
    device5->GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &prebuildInfo);
    return prebuildInfo;
}

Microsoft::WRL::ComPtr<ID3D12Resource> CreateBufferResource(
    ID3D12Device* device,
    UINT64 sizeInBytes,
    D3D12_HEAP_TYPE heapType,
    D3D12_RESOURCE_STATES initialState,
    D3D12_RESOURCE_FLAGS flags,
    const wchar_t* name)
{
    Microsoft::WRL::ComPtr<ID3D12Resource> resource;
    CD3DX12_HEAP_PROPERTIES heapProperties(heapType);
    D3D12_RESOURCE_DESC desc = CD3DX12_RESOURCE_DESC::Buffer(sizeInBytes, flags);
    ThrowIfFailed(device->CreateCommittedResource(
        &heapProperties,
        D3D12_HEAP_FLAG_NONE,
        &desc,
        initialState,
        nullptr,
        IID_PPV_ARGS(&resource)));
    resource->SetName(name);
    return resource;
}

void AddUavBarrier(ID3D12GraphicsCommandList* commandList, ID3D12Resource* resource)
{
    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    barrier.UAV.pResource = resource;
    commandList->ResourceBarrier(1, &barrier);
}

void FillTlasInstanceDescs(
    D3D12_RAYTRACING_INSTANCE_DESC* outDescs,
    std::span<const AccelerationStructureResources::BlasResources> blases,
    std::span<const AccelerationStructureMesh> meshes,
    const InstanceData* instances,
    std::span<const Material> shadowMaterials,
    UINT instanceCount)
{
    for (UINT i = 0; i < instanceCount; ++i)
    {
        D3D12_RAYTRACING_INSTANCE_DESC& desc = outDescs[i];
        ZeroMemory(&desc, sizeof(desc));

        desc.InstanceID = i;
        desc.InstanceMask = HasRenderableTransform(instances[i]) ? 0xFF : 0;
        desc.InstanceContributionToHitGroupIndex = 0;
        desc.Flags = D3D12_RAYTRACING_INSTANCE_FLAG_NONE;
        const SceneMeshId meshId = instances[i].meshId;
        if (meshId >= blases.size() || meshId >= meshes.size())
        {
            continue;
        }
        desc.AccelerationStructure = blases[meshId].result->GetGPUVirtualAddress();
        const uint32_t materialId = instances[i].materialId;
        if (meshes[meshId].usesInstanceMaterial && materialId < shadowMaterials.size() &&
            (shadowMaterials[materialId].flags & kMaterialFlagAlphaMask) != 0)
        {
            desc.Flags = D3D12_RAYTRACING_INSTANCE_FLAG_FORCE_NON_OPAQUE;
        }

        // InstanceData::world is stored as XMMatrixTranspose(M), matching the matrix used by shaders.
        // DXR instance transforms are 3x4 object-to-world matrices, so use the first 3 rows directly.
        const float* src = reinterpret_cast<const float*>(&instances[i].world);
        desc.Transform[0][0] = src[0];
        desc.Transform[0][1] = src[1];
        desc.Transform[0][2] = src[2];
        desc.Transform[0][3] = src[3];
        desc.Transform[1][0] = src[4];
        desc.Transform[1][1] = src[5];
        desc.Transform[1][2] = src[6];
        desc.Transform[1][3] = src[7];
        desc.Transform[2][0] = src[8];
        desc.Transform[2][1] = src[9];
        desc.Transform[2][2] = src[10];
        desc.Transform[2][3] = src[11];
    }
}

void CreateTlasSrv(
    ID3D12Device* device,
    ID3D12Resource* tlas,
    DescriptorAllocation& tlasSrv,
    SimpleDescriptorHeapAllocator& descriptorHeapAllocator)
{
    D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.ViewDimension = D3D12_SRV_DIMENSION_RAYTRACING_ACCELERATION_STRUCTURE;
    srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvDesc.RaytracingAccelerationStructure.Location = tlas->GetGPUVirtualAddress();

    tlasSrv = descriptorHeapAllocator.Allocate();
    device->CreateShaderResourceView(nullptr, &srvDesc, tlasSrv.Cpu());
}

} // namespace

AccelerationStructureMesh BuildAccelerationStructureMesh(
    const SceneMesh& mesh,
    const AccelerationStructureGeometry& range,
    bool classifyOpacity)
{
    AccelerationStructureMesh result;
    const bool indexed = range.indexCount != 0;
    const UINT count = indexed ? range.indexCount : range.vertexCount;
    if (!classifyOpacity || count == 0)
    {
        result.geometries.push_back(range);
        return result;
    }
    if (count % 3 != 0)
    {
        throw std::invalid_argument("Acceleration structure geometry is not a triangle list.");
    }

    for (UINT slot = 0; slot < count; slot += 3)
    {
        bool masked = false;
        for (UINT corner = 0; corner < 3; ++corner)
        {
            const UINT vertex = indexed ? mesh.indices[range.firstIndex + slot + corner]
                                        : range.firstVertex + slot + corner;
            if (vertex >= mesh.vertices.size())
            {
                throw std::out_of_range("Scene mesh index exceeds packed vertices.");
            }
            const UINT material = mesh.vertices[vertex].materialId;
            result.usesInstanceMaterial |= material == kGltfVertexMaterialFromInstance;
            masked |= material < kMaterialCount && material < mesh.materials.size() &&
                mesh.materials[material].alphaMask;
        }

        if (result.geometries.empty() || result.geometries.back().hasMaskedVertexMaterial != masked)
        {
            // Consecutive runs preserve both triangle winding and the original primitive numbering.
            AccelerationStructureGeometry geometry = range;
            geometry.primitiveBase = slot / 3;
            geometry.hasMaskedVertexMaterial = masked;
            if (indexed)
            {
                geometry.firstIndex += slot;
                geometry.indexCount = 0;
            }
            else
            {
                geometry.firstVertex += slot;
                geometry.vertexCount = 0;
            }
            result.geometries.push_back(geometry);
        }

        AccelerationStructureGeometry& geometry = result.geometries.back();
        if (indexed)
        {
            geometry.indexCount += 3;
        }
        else
        {
            geometry.vertexCount += 3;
        }
    }
    if (result.geometries.size() > D3D12_RAYTRACING_MAX_GEOMETRIES_PER_BOTTOM_LEVEL_ACCELERATION_STRUCTURE)
    {
        throw std::overflow_error("Too many opacity ranges in the acceleration structure mesh.");
    }
    return result;
}

bool AccelerationStructureResources::Build(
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
    SimpleDescriptorHeapAllocator& descriptorHeapAllocator)
{
    PIXBeginEvent(commandList, 0, L"BuildAccelerationStructures");

    for (UINT i = 0; i < instanceCount; ++i)
    {
        if (instances[i].meshId >= meshes.size())
        {
            PIXEndEvent(commandList);
            throw std::out_of_range("Scene instance mesh ID is outside the acceleration structure geometry list.");
        }
    }

    Microsoft::WRL::ComPtr<ID3D12Device5> device5;
    if (!QueryDevice5(device, device5))
    {
        PIXEndEvent(commandList);
        return false;
    }

    if (vertexBuffer == nullptr || instanceCount == 0 || totalVertexCount == 0 || meshes.empty())
    {
        PIXEndEvent(commandList);
        return false;
    }

    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> commandList4;
    ThrowIfFailed(commandList->QueryInterface(IID_PPV_ARGS(&commandList4)));

    blases.clear();
    blases.resize(meshes.size());
    std::vector<D3D12_RAYTRACING_GEOMETRY_DESC> geometryDescs;
    for (size_t meshIndex = 0; meshIndex < meshes.size(); ++meshIndex)
    {
        geometryDescs.clear();
        for (const AccelerationStructureGeometry& geometry : meshes[meshIndex].geometries)
        {
            geometryDescs.push_back(CreateTriangleGeometryDesc(vertexBuffer, indexBuffer, totalVertexCount, geometry));
        }
        const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS blasInputs = CreateBlasInputs(geometryDescs);
        const D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO blasPrebuildInfo =
            GetPrebuildInfo(device5.Get(), blasInputs);

        BlasResources& blas = blases[meshIndex];
        blas.scratch = CreateBufferResource(
            device,
            blasPrebuildInfo.ScratchDataSizeInBytes,
            D3D12_HEAP_TYPE_DEFAULT,
            D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
            D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
            L"BLAS Scratch");
        blas.result = CreateBufferResource(
            device,
            blasPrebuildInfo.ResultDataMaxSizeInBytes,
            D3D12_HEAP_TYPE_DEFAULT,
            D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE,
            D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
            L"BLAS");

        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC blasBuildDesc = {};
        blasBuildDesc.Inputs = blasInputs;
        blasBuildDesc.DestAccelerationStructureData = blas.result->GetGPUVirtualAddress();
        blasBuildDesc.ScratchAccelerationStructureData = blas.scratch->GetGPUVirtualAddress();
        commandList4->BuildRaytracingAccelerationStructure(&blasBuildDesc, 0, nullptr);
        AddUavBarrier(commandList, blas.result.Get());
    }

    UINT8* mappedData = nullptr;
    CD3DX12_RANGE readRange(0, 0);
    ThrowIfFailed(tlasInstanceBuffer->Map(0, &readRange, reinterpret_cast<void**>(&mappedData)));
    FillTlasInstanceDescs(
        reinterpret_cast<D3D12_RAYTRACING_INSTANCE_DESC*>(mappedData),
        blases,
        meshes,
        instances,
        shadowMaterials,
        instanceCount);
    tlasInstanceBuffer->Unmap(0, nullptr);

    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS tlasInputs = {};
    tlasInputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
    tlasInputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
    tlasInputs.NumDescs = instanceCount;
    tlasInputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    tlasInputs.InstanceDescs = tlasInstanceBuffer->GetGPUVirtualAddress();

    const D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO tlasPrebuildInfo =
        GetPrebuildInfo(device5.Get(), tlasInputs);
    tlasScratch = CreateBufferResource(
        device,
        tlasPrebuildInfo.ScratchDataSizeInBytes,
        D3D12_HEAP_TYPE_DEFAULT,
        D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
        D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
        L"TLAS Scratch");
    tlas = CreateBufferResource(
        device,
        tlasPrebuildInfo.ResultDataMaxSizeInBytes,
        D3D12_HEAP_TYPE_DEFAULT,
        D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE,
        D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
        L"TLAS");

    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC tlasBuildDesc = {};
    tlasBuildDesc.Inputs = tlasInputs;
    tlasBuildDesc.DestAccelerationStructureData = tlas->GetGPUVirtualAddress();
    tlasBuildDesc.ScratchAccelerationStructureData = tlasScratch->GetGPUVirtualAddress();
    commandList4->BuildRaytracingAccelerationStructure(&tlasBuildDesc, 0, nullptr);
    AddUavBarrier(commandList, tlas.Get());

    CreateTlasSrv(device, tlas.Get(), tlasSrv, descriptorHeapAllocator);

    PIXEndEvent(commandList);
    return true;
}

bool AccelerationStructureResources::RebuildTlas(
    ID3D12Device* device,
    ID3D12GraphicsCommandList* commandList,
    std::span<const AccelerationStructureMesh> meshes,
    const InstanceData* instances,
    std::span<const Material> shadowMaterials,
    UINT instanceCount,
    ID3D12Resource* tlasInstanceBuffer)
{
    if (blases.empty() || tlas == nullptr || tlasScratch == nullptr || tlasInstanceBuffer == nullptr ||
        instanceCount == 0)
    {
        return false;
    }
    for (UINT i = 0; i < instanceCount; ++i)
    {
        if (instances[i].meshId >= meshes.size())
        {
            throw std::out_of_range("Scene instance mesh ID is outside the acceleration structure geometry list.");
        }
    }

    Microsoft::WRL::ComPtr<ID3D12Device5> device5;
    if (!QueryDevice5(device, device5))
    {
        return false;
    }

    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> commandList4;
    ThrowIfFailed(commandList->QueryInterface(IID_PPV_ARGS(&commandList4)));

    UINT8* mappedData = nullptr;
    CD3DX12_RANGE readRange(0, 0);
    ThrowIfFailed(tlasInstanceBuffer->Map(0, &readRange, reinterpret_cast<void**>(&mappedData)));
    FillTlasInstanceDescs(
        reinterpret_cast<D3D12_RAYTRACING_INSTANCE_DESC*>(mappedData),
        blases,
        meshes,
        instances,
        shadowMaterials,
        instanceCount);
    tlasInstanceBuffer->Unmap(0, nullptr);

    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS tlasInputs = {};
    tlasInputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
    tlasInputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
    tlasInputs.NumDescs = instanceCount;
    tlasInputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    tlasInputs.InstanceDescs = tlasInstanceBuffer->GetGPUVirtualAddress();

    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC tlasBuildDesc = {};
    tlasBuildDesc.Inputs = tlasInputs;
    tlasBuildDesc.DestAccelerationStructureData = tlas->GetGPUVirtualAddress();
    tlasBuildDesc.ScratchAccelerationStructureData = tlasScratch->GetGPUVirtualAddress();
    commandList4->BuildRaytracingAccelerationStructure(&tlasBuildDesc, 0, nullptr);
    AddUavBarrier(commandList, tlas.Get());

    // tlasSrv is stable because tlas resource is reused; no need to recreate SRV.
    return true;
}

void AccelerationStructureResources::Release()
{
    tlasSrv.Reset();
    tlas.Reset();
    tlasScratch.Reset();
    blases.clear();
}

} // namespace Engine
