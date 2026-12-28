#pragma once

#include <d3d12.h>
#include <wrl/client.h>

namespace Engine
{

struct SvgfDenoiserSettings
{
    UINT historyCap = 32;
    UINT iterations = 5;
    float sigmaLuminance = 4.0f;
};

// Producer resources for one frame. All textures are render-resolution and
// must be in NON_PIXEL_SHADER_RESOURCE state when the temporal pass is
// recorded, except sceneColor, which the a-trous pass writes as UAV.
struct SvgfDenoiserInputs
{
    ID3D12Resource* currentRadiance = nullptr;
    ID3D12Resource* normalRoughness = nullptr;
    ID3D12Resource* viewZ = nullptr;
    ID3D12Resource* motionVectors = nullptr;
    ID3D12Resource* sceneColor = nullptr;
};

// Built-in SVGF denoiser (Schied et al. 2017), Phase 1: temporal
// accumulation of combined radiance plus variance-guided a-trous filtering.
// Owns its history, moments, previous guides, and filter ping-pong buffers;
// the final a-trous iteration writes the caller's scene color target.
class SvgfDenoiserPass
{
public:
    void Create(ID3D12Device* device, D3D12_SHADER_BYTECODE temporalShader, D3D12_SHADER_BYTECODE atrousShader);
    bool IsReady() const
    {
        return m_temporalPipeline != nullptr && m_atrousPipeline != nullptr;
    }
    UINT Width() const
    {
        return m_width;
    }
    UINT Height() const
    {
        return m_height;
    }
    void InvalidateHistory()
    {
        m_historyValid = false;
    }

    // Records temporal accumulation into the filter input buffer. Returns
    // false when inputs are missing or resources cannot be created, in
    // which case the caller keeps the native PT output.
    bool RecordTemporal(ID3D12GraphicsCommandList* commandList,
                        const SvgfDenoiserInputs& inputs,
                        UINT width,
                        UINT height,
                        bool resetHistory,
                        const SvgfDenoiserSettings& settings);
    // Records the a-trous iterations; the last one writes inputs.sceneColor.
    bool RecordAtrous(ID3D12GraphicsCommandList* commandList,
                      const SvgfDenoiserInputs& inputs,
                      const SvgfDenoiserSettings& settings);

private:
    struct Texture
    {
        Microsoft::WRL::ComPtr<ID3D12Resource> resource;
        DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
        D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
    };

    bool EnsureResources(UINT width, UINT height);
    Texture CreateTexture(UINT width, UINT height, DXGI_FORMAT format);
    void Transition(ID3D12GraphicsCommandList* commandList, Texture& texture, D3D12_RESOURCE_STATES state);
    D3D12_GPU_DESCRIPTOR_HANDLE WriteDescriptors(const SvgfDenoiserInputs& inputs,
                                                 ID3D12Resource* srvResources[8],
                                                 ID3D12Resource* uavResources[5]);

    ID3D12Device* m_device = nullptr;
    Microsoft::WRL::ComPtr<ID3D12RootSignature> m_rootSignature;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_temporalPipeline;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_atrousPipeline;
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_descriptorHeap;
    UINT m_descriptorSize = 0;
    UINT m_descriptorRingIndex = 0;

    UINT m_width = 0;
    UINT m_height = 0;
    bool m_historyValid = false;
    UINT m_historyIndex = 0; // Slot holding the latest accumulated history.
    Texture m_history[2];    // RGBA32F: accumulated radiance + history length.
    Texture m_moments[2];    // RG32F: luminance mean + mean of squares.
    Texture m_guideViewZ[2]; // R32F previous-frame ViewZ.
    Texture m_guideNormal[2]; // RGBA16F previous-frame normal/roughness.
    Texture m_filter[2];     // RGBA32F: radiance + variance ping-pong.
};

} // namespace Engine
