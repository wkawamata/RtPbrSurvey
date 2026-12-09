#include "stdafx.h"

#include "SvgfDenoiserPass.h"

#include "Shared/Error.h"
#include <algorithm>
#include <d3dx12_root_signature.h>

namespace Engine
{
namespace
{

struct SvgfConstants
{
    UINT width = 0;
    UINT height = 0;
    UINT resetHistory = 0;
    UINT stepSize = 1;
    float historyCap = 32.0f;
    float sigmaLuminance = 4.0f;
    float sigmaDepth = 0.1f;
    float normalPower = 128.0f;
    UINT finalOutput = 0;
    UINT padding[3] = {};
};
static_assert(sizeof(SvgfConstants) == 12 * sizeof(UINT));

constexpr UINT kSrvCount = 8;
constexpr UINT kUavCount = 5;
constexpr UINT kDescriptorsPerRecord = kSrvCount + kUavCount;
constexpr UINT kMaxAtrousIterations = 5;
// Each of the two in-flight frames needs a temporal record and one per a-trous iteration.
constexpr UINT kDescriptorRingSets = 2 * (1 + kMaxAtrousIterations);

} // namespace

void SvgfDenoiserPass::Create(ID3D12Device* device,
                              D3D12_SHADER_BYTECODE temporalShader,
                              D3D12_SHADER_BYTECODE atrousShader)
{
    m_device = device;

    CD3DX12_DESCRIPTOR_RANGE1 ranges[2] = {};
    ranges[0].Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, kSrvCount, 0);
    ranges[1].Init(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, kUavCount, 0);
    CD3DX12_ROOT_PARAMETER1 parameters[3] = {};
    parameters[0].InitAsDescriptorTable(1, &ranges[0]);
    parameters[1].InitAsDescriptorTable(1, &ranges[1]);
    parameters[2].InitAsConstants(12, 0);
    CD3DX12_VERSIONED_ROOT_SIGNATURE_DESC desc;
    desc.Init_1_1(3, parameters, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE);
    D3D12_FEATURE_DATA_ROOT_SIGNATURE feature = {D3D_ROOT_SIGNATURE_VERSION_1_1};
    if (FAILED(device->CheckFeatureSupport(D3D12_FEATURE_ROOT_SIGNATURE, &feature, sizeof(feature))))
    {
        feature.HighestVersion = D3D_ROOT_SIGNATURE_VERSION_1_0;
    }
    Microsoft::WRL::ComPtr<ID3DBlob> signature;
    Microsoft::WRL::ComPtr<ID3DBlob> error;
    ThrowIfFailed(D3DX12SerializeVersionedRootSignature(&desc, feature.HighestVersion, &signature, &error));
    ThrowIfFailed(device->CreateRootSignature(
        0, signature->GetBufferPointer(), signature->GetBufferSize(), IID_PPV_ARGS(&m_rootSignature)));

    D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline = {};
    pipeline.pRootSignature = m_rootSignature.Get();
    pipeline.CS = temporalShader;
    ThrowIfFailed(device->CreateComputePipelineState(&pipeline, IID_PPV_ARGS(&m_temporalPipeline)));
    pipeline.CS = atrousShader;
    ThrowIfFailed(device->CreateComputePipelineState(&pipeline, IID_PPV_ARGS(&m_atrousPipeline)));

    D3D12_DESCRIPTOR_HEAP_DESC heapDesc = {};
    heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    heapDesc.NumDescriptors = kDescriptorsPerRecord * kDescriptorRingSets;
    heapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    ThrowIfFailed(device->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&m_descriptorHeap)));
    m_descriptorSize = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
}

SvgfDenoiserPass::Texture SvgfDenoiserPass::CreateTexture(UINT width, UINT height, DXGI_FORMAT format)
{
    Texture texture;
    texture.format = format;
    texture.state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    const CD3DX12_HEAP_PROPERTIES heapProperties(D3D12_HEAP_TYPE_DEFAULT);
    const CD3DX12_RESOURCE_DESC resourceDesc = CD3DX12_RESOURCE_DESC::Tex2D(
        format, width, height, 1, 1, 1, 0, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    ThrowIfFailed(m_device->CreateCommittedResource(&heapProperties,
                                                    D3D12_HEAP_FLAG_NONE,
                                                    &resourceDesc,
                                                    texture.state,
                                                    nullptr,
                                                    IID_PPV_ARGS(&texture.resource)));
    return texture;
}

bool SvgfDenoiserPass::EnsureResources(UINT width, UINT height)
{
    if (!IsReady() || width == 0 || height == 0)
    {
        return false;
    }
    if (m_width == width && m_height == height && m_history[0].resource != nullptr)
    {
        return true;
    }
    for (UINT i = 0; i < 2; ++i)
    {
        m_history[i] = CreateTexture(width, height, DXGI_FORMAT_R32G32B32A32_FLOAT);
        m_moments[i] = CreateTexture(width, height, DXGI_FORMAT_R32G32_FLOAT);
        m_guideViewZ[i] = CreateTexture(width, height, DXGI_FORMAT_R32_FLOAT);
        m_guideNormal[i] = CreateTexture(width, height, DXGI_FORMAT_R16G16B16A16_FLOAT);
        m_filter[i] = CreateTexture(width, height, DXGI_FORMAT_R32G32B32A32_FLOAT);
    }
    m_width = width;
    m_height = height;
    m_historyValid = false;
    m_historyIndex = 0;
    return true;
}

void SvgfDenoiserPass::Transition(ID3D12GraphicsCommandList* commandList,
                                  Texture& texture,
                                  D3D12_RESOURCE_STATES state)
{
    if (texture.state == state)
    {
        if (state == D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
        {
            const CD3DX12_RESOURCE_BARRIER barrier =
                CD3DX12_RESOURCE_BARRIER::UAV(texture.resource.Get());
            commandList->ResourceBarrier(1, &barrier);
        }
        return;
    }
    const CD3DX12_RESOURCE_BARRIER barrier =
        CD3DX12_RESOURCE_BARRIER::Transition(texture.resource.Get(), texture.state, state);
    commandList->ResourceBarrier(1, &barrier);
    texture.state = state;
}

D3D12_GPU_DESCRIPTOR_HANDLE SvgfDenoiserPass::WriteDescriptors(const SvgfDenoiserInputs& inputs,
                                                               ID3D12Resource* srvResources[8],
                                                               ID3D12Resource* uavResources[5])
{
    UNREFERENCED_PARAMETER(inputs);
    const UINT base = m_descriptorRingIndex * kDescriptorsPerRecord;
    m_descriptorRingIndex = (m_descriptorRingIndex + 1) % kDescriptorRingSets;
    D3D12_CPU_DESCRIPTOR_HANDLE cpu = m_descriptorHeap->GetCPUDescriptorHandleForHeapStart();
    cpu.ptr += static_cast<SIZE_T>(base) * m_descriptorSize;
    for (UINT i = 0; i < kSrvCount; ++i)
    {
        D3D12_SHADER_RESOURCE_VIEW_DESC view = {};
        view.Format = srvResources[i]->GetDesc().Format;
        view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        view.Texture2D.MipLevels = 1;
        m_device->CreateShaderResourceView(srvResources[i], &view, cpu);
        cpu.ptr += m_descriptorSize;
    }
    for (UINT i = 0; i < kUavCount; ++i)
    {
        D3D12_UNORDERED_ACCESS_VIEW_DESC view = {};
        view.Format = uavResources[i]->GetDesc().Format;
        view.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
        m_device->CreateUnorderedAccessView(uavResources[i], nullptr, &view, cpu);
        cpu.ptr += m_descriptorSize;
    }
    D3D12_GPU_DESCRIPTOR_HANDLE gpu = m_descriptorHeap->GetGPUDescriptorHandleForHeapStart();
    gpu.ptr += static_cast<UINT64>(base) * m_descriptorSize;
    return gpu;
}

bool SvgfDenoiserPass::RecordTemporal(ID3D12GraphicsCommandList* commandList,
                                      const SvgfDenoiserInputs& inputs,
                                      UINT width,
                                      UINT height,
                                      bool resetHistory,
                                      const SvgfDenoiserSettings& settings)
{
    if (inputs.currentRadiance == nullptr || inputs.normalRoughness == nullptr || inputs.viewZ == nullptr ||
        inputs.motionVectors == nullptr || !EnsureResources(width, height))
    {
        return false;
    }
    const UINT previous = m_historyIndex;
    const UINT current = previous ^ 1u;
    Transition(commandList, m_history[previous], D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    Transition(commandList, m_moments[previous], D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    Transition(commandList, m_guideViewZ[previous], D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    Transition(commandList, m_guideNormal[previous], D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    Transition(commandList, m_history[current], D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    Transition(commandList, m_moments[current], D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    Transition(commandList, m_filter[0], D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    Transition(commandList, m_guideViewZ[current], D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    Transition(commandList, m_guideNormal[current], D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

    ID3D12Resource* srvResources[kSrvCount] = {inputs.currentRadiance,
                                               inputs.normalRoughness,
                                               inputs.viewZ,
                                               inputs.motionVectors,
                                               m_history[previous].resource.Get(),
                                               m_moments[previous].resource.Get(),
                                               m_guideViewZ[previous].resource.Get(),
                                               m_guideNormal[previous].resource.Get()};
    ID3D12Resource* uavResources[kUavCount] = {m_history[current].resource.Get(),
                                               m_moments[current].resource.Get(),
                                               m_filter[0].resource.Get(),
                                               m_guideViewZ[current].resource.Get(),
                                               m_guideNormal[current].resource.Get()};
    const D3D12_GPU_DESCRIPTOR_HANDLE descriptors = WriteDescriptors(inputs, srvResources, uavResources);
    D3D12_GPU_DESCRIPTOR_HANDLE uavTable = descriptors;
    uavTable.ptr += static_cast<UINT64>(kSrvCount) * m_descriptorSize;

    SvgfConstants constants;
    constants.width = width;
    constants.height = height;
    constants.resetHistory = (resetHistory || !m_historyValid) ? 1u : 0u;
    constants.historyCap = static_cast<float>((std::clamp)(settings.historyCap, 1u, 256u));

    ID3D12DescriptorHeap* heaps[] = {m_descriptorHeap.Get()};
    commandList->SetDescriptorHeaps(1, heaps);
    commandList->SetComputeRootSignature(m_rootSignature.Get());
    commandList->SetPipelineState(m_temporalPipeline.Get());
    commandList->SetComputeRootDescriptorTable(0, descriptors);
    commandList->SetComputeRootDescriptorTable(1, uavTable);
    commandList->SetComputeRoot32BitConstants(2, 12, &constants, 0);
    commandList->Dispatch((width + 7) / 8, (height + 7) / 8, 1);

    m_historyIndex = current;
    m_historyValid = true;
    return true;
}

bool SvgfDenoiserPass::RecordAtrous(ID3D12GraphicsCommandList* commandList,
                                    const SvgfDenoiserInputs& inputs,
                                    const SvgfDenoiserSettings& settings)
{
    if (!IsReady() || !m_historyValid || inputs.normalRoughness == nullptr || inputs.viewZ == nullptr ||
        inputs.sceneColor == nullptr || m_filter[0].resource == nullptr)
    {
        return false;
    }
    const UINT iterations = (std::clamp)(settings.iterations, 1u, kMaxAtrousIterations);
    UINT inputIndex = 0;
    for (UINT iteration = 0; iteration < iterations; ++iteration)
    {
        const bool finalIteration = iteration + 1 == iterations;
        const UINT outputIndex = inputIndex ^ 1u;
        Transition(commandList, m_filter[inputIndex], D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        Transition(commandList, m_history[m_historyIndex], D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        if (!finalIteration)
        {
            Transition(commandList, m_filter[outputIndex], D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        }
        ID3D12Resource* output = finalIteration ? inputs.sceneColor : m_filter[outputIndex].resource.Get();
        ID3D12Resource* srvResources[kSrvCount] = {m_filter[inputIndex].resource.Get(),
                                                   inputs.normalRoughness,
                                                   inputs.viewZ,
                                                   inputs.viewZ,
                                                   m_history[m_historyIndex].resource.Get(),
                                                   m_filter[inputIndex].resource.Get(),
                                                   inputs.viewZ,
                                                   inputs.normalRoughness};
        // The shader writes through u2; the remaining slots alias the same
        // output so the table layout matches the temporal dispatch.
        ID3D12Resource* uavResources[kUavCount] = {output, output, output, output, output};
        const D3D12_GPU_DESCRIPTOR_HANDLE descriptors = WriteDescriptors(inputs, srvResources, uavResources);
        D3D12_GPU_DESCRIPTOR_HANDLE uavTable = descriptors;
        uavTable.ptr += static_cast<UINT64>(kSrvCount) * m_descriptorSize;

        SvgfConstants constants;
        constants.width = m_width;
        constants.height = m_height;
        constants.stepSize = 1u << iteration;
        constants.sigmaLuminance = (std::clamp)(settings.sigmaLuminance, 0.1f, 64.0f);
        constants.finalOutput = finalIteration ? 1u : 0u;

        ID3D12DescriptorHeap* heaps[] = {m_descriptorHeap.Get()};
        commandList->SetDescriptorHeaps(1, heaps);
        commandList->SetComputeRootSignature(m_rootSignature.Get());
        commandList->SetPipelineState(m_atrousPipeline.Get());
        commandList->SetComputeRootDescriptorTable(0, descriptors);
        commandList->SetComputeRootDescriptorTable(1, uavTable);
        commandList->SetComputeRoot32BitConstants(2, 12, &constants, 0);
        commandList->Dispatch((m_width + 7) / 8, (m_height + 7) / 8, 1);
        inputIndex = outputIndex;
    }
    return true;
}

} // namespace Engine
