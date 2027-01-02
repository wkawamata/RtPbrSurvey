
#include "stdafx.h"
#include "Renderer/fluid/WaterMeshPass.h"
#include "Shaders/fluid/WaterMeshConfig.h"
#include "MyDx12Utils.h"
#include <d3dx12_core.h>
#include <d3dx12_root_signature.h>
#include <cstring>
#include <algorithm>
#include <cmath>

namespace Engine
{
namespace
{
void DispatchLinear(ID3D12GraphicsCommandList* commands, UINT count)
{
    const UINT groups = (count + 63) / 64;
    commands->Dispatch((std::min)(groups, 65535u), (groups + 65534) / 65535, 1);
}

D3D12_RAYTRACING_GEOMETRY_DESC Geometry(D3D12_GPU_VIRTUAL_ADDRESS vertices, UINT vertexCount)
{
    D3D12_RAYTRACING_GEOMETRY_DESC geometry{};
    geometry.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
    geometry.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
    geometry.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
    geometry.Triangles.VertexCount = vertexCount;
    geometry.Triangles.VertexBuffer = {vertices, 12};
    return geometry;
}
D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS Inputs(D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE type)
{
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs{};
    inputs.Type = type;
    inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD;
    inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    inputs.NumDescs = 1;
    return inputs;
}
struct GeometryLayout
{
    std::vector<UINT64> offsets;
    UINT64 blasBytes = 0;
    UINT64 blasScratchBytes = 0;
    UINT64 tlasBytes = 0;
    UINT64 tlasScratchBytes = 0;
};

GeometryLayout GetGeometryLayout(ID3D12Device5* device, const WaterMeshSettings& settings)
{
    GeometryLayout layout;
    auto bottom = Inputs(D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL);
    for (UINT chunk = 0; chunk < settings.ChunkCount(); ++chunk)
    {
        // Prebuild needs the format/count and a non-null placeholder address.
        const auto geometry = Geometry(256, settings.TriangleCapacityPerChunk() * 3);
        bottom.pGeometryDescs = &geometry;
        D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO sizes{};
        device->GetRaytracingAccelerationStructurePrebuildInfo(&bottom, &sizes);
        if (!sizes.ResultDataMaxSizeInBytes || !sizes.ScratchDataSizeInBytes)
            return {};
        layout.offsets.push_back(layout.blasBytes);
        constexpr UINT64 alignment = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT;
        layout.blasBytes += (sizes.ResultDataMaxSizeInBytes + alignment - 1) & ~(alignment - 1);
        layout.blasScratchBytes = (std::max)(layout.blasScratchBytes, sizes.ScratchDataSizeInBytes);
    }
    auto top = Inputs(D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL);
    top.NumDescs = settings.ChunkCount();
    top.InstanceDescs = 256;
    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO sizes{};
    device->GetRaytracingAccelerationStructurePrebuildInfo(&top, &sizes);
    layout.tlasBytes = sizes.ResultDataMaxSizeInBytes;
    layout.tlasScratchBytes = sizes.ScratchDataSizeInBytes;
    if (!layout.tlasBytes || !layout.tlasScratchBytes)
        return {};
    return layout;
}

void Barrier(ID3D12GraphicsCommandList* commands, ID3D12Resource* resource = nullptr)
{
    const auto barrier = CD3DX12_RESOURCE_BARRIER::UAV(resource);
    commands->ResourceBarrier(1, &barrier);
}
void Transition(ID3D12GraphicsCommandList* commands, ID3D12Resource* resource,
                D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after)
{
    const auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(resource, before, after);
    commands->ResourceBarrier(1, &barrier);
}
void Build(ID3D12GraphicsCommandList4* commands, D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs,
           ID3D12Resource* result, ID3D12Resource* scratch, UINT64 resultOffset = 0)
{
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC desc{};
    desc.Inputs = inputs;
    desc.DestAccelerationStructureData = result->GetGPUVirtualAddress() + resultOffset;
    desc.ScratchAccelerationStructureData = scratch->GetGPUVirtualAddress();
    commands->BuildRaytracingAccelerationStructure(&desc, 0, nullptr);
    Barrier(commands, result);
    // The BLAS chunks reuse a single scratch allocation sequentially.
    Barrier(commands, scratch);
}
}

void WaterMeshPass::Create(ID3D12Device* device, D3D12_SHADER_BYTECODE clear, D3D12_SHADER_BYTECODE deposit,
                           D3D12_SHADER_BYTECODE clearVertices, D3D12_SHADER_BYTECODE marchingCubes,
                           D3D12_SHADER_BYTECODE smoothDensity, D3D12_SHADER_BYTECODE debugNodes)
{
    device_ = device;
    CD3DX12_ROOT_PARAMETER parameters[8];
    parameters[0].InitAsShaderResourceView(0);
    for (UINT i = 1; i < 4; ++i)
        parameters[i].InitAsUnorderedAccessView(i);
    CD3DX12_ROOT_SIGNATURE_DESC desc;
    parameters[4].InitAsConstants(44, 0);
    parameters[5].InitAsShaderResourceView(1);
    parameters[6].InitAsUnorderedAccessView(4);
    parameters[7].InitAsUnorderedAccessView(5);
    desc.Init(_countof(parameters), parameters);
    ComPtr<ID3DBlob> blob;
    ThrowIfFailed(D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, nullptr));
    ThrowIfFailed(device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&root_)));
    auto pipeline = [&](D3D12_SHADER_BYTECODE shader, ComPtr<ID3D12PipelineState>& result)
    {
        D3D12_COMPUTE_PIPELINE_STATE_DESC pso{};
        pso.pRootSignature = root_.Get();
        pso.CS = shader;
        ThrowIfFailed(device->CreateComputePipelineState(&pso, IID_PPV_ARGS(&result)));
    };
    pipeline(clear, clear_);
    pipeline(deposit, deposit_);
    pipeline(clearVertices, clearVertices_);
    pipeline(marchingCubes, marching_);
    pipeline(smoothDensity, smoothDensity_);
    pipeline(debugNodes, debugNodes_);
}

ComPtr<ID3D12Resource> WaterMeshPass::Buffer(UINT64 bytes, D3D12_HEAP_TYPE type, D3D12_RESOURCE_STATES state)
{
    const CD3DX12_HEAP_PROPERTIES heap(type);
    const auto desc = CD3DX12_RESOURCE_DESC::Buffer(bytes, type == D3D12_HEAP_TYPE_DEFAULT ?
        D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS : D3D12_RESOURCE_FLAG_NONE);
    ComPtr<ID3D12Resource> result;
    ThrowIfFailed(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, state, nullptr,
                                                   IID_PPV_ARGS(&result)));
    return result;
}

void WaterMeshPass::SetSettings(const WaterMeshSettings& settings)
{
    if (settings_ == settings)
        return;
    settings_ = settings;
    density_.Reset();
    counter_.Reset();
    vertices_.Reset();
    blas_.Reset();
    tlas_.Reset();
    blasScratch_.Reset();
    tlasScratch_.Reset();
    instance_.Reset();
    blasOffsets_.clear();
    densityReady_ = false;
    ready_ = false;
}

void WaterMeshPass::BindSettings(ID3D12GraphicsCommandList* commands) const
{
    const UINT counts[] = {settings_.nodes[0], settings_.nodes[1], settings_.nodes[2], settings_.particleCount};
    const float physics[] = {settings_.spacing, settings_.support, settings_.densityScale, 0};
    const float offset[] = {settings_.offset[0], settings_.offset[1], settings_.offset[2], 0};
    const float extent[] = {settings_.extent[0], settings_.extent[1], settings_.extent[2], 0};
    commands->SetComputeRoot32BitConstants(4, 4, counts, 24);
    commands->SetComputeRoot32BitConstants(4, 4, physics, 28);
    commands->SetComputeRoot32BitConstants(4, 4, offset, 32);
    commands->SetComputeRoot32BitConstants(4, 4, extent, 36);
}

UINT64 WaterMeshPass::GeometryMemoryBytes(ID3D12Device5* device, const WaterMeshSettings& settings)
{
    const auto layout = GetGeometryLayout(device, settings);
    if (layout.offsets.empty())
        return 0;
    return UINT64(settings.VertexCount()) * 12 + layout.blasBytes + layout.blasScratchBytes +
           layout.tlasBytes + layout.tlasScratchBytes +
           UINT64(settings.ChunkCount()) * sizeof(D3D12_RAYTRACING_INSTANCE_DESC);
}

void WaterMeshPass::AllocateGeometry()
{
    ComPtr<ID3D12Device5> device;
    ThrowIfFailed(device_->QueryInterface(IID_PPV_ARGS(&device)));
    const auto layout = GetGeometryLayout(device.Get(), settings_);
    ThrowIfFailed(layout.offsets.empty() ? E_FAIL : S_OK);
    blasOffsets_ = layout.offsets;
    vertices_ = Buffer(UINT64(settings_.VertexCount()) * 12, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    blas_ = Buffer(layout.blasBytes, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);
    blasScratch_ = Buffer(layout.blasScratchBytes, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    instance_ = Buffer(UINT64(settings_.ChunkCount()) * sizeof(D3D12_RAYTRACING_INSTANCE_DESC),
                       D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
    void* mapped = nullptr;
    const D3D12_RANGE noRead{0, 0};
    ThrowIfFailed(instance_->Map(0, &noRead, &mapped));
    auto* instances = static_cast<D3D12_RAYTRACING_INSTANCE_DESC*>(mapped);
    // InstanceID is the base triangle index of each chunk in the shared vertex buffer.
    static_assert(((98u * 98u * 98u + WATER_MESH_CELLS_PER_CHUNK - 1) / WATER_MESH_CELLS_PER_CHUNK) *
                  WATER_MESH_TRIANGLES_PER_CHUNK < (1u << 24));
    for (UINT chunk = 0; chunk < settings_.ChunkCount(); ++chunk)
    {
        D3D12_RAYTRACING_INSTANCE_DESC instance{};
        instance.Transform[0][0] = instance.Transform[1][1] = instance.Transform[2][2] = 1;
        for (UINT axis = 0; axis < 3; ++axis)
            instance.Transform[axis][3] = -settings_.offset[axis];
        instance.InstanceID = chunk * settings_.TriangleCapacityPerChunk();
        instance.InstanceMask = 255;
        instance.AccelerationStructure = blas_->GetGPUVirtualAddress() + blasOffsets_[chunk];
        instances[chunk] = instance;
    }
    instance_->Unmap(0, nullptr);
    tlas_ = Buffer(layout.tlasBytes, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);
    tlasScratch_ = Buffer(layout.tlasScratchBytes, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
}

void WaterMeshPass::RecordDensity(ID3D12GraphicsCommandList* commands, ID3D12Resource* particles,
                                 const std::function<void(const char*)>& checkpoint)
{
    constexpr auto Read = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    constexpr auto Write = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    if (!density_)
    {
        density_ = Buffer(UINT64(settings_.NodeCount() + WATER_DENSITY_HEADER_UINTS) * 4, D3D12_HEAP_TYPE_DEFAULT, Write);
        counter_ = Buffer(settings_.CounterBytes(), D3D12_HEAP_TYPE_DEFAULT, Write);
    }
    else
    {
        Transition(commands, density_.Get(), Read, Write);
    }

    commands->SetComputeRootSignature(root_.Get());
    BindSettings(commands);
    commands->SetComputeRootShaderResourceView(0, particles->GetGPUVirtualAddress());
    commands->SetComputeRootUnorderedAccessView(1, density_->GetGPUVirtualAddress());
    commands->SetComputeRootUnorderedAccessView(3, counter_->GetGPUVirtualAddress());
    auto dispatch = [&](ID3D12PipelineState* pipeline, UINT count)
    {
        commands->SetPipelineState(pipeline);
        DispatchLinear(commands, count);
        Barrier(commands);
    };
    dispatch(clear_.Get(), settings_.NodeCount());
    dispatch(deposit_.Get(), settings_.particleCount);
    // Scale the complete sum to avoid quantizing individual low-weight contributions to zero.
    commands->SetComputeRoot32BitConstant(4, 3, 0);
    dispatch(smoothDensity_.Get(), settings_.NodeCount());
    checkpoint("Water 3D density");
    // Scratch density follows the triangle count in the raw counter buffer.
    for (UINT iteration = 0; iteration < 2; ++iteration)
    {
        commands->SetComputeRoot32BitConstant(4, 1, 0);
        dispatch(smoothDensity_.Get(), settings_.NodeCount());
        commands->SetComputeRoot32BitConstant(4, 2, 0);
        dispatch(smoothDensity_.Get(), settings_.NodeCount());
    }
    checkpoint("Water density smoothing");
    Transition(commands, density_.Get(), Write, Read);
    densityReady_ = true;
    ready_ = false;
}

void WaterMeshPass::RecordDebugNodes(ID3D12GraphicsCommandList* commands, ID3D12Resource* output,
                                     ID3D12Resource* arguments, UINT capacity, const WaterDensityDebugDesc& desc)
{
    const UINT stride = std::clamp(desc.stride, 1u, 64u);
    const auto& dimensions = settings_.nodes;
    struct Constants
    {
        UINT phase, count, stride, padding;
        std::array<UINT, 3> first;
        UINT padding2;
        float minimum, maximum, diameter;
        UINT filter;
        std::array<float, 4> lowColor, highColor;
        std::array<UINT, 3> sampledDimensions;
        UINT padding3;
    } constants{0, 0, stride, 0, {}, 0, desc.minimum, desc.maximum, desc.diameter,
                desc.filter ? 1u : 0u, desc.lowColor, desc.highColor, {}, 0};
    static_assert(sizeof(Constants) == 96);
    UINT count = 1;
    for (UINT axis = 0; axis < 3; ++axis)
    {
        constants.first[axis] = (std::min)((std::min)(desc.first[axis], desc.last[axis]), dimensions[axis] - 1);
        const UINT last = (std::min)((std::max)(desc.first[axis], desc.last[axis]), dimensions[axis] - 1);
        constants.sampledDimensions[axis] = (last - constants.first[axis]) / stride + 1;
        count *= constants.sampledDimensions[axis];
    }
    count = (std::min)(capacity, count);
    commands->SetComputeRootSignature(root_.Get());
    BindSettings(commands);
    commands->SetPipelineState(debugNodes_.Get());
    commands->SetComputeRootShaderResourceView(5, density_->GetGPUVirtualAddress());
    commands->SetComputeRootUnorderedAccessView(6, output->GetGPUVirtualAddress());
    commands->SetComputeRootUnorderedAccessView(7, arguments->GetGPUVirtualAddress());
    commands->SetComputeRoot32BitConstants(4, sizeof(Constants) / sizeof(UINT), &constants, 0);
    commands->Dispatch(1, 1, 1);
    Barrier(commands, arguments);
    constants.count = count;
    commands->SetComputeRoot32BitConstants(4, sizeof(Constants) / sizeof(UINT), &constants, 0);
    DispatchLinear(commands, (std::max)(1u, count));
    Barrier(commands);
}

UINT64 WaterMeshPass::ValidationBytes() const
{
    return 4 + UINT64(settings_.ChunkCount()) * 8 + UINT64(settings_.VertexCount()) * 12;
}

void WaterMeshPass::RecordValidationCopy(ID3D12GraphicsCommandList* commands, ID3D12Resource* readback) const
{
    const UINT64 counterBytes = UINT64(settings_.ChunkCount()) * 8;
    Transition(commands, counter_.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
    Transition(commands, vertices_.Get(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE);
    commands->CopyBufferRegion(readback, 0, counter_.Get(), 0, 4);
    commands->CopyBufferRegion(readback, 4, counter_.Get(), 4 + UINT64(settings_.NodeCount()) * 4, counterBytes);
    commands->CopyBufferRegion(readback, 4 + counterBytes, vertices_.Get(), 0, UINT64(settings_.VertexCount()) * 12);
    Transition(commands, counter_.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    Transition(commands, vertices_.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
}

WaterMeshValidation WaterMeshPass::ValidateReadback(const void* data) const
{
    const auto* counts = static_cast<const UINT*>(data);
    const auto* vertexData = reinterpret_cast<const float*>(counts + 1 + settings_.ChunkCount() * 2);
    WaterMeshValidation stats;
    stats.chunks = settings_.ChunkCount();
    const UINT chunkCapacity = settings_.TriangleCapacityPerChunk();
    stats.capacity = stats.chunks * chunkCapacity;
    stats.fallback = counts[0] != 0;
    for (UINT chunk = 0; chunk < stats.chunks; ++chunk)
    {
        const UINT current = counts[1 + chunk * 2];
        const UINT previous = counts[2 + chunk * 2];
        if (current > chunkCapacity || previous > chunkCapacity)
            ++stats.invalid;
        const UINT active = (std::min)(current, chunkCapacity);
        stats.active += active;
        if (previous > active)
            stats.clearedTail += (std::min)(previous, chunkCapacity) - active;
        for (UINT triangle = 0; triangle < chunkCapacity; ++triangle)
        {
            const float* v = vertexData + UINT64(chunk * chunkCapacity + triangle) * 9;
            bool valid = true;
            if (triangle < active)
            {
                for (UINT component = 0; component < 9; ++component)
                    valid &= std::isfinite(v[component]);
            }
            else
            {
                valid = std::isnan(v[0]) && std::isnan(v[3]) && std::isnan(v[6]);
            }
            stats.invalid += !valid;
        }
    }
    return stats;
}

void WaterMeshPass::Record(ID3D12GraphicsCommandList* commands, ID3D12Resource* particles,
                           const std::function<void(const char*)>& checkpoint)
{
    constexpr auto Read = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    constexpr auto Write = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    RecordDensity(commands, particles, checkpoint);
    const bool freshGeometry = !vertices_;
    if (freshGeometry)
        AllocateGeometry();
    else
        Transition(commands, vertices_.Get(), Read, Write);
    Transition(commands, density_.Get(), Read, Write);
    commands->SetComputeRootSignature(root_.Get());
    BindSettings(commands);
    commands->SetComputeRootUnorderedAccessView(1, density_->GetGPUVirtualAddress());
    commands->SetComputeRootUnorderedAccessView(2, vertices_->GetGPUVirtualAddress());
    commands->SetComputeRootUnorderedAccessView(3, counter_->GetGPUVirtualAddress());
    auto dispatch = [&](ID3D12PipelineState* pipeline, UINT count)
    {
        commands->SetPipelineState(pipeline);
        DispatchLinear(commands, count);
        Barrier(commands);
    };
    const UINT capacity = settings_.TriangleCapacityPerChunk();
    auto bindChunk = [&](UINT chunk, UINT firstCell, UINT count, UINT stride)
    {
        commands->SetComputeRoot32BitConstant(4, firstCell, 31);
        commands->SetComputeRoot32BitConstant(4, count, 35);
        commands->SetComputeRoot32BitConstant(4, 4 + settings_.NodeCount() * 4 + chunk * 8, 39);
        const UINT mesh[] = {chunk * capacity, capacity, stride, 0};
        commands->SetComputeRoot32BitConstants(4, 4, mesh, 40);
    };
    for (UINT chunk = 0; chunk < settings_.ChunkCount(); ++chunk)
    {
        const UINT count = settings_.ChunkCellCount(chunk);
        bindChunk(chunk, chunk * WATER_MESH_CELLS_PER_CHUNK, count, 1);
        commands->SetComputeRoot32BitConstant(4, freshGeometry ? 2u : 0u, 0);
        dispatch(clearVertices_.Get(), 1);
        commands->SetComputeRoot32BitConstant(4, 0, 0);
        dispatch(marching_.Get(), count);
    }
    // The global overflow flag is generated by all full-resolution chunks.
    // If any overflowed, regenerate the whole surface on a common coarse lattice;
    // each coarse cell retains its worst-case capacity, so no triangle is dropped.
    const UINT coarseStride = settings_.FallbackStride();
    const UINT coarseCells = settings_.CoarseCellCount(coarseStride);
    // Reuse the smoothing scratch for a maximum-density reduction. All fine
    // interior nodes contribute, including liquid close to the walls.
    commands->SetComputeRoot32BitConstant(4, coarseStride, 42);
    commands->SetComputeRoot32BitConstant(4, 4, 0);
    dispatch(clearVertices_.Get(), settings_.CoarseNodeCount(coarseStride));
    commands->SetComputeRoot32BitConstant(4, 5, 0);
    dispatch(clearVertices_.Get(), settings_.NodeCount());
    const UINT cellsPerChunk = settings_.FallbackCellsPerChunk();
    for (UINT chunk = 0; chunk < settings_.ChunkCount(); ++chunk)
    {
        const UINT first = chunk * cellsPerChunk;
        const UINT count = first < coarseCells ? (std::min)(coarseCells - first, cellsPerChunk) : 0;
        bindChunk(chunk, first, count, coarseStride);
        commands->SetComputeRoot32BitConstant(4, 3, 0);
        dispatch(clearVertices_.Get(), 1);
        if (count != 0)
            dispatch(marching_.Get(), count);
        commands->SetComputeRoot32BitConstant(4, 1, 0);
        dispatch(clearVertices_.Get(), capacity);
    }
    Transition(commands, density_.Get(), Write, Read);
    Transition(commands, vertices_.Get(), Write, Read);
    checkpoint("Water Marching Cubes");

    ComPtr<ID3D12GraphicsCommandList4> rayCommands;
    ThrowIfFailed(commands->QueryInterface(IID_PPV_ARGS(&rayCommands)));
    auto bottom = Inputs(D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL);
    for (UINT chunk = 0; chunk < settings_.ChunkCount(); ++chunk)
    {
        const UINT64 firstVertex = UINT64(chunk) * capacity * 3;
        const auto geometry = Geometry(vertices_->GetGPUVirtualAddress() + firstVertex * 12, capacity * 3);
        bottom.pGeometryDescs = &geometry;
        Build(rayCommands.Get(), bottom, blas_.Get(), blasScratch_.Get(), blasOffsets_[chunk]);
    }
    auto top = Inputs(D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL);
    top.NumDescs = settings_.ChunkCount();
    top.InstanceDescs = instance_->GetGPUVirtualAddress();
    Build(rayCommands.Get(), top, tlas_.Get(), tlasScratch_.Get());
    checkpoint("Water BLAS TLAS");
    ready_ = true;
}
}
