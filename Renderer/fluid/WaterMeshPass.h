
#pragma once
#include <d3d12.h>
#include <wrl/client.h>
#include <functional>
#include <array>
#include <vector>
#include "Shaders/fluid/WaterMeshConfig.h"

namespace Engine
{
struct WaterMeshSettings
{
    bool operator==(const WaterMeshSettings&) const = default;
    std::array<UINT, 3> nodes = {WATER_RECONSTRUCTION_NX, WATER_RECONSTRUCTION_NY, WATER_RECONSTRUCTION_NZ};
    UINT particleCount = 6144;
    float spacing = WATER_RECONSTRUCTION_SPACING;
    float support = WATER_RECONSTRUCTION_SUPPORT;
    float densityScale = 1.0f;
    float splatRadius = 0.035f;
    UINT triangleBudget = WATER_MESH_TRIANGLES_PER_CHUNK;
    std::array<float, 3> offset = {WATER_RECONSTRUCTION_OFFSET_X, 0.0f, WATER_RECONSTRUCTION_OFFSET_Z};
    std::array<float, 3> extent = {1.6f, 1.2f, 1.0f};
    UINT NodeCount() const { return nodes[0] * nodes[1] * nodes[2]; }
    UINT CellCount() const { return (nodes[0] - 1) * (nodes[1] - 1) * (nodes[2] - 1); }
    UINT TriangleCapacityPerChunk() const
    {
        const UINT worst = CellCount() * WATER_MESH_TRIANGLES_PER_CELL;
        return worst < triangleBudget ? worst : triangleBudget;
    }
    UINT VertexCount() const { return ChunkCount() * TriangleCapacityPerChunk() * 3; }
    UINT ChunkCount() const { return (CellCount() + WATER_MESH_CELLS_PER_CHUNK - 1) / WATER_MESH_CELLS_PER_CHUNK; }
    UINT ChunkCellCount(UINT chunk) const
    {
        const UINT remaining = CellCount() - chunk * WATER_MESH_CELLS_PER_CHUNK;
        return remaining < WATER_MESH_CELLS_PER_CHUNK ? remaining : WATER_MESH_CELLS_PER_CHUNK;
    }
    std::array<UINT, 3> CoarseCells(UINT stride) const
    {
        std::array<UINT, 3> result{};
        for (UINT axis = 0; axis < 3; ++axis)
        {
            const UINT count = (nodes[axis] - 2 + stride) / stride;
            result[axis] = count < 2 ? 2 : count;
        }
        return result;
    }
    UINT CoarseCellCount(UINT stride) const
    {
        const auto coarse = CoarseCells(stride);
        return coarse[0] * coarse[1] * coarse[2];
    }
    UINT CoarseNodeCount(UINT stride) const
    {
        const auto coarse = CoarseCells(stride);
        return (coarse[0] + 1) * (coarse[1] + 1) * (coarse[2] + 1);
    }
    UINT FallbackCellsPerChunk() const { return TriangleCapacityPerChunk() / WATER_MESH_TRIANGLES_PER_CELL; }
    UINT FallbackStride() const
    {
        UINT stride = 2;
        while (CoarseCellCount(stride) > ChunkCount() * FallbackCellsPerChunk())
            ++stride;
        return stride;
    }
    UINT64 CounterBytes() const { return 4 + UINT64(NodeCount()) * 4 + UINT64(ChunkCount()) * 8; }
};

struct WaterDensityDebugDesc
{
    bool operator==(const WaterDensityDebugDesc&) const = default;
    bool enabled = false;
    bool showNodes = true;
    std::array<UINT, 3> first = {};
    std::array<UINT, 3> last = {WATER_RECONSTRUCTION_NX - 1, WATER_RECONSTRUCTION_NY - 1, WATER_RECONSTRUCTION_NZ - 1};
    UINT stride = 1;
    float minimum = 0.1f;
    float maximum = 7.0f;
    float diameter = 0.018f;
    bool filter = true;
    std::array<float, 4> lowColor = {0.05f, 0.35f, 1.0f, 0.25f};
    std::array<float, 4> highColor = {1.0f, 0.55f, 0.08f, 0.9f};
};

struct WaterMeshValidation
{
    UINT chunks = 0;
    UINT capacity = 0;
    UINT active = 0;
    UINT invalid = 0;
    UINT clearedTail = 0;
    bool fallback = false;
};

class WaterMeshPass
{
public:
    void Create(ID3D12Device* device, D3D12_SHADER_BYTECODE clear, D3D12_SHADER_BYTECODE deposit,
                D3D12_SHADER_BYTECODE clearVertices, D3D12_SHADER_BYTECODE marchingCubes,
                D3D12_SHADER_BYTECODE smoothDensity, D3D12_SHADER_BYTECODE debugNodes);
    void Record(ID3D12GraphicsCommandList* commands, ID3D12Resource* particles,
                const std::function<void(const char*)>& checkpoint);
    void RecordDensity(ID3D12GraphicsCommandList* commands, ID3D12Resource* particles,
                       const std::function<void(const char*)>& checkpoint);
    void RecordDebugNodes(ID3D12GraphicsCommandList* commands, ID3D12Resource* output,
                          ID3D12Resource* arguments, UINT capacity, const WaterDensityDebugDesc& desc);
    // Call only after the GPU has finished using the old resources.
    void SetSettings(const WaterMeshSettings& settings);
    const WaterMeshSettings& Settings() const { return settings_; }
    // Returns zero if the device cannot provide a valid acceleration-structure layout.
    static UINT64 GeometryMemoryBytes(ID3D12Device5* device, const WaterMeshSettings& settings);
    // Blocking readback is requested only by automated validation, never rendering.
    UINT64 ValidationBytes() const;
    void RecordValidationCopy(ID3D12GraphicsCommandList* commands, ID3D12Resource* readback) const;
    WaterMeshValidation ValidateReadback(const void* data) const;
    bool HasResources() const { return density_ != nullptr || vertices_ != nullptr; }
    UINT DensityNodeCount() const { return settings_.NodeCount(); }
    bool DensityReady() const { return densityReady_; }
    bool Ready() const { return ready_; }
    D3D12_GPU_VIRTUAL_ADDRESS Tlas() const { return tlas_->GetGPUVirtualAddress(); }
    D3D12_GPU_VIRTUAL_ADDRESS Density() const { return density_->GetGPUVirtualAddress(); }
    D3D12_GPU_VIRTUAL_ADDRESS Vertices() const { return vertices_->GetGPUVirtualAddress(); }

private:
    void BindSettings(ID3D12GraphicsCommandList* commands) const;
    void AllocateGeometry();
    WaterMeshSettings settings_;
    Microsoft::WRL::ComPtr<ID3D12Resource> Buffer(UINT64 bytes, D3D12_HEAP_TYPE heap, D3D12_RESOURCE_STATES state);
    ID3D12Device* device_ = nullptr;
    Microsoft::WRL::ComPtr<ID3D12RootSignature> root_;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> clear_, deposit_, clearVertices_, marching_, smoothDensity_, debugNodes_;
    Microsoft::WRL::ComPtr<ID3D12Resource> density_, vertices_, counter_, blas_, tlas_, blasScratch_, tlasScratch_, instance_;
    std::vector<UINT64> blasOffsets_;
    bool densityReady_ = false;
    bool ready_ = false;
};
}
