
#include "stdafx.h"
#include "Renderer/fluid/WaterSurfacePass.h"
#include "MyDx12Utils.h"
#include <d3dx12_core.h>
#include <d3dx12_root_signature.h>
#include <cstring>

namespace Engine
{
namespace
{
void Transition(ID3D12GraphicsCommandList* commands, ID3D12Resource* resource,
                D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after)
{
    const auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(resource, before, after);
    commands->ResourceBarrier(1, &barrier);
}
}

void WaterSurfacePass::Create(ID3D12Device* device, D3D12_SHADER_BYTECODE splatVs,
                              D3D12_SHADER_BYTECODE splatPs, D3D12_SHADER_BYTECODE fullscreenVs,
                              D3D12_SHADER_BYTECODE filterPs, D3D12_SHADER_BYTECODE compositePs,
                              D3D12_SHADER_BYTECODE splashVs, D3D12_SHADER_BYTECODE splashPs,
                              D3D12_SHADER_BYTECODE hybridPs)
{
    device_ = device;
    if (!riverSamples_) SetRiverSamples(device, nullptr);
    CD3DX12_ROOT_PARAMETER parameters[7];
    parameters[6].InitAsShaderResourceView(5, 0, D3D12_SHADER_VISIBILITY_PIXEL);
    parameters[0].InitAsConstants(sizeof(Constants) / sizeof(UINT), 0);
    parameters[1].InitAsShaderResourceView(0, 0, D3D12_SHADER_VISIBILITY_VERTEX);
    CD3DX12_DESCRIPTOR_RANGE ranges[4];
    for (UINT i = 0; i < 4; ++i)
    {
        ranges[i].Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, i + 1);
        parameters[i + 2].InitAsDescriptorTable(1, &ranges[i], D3D12_SHADER_VISIBILITY_PIXEL);
    }
    CD3DX12_STATIC_SAMPLER_DESC sampler(0, D3D12_FILTER_MIN_MAG_MIP_LINEAR,
                                       D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
                                       D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
                                       D3D12_TEXTURE_ADDRESS_MODE_CLAMP);
    CD3DX12_ROOT_SIGNATURE_DESC desc;
    desc.Init(7, parameters, 1, &sampler);
    ComPtr<ID3DBlob> signature;
    ThrowIfFailed(D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &signature, nullptr));
    ThrowIfFailed(device->CreateRootSignature(0, signature->GetBufferPointer(), signature->GetBufferSize(),
                                              IID_PPV_ARGS(&root_)));
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
    pso.pRootSignature = root_.Get();
    pso.VS = splatVs;
    pso.PS = splatPs;
    pso.SampleMask = UINT_MAX;
    pso.SampleDesc.Count = 1;
    pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso.RasterizerState = CD3DX12_RASTERIZER_DESC(D3D12_DEFAULT);
    pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    pso.DepthStencilState = CD3DX12_DEPTH_STENCIL_DESC(D3D12_DEFAULT);
    pso.DepthStencilState.DepthEnable = FALSE;
    pso.DepthStencilState.StencilEnable = FALSE;
    pso.BlendState = CD3DX12_BLEND_DESC(D3D12_DEFAULT);
    pso.BlendState.IndependentBlendEnable = TRUE;
    pso.NumRenderTargets = 2;
    pso.RTVFormats[0] = DXGI_FORMAT_R32_FLOAT;
    pso.RTVFormats[1] = DXGI_FORMAT_R16G16_FLOAT;
    for (UINT i = 0; i < 2; ++i)
    {
        auto& blend = pso.BlendState.RenderTarget[i];
        blend.BlendEnable = TRUE;
        blend.SrcBlend = D3D12_BLEND_ONE;
        blend.DestBlend = D3D12_BLEND_ONE;
        blend.BlendOp = i == 0 ? D3D12_BLEND_OP_MIN : D3D12_BLEND_OP_ADD;
    }
    ThrowIfFailed(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&splat_)));
    pso.VS = fullscreenVs;
    pso.PS = filterPs;
    pso.BlendState = CD3DX12_BLEND_DESC(D3D12_DEFAULT);
    pso.NumRenderTargets = 1;
    pso.RTVFormats[1] = DXGI_FORMAT_UNKNOWN;
    ThrowIfFailed(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&filter_)));
    pso.PS = compositePs;
    pso.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
    ThrowIfFailed(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&composite_)));

    pso.PS = hybridPs;
    auto& blendPic = pso.BlendState.RenderTarget[0];
    blendPic.BlendEnable = TRUE;
    blendPic.SrcBlend = D3D12_BLEND_SRC_ALPHA;
    blendPic.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
    blendPic.SrcBlendAlpha = D3D12_BLEND_ZERO;
    blendPic.DestBlendAlpha = D3D12_BLEND_ONE;
    ThrowIfFailed(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&hybrid_)));

    pso.VS = splashVs;
    pso.PS = splashPs;
    auto& splashBlend = pso.BlendState.RenderTarget[0];
    splashBlend.BlendEnable = TRUE;
    splashBlend.SrcBlend = D3D12_BLEND_SRC_ALPHA;
    splashBlend.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
    ThrowIfFailed(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&splash_)));

    D3D12_DESCRIPTOR_HEAP_DESC heap{};
    heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    heap.NumDescriptors = 6;
    heap.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    ThrowIfFailed(device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&srvHeap_)));
    heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    heap.NumDescriptors = 5;
    heap.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    ThrowIfFailed(device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&rtvHeap_)));
}

void WaterSurfacePass::SetRiverSamples(
    ID3D12Device* device, const std::vector<std::array<float, 4>>* samples)
{
    const std::array<float, 4> zero{};
    const bool hasSamples = samples && !samples->empty();
    const void* data = hasSamples ? samples->data() : &zero;
    const size_t bytes = sizeof(zero) * (hasSamples ? samples->size() : 1);
    const CD3DX12_HEAP_PROPERTIES upload(D3D12_HEAP_TYPE_UPLOAD);
    const auto buffer = CD3DX12_RESOURCE_DESC::Buffer(bytes);
    ComPtr<ID3D12Resource> resource;
    ThrowIfFailed(device->CreateCommittedResource(&upload, D3D12_HEAP_FLAG_NONE, &buffer,
        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&resource)));
    void* mapped = nullptr;
    const D3D12_RANGE readRange{0, 0};
    ThrowIfFailed(resource->Map(0, &readRange, &mapped));
    std::memcpy(mapped, data, bytes);
    resource->Unmap(0, nullptr);
    riverSamples_ = std::move(resource);
}

D3D12_CPU_DESCRIPTOR_HANDLE WaterSurfacePass::Rtv(UINT i) const
{
    return CD3DX12_CPU_DESCRIPTOR_HANDLE(rtvHeap_->GetCPUDescriptorHandleForHeapStart(), i,
        device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV));
}

D3D12_GPU_DESCRIPTOR_HANDLE WaterSurfacePass::Srv(UINT i) const
{
    return CD3DX12_GPU_DESCRIPTOR_HANDLE(srvHeap_->GetGPUDescriptorHandleForHeapStart(), i,
        device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV));
}

bool WaterSurfacePass::Matches(ID3D12Resource* depth, ID3D12Resource* color, bool wide) const
{
    return depth_ == depth && color_ == color && textures_[4] && wideTargets_ == wide &&
           color->GetDesc().Width == width_ && color->GetDesc().Height == height_;
}

void WaterSurfacePass::Texture(UINT i, DXGI_FORMAT format, bool renderTarget)
{
    const CD3DX12_HEAP_PROPERTIES heap(D3D12_HEAP_TYPE_DEFAULT);
    const auto desc = CD3DX12_RESOURCE_DESC::Tex2D(format, width_, height_, 1, 1, 1, 0,
        renderTarget ? D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET : D3D12_RESOURCE_FLAG_NONE);
    D3D12_CLEAR_VALUE clear{};
    clear.Format = format;
    clear.Color[0] = i == 0 ? 10000.0f : 0.0f;
    ThrowIfFailed(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, renderTarget ? &clear : nullptr,
        IID_PPV_ARGS(textures_[i].ReleaseAndGetAddressOf())));
    const CD3DX12_CPU_DESCRIPTOR_HANDLE srv(srvHeap_->GetCPUDescriptorHandleForHeapStart(), i,
        device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV));
    device_->CreateShaderResourceView(textures_[i].Get(), nullptr, srv);
    if (renderTarget)
        device_->CreateRenderTargetView(textures_[i].Get(), nullptr, Rtv(i));
}

void WaterSurfacePass::Resize(ID3D12Resource* depth, ID3D12Resource* color, bool wide)
{
    depth_ = depth;
    color_ = color;
    width_ = static_cast<UINT>(color->GetDesc().Width);
    height_ = color->GetDesc().Height;
    wideTargets_ = wide;
    if (wide)
    {
        for (UINT i = 0; i < 4; ++i)
            textures_[i].Reset();
    }
    else
    {
        Texture(0, DXGI_FORMAT_R32_FLOAT, true);
        Texture(1, DXGI_FORMAT_R16G16_FLOAT, true);
        Texture(2, DXGI_FORMAT_R32_FLOAT, true);
        Texture(3, DXGI_FORMAT_R32_FLOAT, true);
    }
    Texture(4, DXGI_FORMAT_R16G16B16A16_FLOAT, false);
    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.Format = DXGI_FORMAT_R32_FLOAT;
    srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Texture2D.MipLevels = 1;
    device_->CreateShaderResourceView(depth, &srv, CD3DX12_CPU_DESCRIPTOR_HANDLE(
        srvHeap_->GetCPUDescriptorHandleForHeapStart(), 5,
        device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV)));
    device_->CreateRenderTargetView(color, nullptr, Rtv(4));
}

void WaterSurfacePass::Record(ID3D12GraphicsCommandList* commands, const ParticleDrawDesc& camera,
                              const DirectX::XMFLOAT4X4& inverseViewProjection,
                              const ParticleRenderPass& particles,
                              float radius, const std::array<float, 3>& extent, const std::array<float, 3>& offset,
                              const std::function<void(const char*)>& checkpoint, const WideWaterSurface* wide,
                              bool orthographic)
{
    constexpr auto Read = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    constexpr auto Write = D3D12_RESOURCE_STATE_RENDER_TARGET;
    commands->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
    Transition(commands, depth_, D3D12_RESOURCE_STATE_DEPTH_READ, Read);
    Transition(commands, color_, Write, D3D12_RESOURCE_STATE_COPY_SOURCE);
    Transition(commands, textures_[4].Get(), Read, D3D12_RESOURCE_STATE_COPY_DEST);
    commands->CopyResource(textures_[4].Get(), color_);
    Transition(commands, textures_[4].Get(), D3D12_RESOURCE_STATE_COPY_DEST, Read);
    Transition(commands, color_, D3D12_RESOURCE_STATE_COPY_SOURCE, Write);

    const CD3DX12_VIEWPORT viewport(0.0f, 0.0f, float(width_), float(height_));
    const CD3DX12_RECT scissor(0, 0, width_, height_);
    commands->RSSetViewports(1, &viewport);
    commands->RSSetScissorRects(1, &scissor);
    ID3D12DescriptorHeap* heaps[] = {srvHeap_.Get()};
    commands->SetDescriptorHeaps(1, heaps);
    commands->SetGraphicsRootSignature(root_.Get());
    commands->SetGraphicsRootShaderResourceView(6, riverSamples_->GetGPUVirtualAddress());
    Constants constants{camera.viewProjection, inverseViewProjection, camera.cameraPosition, radius,
                        camera.cameraRight, float(width_), camera.cameraUp, float(height_), 0,
                        {-offset[0], -offset[1], -offset[2]},
                        {extent[0] - offset[0], extent[1] - offset[1], extent[2] - offset[2]}, foam_ ? 1.0f : 0.0f};
    constexpr UINT OrthographicFlag = 2u;
    const UINT viewFlags = orthographic ? OrthographicFlag : 0u;
    constants.filterAxis = viewFlags;
    const Constants picConstants = constants;
    if (wide)
    {
        const UINT sampleCount = wide->riverSamples ? static_cast<UINT>(wide->riverSamples->size()) : 0u;
        const UINT shape = sampleCount >= 2 ? 3u : (wide->ellipse ? 2u : 1u);
        constants.wideShape = shape | (wide->outletWave ? 4u : 0u) | (sampleCount << 8);
        constants.wideLevel = wide->level;
        constants.wideFlow = wide->flowSpeed;
        constants.wideTime = wide->time;
        // The broad surface does not use the billboard axes or particle size.
        const auto& a = wide->waves[0];
        const auto& b = wide->waves[1];
        constants.cameraRight = {a.center[0], a.center[1], a.age};
        constants.radius = a.amplitude;
        constants.cameraUp = {b.center[0], b.center[1], b.age};
        constants.foamEnabled = b.amplitude;
        // Wide water intersects its own level plane and only reads XZ bounds.
        constants.boundsMinimum = {wide->center[0] - wide->halfSize[0], wide->outletDirectionXZ[0],
                                   wide->center[1] - wide->halfSize[1]};
        constants.boundsMaximum = {wide->center[0] + wide->halfSize[0], wide->outletDirectionXZ[1],
                                   wide->center[1] + wide->halfSize[1]};
    }
    static_assert(sizeof(Constants) == 56 * sizeof(UINT));
    commands->SetGraphicsRoot32BitConstants(0, sizeof(Constants) / sizeof(UINT), &constants, 0);
    const bool hybrid = wide && wide->overlayPic && !wideTargets_;
    if (wide)
    {
        commands->SetGraphicsRootDescriptorTable(2, Srv(5));
        commands->SetGraphicsRootDescriptorTable(3, Srv(4));
        commands->SetGraphicsRootDescriptorTable(4, Srv(4));
        commands->SetGraphicsRootDescriptorTable(5, Srv(4));
        commands->SetPipelineState(composite_.Get());
        commands->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        const auto target = Rtv(4);
        commands->OMSetRenderTargets(1, &target, FALSE, nullptr);
        commands->DrawInstanced(3, 1, 0, 0);
        commands->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
        checkpoint("Wide water");
        if (!hybrid)
        {
            Transition(commands, depth_, Read, D3D12_RESOURCE_STATE_DEPTH_READ);
            return;
        }
        constants = picConstants;
        constants.wideShape = wide->riverSamples ? 3u : 0u;
        constants.wideLevel = wide->level;
        commands->SetGraphicsRoot32BitConstants(0, sizeof(Constants) / sizeof(UINT), &constants, 0);
    }
    commands->SetGraphicsRootShaderResourceView(1, particles.ParticleBuffer()->GetGPUVirtualAddress());
    commands->SetGraphicsRootDescriptorTable(2, Srv(5));
    commands->SetGraphicsRootDescriptorTable(3, Srv(4));
    commands->SetGraphicsRootDescriptorTable(4, Srv(4));
    commands->SetGraphicsRootDescriptorTable(5, Srv(4));

    Transition(commands, textures_[0].Get(), Read, Write);
    Transition(commands, textures_[1].Get(), Read, Write);
    const float farDepth[] = {10000, 0, 0, 0};
    const float zero[] = {0, 0, 0, 0};
    const D3D12_CPU_DESCRIPTOR_HANDLE targets[] = {Rtv(0), Rtv(1)};
    commands->ClearRenderTargetView(targets[0], farDepth, 0, nullptr);
    commands->ClearRenderTargetView(targets[1], zero, 0, nullptr);
    commands->OMSetRenderTargets(2, targets, FALSE, nullptr);
    commands->SetPipelineState(splat_.Get());
    particles.RecordIndirect(commands);
    commands->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
    Transition(commands, textures_[0].Get(), Write, Read);
    Transition(commands, textures_[1].Get(), Write, Read);
    checkpoint("Water splat and thickness");
    commands->SetGraphicsRootDescriptorTable(4, Srv(1));

    commands->SetPipelineState(filter_.Get());
    commands->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    for (UINT pass = 0; pass < 4; ++pass)
    {
        const UINT axis = pass % 2;
        const UINT source = pass == 0 ? 0 : (axis == 0 ? 3 : 2);
        const UINT target = 2 + axis;
        constants.filterAxis = viewFlags | axis;
        commands->SetGraphicsRoot32BitConstants(0, sizeof(Constants) / sizeof(UINT), &constants, 0);
        commands->SetGraphicsRootDescriptorTable(3, Srv(source));
        Transition(commands, textures_[target].Get(), Read, Write);
        const auto rtv = Rtv(target);
        commands->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
        commands->DrawInstanced(3, 1, 0, 0);
        commands->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
        Transition(commands, textures_[target].Get(), Write, Read);
    }
    checkpoint("Water depth filter");

    commands->SetPipelineState(hybrid ? hybrid_.Get() : composite_.Get());
    commands->SetGraphicsRootDescriptorTable(3, Srv(3));
    const auto rtv = Rtv(4);
    commands->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    commands->DrawInstanced(3, 1, 0, 0);
    commands->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
    checkpoint("Water HDR composite");
    if (splashEnabled_)
    {
        commands->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
        commands->SetPipelineState(splash_.Get());
        particles.RecordIndirect(commands);
        commands->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
        checkpoint("Water splash");
    }
    Transition(commands, depth_, Read, D3D12_RESOURCE_STATE_DEPTH_READ);
}
}
