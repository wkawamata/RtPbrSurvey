//*********************************************************
//
// Copyright (c) Microsoft. All rights reserved.
// This code is licensed under the MIT License (MIT).
// THIS CODE IS PROVIDED *AS IS* WITHOUT WARRANTY OF
// ANY KIND, EITHER EXPRESS OR IMPLIED, INCLUDING ANY
// IMPLIED WARRANTIES OF FITNESS FOR A PARTICULAR
// PURPOSE, MERCHANTABILITY, OR NON-INFRINGEMENT.
//
//*********************************************************

#include "stdafx.h"

#include "DebugLinePass.h"
#include "../MyDx12Utils.h"
#include <d3dx12_core.h>
#include <d3dx12_root_signature.h>

namespace Engine
{

void DebugLinePass::Create(
    ID3D12Device* device,
    D3D12_SHADER_BYTECODE vs,
    D3D12_SHADER_BYTECODE ps,
    DXGI_FORMAT presentationFormat,
    UINT frameCount)
{
    CreateRootSignature(device);
    CreatePipelineStates(device, vs, ps, presentationFormat);
    CreateVertexBuffer(device, frameCount);
}

void DebugLinePass::CreateRootSignature(ID3D12Device* device)
{
    CD3DX12_ROOT_PARAMETER1 rootParameters[2] = {};
    rootParameters[0].InitAsConstantBufferView(0);
    rootParameters[1].InitAsConstants(1, 1, 0, D3D12_SHADER_VISIBILITY_PIXEL);

    CD3DX12_VERSIONED_ROOT_SIGNATURE_DESC rootSignatureDesc = {};
    rootSignatureDesc.Init_1_1(_countof(rootParameters), rootParameters, 0, nullptr,
                               D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT);

    ComPtr<ID3DBlob> signature;
    ComPtr<ID3DBlob> error;
    ThrowIfFailed(D3D12SerializeVersionedRootSignature(&rootSignatureDesc, &signature, &error));
    ThrowIfFailed(device->CreateRootSignature(
        0, signature->GetBufferPointer(), signature->GetBufferSize(), IID_PPV_ARGS(&m_rootSignature)));
}

void DebugLinePass::CreatePipelineStates(ID3D12Device* device, D3D12_SHADER_BYTECODE vs, D3D12_SHADER_BYTECODE ps, DXGI_FORMAT presentationFormat)
{
    D3D12_INPUT_ELEMENT_DESC inputElementDescs[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 0,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
    };

    D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc = {};
    psoDesc.pRootSignature = m_rootSignature.Get();
    psoDesc.VS = vs;
    psoDesc.PS = ps;
    psoDesc.InputLayout = {inputElementDescs, _countof(inputElementDescs)};
    psoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
    psoDesc.IBStripCutValue = D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED;
    psoDesc.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
    psoDesc.NumRenderTargets = 1;
    psoDesc.SampleDesc.Count = 1;
    psoDesc.SampleMask = UINT_MAX;

    psoDesc.DSVFormat = DXGI_FORMAT_D32_FLOAT;
    psoDesc.DepthStencilState.DepthEnable = TRUE;
    psoDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    psoDesc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    psoDesc.DepthStencilState.StencilEnable = FALSE;

    // Default rasterizer: solid fill, back-face cull.
    psoDesc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    psoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_BACK;
    psoDesc.RasterizerState.FrontCounterClockwise = FALSE;

    psoDesc.BlendState = CD3DX12_BLEND_DESC(D3D12_DEFAULT);


    ThrowIfFailed(device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&m_depthTestedPipelineState)));
    psoDesc.DepthStencilState.DepthEnable = FALSE;
    ThrowIfFailed(device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&m_overlayPipelineState)));

    psoDesc.RTVFormats[0] = presentationFormat;
    auto& blend = psoDesc.BlendState.RenderTarget[0];
    blend.BlendEnable = TRUE;
    blend.SrcBlend = D3D12_BLEND_SRC_ALPHA;
    blend.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
    blend.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
    ThrowIfFailed(device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&m_presentationOverlayPipelineState)));
    psoDesc.DepthStencilState.DepthEnable = TRUE;
    ThrowIfFailed(device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&m_presentationDepthPipelineState)));
}

void DebugLinePass::CreateVertexBuffer(ID3D12Device* device, UINT frameCount)
{
    const UINT bufferSize = sizeof(DebugLineVertex) * kMaxDebugVertices;
    m_frameCount = frameCount;
    MyDx12Util::CreateUploadBuffer(device, bufferSize * frameCount, m_vertexBuffer);

    m_vertexBufferView.BufferLocation = m_vertexBuffer->GetGPUVirtualAddress();
    m_vertexBufferView.StrideInBytes = sizeof(DebugLineVertex);
    m_vertexBufferView.SizeInBytes = bufferSize;
}

void DebugLinePass::UpdateLines(
    const std::vector<DebugLineVertex>& depthTested,
    const std::vector<DebugLineVertex>& overlay,
    UINT frameIndex)
{
    m_depthTestedVertexCount =
        static_cast<UINT>((std::min)(depthTested.size(), static_cast<size_t>(kMaxDebugVertices)));
    m_overlayVertexCount = static_cast<UINT>(
        (std::min)(overlay.size(), static_cast<size_t>(kMaxDebugVertices - m_depthTestedVertexCount)));
    const UINT count = m_depthTestedVertexCount + m_overlayVertexCount;

    if (count == 0)
    {
        return;
    }

    // Map and copy vertex data.
    void* mappedData = nullptr;
    CD3DX12_RANGE readRange(0, 0);
    ThrowIfFailed(m_vertexBuffer->Map(0, &readRange, &mappedData));
    assert(frameIndex < m_frameCount);
    const SIZE_T offset = static_cast<SIZE_T>(frameIndex) * m_vertexBufferView.SizeInBytes;
    auto* frameData = static_cast<uint8_t*>(mappedData) + offset;
    m_vertexBufferView.BufferLocation = m_vertexBuffer->GetGPUVirtualAddress() + offset;
    if (m_depthTestedVertexCount > 0)
    {
        memcpy(frameData, depthTested.data(), sizeof(DebugLineVertex) * m_depthTestedVertexCount);
    }
    if (m_overlayVertexCount > 0)
    {
        memcpy(frameData + sizeof(DebugLineVertex) * m_depthTestedVertexCount,
               overlay.data(),
               sizeof(DebugLineVertex) * m_overlayVertexCount);
    }
    const CD3DX12_RANGE writtenRange(offset, offset + sizeof(DebugLineVertex) * count);
    m_vertexBuffer->Unmap(0, &writtenRange);
}

void DebugLinePass::RecordDraw(
    ID3D12GraphicsCommandList* commandList,
    D3D12_GPU_VIRTUAL_ADDRESS viewProjCbv, bool presentation, float hdrWhiteScale) const
{
    if (m_depthTestedVertexCount == 0 && m_overlayVertexCount == 0)
    {
        return;
    }

    commandList->SetGraphicsRootSignature(m_rootSignature.Get());
    commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_LINELIST);
    commandList->IASetVertexBuffers(0, 1, &m_vertexBufferView);
    commandList->SetGraphicsRootConstantBufferView(0, viewProjCbv);
    commandList->SetGraphicsRoot32BitConstants(1, 1, &hdrWhiteScale, 0);
    if (m_depthTestedVertexCount > 0)
    {
        commandList->SetPipelineState(presentation ? m_presentationDepthPipelineState.Get() : m_depthTestedPipelineState.Get());
        commandList->DrawInstanced(m_depthTestedVertexCount, 1, 0, 0);
    }
    if (m_overlayVertexCount > 0)
    {
        commandList->SetPipelineState(presentation ? m_presentationOverlayPipelineState.Get() : m_overlayPipelineState.Get());
        commandList->DrawInstanced(m_overlayVertexCount, 1, m_depthTestedVertexCount, 0);
    }
}

} // namespace Engine
