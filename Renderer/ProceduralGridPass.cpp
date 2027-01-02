#include "stdafx.h"

#include "ProceduralGridPass.h"
#include "../MyDx12Utils.h"
#include <d3dx12_core.h>
#include <d3dx12_root_signature.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>

namespace Engine
{

namespace
{
constexpr UINT kGridConstantCount = 36;
constexpr UINT kVerticesPerGridLine = 6;
} // namespace

void ProceduralGridPass::Create(
    ID3D12Device* device,
    D3D12_SHADER_BYTECODE vertexShader,
    D3D12_SHADER_BYTECODE pixelShader, DXGI_FORMAT presentationFormat)
{
    CD3DX12_ROOT_PARAMETER1 rootParameter = {};
    rootParameter.InitAsConstants(kGridConstantCount, 0);

    CD3DX12_VERSIONED_ROOT_SIGNATURE_DESC rootSignatureDesc = {};
    rootSignatureDesc.Init_1_1(1, &rootParameter, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE);

    Microsoft::WRL::ComPtr<ID3DBlob> signature;
    Microsoft::WRL::ComPtr<ID3DBlob> error;
    ThrowIfFailed(D3D12SerializeVersionedRootSignature(&rootSignatureDesc, &signature, &error));
    ThrowIfFailed(device->CreateRootSignature(
        0, signature->GetBufferPointer(), signature->GetBufferSize(), IID_PPV_ARGS(&m_rootSignature)));

    D3D12_GRAPHICS_PIPELINE_STATE_DESC pipelineDesc = {};
    pipelineDesc.pRootSignature = m_rootSignature.Get();
    pipelineDesc.VS = vertexShader;
    pipelineDesc.PS = pixelShader;
    pipelineDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pipelineDesc.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
    pipelineDesc.NumRenderTargets = 1;
    pipelineDesc.SampleDesc.Count = 1;
    pipelineDesc.SampleMask = UINT_MAX;
    pipelineDesc.DSVFormat = DXGI_FORMAT_D32_FLOAT;
    pipelineDesc.DepthStencilState.DepthEnable = TRUE;
    pipelineDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    pipelineDesc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    pipelineDesc.RasterizerState = CD3DX12_RASTERIZER_DESC(D3D12_DEFAULT);
    pipelineDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    pipelineDesc.BlendState = CD3DX12_BLEND_DESC(D3D12_DEFAULT);

    D3D12_RENDER_TARGET_BLEND_DESC& blend = pipelineDesc.BlendState.RenderTarget[0];
    blend.BlendEnable = TRUE;
    blend.SrcBlend = D3D12_BLEND_SRC_ALPHA;
    blend.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
    blend.BlendOp = D3D12_BLEND_OP_ADD;
    blend.SrcBlendAlpha = D3D12_BLEND_ONE;
    blend.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
    blend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    blend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

    ThrowIfFailed(device->CreateGraphicsPipelineState(&pipelineDesc, IID_PPV_ARGS(&m_pipelineState)));
    if (presentationFormat != DXGI_FORMAT_UNKNOWN)
    {
        pipelineDesc.RTVFormats[0] = presentationFormat;
        blend.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
        ThrowIfFailed(device->CreateGraphicsPipelineState(&pipelineDesc, IID_PPV_ARGS(&m_presentationDepthPipelineState)));
        pipelineDesc.DepthStencilState.DepthEnable = FALSE;
        ThrowIfFailed(device->CreateGraphicsPipelineState(&pipelineDesc, IID_PPV_ARGS(&m_presentationOverlayPipelineState)));
    }
}

void ProceduralGridPass::RecordDraw(
    ID3D12GraphicsCommandList* commandList,
    const DirectX::XMFLOAT4X4& viewProjection,
    unsigned int viewportWidth,
    unsigned int viewportHeight,
    const ProceduralGridDesc& desc, bool presentation, bool depthTest, float hdrWhiteScale) const
{
    if (desc.maxLineCount == 0 || viewportWidth == 0 || viewportHeight == 0 || desc.spacing <= 0.0f ||
        desc.lineWidthPixels <= 0.0f)
    {
        return;
    }

    const UINT halfExtent = (std::min)(desc.halfExtent, 18918u);
    const bool rectangular = desc.explicitBounds || (desc.cells[0] && desc.cells[1] && desc.cells[2]);
    std::array<UINT, 3> cells{};
    std::array<float, 3> minimum{};
    for (UINT axis = 0; axis < 3; ++axis)
    {
        cells[axis] = rectangular ? (std::min)(desc.cells[axis], 37836u) : 2u * halfExtent;
        minimum[axis] = desc.origin[axis] - (rectangular ? 0.0f : halfExtent * desc.spacing);
    }
    if (desc.xzPlane)
    {
        cells[1] = 0;
        minimum[1] = desc.origin[1];
    }
    const UINT stride = std::clamp(desc.lineStride, 1u, 37836u);
    const UINT64 nx = (UINT64(cells[0]) + stride - 1) / stride + 1;
    const UINT64 ny = (UINT64(cells[1]) + stride - 1) / stride + 1;
    const UINT64 nz = (UINT64(cells[2]) + stride - 1) / stride + 1;
    const UINT64 xLines = cells[0] ? ny * nz : 0;
    const UINT64 yLines = cells[1] ? nx * nz : 0;
    const UINT64 zLines = cells[2] ? nx * ny : 0;
    const UINT64 totalLineCount = xLines + yLines + zLines;
    const UINT64 requestedLineCount = (std::min)(
        static_cast<UINT64>(desc.maxLineCount), static_cast<UINT64>(UINT_MAX / kVerticesPerGridLine));
    const UINT lineCount = static_cast<UINT>((std::min)(totalLineCount, requestedLineCount));
    if (lineCount == 0)
    {
        return;
    }

    std::array<UINT, kGridConstantCount> constants = {};
    std::memcpy(constants.data(), &viewProjection, sizeof(viewProjection));
    std::memcpy(&constants[16], minimum.data(), sizeof(minimum));
    constants[19] = std::bit_cast<UINT>(desc.spacing);
    std::memcpy(&constants[20], desc.color, sizeof(desc.color));
    constants[24] = std::bit_cast<UINT>(hdrWhiteScale);
    constants[25] = std::bit_cast<UINT>(desc.lineWidthPixels);
    constants[26] = std::bit_cast<UINT>(static_cast<float>(viewportWidth));
    constants[27] = std::bit_cast<UINT>(static_cast<float>(viewportHeight));
    constants[28] = lineCount;
    constants[29] = static_cast<UINT>(totalLineCount);
    constants[30] = static_cast<UINT>(xLines);
    constants[31] = static_cast<UINT>(yLines);
    std::copy(cells.begin(), cells.end(), constants.begin() + 32);
    constants[35] = stride;

    commandList->SetGraphicsRootSignature(m_rootSignature.Get());
    commandList->SetPipelineState(presentation ? (depthTest ? m_presentationDepthPipelineState.Get() :
        m_presentationOverlayPipelineState.Get()) : m_pipelineState.Get());
    commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    commandList->SetGraphicsRoot32BitConstants(0, kGridConstantCount, constants.data(), 0);
    commandList->DrawInstanced(lineCount * kVerticesPerGridLine, 1, 0, 0);
}

} // namespace Engine
