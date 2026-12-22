#pragma once

#include "Shared/ParticleData.h"

#include <d3d12.h>
#include <d3dx12_core.h>
#include <wrl/client.h>
#include <DirectXMath.h>
#include <vector>

namespace Engine
{

using ParticleGpuData = RtPbrSurvey::ParticleGpuData;

// Per-draw inputs for ParticleRenderPass::RecordDraw. The camera basis is
// supplied by the caller (the engine) so the pass stays free of scene state.
struct ParticleDrawDesc
{
    DirectX::XMFLOAT4X4 viewProjection = {};
    DirectX::XMFLOAT3 cameraRight = {1.0f, 0.0f, 0.0f};
    DirectX::XMFLOAT3 cameraUp = {0.0f, 1.0f, 0.0f};
    DirectX::XMFLOAT3 cameraPosition = {0.0f, 0.0f, 0.0f};
    RtPbrSurvey::ParticleBlendMode blendMode = RtPbrSurvey::ParticleBlendMode::Alpha;
    bool useTexture = false;
    bool arrows = false;
    bool cells = false;
    bool depthTest = true;
    bool presentation = false;
    float hdrWhiteScale = 0.0f;
    float arrowWidth = 2.0f;
    float arrowLengthScale = 1.0f;
    float arrowMaxLength = 0.0f;
    DirectX::XMFLOAT2 viewportSize = {1.0f, 1.0f};
};

// Renders camera-facing billboard particles from a structured buffer.
// The pass owns its root signature, PSOs, and a small descriptor heap
// (particle SRV / sprite SRV / particle UAV), following the self-contained
// shape of DebugLinePass instead of the engine's bindless heap.
//
// The particle buffer is UAV-capable: an external producer (fluid
// simulator, later an emitter simulation) can write it each frame through
// ParticleBufferUav() and publish the live count through the indirect
// arguments buffer (ArgsBuffer()); see PrepareForExternalWrite.
class ParticleRenderPass
{
public:
    ParticleRenderPass() = default;
    ~ParticleRenderPass() = default;

    ParticleRenderPass(const ParticleRenderPass&) = delete;
    ParticleRenderPass& operator=(const ParticleRenderPass&) = delete;

    void Create(
        ID3D12Device* device,
        D3D12_SHADER_BYTECODE vs,
        D3D12_SHADER_BYTECODE ps, DXGI_FORMAT presentationFormat = DXGI_FORMAT_UNKNOWN);

    // (Re)creates the particle buffer and indirect arguments buffer for the
    // given capacity. Does not record any commands; call only while no
    // previously created buffers are in use by the GPU (the engine calls
    // this after WaitForGpu), or use ReleaseBuffers first.
    void CreateBuffers(ID3D12Device* device, UINT capacity);
    void ReleaseBuffers();
    bool HasBuffers() const { return m_particleBuffer != nullptr; }
    UINT Capacity() const { return m_capacity; }
    UINT ParticleCount() const { return m_particleCount; }

    // Records a staging copy of the given particles into the particle
    // buffer and publishes the draw count in the arguments buffer.
    // Staging resources stay alive inside the pass until the next
    // CreateBuffers / ReleaseBuffers call, which the caller must only make
    // once the GPU has finished with them.
    void UploadParticles(
        ID3D12GraphicsCommandList* commandList,
        const std::vector<ParticleGpuData>& particles);

    // Maps and writes the per-draw constants consumed by RecordDraw.

    void RecordDraw(
        ID3D12GraphicsCommandList* commandList,
        const ParticleDrawDesc& desc) const;

    void PrepareForIndirectDraw(ID3D12GraphicsCommandList* commandList) const;
    void RecordIndirect(ID3D12GraphicsCommandList* commandList) const;

    // External producer interface. The producer writes the particle buffer
    // through the UAV and the live instance count into the second field of
    // the arguments buffer (D3D12_DRAW_INSTANCED_ARGUMENTS), then the
    // render draw transitions the buffer back to a shader-readable state.
    ID3D12Resource* ParticleBuffer() const { return m_particleBuffer.Get(); }
    ID3D12Resource* ArgsBuffer() const { return m_argsBuffer.Get(); }
    D3D12_GPU_DESCRIPTOR_HANDLE ParticleBufferUav() const;
    D3D12_GPU_DESCRIPTOR_HANDLE ArgsBufferUav() const;
    void PrepareForExternalWrite(ID3D12GraphicsCommandList* commandList);

private:
    struct ParticleConstants
    {
        DirectX::XMFLOAT4X4 viewProjection = {};
        DirectX::XMFLOAT3 cameraRight = {1.0f, 0.0f, 0.0f};
        float padding0 = 0.0f;
        DirectX::XMFLOAT3 cameraUp = {0.0f, 1.0f, 0.0f};
        float padding1 = 0.0f;
        DirectX::XMFLOAT3 cameraPosition = {0.0f, 0.0f, 0.0f};
        UINT useTexture = 0;
        DirectX::XMFLOAT2 viewportSize = {1.0f, 1.0f};
        float arrowWidth = 2.0f;
        UINT glyphMode = 0;
        float arrowLengthScale = 1.0f;
        float arrowMaxLength = 0.0f;
        float hdrWhiteScale = 0.0f;
        float padding2 = 0.0f;
    };
    static_assert(sizeof(ParticleConstants) == 144);

    void CreateRootSignature(ID3D12Device* device);
    void CreatePipelineStates(ID3D12Device* device, D3D12_SHADER_BYTECODE vs, D3D12_SHADER_BYTECODE ps,
                              DXGI_FORMAT presentationFormat);
    void CreateDescriptorHeap(ID3D12Device* device);
    void CreateDescriptors(ID3D12Device* device);
    void TransitionParticleBuffer(ID3D12GraphicsCommandList* commandList, D3D12_RESOURCE_STATES state) const;

    Microsoft::WRL::ComPtr<ID3D12RootSignature> m_rootSignature;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_alphaPipelineState;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_additivePipelineState;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_noDepthPipelineState;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_presentationDepthPipelineState, m_presentationOverlayPipelineState;
    Microsoft::WRL::ComPtr<ID3D12CommandSignature> m_commandSignature;
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_descriptorHeap;
    Microsoft::WRL::ComPtr<ID3D12Resource> m_particleBuffer;
    Microsoft::WRL::ComPtr<ID3D12Resource> m_argsBuffer;
    std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> m_stagingBuffers;
    ID3D12Device* m_device = nullptr;
    UINT m_capacity = 0;
    UINT m_particleCount = 0;
    mutable D3D12_RESOURCE_STATES m_particleBufferState = D3D12_RESOURCE_STATE_COMMON;
    mutable D3D12_RESOURCE_STATES m_argsBufferState = D3D12_RESOURCE_STATE_COMMON;
};

} // namespace Engine
