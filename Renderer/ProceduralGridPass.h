#pragma once

#include <d3d12.h>
#include <wrl/client.h>
#include <DirectXMath.h>

namespace Engine
{

struct ProceduralGridDesc
{
    bool enabled = false;
    bool xzPlane = false;
    float origin[3] = {0.0f, 0.0f, 0.0f};
    float spacing = 1.0f;
    unsigned int halfExtent = 10;
    // Nonzero XYZ counts select a rectangular grid whose origin is its minimum corner.
    unsigned int cells[3] = {};
    bool explicitBounds = false; // also permits a single plane with zero cells on one axis
    float lineWidthPixels = 1.5f;
    float color[4] = {0.35f, 0.4f, 0.48f, 0.8f};
    unsigned int maxLineCount = 10000;
    unsigned int lineStride = 1;
};

class ProceduralGridPass
{
public:
    void Create(ID3D12Device* device, D3D12_SHADER_BYTECODE vertexShader, D3D12_SHADER_BYTECODE pixelShader, DXGI_FORMAT presentationFormat = DXGI_FORMAT_UNKNOWN);
    void RecordDraw(
        ID3D12GraphicsCommandList* commandList,
        const DirectX::XMFLOAT4X4& viewProjection,
        unsigned int viewportWidth,
        unsigned int viewportHeight,
        const ProceduralGridDesc& desc, bool presentation = false, bool depthTest = true, float hdrWhiteScale = 0.0f) const;

private:
    Microsoft::WRL::ComPtr<ID3D12RootSignature> m_rootSignature;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_pipelineState;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_presentationDepthPipelineState, m_presentationOverlayPipelineState;
};

} // namespace Engine
