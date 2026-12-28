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

#include "ParticleRenderPass.h"
#include "../MyDx12Utils.h"
#include <d3dx12_core.h>
#include <d3dx12_root_signature.h>

#include <cstring>

namespace Engine
{

namespace
{
constexpr UINT kDescriptorCount = 4;
constexpr UINT kParticleSrvSlot = 0;
constexpr UINT kSpriteSrvSlot = 1;
constexpr UINT kParticleUavSlot = 2;
constexpr UINT kArgsUavSlot = 3;
} // namespace

void ParticleRenderPass::Create(
    ID3D12Device* device,
    D3D12_SHADER_BYTECODE vs,
    D3D12_SHADER_BYTECODE ps, DXGI_FORMAT presentationFormat)
{
    m_device = device;
    CreateRootSignature(device);
    CreatePipelineStates(device, vs, ps, presentationFormat);
    CreateDescriptorHeap(device);

    D3D12_INDIRECT_ARGUMENT_DESC argumentDesc = {};
    argumentDesc.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW;
    D3D12_COMMAND_SIGNATURE_DESC signatureDesc = {};
    signatureDesc.ByteStride = sizeof(D3D12_DRAW_ARGUMENTS);
    signatureDesc.NumArgumentDescs = 1;
    signatureDesc.pArgumentDescs = &argumentDesc;
    ThrowIfFailed(device->CreateCommandSignature(
        &signatureDesc, nullptr, IID_PPV_ARGS(&m_commandSignature)));
}

void ParticleRenderPass::CreateRootSignature(ID3D12Device* device)
{
    CD3DX12_DESCRIPTOR_RANGE1 particleSrv = {};
    particleSrv.Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0);
    CD3DX12_DESCRIPTOR_RANGE1 spriteSrv = {};
    spriteSrv.Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 1);

    CD3DX12_ROOT_PARAMETER1 rootParameters[3] = {};
    rootParameters[0].InitAsConstants(sizeof(ParticleConstants) / sizeof(UINT), 0);
    rootParameters[1].InitAsDescriptorTable(1, &particleSrv, D3D12_SHADER_VISIBILITY_VERTEX);
    rootParameters[2].InitAsDescriptorTable(1, &spriteSrv, D3D12_SHADER_VISIBILITY_PIXEL);

    CD3DX12_STATIC_SAMPLER_DESC sampler = {};
    sampler.Init(0);
    sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;

    CD3DX12_VERSIONED_ROOT_SIGNATURE_DESC rootSignatureDesc = {};
    rootSignatureDesc.Init_1_1(_countof(rootParameters), rootParameters, 1, &sampler);

    ComPtr<ID3DBlob> signature;
    ComPtr<ID3DBlob> error;
    ThrowIfFailed(D3D12SerializeVersionedRootSignature(&rootSignatureDesc, &signature, &error));
    ThrowIfFailed(device->CreateRootSignature(
        0, signature->GetBufferPointer(), signature->GetBufferSize(), IID_PPV_ARGS(&m_rootSignature)));
}

void ParticleRenderPass::CreatePipelineStates(ID3D12Device* device, D3D12_SHADER_BYTECODE vs, D3D12_SHADER_BYTECODE ps,
                                              DXGI_FORMAT presentationFormat)
{
    D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc = {};
    psoDesc.pRootSignature = m_rootSignature.Get();
    psoDesc.VS = vs;
    psoDesc.PS = ps;
    psoDesc.InputLayout = {nullptr, 0};
    psoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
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

    // Billboards face the camera; winding depends on the rotation sign.
    psoDesc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    psoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    psoDesc.RasterizerState.FrontCounterClockwise = FALSE;

    psoDesc.BlendState = CD3DX12_BLEND_DESC(D3D12_DEFAULT);
    D3D12_RENDER_TARGET_BLEND_DESC& blendDesc = psoDesc.BlendState.RenderTarget[0];
    blendDesc.BlendEnable = TRUE;
    blendDesc.LogicOpEnable = FALSE;
    blendDesc.SrcBlend = D3D12_BLEND_SRC_ALPHA;
    blendDesc.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
    blendDesc.BlendOp = D3D12_BLEND_OP_ADD;
    blendDesc.SrcBlendAlpha = D3D12_BLEND_ONE;
    blendDesc.DestBlendAlpha = D3D12_BLEND_ZERO;
    blendDesc.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    blendDesc.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    ThrowIfFailed(device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&m_alphaPipelineState)));

    psoDesc.DepthStencilState.DepthEnable = FALSE;
    ThrowIfFailed(device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&m_noDepthPipelineState)));
    psoDesc.DepthStencilState.DepthEnable = TRUE;
    blendDesc.DestBlend = D3D12_BLEND_ONE;
    ThrowIfFailed(device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&m_additivePipelineState)));
    if (presentationFormat != DXGI_FORMAT_UNKNOWN)
    {
        psoDesc.RTVFormats[0] = presentationFormat;
        blendDesc.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
        blendDesc.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
        ThrowIfFailed(device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&m_presentationDepthPipelineState)));
        psoDesc.DepthStencilState.DepthEnable = FALSE;
        ThrowIfFailed(device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&m_presentationOverlayPipelineState)));
    }
}

void ParticleRenderPass::CreateDescriptorHeap(ID3D12Device* device)
{
    D3D12_DESCRIPTOR_HEAP_DESC heapDesc = {};
    heapDesc.NumDescriptors = kDescriptorCount;
    heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    heapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    ThrowIfFailed(device->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&m_descriptorHeap)));
}


void ParticleRenderPass::CreateBuffers(ID3D12Device* device, UINT capacity)
{
    ReleaseBuffers();
    m_capacity = capacity;
    if (capacity == 0)
    {
        return;
    }

    const CD3DX12_HEAP_PROPERTIES heapProperties(D3D12_HEAP_TYPE_DEFAULT);
    const auto particleDesc = CD3DX12_RESOURCE_DESC::Buffer(
        static_cast<UINT64>(capacity) * sizeof(ParticleGpuData), D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    ThrowIfFailed(device->CreateCommittedResource(&heapProperties,
                                                  D3D12_HEAP_FLAG_NONE,
                                                  &particleDesc,
                                                  D3D12_RESOURCE_STATE_COMMON,
                                                  nullptr,
                                                  IID_PPV_ARGS(&m_particleBuffer)));
    m_particleBufferState = D3D12_RESOURCE_STATE_COMMON;

    const auto argsDesc = CD3DX12_RESOURCE_DESC::Buffer(
        sizeof(D3D12_DRAW_ARGUMENTS), D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    ThrowIfFailed(device->CreateCommittedResource(&heapProperties,
                                                  D3D12_HEAP_FLAG_NONE,
                                                  &argsDesc,
                                                  D3D12_RESOURCE_STATE_COMMON,
                                                  nullptr,
                                                  IID_PPV_ARGS(&m_argsBuffer)));
    m_argsBufferState = D3D12_RESOURCE_STATE_COMMON;

    CreateDescriptors(device);
}

void ParticleRenderPass::ReleaseBuffers()
{
    m_particleBuffer.Reset();
    m_argsBuffer.Reset();
    m_stagingBuffers.clear();
    m_capacity = 0;
    m_particleCount = 0;
    m_particleBufferState = D3D12_RESOURCE_STATE_COMMON;
    m_argsBufferState = D3D12_RESOURCE_STATE_COMMON;
}

void ParticleRenderPass::CreateDescriptors(ID3D12Device* device)
{
    const UINT increment = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    const CD3DX12_CPU_DESCRIPTOR_HANDLE heapStart(m_descriptorHeap->GetCPUDescriptorHandleForHeapStart());

    D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Format = DXGI_FORMAT_UNKNOWN;
    srvDesc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
    srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvDesc.Buffer.FirstElement = 0;
    srvDesc.Buffer.NumElements = m_capacity;
    srvDesc.Buffer.StructureByteStride = sizeof(ParticleGpuData);
    srvDesc.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_NONE;
    device->CreateShaderResourceView(
        m_particleBuffer.Get(), &srvDesc, CD3DX12_CPU_DESCRIPTOR_HANDLE(heapStart, kParticleSrvSlot, increment));

    // Null texture SRV until a sprite texture is bound (Phase 1 always uses
    // the procedural falloff; the slot keeps the root signature stable).
    D3D12_SHADER_RESOURCE_VIEW_DESC nullTextureDesc = {};
    nullTextureDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    nullTextureDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    nullTextureDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    nullTextureDesc.Texture2D.MipLevels = 1;
    device->CreateShaderResourceView(
        nullptr, &nullTextureDesc, CD3DX12_CPU_DESCRIPTOR_HANDLE(heapStart, kSpriteSrvSlot, increment));

    D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc = {};
    uavDesc.Format = DXGI_FORMAT_UNKNOWN;
    uavDesc.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
    uavDesc.Buffer.FirstElement = 0;
    uavDesc.Buffer.NumElements = m_capacity;
    uavDesc.Buffer.StructureByteStride = sizeof(ParticleGpuData);
    uavDesc.Buffer.CounterOffsetInBytes = 0;
    uavDesc.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_NONE;
    device->CreateUnorderedAccessView(m_particleBuffer.Get(),
                                      nullptr,
                                      &uavDesc,
                                      CD3DX12_CPU_DESCRIPTOR_HANDLE(heapStart, kParticleUavSlot, increment));

    D3D12_UNORDERED_ACCESS_VIEW_DESC argsUavDesc = {};
    argsUavDesc.Format = DXGI_FORMAT_R32_TYPELESS;
    argsUavDesc.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
    argsUavDesc.Buffer.FirstElement = 0;
    argsUavDesc.Buffer.NumElements = sizeof(D3D12_DRAW_ARGUMENTS) / sizeof(UINT);
    argsUavDesc.Buffer.StructureByteStride = 0;
    argsUavDesc.Buffer.CounterOffsetInBytes = 0;
    argsUavDesc.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
    device->CreateUnorderedAccessView(m_argsBuffer.Get(),
                                      nullptr,
                                      &argsUavDesc,
                                      CD3DX12_CPU_DESCRIPTOR_HANDLE(heapStart, kArgsUavSlot, increment));
}

void ParticleRenderPass::TransitionParticleBuffer(ID3D12GraphicsCommandList* commandList, D3D12_RESOURCE_STATES state) const
{
    if (m_particleBufferState == state)
    {
        return;
    }
    const auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(m_particleBuffer.Get(), m_particleBufferState, state);
    commandList->ResourceBarrier(1, &barrier);
    m_particleBufferState = state;
}

void ParticleRenderPass::UploadParticles(
    ID3D12GraphicsCommandList* commandList,
    const std::vector<ParticleGpuData>& particles)
{
    if (!HasBuffers())
    {
        return;
    }

    const UINT count = static_cast<UINT>((std::min)(particles.size(), static_cast<size_t>(m_capacity)));
    m_particleCount = count;

    if (count > 0)
    {
        ComPtr<ID3D12Resource> staging;
        const UINT64 bytes = static_cast<UINT64>(count) * sizeof(ParticleGpuData);
        MyDx12Util::CreateUploadBuffer(m_device, static_cast<size_t>(bytes), staging);
        void* mapped = nullptr;
        const CD3DX12_RANGE noRead(0, 0);
        ThrowIfFailed(staging->Map(0, &noRead, &mapped));
        std::memcpy(mapped, particles.data(), static_cast<size_t>(bytes));
        staging->Unmap(0, nullptr);

        TransitionParticleBuffer(commandList, D3D12_RESOURCE_STATE_COPY_DEST);
        commandList->CopyBufferRegion(m_particleBuffer.Get(), 0, staging.Get(), 0, bytes);
        TransitionParticleBuffer(commandList, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        m_stagingBuffers.push_back(std::move(staging));
    }

    // Publish the draw arguments: one quad (4 vertices) per particle.
    {
        ComPtr<ID3D12Resource> staging;
        MyDx12Util::CreateUploadBuffer(m_device, sizeof(D3D12_DRAW_ARGUMENTS), staging);
        const D3D12_DRAW_ARGUMENTS arguments = {4, count, 0, 0};
        void* mapped = nullptr;
        const CD3DX12_RANGE noRead(0, 0);
        ThrowIfFailed(staging->Map(0, &noRead, &mapped));
        std::memcpy(mapped, &arguments, sizeof(arguments));
        staging->Unmap(0, nullptr);

        if (m_argsBufferState != D3D12_RESOURCE_STATE_COPY_DEST)
        {
            const auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(
                m_argsBuffer.Get(), m_argsBufferState, D3D12_RESOURCE_STATE_COPY_DEST);
            commandList->ResourceBarrier(1, &barrier);
        }
        commandList->CopyBufferRegion(
            m_argsBuffer.Get(), 0, staging.Get(), 0, sizeof(D3D12_DRAW_ARGUMENTS));
        const auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(
            m_argsBuffer.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
        commandList->ResourceBarrier(1, &barrier);
        m_argsBufferState = D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT;
        m_stagingBuffers.push_back(std::move(staging));
    }
}

void ParticleRenderPass::RecordDraw(
    ID3D12GraphicsCommandList* commandList,
    const ParticleDrawDesc& desc) const
{
    if (!HasBuffers())
    {
        return;
    }

    PrepareForIndirectDraw(commandList);

    commandList->SetGraphicsRootSignature(m_rootSignature.Get());
    ID3D12DescriptorHeap* heaps[] = {m_descriptorHeap.Get()};
    commandList->SetDescriptorHeaps(_countof(heaps), heaps);
    ParticleConstants constants = {};
    constants.viewProjection = desc.viewProjection;
    constants.cameraRight = desc.cameraRight;
    constants.cameraUp = desc.cameraUp;
    constants.cameraPosition = desc.cameraPosition;
    constants.useTexture = desc.useTexture ? 1 : 0;
    constants.viewportSize = desc.viewportSize;
    constants.arrowWidth = desc.arrowWidth;
    constants.glyphMode = desc.cells ? 2 : desc.arrows ? 1 : 0;
    constants.arrowLengthScale = desc.arrowLengthScale;
    constants.arrowMaxLength = desc.arrowMaxLength;
    constants.hdrWhiteScale = desc.hdrWhiteScale;
    commandList->SetGraphicsRoot32BitConstants(0, sizeof(ParticleConstants) / sizeof(UINT), &constants, 0);
    const auto heapStart = m_descriptorHeap->GetGPUDescriptorHandleForHeapStart();
    const UINT descriptorSize = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    commandList->SetGraphicsRootDescriptorTable(1, heapStart);
    commandList->SetGraphicsRootDescriptorTable(2, CD3DX12_GPU_DESCRIPTOR_HANDLE(heapStart, kSpriteSrvSlot, descriptorSize));
    commandList->SetPipelineState(desc.blendMode == RtPbrSurvey::ParticleBlendMode::Additive ?
                                      m_additivePipelineState.Get() :
                                      m_alphaPipelineState.Get());
    if (desc.presentation)
        commandList->SetPipelineState(desc.depthTest ? m_presentationDepthPipelineState.Get() : m_presentationOverlayPipelineState.Get());
    else if (!desc.depthTest)
        commandList->SetPipelineState(m_noDepthPipelineState.Get());
    if (desc.arrows || desc.cells)
    {
        commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        commandList->ExecuteIndirect(m_commandSignature.Get(), 1, m_argsBuffer.Get(), 0, nullptr, 0);
    }
    else
    {
        RecordIndirect(commandList);
    }
}

void ParticleRenderPass::PrepareForIndirectDraw(ID3D12GraphicsCommandList* commandList) const
{
    TransitionParticleBuffer(commandList, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    if (m_argsBufferState != D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT)
    {
        const auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(
            m_argsBuffer.Get(), m_argsBufferState, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
        commandList->ResourceBarrier(1, &barrier);
        m_argsBufferState = D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT;
    }

}

void ParticleRenderPass::RecordIndirect(ID3D12GraphicsCommandList* commandList) const
{
    commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    commandList->ExecuteIndirect(m_commandSignature.Get(), 1, m_argsBuffer.Get(), 0, nullptr, 0);
}

D3D12_GPU_DESCRIPTOR_HANDLE ParticleRenderPass::ParticleBufferUav() const
{
    const UINT increment = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    CD3DX12_GPU_DESCRIPTOR_HANDLE handle(m_descriptorHeap->GetGPUDescriptorHandleForHeapStart());
    handle.Offset(kParticleUavSlot, increment);
    return handle;
}

D3D12_GPU_DESCRIPTOR_HANDLE ParticleRenderPass::ArgsBufferUav() const
{
    const UINT increment = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    CD3DX12_GPU_DESCRIPTOR_HANDLE handle(m_descriptorHeap->GetGPUDescriptorHandleForHeapStart());
    handle.Offset(kArgsUavSlot, increment);
    return handle;
}

void ParticleRenderPass::PrepareForExternalWrite(ID3D12GraphicsCommandList* commandList)
{
    if (!HasBuffers())
    {
        return;
    }
    TransitionParticleBuffer(commandList, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    if (m_argsBufferState != D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
    {
        const auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(
            m_argsBuffer.Get(), m_argsBufferState, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        commandList->ResourceBarrier(1, &barrier);
        m_argsBufferState = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    }
}

} // namespace Engine
