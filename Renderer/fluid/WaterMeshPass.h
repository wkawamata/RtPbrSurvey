
#pragma once
#include <d3d12.h>
#include <wrl/client.h>
#include <functional>

namespace Engine
{
class WaterMeshPass
{
public:
    void Create(ID3D12Device* device, D3D12_SHADER_BYTECODE clear, D3D12_SHADER_BYTECODE deposit,
                D3D12_SHADER_BYTECODE clearVertices, D3D12_SHADER_BYTECODE marchingCubes);
    void Record(ID3D12GraphicsCommandList* commands, ID3D12Resource* particles,
                const std::function<void(const char*)>& checkpoint);
    bool Ready() const { return ready_; }
    D3D12_GPU_VIRTUAL_ADDRESS Tlas() const { return tlas_->GetGPUVirtualAddress(); }
    D3D12_GPU_VIRTUAL_ADDRESS Density() const { return density_->GetGPUVirtualAddress(); }
    D3D12_GPU_VIRTUAL_ADDRESS Vertices() const { return vertices_->GetGPUVirtualAddress(); }

private:
    void Allocate();
    Microsoft::WRL::ComPtr<ID3D12Resource> Buffer(UINT64 bytes, D3D12_HEAP_TYPE heap, D3D12_RESOURCE_STATES state);
    ID3D12Device* device_ = nullptr;
    Microsoft::WRL::ComPtr<ID3D12RootSignature> root_;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> clear_, deposit_, clearVertices_, marching_;
    Microsoft::WRL::ComPtr<ID3D12Resource> density_, vertices_, counter_, blas_, tlas_, blasScratch_, tlasScratch_, instance_;
    bool ready_ = false;
};
}
