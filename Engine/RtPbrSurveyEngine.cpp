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
#include "Runtime/RrFenceTrace.h"
#include "Runtime/RrCrashLog.h"
#include "Scene/ImportedVolumeScene.h"
#include "Shared/PathTracingVertexExperiment.h"

#include <cstdio>

#include "RtPbrSurveyEngine.h"

#include <algorithm>
#include <type_traits>
#include <windows.h>

#include "MyDx12Utils.h"
#include "Renderer/DebugDumpReport.h"
#include "Renderer/RootSignatureFactory.h"
#include "Renderer/TextureMipChain.h"
#include "Scene/CameraProjection.h"
#include "Scene/CameraView.h"
#include "Scene/PathTracingTangents.h"
// Forward declaration for the staged allocator smoke test.


#include <random>
#include <combaseapi.h>
#include <DirectXMath.h>
#include <DirectXPackedVector.h>
#include <DirectXMathConvert.inl>
#include <DirectXMathMatrix.inl>
#include <wrl\client.h>
#include <array>
#include <cassert>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>
#include <nlohmann/json.hpp>
#include "Shared/Error.h"
#include "Platform/FileIO.h"
#include "Platform/AssetPath.h"
#include "Rhi/Dx12/GraphicsDevice.h"
#include "Renderer\ClearPass.h"
#include "Renderer\DebugDumpCapture.h"
#include "Renderer\GBuffer.h"
#include "Renderer\HybridReflectionPass.h"
#include "Renderer\LightingPass.h"
#include "Renderer\ReflectionEvaluatePass.h"
#include "Renderer\TemporalReflectionPass.h"
#include "Renderer\Material.h"
#include "Renderer\PipelineFactory.h"
#include "Renderer\RayQueryShadowPass.h"
#include "Renderer\SpecularDebugRayQueryPass.h"
#include "Renderer\RayQueryTlasDebugPass.h"
#include "Renderer\ReflectionRayHitDebugPass.h"
#include "Renderer\RayTracingSupport.h"
#include "Renderer\RayReconstructionRoughnessPass.h"
#include "Renderer\RayReconstructionSpecularHitDistancePass.h"
#include "Renderer\StreamlineAdapter.h"
#include "Renderer\TemporalUpscalerSupport.h"
#include "FrameGraph/RenderPassExecution.h"
#include "FrameGraph/RenderPassResources.h"
#include "Renderer\ResolvedRenderTargets.h"
#include "Renderer\SceneGeometryPass.h"
#include "Renderer\SimpleDescriptorHeapAllocator.h"
#include "Renderer\ToneMap.h"
#include "Scene\Scene.h"
#include <d3d12.h>
#include <d3dx12_barriers.h>
#include <d3dx12_core.h>
#include <d3dx12_resource_helpers.h>
#include <d3dx12_root_signature.h>
#include <dxgiformat.h>
#include <d3dcompiler.h>
#include <pix3.h>
#include <limits>

extern "C"
{
    __declspec(dllexport) extern const UINT D3D12SDKVersion = 618;
}
extern "C"
{
    __declspec(dllexport) extern const char* D3D12SDKPath = ".\\D3D12\\";
}

namespace
{
constexpr UINT kTemporalJitterSampleCount = 32;

std::string WideToUtf8(const wchar_t* value)
{
    if (value == nullptr)
    {
        return {};
    }
    const int length = WideCharToMultiByte(CP_UTF8, 0, value, -1, nullptr, 0, nullptr, nullptr);
    if (length <= 1)
    {
        return {};
    }
    std::string result(static_cast<size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, value, -1, result.data(), length, nullptr, nullptr);
    result.pop_back();
    return result;
}

float Halton(UINT index, UINT base)
{
    float fraction = 1.0f;
    float result = 0.0f;
    while (index > 0)
    {
        fraction /= static_cast<float>(base);
        result += fraction * static_cast<float>(index % base);
        index /= base;
    }
    return result;
}

bool CameraStatesEqual(const Engine::CameraState& left, const Engine::CameraState& right)
{
    return left.pos.x == right.pos.x && left.pos.y == right.pos.y && left.pos.z == right.pos.z &&
        left.rot.x == right.rot.x && left.rot.y == right.rot.y && left.rot.z == right.rot.z &&
        left.gazePoint.x == right.gazePoint.x && left.gazePoint.y == right.gazePoint.y &&
        left.gazePoint.z == right.gazePoint.z && left.up.x == right.up.x && left.up.y == right.up.y &&
        left.up.z == right.up.z && left.projection == right.projection && left.fov == right.fov &&
        left.lensShiftX == right.lensShiftX && left.lensShiftY == right.lensShiftY &&
        left.orthographicHeight == right.orthographicHeight && left.nearZ == right.nearZ &&
        left.farZ == right.farZ;
}

bool MatricesEqual(const DirectX::XMFLOAT4X4& left, const DirectX::XMFLOAT4X4& right)
{
    return left._11 == right._11 && left._12 == right._12 && left._13 == right._13 && left._14 == right._14 &&
        left._21 == right._21 && left._22 == right._22 && left._23 == right._23 && left._24 == right._24 &&
        left._31 == right._31 && left._32 == right._32 && left._33 == right._33 && left._34 == right._34 &&
        left._41 == right._41 && left._42 == right._42 && left._43 == right._43 && left._44 == right._44;
}

bool SceneInstancesEqual(const std::vector<Engine::InstanceData>& left,
                         const std::vector<Engine::InstanceData>& right)
{
    if (left.size() != right.size())
    {
        return false;
    }
    for (size_t index = 0; index < left.size(); ++index)
    {
        if (left[index].materialId != right[index].materialId || left[index].meshId != right[index].meshId ||
            !MatricesEqual(left[index].world, right[index].world))
        {
            return false;
        }
    }
    return true;
}

RtPbrSurveyEngine::PathTracingDiagnostics BuildPathTracingDiagnostics(
    const std::vector<MyDx12Util::GpuWorkMeter::CheckPoint>& checkPoints,
    UINT renderWidth,
    UINT renderHeight,
    const RtPbrSurveyEngine::PathTracingSettings& settings,
    UINT maxBounces,
    bool shadowRayEnabled,
    bool directLightEnabled,
    UINT lightCount,
    bool thinTransmission,
    bool emissiveNeeActive)
{
    RtPbrSurveyEngine::PathTracingDiagnostics diagnostics;
    for (size_t i = 1; i < checkPoints.size(); ++i)
        Engine::AddPathTracingReconstructionTiming(diagnostics.reconstructionTimings,
                                                   checkPoints[i].name,
                                                   checkPoints[i].timeStamp - checkPoints[i - 1].timeStamp);
    diagnostics.primarySamplesPerFrame = static_cast<uint64_t>(renderWidth) * renderHeight *
                                         (std::max)(settings.samplesPerFrame, 1u);
    diagnostics.maxPathSegmentsPerFrame =
        diagnostics.primarySamplesPerFrame * maxBounces;
    diagnostics.maxRayQueriesPerFrame = diagnostics.maxPathSegmentsPerFrame;
    if (settings.denoiserDistanceDiagnostics)
    {
        diagnostics.maxRayQueriesPerFrame += 2ull * renderWidth * renderHeight;
    }
    if (settings.directLightingEnabled && directLightEnabled && shadowRayEnabled)
    {
        // Thin direct shadows use up to sixteen interfaces and a final miss query.
        diagnostics.maxRayQueriesPerFrame += diagnostics.maxPathSegmentsPerFrame *
            (std::min)(lightCount, 16u) * (thinTransmission ? 17ull : 1ull);
    }
    if (emissiveNeeActive)
    {
        diagnostics.maxRayQueriesPerFrame += diagnostics.primarySamplesPerFrame *
            (maxBounces - 1u);
    }
    if (settings.environmentEnabled && settings.environmentSamplingMode >= 2 && shadowRayEnabled)
    {
        diagnostics.maxRayQueriesPerFrame += diagnostics.primarySamplesPerFrame *
            (maxBounces - 1u);
    }

    for (size_t i = 1; i < checkPoints.size(); ++i)
    {
        if (checkPoints[i].name != "PathTracingPass")
        {
            continue;
        }

        diagnostics.gpuTimeMs = checkPoints[i].timeStamp - checkPoints[i - 1].timeStamp;
        diagnostics.gpuTimingAvailable = diagnostics.gpuTimeMs >= 0.0f;
        if (diagnostics.gpuTimeMs > 0.0f)
        {
            diagnostics.primarySamplesPerSecond =
                static_cast<double>(diagnostics.primarySamplesPerFrame) * 1000.0 /
                diagnostics.gpuTimeMs;
        }
        break;
    }
    return diagnostics;
}

struct Snorm8PathTracingVertex
{
    DirectX::XMFLOAT3 position;
    DirectX::XMFLOAT2 uv;
    uint32_t normal;
    uint32_t tangent;
    uint32_t materialId;
};

struct Snorm16PathTracingVertex
{
    DirectX::XMFLOAT3 position;
    DirectX::XMFLOAT2 uv;
    uint32_t normal[2];
    uint32_t tangent[2];
    uint32_t materialId;
};

static_assert(sizeof(Snorm8PathTracingVertex) == RTPBRSURVEY_PT_SNORM8_STRIDE);
static_assert(offsetof(Snorm8PathTracingVertex, uv) == 12);
static_assert(offsetof(Snorm8PathTracingVertex, normal) == 20);
static_assert(offsetof(Snorm8PathTracingVertex, tangent) == RTPBRSURVEY_PT_SNORM8_TANGENT_OFFSET);
static_assert(offsetof(Snorm8PathTracingVertex, materialId) == RTPBRSURVEY_PT_SNORM8_MATERIAL_OFFSET);
static_assert(sizeof(Snorm16PathTracingVertex) == RTPBRSURVEY_PT_SNORM16_STRIDE);
static_assert(offsetof(Snorm16PathTracingVertex, uv) == 12);
static_assert(offsetof(Snorm16PathTracingVertex, normal) == 20);
static_assert(offsetof(Snorm16PathTracingVertex, tangent) == RTPBRSURVEY_PT_SNORM16_TANGENT_OFFSET);
static_assert(offsetof(Snorm16PathTracingVertex, materialId) == RTPBRSURVEY_PT_SNORM16_MATERIAL_OFFSET);

static constexpr uint32_t PackPathTracingSnorm(float value, uint32_t bits)
{
    const float maxFinite = (std::numeric_limits<float>::max)();
    const float finite = value >= -maxFinite && value <= maxFinite ? value : 0.0f;
    const float maxCode = static_cast<float>((1u << (bits - 1)) - 1u);
    const float scaled = std::clamp(finite, -1.0f, 1.0f) * maxCode;
    const int32_t code = static_cast<int32_t>(scaled < 0.0f ? scaled - 0.5f : scaled + 0.5f);
    return static_cast<uint32_t>(code) & ((1u << bits) - 1u);
}

static_assert(PackPathTracingSnorm(-1.0f, 8) == 0x81u);
static_assert(PackPathTracingSnorm(0.0f, 8) == 0u);
static_assert(PackPathTracingSnorm(1.0f, 8) == 0x7fu);
static_assert(PackPathTracingSnorm(-1.0f, 16) == 0x8001u);
static_assert(PackPathTracingSnorm(0.0f, 16) == 0u);
static_assert(PackPathTracingSnorm(1.0f, 16) == 0x7fffu);
static_assert(PackPathTracingSnorm(std::numeric_limits<float>::infinity(), 8) == 0u);
static_assert(PackPathTracingSnorm(std::numeric_limits<float>::quiet_NaN(), 16) == 0u);

static constexpr uint32_t PackSnorm16Pair(float x, float y)
{
    return PackPathTracingSnorm(x, 16) | (PackPathTracingSnorm(y, 16) << 16);
}

static_assert((PackSnorm16Pair(0.0f, -1.0f) >> 16) == 0x8001u);
static_assert((PackSnorm16Pair(0.0f, 1.0f) >> 16) == 0x7fffu);

#if RTPBRSURVEY_PT_VERTEX_FORMAT == RTPBRSURVEY_PT_VERTEX_SNORM16
static double UnpackPathTracingSnorm16(uint32_t word)
{
    const int32_t code = static_cast<int32_t>(word & 0xffffu);
    return (code >= 0x8000 ? code - 0x10000 : code) / 32767.0;
}

struct PathTracingVertexAngleError
{
    double maxDegrees = 0.0;
    double maxComponentError = 0.0;
    size_t measured = 0;
    size_t zero = 0;
    size_t invalid = 0;
    size_t aboveBound = 0;

    void Add(double x, double y, double z, const uint32_t (&packed)[2])
    {
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z))
        {
            ++invalid;
            return;
        }

        const double length = std::sqrt(x * x + y * y + z * z);
        if (length == 0.0)
        {
            ++zero;
            return;
        }

        const double qx = UnpackPathTracingSnorm16(packed[0]);
        const double qy = UnpackPathTracingSnorm16(packed[0] >> 16);
        const double qz = UnpackPathTracingSnorm16(packed[1]);
        if (qx == 0.0 && qy == 0.0 && qz == 0.0)
        {
            ++invalid;
            return;
        }

        const double crossX = y * qz - z * qy;
        const double crossY = z * qx - x * qz;
        const double crossZ = x * qy - y * qx;
        const double crossLength = std::sqrt(crossX * crossX + crossY * crossY + crossZ * crossZ);
        const double angle = std::atan2(crossLength, x * qx + y * qy + z * qz);
        constexpr double radiansToDegrees = 57.29577951308232;
        // Allow for rounding in the CPU's float multiply and addition before quantization.
        constexpr double componentBound = 1.0 / 65534.0 + std::numeric_limits<float>::epsilon();
        const double angleBound = std::asin((std::min)(1.0, std::sqrt(3.0) * componentBound / length));
        ++measured;
        maxDegrees = (std::max)(maxDegrees, angle * radiansToDegrees);
        const double componentError = (std::max)({std::abs(x - qx), std::abs(y - qy), std::abs(z - qz)});
        maxComponentError = (std::max)(maxComponentError, componentError);
        aboveBound += angle > angleBound ? 1u : 0u;
    }

    void Log(const char* attribute) const
    {
        std::fprintf(stderr,
            "[PT Vertex Angle] attribute=%s measured=%zu zero=%zu invalid=%zu aboveBound=%zu maxDegrees=%.9g maxComponentError=%.9g\n",
            attribute, measured, zero, invalid, aboveBound, maxDegrees, maxComponentError);
    }
};
#endif

static_assert(sizeof(Engine::SceneVertex) == 52,
              "shaders_HybridReflection.hlsl reads SceneVertex normals through a byte-address buffer.");
static_assert(offsetof(Engine::SceneVertex, tangent) == 32,
              "SceneRayQuery.hlsli tangent offset must match SceneVertex.");
static_assert(sizeof(Engine::InstanceData) == 144,
              "shaders_HybridReflection.hlsl reads InstanceData materialId through a byte-address buffer.");
static_assert(offsetof(Engine::InstanceData, meshId) == 132,
              "CPU and HLSL InstanceData meshId layouts must match.");
static_assert(sizeof(Engine::SceneMesh::Range) == 16,
              "Hybrid reflection reads SceneMesh::Range as four uint values.");
static_assert(sizeof(Engine::Material) == 160, "Material.hlsli must match Engine::Material structured buffer layout.");
static_assert(offsetof(Engine::Material, baseColorFactor) == 60,
              "CPU and HLSL base color factor offsets must match.");
static_assert(offsetof(Engine::Material, uvScale) == 44, "Material UV scale offset must match Material.hlsli.");
static_assert(offsetof(Engine::Material, uvOffset) == 52, "Material UV offset must match Material.hlsli.");
static_assert(offsetof(Engine::Material, baseColorFactor) == 60, "Material color factor must match Material.hlsli.");
static_assert(offsetof(Engine::Material, emissiveFactor) == 76, "Material emissive factor must match Material.hlsli.");
static_assert(offsetof(Engine::Material, normalTextureScale) == 88, "Material normal scale must match Material.hlsli.");
static_assert(offsetof(Engine::Material, transmissionFactor) == 92, "Material transmission must match Material.hlsli.");
static_assert(offsetof(Engine::Material, transmissionTint) == 96, "Material transmission tint must match Material.hlsli.");
static_assert(offsetof(Engine::Material, transmissionIor) == 108, "Material IOR must match Material.hlsli.");
static_assert(offsetof(Engine::Material, transmissionTexIndex) == 112, "Material transmission texture offset must match Material.hlsli.");
static_assert(offsetof(Engine::Material, transmissionTintTexIndex) == 116, "Material transmission tint texture offset must match Material.hlsli.");
static_assert(offsetof(Engine::Material, alphaCutoff) == 120, "Material alpha cutoff offset must match Material.hlsli.");
static_assert(offsetof(Engine::Material, volumeAbsorption) == 124, "Volume absorption offset must match Material.hlsli.");

const wchar_t* EnvironmentSourceName(Engine::EnvironmentSource source)
{
    switch (source)
    {
        case Engine::EnvironmentSource::AssetHdr:
            return L"AssetHdr";
        case Engine::EnvironmentSource::ProceduralStudio:
            return L"ProceduralStudio";
        case Engine::EnvironmentSource::ProceduralSun:
            return L"ProceduralSun";
        case Engine::EnvironmentSource::ProceduralColorPanels:
            return L"ProceduralColorPanels";
        case Engine::EnvironmentSource::ProceduralHorizon:
            return L"ProceduralHorizon";
        default:
            return L"Unknown";
    }
}


void WriteNullPathTracingGuideUav(ID3D12Device* device, D3D12_CPU_DESCRIPTOR_HANDLE descriptor)
{
    D3D12_UNORDERED_ACCESS_VIEW_DESC view = {};
    view.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
    view.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
    device->CreateUnorderedAccessView(nullptr, nullptr, &view, descriptor);
}

} // namespace

const char* RtPbrSurveyEngine::PathTracingRuntimeState::ResetReasonText() const
{
    switch (lastResetReason)
    {
        case PathTracingResetReason::Initial:
            return "Initial";
        case PathTracingResetReason::Manual:
            return "Manual";
        case PathTracingResetReason::Camera:
            return "Camera";
        case PathTracingResetReason::Scene:
            return "Scene";
        case PathTracingResetReason::Material:
            return "Material";
        case PathTracingResetReason::Lighting:
            return "Lighting";
        case PathTracingResetReason::RenderSize:
            return "Render Size";
        case PathTracingResetReason::Settings:
            return "Settings";
        case PathTracingResetReason::RenderingPath:
            return "Rendering Path";
        default:
            return "Unknown";
    }
}

RtPbrSurveyEngine::RtPbrSurveyEngine(GraphicsDevice& graphicsDevice)
    : m_graphicsDevice(graphicsDevice), m_width(0), m_height(0), m_renderWidth(0), m_renderHeight(0),
      m_aspectRatio(1.0f), m_previousFrameIndex(0), m_currentFrameIndex(0), m_rtvDescriptorSize(0)
{
    m_assetsPath = Platform::GetRuntimeAssetsPath();
    WCHAR shaderPath[512];
    GetAssetsPath(shaderPath, _countof(shaderPath));
    m_shaderPath = shaderPath;

    RegisterPassBindingResolvers();
    RegisterPassConstantsHandlers();
    RegisterResourceResolvers();
    RegisterDebugResourceViews();
}

void RtPbrSurveyEngine::Initialize(UINT width, UINT height)
{
    assert(m_graphicsDevice.Device() != nullptr);
    assert(m_graphicsDevice.HasSwapChain());

    m_width = width;
    m_height = height;
    m_temporalUpscalerSupport = Engine::QueryStreamlineSupport();
    m_rayReconstructionSupport = Engine::QueryStreamlineRayReconstructionSupport();
    UpdateRenderDimensions();
    m_viewport = CD3DX12_VIEWPORT(0.0f, 0.0f, static_cast<float>(m_width), static_cast<float>(m_height));
    m_scissorRect = CD3DX12_RECT(0, 0, static_cast<LONG>(m_width), static_cast<LONG>(m_height));
    m_renderViewport = CD3DX12_VIEWPORT(
        0.0f, 0.0f, static_cast<float>(m_renderWidth), static_cast<float>(m_renderHeight), D3D12_MIN_DEPTH, D3D12_MAX_DEPTH);
    m_renderScissorRect = CD3DX12_RECT(0, 0, static_cast<LONG>(m_renderWidth), static_cast<LONG>(m_renderHeight));

    InitializeFrameResources();
}

Engine::TemporalUpscalerQualityMode RtPbrSurveyEngine::RequestedPtRrRenderQuality() const
{
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
    if (IsPtRrNativeRequested() && m_rayReconstructionSupport.IsAvailable())
    {
        return m_pathTracingSettings.rrQualityMode;
    }
#endif
    return Engine::TemporalUpscalerQualityMode::Native;
}

void RtPbrSurveyEngine::RequestResizeForPtRrQualityChange(Engine::TemporalUpscalerQualityMode previousQuality)
{
    if (m_width > 0 && m_height > 0 && previousQuality != RequestedPtRrRenderQuality())
    {
        const UINT resizeWidth = m_pendingResize ? m_pendingResizeWidth : m_width;
        const UINT resizeHeight = m_pendingResize ? m_pendingResizeHeight : m_height;
        RequestResize(resizeWidth, resizeHeight);
    }
}

void RtPbrSurveyEngine::ResolveRenderDimensions(
    UINT outputWidth, UINT outputHeight, UINT& renderWidth, UINT& renderHeight)
{
    using Quality = Engine::TemporalUpscalerQualityMode;
    m_ptRrRenderQuality = Quality::Native;
    if (outputWidth == 0 || outputHeight == 0)
    {
        renderWidth = 0;
        renderHeight = 0;
        return;
    }

    if (m_renderingPath == RenderingPath::PathTracing)
    {
        renderWidth = outputWidth;
        renderHeight = outputHeight;
        const Quality requested = RequestedPtRrRenderQuality();
        if (requested != Quality::Native &&
            Engine::QueryStreamlineRayReconstructionRenderSize(
                {outputWidth, outputHeight, requested}, renderWidth, renderHeight) &&
            (renderWidth < outputWidth || renderHeight < outputHeight))
        {
            m_ptRrRenderQuality = requested;
        }
        return;
    }

    if (m_renderingPath == RenderingPath::Deferred && m_temporalUpscalerSettings.enabled &&
        m_temporalUpscalerSettings.backend == Engine::TemporalUpscalerBackend::Streamline &&
        m_temporalUpscalerSupport.IsAvailable())
    {
        Engine::StreamlineDlssOptimalSettingsInputs inputs;
        inputs.outputWidth = outputWidth;
        inputs.outputHeight = outputHeight;
        inputs.qualityMode = m_temporalUpscalerSettings.qualityMode;
        inputs.preset = m_temporalUpscalerSettings.preset;
        const Engine::StreamlineDlssOptimalSettingsResult result =
            Engine::QueryStreamlineDlssOptimalSettings(inputs);
        if (result.available && result.recommendedRenderWidth > 0 && result.recommendedRenderHeight > 0)
        {
            renderWidth = result.recommendedRenderWidth;
            renderHeight = result.recommendedRenderHeight;
            return;
        }
    }

    const float renderScale = m_temporalUpscalerSettings.ClampedRenderScale();
    renderWidth = (std::max)(1u, static_cast<UINT>(static_cast<float>(outputWidth) * renderScale + 0.5f));
    renderHeight = (std::max)(1u, static_cast<UINT>(static_cast<float>(outputHeight) * renderScale + 0.5f));
}

void RtPbrSurveyEngine::UpdateRenderDimensions()
{
    const Engine::SceneViewport output = ResolvedSceneViewport();
    ResolveRenderDimensions(output.width, output.height, m_renderWidth, m_renderHeight);
    if (m_renderWidth == 0 || m_renderHeight == 0)
    {
        m_aspectRatio = 1.0f;
        return;
    }

    m_aspectRatio = m_renderingPath == RenderingPath::PathTracing
        ? static_cast<float>(output.width) / static_cast<float>(output.height)
        : static_cast<float>(m_renderWidth) / static_cast<float>(m_renderHeight);
}

bool RtPbrSurveyEngine::IsPtRrFrameJitterEnabled() const
{
    return CanRunPtRrNative() && m_rayReconstructionSupport.IsAvailable() &&
           !m_pathTracingSettings.pixelCenterPrimary &&
           m_renderWidth > 0 && m_renderHeight > 0;
}

bool RtPbrSurveyEngine::IsTemporalJitterEnabled() const
{
    if (IsPtRrFrameJitterEnabled())
        return true;
    return m_renderingPath == RenderingPath::Deferred && m_temporalUpscalerSettings.enabled &&
        m_temporalUpscalerSettings.backend == Engine::TemporalUpscalerBackend::Streamline &&
        m_temporalUpscalerSupport.IsAvailable() && m_renderWidth > 0 && m_renderHeight > 0;
}

auto RtPbrSurveyEngine::MakeStreamlineFrameConstants() const -> Engine::TemporalUpscalerFrameConstants
{
    const XMMATRIX projection = Engine::CreateCameraProjectionMatrix(m_scene.camera, m_aspectRatio);
    const XMMATRIX currentViewProjection = XMLoadFloat4x4(&m_jitterFreeViewProjection);
    const XMMATRIX previousViewProjection = XMLoadFloat4x4(&m_jitterFreePrevViewProjection);
    const XMMATRIX clipToPreviousClip =
        XMMatrixMultiply(XMMatrixInverse(nullptr, currentViewProjection), previousViewProjection);

    Engine::TemporalUpscalerFrameConstants constants;
    const auto storeMatrix = [](std::array<float, 16>& destination, FXMMATRIX matrix)
    {
        XMFLOAT4X4 value;
        XMStoreFloat4x4(&value, matrix);
        memcpy(destination.data(), &value, sizeof(value));
    };
    storeMatrix(constants.cameraViewToClip, projection);
    storeMatrix(constants.clipToCameraView, XMMatrixInverse(nullptr, projection));
    storeMatrix(constants.clipToPrevClip, clipToPreviousClip);
    storeMatrix(constants.prevClipToClip, XMMatrixInverse(nullptr, clipToPreviousClip));

    const XMVECTOR eye = XMLoadFloat3(&m_scene.camera.pos);
    const Engine::CameraBasis basis = Engine::ResolveCameraBasis(m_scene.camera);
    XMFLOAT3 vector;
    XMStoreFloat3(&vector, eye);
    constants.cameraPosition = {vector.x, vector.y, vector.z};
    XMStoreFloat3(&vector, basis.up);
    constants.cameraUp = {vector.x, vector.y, vector.z};
    XMStoreFloat3(&vector, basis.right);
    constants.cameraRight = {vector.x, vector.y, vector.z};
    XMStoreFloat3(&vector, basis.forward);
    constants.cameraForward = {vector.x, vector.y, vector.z};
    constants.jitterOffset = {m_jitterOffsetPixels.x, m_jitterOffsetPixels.y};
    constants.cameraNear = m_scene.camera.nearZ;
    constants.cameraFar = m_scene.camera.farZ;
    constants.cameraFovRadians = XMConvertToRadians(m_scene.camera.fov);
    constants.cameraAspectRatio = m_aspectRatio;
    constants.orthographicProjection = m_scene.camera.projection == Engine::CameraProjection::Orthographic;
    return constants;
}

auto RtPbrSurveyEngine::MakeRayReconstructionFrameConstants() const -> Engine::RayReconstructionFrameConstants
{
    Engine::RayReconstructionFrameConstants constants;
    constants.temporal = MakeStreamlineFrameConstants();
    constants.motionVectorScale = m_temporalUpscalerSettings.motionVectorScale;
    constants.motionVectorValueOffset = m_temporalUpscalerSettings.motionVectorValueOffset;
    constants.preExposure = 1.0f;
    constants.exposureScale = m_toneMapPass.settings.exposure;

    const XMMATRIX worldToCameraView = Engine::CreateCameraViewMatrix(m_scene.camera);
    const XMMATRIX cameraViewToWorld = XMMatrixInverse(nullptr, worldToCameraView);
    const auto storeMatrix = [](std::array<float, 16>& destination, FXMMATRIX matrix)
    {
        XMFLOAT4X4 value;
        XMStoreFloat4x4(&value, matrix);
        memcpy(destination.data(), &value, sizeof(value));
    };
    storeMatrix(constants.worldToCameraView, worldToCameraView);
    storeMatrix(constants.cameraViewToWorld, cameraViewToWorld);
    return constants;
}

void RtPbrSurveyEngine::InitializeFrameResources()
{
    m_rayTracingSupport = Engine::RayTracingSupportInfo::Create(m_graphicsDevice.Device());
    wchar_t debugMessage[256] = {};
    swprintf_s(debugMessage,
               L"Ray tracing support: supported=%s tier=%s raw=%d\nTemporal upscaler support: available=%S backend=%S status=%S\nRay reconstruction support: available=%S backend=%S status=%S\n",
               m_rayTracingSupport.IsSupported() ? L"true" : L"false",
               m_rayTracingSupport.TierName(),
               static_cast<int>(m_rayTracingSupport.Tier()),
               m_temporalUpscalerSupport.IsAvailable() ? "true" : "false",
               m_temporalUpscalerSupport.BackendName(),
               m_temporalUpscalerSupport.StatusText(),
               m_rayReconstructionSupport.IsAvailable() ? "true" : "false",
               m_rayReconstructionSupport.BackendName(),
               m_rayReconstructionSupport.StatusText());
    OutputDebugStringW(debugMessage);

    m_prevTime = std::chrono::steady_clock::now();
    LoadPipeline();
    LoadAssets();
    InitResourceDefaultStates();
}

void RtPbrSurveyEngine::InitResourceDefaultStates()
{
    m_resourceDefaultStates.clear();
    m_resourceDefaultStates.push_back({kBackBufferResourceName, D3D12_RESOURCE_STATE_PRESENT});
    m_resourceDefaultStates.push_back({kDepthStencilResourceName, D3D12_RESOURCE_STATE_DEPTH_WRITE});
    m_resourceDefaultStates.push_back({kLightPassRenderTargetResourceName, D3D12_RESOURCE_STATE_RENDER_TARGET});
    m_resourceDefaultStates.push_back({kReflectionEvaluatedRadianceResourceName, D3D12_RESOURCE_STATE_RENDER_TARGET});
    m_resourceDefaultStates.push_back({kReflectionDenoisedRadianceResourceName, D3D12_RESOURCE_STATE_RENDER_TARGET});
    m_resourceDefaultStates.push_back({kReflectionSpecularEstimateResourceName, D3D12_RESOURCE_STATE_RENDER_TARGET});
    m_resourceDefaultStates.push_back({kReflectionRoughnessResourceName, D3D12_RESOURCE_STATE_RENDER_TARGET});
    m_resourceDefaultStates.push_back({kReflectionSpecularAlbedoResourceName, D3D12_RESOURCE_STATE_RENDER_TARGET});
    m_resourceDefaultStates.push_back({kReflectionSpecularHitDistanceResourceName, D3D12_RESOURCE_STATE_RENDER_TARGET});
    for (const char* resourceName : kReflectionResolvedRadianceResourceNames)
    {
        m_resourceDefaultStates.push_back({resourceName, D3D12_RESOURCE_STATE_RENDER_TARGET});
    }
    for (const char* resourceName : kReflectionHistoryDepthResourceNames)
    {
        m_resourceDefaultStates.push_back({resourceName, D3D12_RESOURCE_STATE_RENDER_TARGET});
    }
    for (const char* resourceName : kReflectionHistoryNormalResourceNames)
    {
        m_resourceDefaultStates.push_back({resourceName, D3D12_RESOURCE_STATE_RENDER_TARGET});
    }
    for (const char* resourceName : kReflectionResolvedSpecularEstimateResourceNames)
    {
        m_resourceDefaultStates.push_back({resourceName, D3D12_RESOURCE_STATE_RENDER_TARGET});
    }
    for (const char* resourceName : kReflectionSpecularMomentsResourceNames)
    {
        m_resourceDefaultStates.push_back({resourceName, D3D12_RESOURCE_STATE_RENDER_TARGET});
    }
    for (const char* resourceName : kReflectionSpecularConfidenceResourceNames)
    {
        m_resourceDefaultStates.push_back({resourceName, D3D12_RESOURCE_STATE_RENDER_TARGET});
    }
    m_resourceDefaultStates.push_back({kTemporalUpscalerSceneColorResourceName, D3D12_RESOURCE_STATE_RENDER_TARGET});
    m_resourceDefaultStates.push_back({kEnvironmentMapResourceName, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE});
    m_resourceDefaultStates.push_back({kPathTracingAccumulationResourceName, D3D12_RESOURCE_STATE_UNORDERED_ACCESS});
    m_resourceDefaultStates.push_back({kPathTracingSceneColorResourceName, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE});
    for (const char* resourceName : kPathTracingGuideTextureResourceNames)
    {
        m_resourceDefaultStates.push_back({resourceName, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE});
    }
    for (const char* resourceName : kDebugTexturePreviewResourceNames)
    {
        m_resourceDefaultStates.push_back({resourceName, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE});
    }
    m_resourceDefaultStates.push_back({kShadowMaskResourceName, D3D12_RESOURCE_STATE_UNORDERED_ACCESS});
    m_resourceDefaultStates.push_back({kDiffuseEnvironmentVisibilityResourceName, D3D12_RESOURCE_STATE_UNORDERED_ACCESS});
    m_resourceDefaultStates.push_back({kReflectionRayHitResourceName, D3D12_RESOURCE_STATE_UNORDERED_ACCESS});
    m_resourceDefaultStates.push_back({kReflectionRayColorResourceName, D3D12_RESOURCE_STATE_UNORDERED_ACCESS});
    m_resourceDefaultStates.push_back({kReflectionRayMaterialResourceName, D3D12_RESOURCE_STATE_UNORDERED_ACCESS});
    m_resourceDefaultStates.push_back({kReflectionRayEmissionResourceName, D3D12_RESOURCE_STATE_UNORDERED_ACCESS});
    m_resourceDefaultStates.push_back({kRoughEnvironmentRgbResourceName, D3D12_RESOURCE_STATE_UNORDERED_ACCESS});
    m_resourceDefaultStates.push_back(
        {kSceneTlasResourceName, D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE});
    m_resourceDefaultStates.push_back({kSceneVertexBufferResourceName, D3D12_RESOURCE_STATE_GENERIC_READ});
    m_resourceDefaultStates.push_back({kSceneIndexBufferResourceName, D3D12_RESOURCE_STATE_GENERIC_READ});
    m_resourceDefaultStates.push_back({kSceneInstanceBufferResourceName, D3D12_RESOURCE_STATE_GENERIC_READ});
    m_resourceDefaultStates.push_back({kSceneMeshRangeBufferResourceName, D3D12_RESOURCE_STATE_GENERIC_READ});
    m_resourceDefaultStates.push_back({kPathTracingVertexBufferResourceName, D3D12_RESOURCE_STATE_GENERIC_READ});
    m_resourceDefaultStates.push_back({kPathTracingIndexBufferResourceName, D3D12_RESOURCE_STATE_GENERIC_READ});
    m_resourceDefaultStates.push_back({kSceneCameraConstantsResourceName, D3D12_RESOURCE_STATE_GENERIC_READ});
#ifdef RTPBRSURVEY_NRD_RECONSTRUCTION_DIAGNOSTICS
    m_resourceDefaultStates.push_back({kNrdReconstructionConstantsResourceName, D3D12_RESOURCE_STATE_GENERIC_READ});
#endif
    m_resourceDefaultStates.push_back({kMaterialBufferResourceName, D3D12_RESOURCE_STATE_GENERIC_READ});
    for (UINT i = 0; i < Engine::GBuffer::kCount; ++i)
    {
        m_resourceDefaultStates.push_back({kGBufferResourceNames[i], D3D12_RESOURCE_STATE_RENDER_TARGET});
    }
}

std::wstring RtPbrSurveyEngine::GetAssetFullPath(LPCWSTR assetName)
{
    return m_assetsPath + assetName;
}

std::wstring RtPbrSurveyEngine::GetShaderFullPath(LPCWSTR shaderName)
{
    return m_shaderPath + shaderName;
}

RtPbrSurveyEngine::UiFrameContext RtPbrSurveyEngine::GetUiFrameContext() const
{
    const UINT maxBounces = (std::max)(m_pathTracingSettings.maxBounces,
        m_pathTracingSettings.primaryGlassBounceOverride && (m_sceneHasThinTransmission || m_sceneHasVolumeTransmission)
            ? m_pathTracingSettings.primaryGlassMaxBounces : 1u);
    PathTracingDiagnostics pathTracingDiagnostics =
        BuildPathTracingDiagnostics(m_completedGpuWorkMeterCheckPoints,
                                    m_renderWidth,
                                    m_renderHeight,
                                    m_pathTracingSettings,
                                    maxBounces,
                                    m_shadowSettings.enabled,
                                    m_lightingParams.directLightEnabled,
                                    static_cast<UINT>(m_lightingParams.lights.size()),
                                    m_sceneHasThinTransmission,
                                    m_shadowSettings.enabled && m_pathTracingSettings.emissiveEnabled &&
                                        m_lightingParams.emissiveEnabled && m_pathTracingSettings.emissiveSamplingMode >= 1 &&
                                        !m_emissiveTriangles.empty());
    pathTracingDiagnostics.emissiveTriangleCount = static_cast<UINT>(m_emissiveTriangles.size());
    pathTracingDiagnostics.thinTransmissionActive = m_sceneHasThinTransmission;
    pathTracingDiagnostics.emissiveTableStatus = m_emissiveTableStatus;
#ifdef RTPBRSURVEY_NRD_SDK_DIAGNOSTICS
    pathTracingDiagnostics.nrdPreviewBuilt = true;
    pathTracingDiagnostics.nrdHistoryFrameCount = m_nrdFrameIndex;
    pathTracingDiagnostics.nrdFailureReason = m_nrdFailureReason;
    pathTracingDiagnostics.nrdEvaluationRecorded = m_nrdLastEvaluationRecorded;
    pathTracingDiagnostics.nrdRecordedDispatches = m_nrdLastDispatchCount;
    pathTracingDiagnostics.nrdPreparedDispatches = m_nrdPreparedDispatches;
    pathTracingDiagnostics.nrdPlannedDispatches = m_nrdPlannedDispatches;
    pathTracingDiagnostics.nrdFailureCount = m_nrdFailureCount;
#endif
    pathTracingDiagnostics.reconstructionPresentation = ResolvePathTracingReconstructionPresentation();
    pathTracingDiagnostics.svgfHistoryFrameCount = m_svgfHistoryFrameCount;
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
    if (m_ptRrLive)
    {
        pathTracingDiagnostics.rrLivePhase = m_ptRrLive->Status();
        pathTracingDiagnostics.rrLiveFailure = m_ptRrLive->Failure();
        pathTracingDiagnostics.rrRetainedFrameId = m_ptRrLive->FrameId();
        pathTracingDiagnostics.rrInputFrameId = m_ptRrLive->InputFrameId();
        pathTracingDiagnostics.rrCompletedCount = m_ptRrLive->CompletedCount();
        if (m_ptRrLive->Epoch() ==
            m_pathTracingReconstructionHistory.Epoch(Engine::PathTracingReconstructionBackend::Rr))
        {
            pathTracingDiagnostics.rrHistoryOutputCount = m_ptRrLive->HistoryOutputCount();
        }
        pathTracingDiagnostics.rrContinuousCount = m_ptRrLive->ContinuousCount();
        pathTracingDiagnostics.rrResetCount = m_ptRrLive->ResetCount();
        pathTracingDiagnostics.rrCancelledCount = m_ptRrLive->CancelledCount();
        pathTracingDiagnostics.rrInputRejectionCount = m_ptRrLive->InputRejectionCount();
        pathTracingDiagnostics.rrLastReset = m_ptRrLive->LastReset();
        pathTracingDiagnostics.rrChainedPacket = m_rrChainedSchedule;
        pathTracingDiagnostics.rrHistoryDirty = m_ptRrLive->HistoryDirty();
        pathTracingDiagnostics.rrFinalFence = m_ptRrLive->FinalFence();
        pathTracingDiagnostics.rrOutputRejected = m_ptRrLive->OutputRejectionCount();
        pathTracingDiagnostics.rrSdkFailures = m_ptRrLive->SdkFailureCount();
        pathTracingDiagnostics.rrProductionSerial = m_ptRrLive->ProductionSerial();
        pathTracingDiagnostics.rrWritingSlot = m_ptRrLive->WritingSlot();
        pathTracingDiagnostics.rrPublishedSlot = m_ptRrLive->PublishedSlot();
        pathTracingDiagnostics.rrRetainedAgeMs = m_ptRrLive->RetainedAgeMs();
        const auto& latency = m_ptRrLive->LastPacketLatency();
        pathTracingDiagnostics.rrLatencyFrameId = latency.frameId;
        pathTracingDiagnostics.rrInputPolls = latency.inputPolls;
        pathTracingDiagnostics.rrOutputPolls = latency.outputPolls;
        pathTracingDiagnostics.rrInputWaitMs = latency.inputWaitMs;
        pathTracingDiagnostics.rrAdmittedWaitMs = latency.admittedWaitMs;
        pathTracingDiagnostics.rrEvaluateCpuMs = latency.evaluateCpuMs;
        pathTracingDiagnostics.rrOutputWaitMs = latency.outputWaitMs;
        pathTracingDiagnostics.rrPacketMs = latency.totalMs;
        pathTracingDiagnostics.rrRetainedOutputVerified =
            m_ptRrLive->OutputReady() && m_ptRrLive->Epoch() == m_pathTracingReconstructionHistory.Epoch(
                                                                    Engine::PathTracingReconstructionBackend::Rr);
    }
#endif
    pathTracingDiagnostics.nrdPresentationStatus = ResolvePathTracingNrdPresentation();
    pathTracingDiagnostics.completedReconstructionPlan = m_completedReconstructionPlan;
    return {static_cast<int>(m_currentFrameIndex),
            m_cpuFrameTime,
            m_renderWidth,
            m_renderHeight,
            ResolvedSceneViewport().width,
            ResolvedSceneViewport().height,
            m_rayTracingSupport.IsSupported(),
            m_rayTracingSupport.TierName(),
            static_cast<int>(m_rayTracingSupport.Tier()),
            m_rayTracingSupport.Tier() >= D3D12_RAYTRACING_TIER_1_1,
            m_pathTracingPipeline != nullptr && m_importedVolumeStatus.empty(),
            !m_importedVolumeStatus.empty() ? m_importedVolumeStatus.c_str() :
            m_rayTracingSupport.Tier() >= D3D12_RAYTRACING_TIER_1_1 ?
                "Progressive metallic-roughness path tracing" :
                "Requires DXR 1.1",
            m_pathTracingRuntimeState,
            pathTracingDiagnostics,
            m_temporalUpscalerSupport.IsAvailable(),
            m_temporalUpscalerSupport.BackendName(),
            m_temporalUpscalerSupport.StatusText(),
            m_temporalUpscalerOutputAvailable,
            m_temporalUpscalerLastEvaluateResult,
            Engine::QueryStreamlineDlssDiagnostics(
                {ResolvedSceneViewport().width,
                 ResolvedSceneViewport().height,
                 m_temporalUpscalerSettings.qualityMode,
                 m_temporalUpscalerSettings.preset}),
            m_rayReconstructionSupport.IsAvailable(),
            m_rayReconstructionSupport.BackendName(),
            m_rayReconstructionSupport.StatusText(),
            Engine::QueryStreamlineRayReconstructionDiagnostics(),
            m_temporalJitterSampleIndex,
            m_temporalJitterHalton,
            m_jitterOffsetPixels,
            m_completedGpuWorkMeterCheckPoints,
            m_renderGraphDocumentCpuMs};
}

void RtPbrSurveyEngine::SetUpdateHandler(UpdateHandler handler)
{
    m_updateHandler = std::move(handler);
}

void RtPbrSurveyEngine::SetLightingParams(const LightingParams& params)
{
    LightingParams validated = params;
    RtPbrSurvey::ValidateDirectLights(validated.lights);
    if (!std::isfinite(validated.emissiveMultiplier) || validated.emissiveMultiplier < 0.0f)
    {
        validated.emissiveMultiplier = 1.0f;
    }
    for (LightingParams::EmissiveOverride& emissiveOverride : validated.emissiveOverrides)
    {
        // Invalid override values fail safe to no emission.
        for (float& channel : emissiveOverride.emissiveFactor)
        {
            if (!std::isfinite(channel) || channel < 0.0f)
            {
                channel = 0.0f;
            }
        }
        if (!std::isfinite(emissiveOverride.emissiveScale) || emissiveOverride.emissiveScale < 0.0f)
        {
            emissiveOverride.emissiveScale = 0.0f;
        }
    }
    const bool emissiveMultiplierChanged = m_lightingParams.emissiveMultiplier != validated.emissiveMultiplier;
    bool emissiveOverridesChanged =
        m_lightingParams.emissiveOverrides.size() != validated.emissiveOverrides.size();
    for (size_t index = 0; !emissiveOverridesChanged && index < validated.emissiveOverrides.size(); ++index)
    {
        const LightingParams::EmissiveOverride& current = m_lightingParams.emissiveOverrides[index];
        const LightingParams::EmissiveOverride& next = validated.emissiveOverrides[index];
        emissiveOverridesChanged = current.materialName != next.materialName ||
            current.emissiveTextureFromMaterial != next.emissiveTextureFromMaterial ||
            current.emissiveScale != next.emissiveScale || current.emissiveFactor[0] != next.emissiveFactor[0] ||
            current.emissiveFactor[1] != next.emissiveFactor[1] ||
            current.emissiveFactor[2] != next.emissiveFactor[2];
    }
    const bool emissiveSettingsChanged = emissiveMultiplierChanged || emissiveOverridesChanged;
    const bool reflectionHistoryChanged =
        emissiveSettingsChanged ||
        m_lightingParams.lights != validated.lights ||
        m_lightingParams.primaryShadowLightId != validated.primaryShadowLightId ||
        m_lightingParams.iblIntensity != params.iblIntensity ||
        m_lightingParams.directLightEnabled != params.directLightEnabled ||
        m_lightingParams.diffuseIblEnabled != params.diffuseIblEnabled ||
        m_lightingParams.specularIblEnabled != params.specularIblEnabled ||
        m_lightingParams.emissiveEnabled != params.emissiveEnabled;
    const bool pathTracingHistoryChanged =
        reflectionHistoryChanged || m_lightingParams.skyboxEnabled != params.skyboxEnabled;

    m_lightingParams = std::move(validated);
    if (emissiveSettingsChanged && m_materialBuffer.Resource() != nullptr)
    {
        WaitForGpu();
        ResolveEmissiveOverrides();
        m_materialBuffer.Update(m_materialData, m_lightingParams.emissiveMultiplier, m_resolvedEmissiveOverrides);
    }
    if (reflectionHistoryChanged)
    {
        InvalidateReflectionHistory();
    }
    if (pathTracingHistoryChanged)
    {
        InvalidatePathTracingHistory(PathTracingResetReason::Lighting);
    }
}

void RtPbrSurveyEngine::SetShadowSettings(const ShadowSettings& settings)
{
    const bool pathTracingHistoryChanged =
        m_shadowSettings.enabled != settings.enabled ||
        m_shadowSettings.normalBias != settings.normalBias ||
        m_shadowSettings.rayTMin != settings.rayTMin || m_shadowSettings.rayTMax != settings.rayTMax;
    m_shadowSettings = settings;
    if (pathTracingHistoryChanged)
    {
        InvalidatePathTracingHistory(PathTracingResetReason::Settings);
    }
}

void RtPbrSurveyEngine::SetTemporalUpscalerSettings(const Engine::TemporalUpscalerSettings& settings)
{
    const bool resizeRequired =
        m_temporalUpscalerSettings.enabled != settings.enabled ||
        m_temporalUpscalerSettings.backend != settings.backend ||
        m_temporalUpscalerSettings.qualityMode != settings.qualityMode ||
        m_temporalUpscalerSettings.ClampedRenderScale() != settings.ClampedRenderScale();
    const bool historyResetRequired = resizeRequired ||
        m_temporalUpscalerSettings.preset != settings.preset ||
        m_temporalUpscalerSettings.ClampedJitterScale() != settings.ClampedJitterScale() ||
        m_temporalUpscalerSettings.motionVectorScale != settings.motionVectorScale ||
        m_temporalUpscalerSettings.motionVectorValueOffset != settings.motionVectorValueOffset;

    m_temporalUpscalerSettings = settings;
    m_temporalUpscalerHistoryReset = m_temporalUpscalerHistoryReset || historyResetRequired;
    if (historyResetRequired)
    {
        m_temporalFrameIndex = 0;
    }
    if (resizeRequired && m_width > 0 && m_height > 0)
    {
        const UINT resizeWidth = m_pendingResize ? m_pendingResizeWidth : m_width;
        const UINT resizeHeight = m_pendingResize ? m_pendingResizeHeight : m_height;
        RequestResize(resizeWidth, resizeHeight);
    }
}

void RtPbrSurveyEngine::SetRayReconstructionSettings(const Engine::RayReconstructionSettings& settings)
{
    const auto previousQuality = RequestedPtRrRenderQuality();
    if (m_rayReconstructionSettings.enabled != settings.enabled ||
        m_rayReconstructionSettings.experimentalNativeEvaluationEnabled !=
            settings.experimentalNativeEvaluationEnabled)
    {
        RtPbrSurvey::g_rrCrashLog.Record("rr.settings", settings.enabled,
                                        settings.experimentalNativeEvaluationEnabled);
        InvalidateReflectionHistory();
        if (m_renderingPath == RenderingPath::PathTracing)
            InvalidatePathTracingHistory(PathTracingResetReason::Settings);
    }
    m_rayReconstructionSettings = settings;
    RequestResizeForPtRrQualityChange(previousQuality);
}

void RtPbrSurveyEngine::SetPathTracingSettings(const PathTracingSettings& settings)
{
    const auto previousQuality = RequestedPtRrRenderQuality();
    PathTracingSettings validated = settings;
    const bool reconstructionChanged =
        Engine::EffectivePathTracingBackend(m_pathTracingSettings.reconstructionBackend,
                                            m_pathTracingSettings.nrdPreview) !=
            Engine::EffectivePathTracingBackend(validated.reconstructionBackend, validated.nrdPreview) ||
        m_pathTracingSettings.reconstructionDiagnostics != validated.reconstructionDiagnostics ||
        m_pathTracingSettings.rrQualityMode != validated.rrQualityMode ||
        m_pathTracingSettings.rrContinuous != validated.rrContinuous ||
        m_pathTracingSettings.rrThinExperiment != validated.rrThinExperiment ||
        m_pathTracingSettings.rrSmoothVolumeExperiment != validated.rrSmoothVolumeExperiment ||
        m_pathTracingSettings.rrRoughVolumeExperiment != validated.rrRoughVolumeExperiment ||
        m_pathTracingSettings.rrTransmissionMotionExperiment != validated.rrTransmissionMotionExperiment ||
        m_pathTracingSettings.rrPlanarReflectionPsr != validated.rrPlanarReflectionPsr ||
        m_pathTracingSettings.rrGlassGuideMode != validated.rrGlassGuideMode;
    validated.environmentSamplingMode = (std::min)(validated.environmentSamplingMode, 7u);
    validated.emissiveSamplingMode = (std::min)(validated.emissiveSamplingMode, 2u);
    validated.samplesPerFrame = (std::clamp)(validated.samplesPerFrame, 1u, 16u);
    validated.maxBounces = (std::clamp)(validated.maxBounces, 1u, 16u);
    validated.svgfHistoryCap = (std::clamp)(validated.svgfHistoryCap, 1u, 256u);
    validated.svgfIterations = (std::clamp)(validated.svgfIterations, 1u, 5u);
    validated.svgfSigmaLuminance = std::isfinite(validated.svgfSigmaLuminance)
        ? (std::clamp)(validated.svgfSigmaLuminance, 0.1f, 64.0f) : 4.0f;
    validated.primaryGlassMaxBounces = (std::clamp)(validated.primaryGlassMaxBounces, 1u, 16u);
    validated.throughputThreshold = std::isfinite(validated.throughputThreshold)
        ? (std::clamp)(validated.throughputThreshold, 0.0f, 1.0f) : 0.0f;
    const bool changed =
        m_pathTracingSettings.throughputThreshold != validated.throughputThreshold ||
        m_pathTracingSettings.accumulate != validated.accumulate ||
        m_pathTracingSettings.pixelCenterPrimary != validated.pixelCenterPrimary ||
        m_pathTracingSettings.denoiserDistanceDiagnostics != validated.denoiserDistanceDiagnostics ||
        m_pathTracingSettings.maxBounces != validated.maxBounces ||
        m_pathTracingSettings.primaryGlassBounceOverride != validated.primaryGlassBounceOverride ||
        (validated.primaryGlassBounceOverride &&
            m_pathTracingSettings.primaryGlassMaxBounces != validated.primaryGlassMaxBounces) ||
        m_pathTracingSettings.randomSeed != validated.randomSeed ||
        m_pathTracingSettings.directLightingEnabled != validated.directLightingEnabled ||
        m_pathTracingSettings.environmentEnabled != validated.environmentEnabled ||
        m_pathTracingSettings.environmentSamplingMode != validated.environmentSamplingMode ||
        m_pathTracingSettings.emissiveSamplingMode != validated.emissiveSamplingMode ||
        m_pathTracingSettings.emissiveEnabled != validated.emissiveEnabled ||
        m_pathTracingSettings.russianRouletteEnabled != validated.russianRouletteEnabled ||
        m_pathTracingSettings.russianRouletteRtxgi != validated.russianRouletteRtxgi ||
        m_pathTracingSettings.russianRouletteLuminanceEarly != validated.russianRouletteLuminanceEarly ||
        m_pathTracingSettings.debugOutput != validated.debugOutput;

    if (m_pathTracingSettings.samplesPerFrame != validated.samplesPerFrame)
    {
        m_pathTracingReconstructionHistory.Invalidate();
#ifdef RTPBRSURVEY_NRD_SDK_DIAGNOSTICS
        m_nrdComposedOutputValid = false;
        m_nrdFrameIndex = 0;
#endif
    }
    if (m_pathTracingSettings.reconstructionBackend != validated.reconstructionBackend)
    {
        RtPbrSurvey::g_rrCrashLog.Record("pt.reconstruction",
                                        static_cast<uint64_t>(m_pathTracingSettings.reconstructionBackend),
                                        static_cast<uint64_t>(validated.reconstructionBackend));
    }
    m_pathTracingSettings = validated;
    RequestResizeForPtRrQualityChange(previousQuality);
    if (changed || reconstructionChanged)
    {
        InvalidatePathTracingHistory(PathTracingResetReason::Settings);
    }
}

void RtPbrSurveyEngine::ResetPathTracingAccumulation()
{
    InvalidatePathTracingHistory(PathTracingResetReason::Manual);
}

void RtPbrSurveyEngine::SetPathTracingAccumulationPaused(bool paused)
{
    m_pathTracingRuntimeState.accumulationPaused = paused;
    m_pathTracingRuntimeState.stepPending = false;
}

void RtPbrSurveyEngine::StepPathTracingFrame()
{
    if (m_pathTracingRuntimeState.accumulationPaused)
    {
        m_pathTracingRuntimeState.stepPending = true;
    }
}

bool RtPbrSurveyEngine::ShouldAdvancePathTracingFrame() const
{
    return m_pathTracingFrameAdvance &&
           (!m_pathTracingRuntimeState.accumulationPaused || m_pathTracingRuntimeState.stepPending);
}

bool RtPbrSurveyEngine::ShouldRunTemporalUpscaler() const
{
    return m_renderingPath == RenderingPath::Deferred &&
        m_debugViewSettings.renderViewMode == RenderViewMode::LightPass &&
        m_temporalUpscalerSettings.enabled && m_temporalUpscalerSupport.IsAvailable();
}

bool RtPbrSurveyEngine::ShouldRunRayReconstruction() const
{
    return m_renderingPath == RenderingPath::Deferred && m_rayReconstructionSettings.enabled &&
        m_rayReconstructionSettings.backend == Engine::RayReconstructionBackend::Streamline &&
        m_rayReconstructionSupport.IsAvailable();
}

Engine::NrdRelaxPresentationStatus RtPbrSurveyEngine::ResolvePathTracingNrdPresentation() const
{
    const bool nrdRequested = MakePathTracingReconstructionPlan().backend == Engine::PathTracingReconstructionBackend::Nrd;
    if (nrdRequested && m_sceneHasVolumeTransmission)
    {
        return Engine::NrdRelaxPresentationStatus::UnsupportedVolume;
    }
    const auto presentation = ResolvePathTracingReconstructionPresentation();
    return presentation.requested == Engine::PathTracingReconstructionBackend::Nrd
               ? Engine::NrdRelaxPresentationFromCommon(presentation.status)
               : Engine::NrdRelaxPresentationStatus::Native;
}

Engine::PathTracingReconstructionPresentation RtPbrSurveyEngine::ResolvePathTracingReconstructionPresentation() const
{
    const auto backend = MakePathTracingReconstructionPlan().backend;
    if (backend == Engine::PathTracingReconstructionBackend::Rr)
    {
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
        const bool available =
            IsPtRrNativeRequested() && m_rayReconstructionSupport.IsAvailable() && m_ptRrLive != nullptr;
        const bool compatible = SupportsPtRrSurfaces() && m_pathTracingSettings.samplesPerFrame >= 1 && m_pathTracingSettings.samplesPerFrame <= 16 &&
                                (m_pathTracingSettings.pixelCenterPrimary || IsPtRrFrameJitterEnabled()) &&
                                m_pathTracingSettings.debugOutput == PathTracingDebugOutput::Radiance &&
                                m_ptRrLive != nullptr && (m_ptRrLive->Failure().empty() ||
                                    (m_rrChainedSchedule && m_ptRrLive->OutputReady()));
        return Engine::ResolvePathTracingReconstructionPresentation(
            backend,
            true,
            available,
            compatible,
            m_ptRrLive != nullptr &&
                m_ptRrLive->Epoch() ==
                    m_pathTracingReconstructionHistory.Epoch(Engine::PathTracingReconstructionBackend::Rr) &&
                m_ptRrLive->OutputReady());
#else
        return Engine::ResolvePathTracingReconstructionPresentation(backend, false, false, false, false);
#endif
    }
    if (backend == Engine::PathTracingReconstructionBackend::Svgf)
    {
        // Built-in backend: always built, no SDK or surface restrictions.
        const bool compatible = m_renderingPath == RenderingPath::PathTracing && m_sceneResourcesAvailable &&
                                m_pathTracingSettings.debugOutput == PathTracingDebugOutput::Radiance;
        return Engine::ResolvePathTracingReconstructionPresentation(backend, true, true, compatible,
                                                                    m_svgfOutputValid);
    }
    const bool compatible = m_renderingPath == RenderingPath::PathTracing && m_sceneResourcesAvailable &&
                            SupportsPathTracingReconstructionSurfaces() &&
                            m_pathTracingSettings.debugOutput == PathTracingDebugOutput::Radiance &&
                            m_pathTracingSettings.denoiserDistanceDiagnostics &&
                            Engine::QueryNrdRelaxSamplingReadiness(m_pathTracingSettings.samplesPerFrame,
                                                                   m_pathTracingSettings.pixelCenterPrimary)
                                .ready;
#ifdef RTPBRSURVEY_NRD_SDK_DIAGNOSTICS
    const bool backendReady = m_nrdFailureReason.empty() && m_nrdGpu != nullptr && m_nrdConversionPipeline != nullptr &&
                              m_nrdReconstructionPipeline != nullptr && m_nrdAdmissionPipeline != nullptr &&
                              m_nrdCompositionPipeline != nullptr &&
                              m_pathTracingGuideTextureSrvs[PathTracingGuideNrdSceneColor].IsValid();
    return Engine::ResolvePathTracingReconstructionPresentation(
        backend, true, backendReady, compatible && m_pathTracingReferenceComponent == 0, m_nrdComposedOutputValid);
#else
    return Engine::ResolvePathTracingReconstructionPresentation(backend, false, false, compatible, false);
#endif
}

Engine::PathTracingReconstructionPlan RtPbrSurveyEngine::MakePathTracingReconstructionPlan() const
{
    if (m_renderingPath != RenderingPath::PathTracing)
        return {};
    bool inspectNrd = false, inspectRr = false;
    for (UINT index = 0; index < kMaxDebugTextureOutputCount; ++index)
    {
        if ((m_debugTexturePreviewActiveSlotMask & (1u << index)) == 0)
            continue;
        inspectNrd |= m_debugTexturePreviewSources[index].starts_with("PathTracing.Nrd");
        inspectRr |= m_debugTexturePreviewSources[index].starts_with("PathTracing.Rr");
    }
    auto plan = Engine::PlanPathTracingReconstruction(m_pathTracingSettings.reconstructionBackend,
                                                 m_pathTracingSettings.nrdPreview,
                                                 m_pathTracingSettings.reconstructionDiagnostics,
                                                 inspectNrd,
                                                 inspectRr);
    if (!SupportsPathTracingReconstructionSurfaces())
        plan.runNrd = false;
    if (!SupportsPtRrSurfaces())
        plan.runRrConversion = false;
    return plan;
}

D3D12_GPU_DESCRIPTOR_HANDLE RtPbrSurveyEngine::ResolveToneMapSceneColorSrv() const
{
    if (m_renderingPath == RenderingPath::PathTracing && m_pathTracingSceneColorSrv.IsValid())
    {
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
        if (ResolvePathTracingReconstructionPresentation().output == Engine::PathTracingReconstructionBackend::Rr)
            return m_pathTracingGuideTextureSrvs[PathTracingGuideRrOutput + m_ptRrLive->PublishedSlot()].gpu;
#endif
#ifdef RTPBRSURVEY_NRD_SDK_DIAGNOSTICS
        if (ResolvePathTracingReconstructionPresentation().output == Engine::PathTracingReconstructionBackend::Nrd)
        {
            return m_pathTracingGuideTextureSrvs[PathTracingGuideNrdSceneColor].gpu;
        }
#endif
        return m_pathTracingSceneColorSrv.gpu;
    }

    if (m_temporalUpscalerOutputAvailable)
    {
        return m_temporalUpscalerSceneColorSrv.gpu;
    }

    return m_lightPassColorSrv.gpu;
}

RtPbrSurveyEngine::PreToneMapCaptureSource RtPbrSurveyEngine::ResolvePreToneMapCaptureSource() const
{
    if (m_renderingPath != RenderingPath::PathTracing)
    {
        return {kLightPassRenderTargetResourceName, m_lightPassRenderTarget.Get(), false};
    }

#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
    if (ResolvePathTracingReconstructionPresentation().output == Engine::PathTracingReconstructionBackend::Rr &&
        m_ptRrLive != nullptr)
    {
        const UINT index = PathTracingGuideRrOutput + m_ptRrLive->PublishedSlot();
        return {kPathTracingGuideTextureResourceNames[index], m_pathTracingGuideTextures[index].Get(), false};
    }
#endif
#ifdef RTPBRSURVEY_NRD_SDK_DIAGNOSTICS
    if (ResolvePathTracingReconstructionPresentation().output == Engine::PathTracingReconstructionBackend::Nrd)
    {
        return {kPathTracingGuideTextureResourceNames[PathTracingGuideNrdSceneColor],
                m_pathTracingGuideTextures[PathTracingGuideNrdSceneColor].Get(),
                false};
    }
#endif

    if (ResolvePathTracingReconstructionPresentation().output == Engine::PathTracingReconstructionBackend::Svgf)
    {
        // SVGF writes its denoised result into SceneColor (the same surface
        // ResolveToneMapSceneColorSrv presents), already normalized.
        return {kPathTracingSceneColorResourceName, m_pathTracingSceneColor.Get(), false};
    }

    // Native PT presentation is the normalized accumulation image. Capture the
    // float32 accumulation directly instead of the half-float SceneColor copy
    // so ground-truth EXR files do not lose precision before encoding.
    return {kPathTracingAccumulationResourceName, m_pathTracingAccumulation.Get(), true};
}

D3D12_GPU_DESCRIPTOR_HANDLE RtPbrSurveyEngine::ResolveDebugTexturePreviewSourceSrv(UINT previewIndex) const
{
    if (previewIndex >= kMaxDebugTextureOutputCount)
    {
        return m_lightPassColorSrv.gpu;
    }

    const std::string& source = m_debugTexturePreviewSources[previewIndex];
    if (m_debugTexturePreviewBufferSources[previewIndex] &&
        m_debugTexturePreviewSourceDescriptorNames[previewIndex] == Desc::MaterialBufferRawSrv)
    {
        return m_materialBuffer.RawSrv().gpu;
    }
    if (source == kLightPassRenderTargetResourceName)
    {
        return m_lightPassColorSrv.gpu;
    }
    if (source == kDepthStencilResourceName)
    {
        return m_depthStencilSrv.gpu;
    }
    if (source == kTemporalUpscalerSceneColorResourceName && m_temporalUpscalerSceneColorSrv.Index != UINT_MAX)
    {
        return m_temporalUpscalerSceneColorSrv.gpu;
    }
    if (source == kPathTracingAccumulationResourceName && m_pathTracingAccumulationSrv.IsValid())
    {
        return m_pathTracingAccumulationSrv.gpu;
    }
    if (source == kPathTracingSceneColorResourceName && m_pathTracingSceneColorSrv.IsValid())
    {
        return m_pathTracingSceneColorSrv.gpu;
    }
    for (UINT i = 0; i < PathTracingGuideTextureCount; ++i)
    {
        if (source == kPathTracingGuideTextureResourceNames[i] && m_pathTracingGuideTextureSrvs[i].IsValid())
        {
            return m_pathTracingGuideTextureSrvs[i].gpu;
        }
    }
    if (source == kReflectionEvaluatedRadianceResourceName)
    {
        return m_reflectionEvaluatedRadianceSrv.gpu;
    }
    if (source == kReflectionSpecularAlbedoResourceName)
    {
        return m_reflectionSpecularAlbedoSrv.gpu;
    }
    if (source == kReflectionRoughnessResourceName)
    {
        return m_reflectionRoughnessSrv.gpu;
    }
    if (source == kReflectionSpecularHitDistanceResourceName)
    {
        return m_reflectionSpecularHitDistanceSrv.gpu;
    }
    for (UINT i = 0; i < 2; ++i)
    {
        if (source == kReflectionResolvedRadianceResourceNames[i])
        {
            return m_reflectionResolvedRadianceSrv[i].gpu;
        }
    }
    for (UINT i = 0; i < Engine::GBuffer::kCount; ++i)
    {
        if (source == kGBufferResourceNames[i])
        {
            return m_gbuffer.srvHandles[i].gpu;
        }
    }
    return m_lightPassColorSrv.gpu;
}

void RtPbrSurveyEngine::RegisterDebugResourceViews()
{
    const auto registerTexture = [this](const char* name,
                                        Engine::DebugTexturePreviewSemantic semantic,
                                        DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN)
    {
        m_debugResourceViewRegistry.Register(
            {name, Engine::DebugResourceViewKind::Texture, semantic, format});
    };

    registerTexture(kLightPassRenderTargetResourceName, Engine::DebugTexturePreviewSemantic::Color);
    registerTexture(kDepthStencilResourceName, Engine::DebugTexturePreviewSemantic::Depth, DXGI_FORMAT_R32_FLOAT);
    registerTexture(kTemporalUpscalerSceneColorResourceName, Engine::DebugTexturePreviewSemantic::Color);
    registerTexture(kPathTracingAccumulationResourceName,
                    Engine::DebugTexturePreviewSemantic::Color,
                    DXGI_FORMAT_R32G32B32A32_FLOAT);
    registerTexture(kPathTracingSceneColorResourceName,
                    Engine::DebugTexturePreviewSemantic::Color,
                    DXGI_FORMAT_R16G16B16A16_FLOAT);
    registerTexture(kPathTracingGuideTextureResourceNames[PathTracingGuideNormalRoughness],
                    Engine::DebugTexturePreviewSemantic::Normal,
                    DXGI_FORMAT_R16G16B16A16_FLOAT);
    registerTexture(kPathTracingGuideTextureResourceNames[PathTracingGuideViewZ],
                    Engine::DebugTexturePreviewSemantic::Scalar,
                    DXGI_FORMAT_R32_FLOAT);
    registerTexture(kPathTracingGuideTextureResourceNames[PathTracingGuideMotionVectors],
                    Engine::DebugTexturePreviewSemantic::MotionVector,
                    DXGI_FORMAT_R16G16_FLOAT);
    registerTexture(kPathTracingGuideTextureResourceNames[PathTracingGuideAlbedo],
                    Engine::DebugTexturePreviewSemantic::Color,
                    DXGI_FORMAT_R16G16B16A16_FLOAT);
    registerTexture(kPathTracingGuideTextureResourceNames[PathTracingGuideDiffuseRadianceHitT],
                    Engine::DebugTexturePreviewSemantic::Color,
                    DXGI_FORMAT_R16G16B16A16_FLOAT);
    registerTexture(kPathTracingGuideTextureResourceNames[PathTracingGuideSpecularRadianceHitT],
                    Engine::DebugTexturePreviewSemantic::Color,
                    DXGI_FORMAT_R16G16B16A16_FLOAT);
    registerTexture(kPathTracingGuideTextureResourceNames[PathTracingGuideCurrentFrameRadiance],
                    Engine::DebugTexturePreviewSemantic::Color,
                    DXGI_FORMAT_R32G32B32A32_FLOAT);
    registerTexture(kPathTracingGuideTextureResourceNames[PathTracingGuideMaterialF0Metallic],
                    Engine::DebugTexturePreviewSemantic::Color,
                    DXGI_FORMAT_R16G16B16A16_FLOAT);
    registerTexture(kPathTracingGuideTextureResourceNames[PathTracingGuideStableRadiance],
                    Engine::DebugTexturePreviewSemantic::Color,
                    DXGI_FORMAT_R32G32B32A32_FLOAT);
    registerTexture(kPathTracingGuideTextureResourceNames[PathTracingGuideBackgroundRadiance],
                    Engine::DebugTexturePreviewSemantic::Color,
                    DXGI_FORMAT_R32G32B32A32_FLOAT);
    registerTexture(kPathTracingGuideTextureResourceNames[PathTracingGuideSecondaryRayData],
                    Engine::DebugTexturePreviewSemantic::Scalar,
                    DXGI_FORMAT_R32G32B32A32_FLOAT);
    registerTexture(kPathTracingGuideTextureResourceNames[PathTracingGuidePhysicalDiffuse],
                    Engine::DebugTexturePreviewSemantic::Color, DXGI_FORMAT_R32G32B32A32_FLOAT);
    registerTexture(kPathTracingGuideTextureResourceNames[PathTracingGuidePhysicalSpecular],
                    Engine::DebugTexturePreviewSemantic::Color, DXGI_FORMAT_R32G32B32A32_FLOAT);
    registerTexture(kPathTracingGuideTextureResourceNames[PathTracingGuidePrimaryContinuation],
                    Engine::DebugTexturePreviewSemantic::Normal, DXGI_FORMAT_R32G32B32A32_FLOAT);
    registerTexture(kPathTracingGuideTextureResourceNames[PathTracingGuideSecondarySurfaceDistance],
                    Engine::DebugTexturePreviewSemantic::Scalar, DXGI_FORMAT_R32G32B32A32_FLOAT);
    registerTexture(kPathTracingGuideTextureResourceNames[PathTracingGuideDenoiserDiffuseDirection],
                    Engine::DebugTexturePreviewSemantic::Normal, DXGI_FORMAT_R32G32B32A32_FLOAT);
    registerTexture(kPathTracingGuideTextureResourceNames[PathTracingGuideDenoiserSpecularDirection],
                    Engine::DebugTexturePreviewSemantic::Normal, DXGI_FORMAT_R32G32B32A32_FLOAT);
    registerTexture(kPathTracingGuideTextureResourceNames[PathTracingGuideDenoiserDiffuseDistance],
                    Engine::DebugTexturePreviewSemantic::Scalar, DXGI_FORMAT_R32G32B32A32_FLOAT);
    registerTexture(kPathTracingGuideTextureResourceNames[PathTracingGuideDenoiserSpecularDistance],
                    Engine::DebugTexturePreviewSemantic::Scalar,
                    DXGI_FORMAT_R32G32B32A32_FLOAT);
    registerTexture(kPathTracingGuideTextureResourceNames[PathTracingGuideDenoiserPrimaryPosition],
                    Engine::DebugTexturePreviewSemantic::Color,
                    DXGI_FORMAT_R32G32B32A32_FLOAT);
#ifdef RTPBRSURVEY_NRD_CONVERSION_DIAGNOSTICS
    for (UINT index : {PathTracingGuideNrdDiffuseCandidate,
                       PathTracingGuideNrdSpecularCandidate,
                       PathTracingGuideNrdConversionDiagnostics,
                       PathTracingGuideNrdValidity})
    {
        registerTexture(kPathTracingGuideTextureResourceNames[index],
                        Engine::DebugTexturePreviewSemantic::Color,
                        DXGI_FORMAT_R32G32B32A32_FLOAT);
    }
    registerTexture(kPathTracingGuideTextureResourceNames[PathTracingGuideNrdNormalRoughness],
                    Engine::DebugTexturePreviewSemantic::Normal, DXGI_FORMAT_R32G32B32A32_FLOAT);
    registerTexture(kPathTracingGuideTextureResourceNames[PathTracingGuideNrdViewZ],
                    Engine::DebugTexturePreviewSemantic::Scalar, DXGI_FORMAT_R32G32B32A32_FLOAT);
#ifdef RTPBRSURVEY_NRD_RECONSTRUCTION_DIAGNOSTICS
    registerTexture(kPathTracingGuideTextureResourceNames[PathTracingGuideNrdTiles],
                    Engine::DebugTexturePreviewSemantic::Scalar,
                    DXGI_FORMAT_R32_FLOAT);
    for (UINT index : {PathTracingGuideNrdReconstructedSpecular,
                       PathTracingGuideNrdReconstructedDiffuse,
                       PathTracingGuideNrdInputDiffuse,
                       PathTracingGuideNrdInputSpecular,
                       PathTracingGuideNrdInputAdmission,
#ifdef RTPBRSURVEY_NRD_SDK_DIAGNOSTICS
                       PathTracingGuideNrdOutputDiffuse,
                       PathTracingGuideNrdOutputSpecular,
                       PathTracingGuideNrdDiffuseFactor,
                       PathTracingGuideNrdSpecularFactor,
                       PathTracingGuideNrdSceneColor,
                       PathTracingGuideNrdCompositionDiagnostics,
#endif
         })
    {
        registerTexture(kPathTracingGuideTextureResourceNames[index],
                        Engine::DebugTexturePreviewSemantic::Color,
                        DXGI_FORMAT_R32G32B32A32_FLOAT);
    }
    registerTexture(kPathTracingGuideTextureResourceNames[PathTracingGuideNrdInputViewZ],
                    Engine::DebugTexturePreviewSemantic::Scalar,
                    DXGI_FORMAT_R32G32B32A32_FLOAT);
#endif
#endif
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
    for (UINT index = PathTracingGuideRrColor; index <= PathTracingGuideRrStatus; ++index)
    {
        const DXGI_FORMAT format = index <= PathTracingGuideRrNormal ? DXGI_FORMAT_R32G32B32A32_FLOAT :
            index == PathTracingGuideRrMotion ? DXGI_FORMAT_R32G32_FLOAT : DXGI_FORMAT_R32_FLOAT;
        const auto semantic = index == PathTracingGuideRrNormal ? Engine::DebugTexturePreviewSemantic::Normal :
            index == PathTracingGuideRrMotion ? Engine::DebugTexturePreviewSemantic::MotionVector :
            index <= PathTracingGuideRrSpecularAlbedo ? Engine::DebugTexturePreviewSemantic::Color :
                                                      Engine::DebugTexturePreviewSemantic::Scalar;
        registerTexture(kPathTracingGuideTextureResourceNames[index], semantic, format);
    }
#endif
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
    registerTexture(kPathTracingGuideTextureResourceNames[PathTracingGuideRrOutput],
                    Engine::DebugTexturePreviewSemantic::Color,
                    DXGI_FORMAT_R32G32B32A32_FLOAT);
    registerTexture(kPathTracingGuideTextureResourceNames[PathTracingGuideRrOutputAlternate],
                    Engine::DebugTexturePreviewSemantic::Color,
                    DXGI_FORMAT_R32G32B32A32_FLOAT);
#endif
    registerTexture(kReflectionEvaluatedRadianceResourceName, Engine::DebugTexturePreviewSemantic::Color);
    registerTexture(kReflectionSpecularAlbedoResourceName, Engine::DebugTexturePreviewSemantic::Color);
    registerTexture(kReflectionRoughnessResourceName, Engine::DebugTexturePreviewSemantic::Scalar);
    registerTexture(kReflectionSpecularHitDistanceResourceName, Engine::DebugTexturePreviewSemantic::Scalar);
    for (UINT i = 0; i < 2; ++i)
    {
        registerTexture(kReflectionResolvedRadianceResourceNames[i], Engine::DebugTexturePreviewSemantic::Color);
    }

    registerTexture(kGBufferResourceNames[Engine::GBuffer::Albedo],
                    Engine::DebugTexturePreviewSemantic::Color,
                    m_gbuffer.formats[Engine::GBuffer::Albedo]);
    registerTexture(kGBufferResourceNames[Engine::GBuffer::Normal],
                    Engine::DebugTexturePreviewSemantic::Normal,
                    m_gbuffer.formats[Engine::GBuffer::Normal]);
    m_debugResourceViewRegistry.RegisterUnsupported(
        kGBufferResourceNames[Engine::GBuffer::Material],
        "Unsigned integer Material texture preview is not registered.");
    registerTexture(kGBufferResourceNames[Engine::GBuffer::MotionVector],
                    Engine::DebugTexturePreviewSemantic::MotionVector,
                    m_gbuffer.formats[Engine::GBuffer::MotionVector]);
    registerTexture(kGBufferResourceNames[Engine::GBuffer::PBRParams],
                    Engine::DebugTexturePreviewSemantic::Color,
                    m_gbuffer.formats[Engine::GBuffer::PBRParams]);
    registerTexture(kGBufferResourceNames[Engine::GBuffer::Emissive],
                    Engine::DebugTexturePreviewSemantic::Color,
                    m_gbuffer.formats[Engine::GBuffer::Emissive]);
    m_debugResourceViewRegistry.RegisterUnsupported(
        kGBufferResourceNames[Engine::GBuffer::ObjectId],
        "Unsigned integer Object ID texture preview is not registered.");
    Engine::DebugResourceViewDescriptor materialBufferDescriptor;
    materialBufferDescriptor.resourceName = kMaterialBufferResourceName;
    materialBufferDescriptor.viewKind = Engine::DebugResourceViewKind::StructuredBuffer;
    materialBufferDescriptor.semantic = Engine::DebugTexturePreviewSemantic::Color;
    materialBufferDescriptor.elementCount = Engine::kMaterialCount;
    materialBufferDescriptor.elementStride = sizeof(Engine::Material);
    materialBufferDescriptor.imageLayout = {16,
                                            16,
                                            16,
                                            static_cast<uint32_t>(offsetof(Engine::Material, roughnessFactor)),
                                            4,
                                            Engine::DebugBufferComponentType::Float32};
    materialBufferDescriptor.sourceDescriptorName = Desc::MaterialBufferRawSrv;
    m_debugResourceViewRegistry.Register(std::move(materialBufferDescriptor));
    m_debugResourceViewRegistry.RegisterUnsupported(
        kBackBufferResourceName, "BackBuffer does not expose a registered Preview SRV.");
    for (const char* name : kDebugTexturePreviewResourceNames)
    {
        m_debugResourceViewRegistry.RegisterUnsupported(
            name, "Preview output resources cannot be opened as Preview inputs.");
    }
}

void RtPbrSurveyEngine::SetHybridReflectionSettings(const HybridReflectionSettings& settings)
{
    const bool reflectionHistoryChanged =
        m_hybridReflectionSettings.enabled != settings.enabled ||
        m_hybridReflectionSettings.materialGateEnabled != settings.materialGateEnabled ||
        m_hybridReflectionSettings.maxRoughness != settings.maxRoughness ||
        m_hybridReflectionSettings.minMetallic != settings.minMetallic ||
        m_hybridReflectionSettings.hitNormalSource != settings.hitNormalSource ||
        m_hybridReflectionSettings.contributionEnabled != settings.contributionEnabled ||
        m_hybridReflectionSettings.stochasticSamplingEnabled != settings.stochasticSamplingEnabled ||
        m_hybridReflectionSettings.temporalHistoryWeight != settings.temporalHistoryWeight ||
        m_hybridReflectionSettings.temporalNoiseStrength != settings.temporalNoiseStrength ||
        m_hybridReflectionSettings.rejectedPixelNeighborhoodEnabled != settings.rejectedPixelNeighborhoodEnabled ||
        m_hybridReflectionSettings.varianceGuidedTemporalEnabled != settings.varianceGuidedTemporalEnabled;

    m_hybridReflectionSettings = settings;
    if (reflectionHistoryChanged)
    {
        InvalidateReflectionHistory();
    }
}

void RtPbrSurveyEngine::ResetHybridReflectionHistoryForDiagnostics()
{
    InvalidateReflectionHistory();
}

void RtPbrSurveyEngine::SetMaterialParams(UINT materialIndex, const MaterialParams& params)
{
    if (materialIndex >= m_materialData.size())
    {
        return;
    }

    Engine::Material& material = m_materialData[materialIndex];
    const bool updateVolume = params.updateVolume && (material.flags & Engine::kMaterialFlagVolumeTransmission) != 0;
    if (updateVolume)
    {
        if (!std::isfinite(params.transmissionIor) || params.transmissionIor < 1.0f || params.transmissionIor > 4.0f ||
            std::isnan(params.volumeAbsorption.attenuationDistance) || params.volumeAbsorption.attenuationDistance <= 0.0f)
        {
            return;
        }
        for (float color : params.volumeAbsorption.attenuationColor)
        {
            if (!std::isfinite(color) || color < 0.0f || color > 1.0f)
            {
                return;
            }
        }
    }
    const bool volumeChanged = updateVolume &&
        (material.transmissionIor != params.transmissionIor ||
         material.volumeAbsorption.attenuationDistance != params.volumeAbsorption.attenuationDistance ||
         material.volumeAbsorption.attenuationColor[0] != params.volumeAbsorption.attenuationColor[0] ||
         material.volumeAbsorption.attenuationColor[1] != params.volumeAbsorption.attenuationColor[1] ||
         material.volumeAbsorption.attenuationColor[2] != params.volumeAbsorption.attenuationColor[2]);
    const float emissiveScale = (material.flags & Engine::kMaterialFlagUnlit) != 0 ? 0.0f : params.emissiveScale;
    const bool reflectionHistoryChanged = volumeChanged ||
        material.roughnessFactor != params.roughnessFactor ||
        material.metallicFactor != params.metallicFactor ||
        material.emissiveScale != emissiveScale;
    const bool pathTracingHistoryChanged = reflectionHistoryChanged ||
        material.ambientOcclusionFactor != params.ambientOcclusionFactor;
    material.roughnessFactor = params.roughnessFactor;
    material.metallicFactor = params.metallicFactor;
    material.ambientOcclusionFactor = params.ambientOcclusionFactor;
    material.emissiveScale = emissiveScale;
    if (updateVolume)
    {
        material.transmissionIor = params.transmissionIor;
        material.volumeAbsorption = params.volumeAbsorption;
    }
    m_materialBuffer.Update(m_materialData, m_lightingParams.emissiveMultiplier, m_resolvedEmissiveOverrides);
    if (reflectionHistoryChanged)
    {
        InvalidateReflectionHistory();
    }
    if (pathTracingHistoryChanged)
    {
        InvalidatePathTracingHistory(PathTracingResetReason::Material);
    }
}

bool RtPbrSurveyEngine::IsRoughEnvironmentOcclusionActive() const
{
    return m_renderingPath == RenderingPath::Deferred && m_rayTracingSupport.IsSupported() &&
        m_accelerationStructures.tlasSrv.IsValid() && m_hybridReflectionSettings.enabled &&
        m_hybridReflectionSettings.roughEnvironmentOcclusionEnabled && m_lightingParams.specularIblEnabled &&
        m_lightingParams.iblIntensity > 0 &&
        (!m_sceneHasAlphaMask || m_hybridReflectionSettings.roughEnvironmentOcclusionForceMask) && !m_sceneHasThinTransmission &&
        !m_sceneHasVolumeTransmission;
}

bool RtPbrSurveyEngine::IsForcedMirrorEnvironmentOcclusionActive() const
{
    return m_sceneHasAlphaMask && m_hybridReflectionSettings.mirrorEnvironmentOcclusionEnabled &&
        IsRoughEnvironmentOcclusionActive();
}

auto RtPbrSurveyEngine::MakeLightingConstants() const -> LightingConstants
{
    LightingConstants result = {
        RtPbrSurvey::ShadowLightDirection(m_lightingParams.lights, m_lightingParams.primaryShadowLightId),
        m_lightingParams.iblIntensity,
        {0.0f, 0.0f, 0.0f},
        0.0f,
        {m_backBufferClearColor[0], m_backBufferClearColor[1], m_backBufferClearColor[2], m_backBufferClearColor[3]},
        m_lightingParams.skyboxEnabled ? 1.0f : 0.0f,
        m_lightingParams.skyboxPreview ? 1.0f : 0.0f,
        m_lightingParams.skyboxPreviewExposure,
        m_debugViewSettings.IsLightPassDebugView()
            ? static_cast<float>(static_cast<int>(m_debugViewSettings.renderViewMode) -
                                 static_cast<int>(RenderViewMode::ReflectionDirection) + 1)
            : 0.0f,
        m_lightingParams.directLightEnabled ? 1.0f : 0.0f,
        m_lightingParams.diffuseIblEnabled ? 1.0f : 0.0f,
        m_lightingParams.specularIblEnabled ? 1.0f : 0.0f,
        m_lightingParams.emissiveEnabled ? 1.0f : 0.0f,
        m_lightingParams.iblDebugMip,
        m_lightingParams.iblDebugExposure,
        m_rayTracingSupport.IsSupported() && !m_rasterBenchmarkMode ? 1.0f : 0.0f,
        m_shadowSettings.softShadowEnabled ? 1.0f : 0.0f,
        (m_rayTracingSupport.IsSupported() && m_hybridReflectionSettings.enabled &&
        m_hybridReflectionSettings.hitOverlayEnabled) ?
            1.0f :
            0.0f,
        m_hybridReflectionSettings.hitOverlayIntensity,
        static_cast<float>(m_hybridReflectionSettings.hitOverlayMode),
        (m_rayTracingSupport.IsSupported() && m_hybridReflectionSettings.enabled &&
         m_hybridReflectionSettings.contributionEnabled) ?
            1.0f :
            0.0f,
        m_hybridReflectionSettings.contributionIntensity,
        m_hybridReflectionSettings.contributionMaxDistance,
    };
    result.lightCount = static_cast<uint32_t>(m_lightingParams.lights.size());
    result.reflectionRayNormalBias = m_shadowSettings.normalBias;
    result.reflectionLightSamplingEnabled = m_hybridReflectionSettings.stochasticSamplingEnabled ? 1u : 0u;
    result.reflectionLightSamplingFrame = m_reflectionSamplingFrameIndex;
    result.roughEnvironmentOcclusionEnabled = IsRoughEnvironmentOcclusionActive() ? 1u : 0u;
    result.roughEnvironmentIntegrateRgb = m_hybridReflectionSettings.roughEnvironmentIntegrateRgb ? 1u : 0u;
    result.roughEnvironmentSpatialFilter = m_hybridReflectionSettings.roughEnvironmentSpatialFilter ? 1u : 0u;
    result.mirrorEnvironmentOcclusionEnabled =
        IsForcedMirrorEnvironmentOcclusionActive() ? 2u :
        (m_renderingPath == RenderingPath::Deferred && m_rayTracingSupport.IsSupported() &&
        m_hybridReflectionSettings.enabled && m_hybridReflectionSettings.mirrorEnvironmentOcclusionEnabled &&
        !m_hybridReflectionSettings.stochasticSamplingEnabled && !m_sceneHasAlphaMask &&
        !m_sceneHasThinTransmission && !m_sceneHasVolumeTransmission ? 1u : 0u);
    for (uint32_t i = 0; i < result.lightCount; ++i)
    {
        const RtPbrSurvey::DirectLight& light = m_lightingParams.lights[i];
        result.lights[i] = RtPbrSurvey::MakeLightGpuData(light);
        if (light.id == m_lightingParams.primaryShadowLightId && light.enabled &&
            light.type == RtPbrSurvey::LightType::Directional)
        {
            result.primaryShadowLightIndex = i;
        }
    }
    return result;
}

void RtPbrSurveyEngine::SetRenderingPath(RenderingPath renderingPath)
{
    if (m_renderingPath != renderingPath)
    {
        InvalidateReflectionHistory();
        InvalidatePathTracingHistory(PathTracingResetReason::RenderingPath);
        if (m_width > 0 && m_height > 0)
        {
            const UINT resizeWidth = m_pendingResize ? m_pendingResizeWidth : m_width;
            const UINT resizeHeight = m_pendingResize ? m_pendingResizeHeight : m_height;
            RequestResize(resizeWidth, resizeHeight);
        }
    }
    m_renderingPath = renderingPath;
}

void RtPbrSurveyEngine::SetLightingPassDebugGradient(bool enabled)
{
    m_lightingPassDebugGradientEnabled = enabled;
}

const char* RtPbrSurveyEngine::GetDiffuseEnvironmentVisibilityStatus() const
{
    if (m_renderingPath != RenderingPath::Deferred)
    {
        return "Requires Deferred rendering";
    }
    if (!m_rayTracingSupport.IsSupported())
    {
        return "Requires RayQuery support";
    }
    if (!m_accelerationStructures.tlasSrv.IsValid())
    {
        return "No scene TLAS";
    }
    if (m_sceneHasThinTransmission || m_sceneHasVolumeTransmission)
    {
        return "Opaque-only diagnostic: transmission/volume unsupported";
    }
    if (m_sceneHasAlphaMask)
    {
        return m_diffuseEnvironmentVisibilitySettings.forceMaskedGeometry ?
            "Ready (forced MASK: transparent areas are treated as opaque)" :
            "Opaque-only diagnostic: MASK unsupported";
    }
    return "Ready";
}

bool RtPbrSurveyEngine::IsDiffuseEnvironmentVisibilityActive() const
{
    return m_diffuseEnvironmentVisibilitySettings.enabled &&
        m_diffuseEnvironmentVisibilitySettings.strength > 0 && m_lightingParams.diffuseIblEnabled &&
        m_lightingParams.iblIntensity > 0 && std::strncmp(GetDiffuseEnvironmentVisibilityStatus(), "Ready", 5) == 0;
}

void RtPbrSurveyEngine::SetDiffuseEnvironmentVisibilitySettings(
    const RtPbrSurvey::DiffuseEnvironmentVisibilitySettings& settings)
{
    if (!settings.IsValid())
    {
        throw std::invalid_argument("Invalid diffuse environment visibility settings");
    }
    m_diffuseEnvironmentVisibilitySettings = settings;
}

void RtPbrSurveyEngine::SetBackBufferClearColor(const std::array<float, 4>& color)
{
    const bool pathTracingHistoryChanged = m_backBufferClearColor != color;
    m_backBufferClearColor = color;
    if (pathTracingHistoryChanged)
    {
        InvalidatePathTracingHistory(PathTracingResetReason::Lighting);
    }
}

void RtPbrSurveyEngine::SetScene(const Scene& scene)
{
    bool preserveNrdCameraHistory = false;
#ifdef RTPBRSURVEY_NRD_SDK_DIAGNOSTICS
    preserveNrdCameraHistory =
        m_nrdContinuousCameraHistory && Engine::NrdCameraProjectionMatches(m_scene.camera, scene.camera);
#endif
    const bool cameraChanged = !CameraStatesEqual(m_scene.camera, scene.camera);
    const bool sceneChanged = m_scene.mesh != scene.mesh || !SceneInstancesEqual(m_scene.instances, scene.instances);
    const bool preserveRrCameraHistory = CanPreservePtRrCameraHistory(scene.camera);
    bool preserveRrObjectHistory = preserveRrCameraHistory && m_scene.mesh == scene.mesh &&
        m_scene.instances.size() == scene.instances.size();
    for (size_t i = 0; preserveRrObjectHistory && i < scene.instances.size(); ++i)
    {
        preserveRrObjectHistory = m_scene.instances[i].meshId == scene.instances[i].meshId &&
            m_scene.instances[i].materialId == scene.instances[i].materialId &&
            Engine::HasRenderableTransform(m_scene.instances[i]) &&
            Engine::HasRenderableTransform(scene.instances[i]);
    }
    m_scene = scene;
    if (sceneChanged)
    {
        const auto guard = RtPbrSurvey::BuildImportedVolumeSceneGuard(m_scene, m_importedVolumeSceneError);
        m_importedVolumeBounds = guard ? std::make_shared<RtPbrSurvey::ConvexVolumeBounds>(*guard) : nullptr;
    }
    RefreshImportedVolumeCameraStatus();
    m_depthVisualizationSettings.Reset(m_scene.camera.nearZ, m_scene.camera.farZ);
    if (sceneChanged)
    {
        InvalidatePathTracingHistory(PathTracingResetReason::Scene, false, preserveRrObjectHistory);
    }
    else if (cameraChanged)
    {
        InvalidatePathTracingHistory(PathTracingResetReason::Camera, preserveNrdCameraHistory, preserveRrCameraHistory);
    }
}

void RtPbrSurveyEngine::SetCamera(const CameraState& camera)
{
    bool preserveNrdCameraHistory = false;
#ifdef RTPBRSURVEY_NRD_SDK_DIAGNOSTICS
    preserveNrdCameraHistory =
        m_nrdContinuousCameraHistory && Engine::NrdCameraProjectionMatches(m_scene.camera, camera);
#endif
    const bool cameraChanged = !CameraStatesEqual(m_scene.camera, camera);
    const bool preserveRrCameraHistory = CanPreservePtRrCameraHistory(camera);
    m_scene.camera = camera;
    RefreshImportedVolumeCameraStatus();
    if (cameraChanged)
    {
        InvalidatePathTracingHistory(PathTracingResetReason::Camera, preserveNrdCameraHistory, preserveRrCameraHistory);
    }
}

void RtPbrSurveyEngine::RefreshImportedVolumeCameraStatus()
{
    m_importedVolumeStatus = m_importedVolumeSceneError;
    if (m_importedVolumeStatus.empty() && m_importedVolumeBounds &&
        m_importedVolumeBounds->ClassifyPoint({m_scene.camera.pos.x, m_scene.camera.pos.y, m_scene.camera.pos.z}) !=
            RtPbrSurvey::VolumePointLocation::Outside)
    {
        m_importedVolumeStatus = "Imported volume: camera must be outside the solid and boundary band";
    }
}

#ifdef RTPBRSURVEY_NRD_SDK_DIAGNOSTICS
void RtPbrSurveyEngine::SetNrdContinuousCameraHistory(bool enabled)
{
    if (m_nrdContinuousCameraHistory != enabled)
    {
        m_nrdContinuousCameraHistory = enabled;
        m_pathTracingReconstructionHistory.RequestReset(Engine::PathTracingReconstructionBackend::Nrd);
        m_nrdFrameIndex = 0;
    }
}

void RtPbrSurveyEngine::SetNrdFailureInjectionForDiagnostics(bool initialization, UINT afterFrames)
{
    m_nrdInjectInitializationFailure = initialization;
    m_nrdInjectFailureAfterFrames = afterFrames;
}

void RtPbrSurveyEngine::SetNrdAntilagDisabledForDiagnostics(bool disabled)
{
    if (m_nrdGpu)
        throw std::logic_error("NRD antilag diagnostic must be set before backend initialization.");
    m_nrdAntilagDisabled = disabled;
}

void RtPbrSurveyEngine::SetNrdPrepassProfileForDiagnostics(const std::string& profile)
{
    if (m_nrdGpu)
        throw std::logic_error("NRD prepass profile must be set before backend initialization.");
    Engine::NrdPrepassSettings settings;
    if (profile == "specular-10")
        settings.specularRadius = 10.0f;
    else if (profile == "diffuse-5")
        settings.diffuseRadius = 5.0f;
    else if (profile != "control")
        throw std::invalid_argument("Unknown NRD prepass profile.");
    m_nrdPrepass = settings;
    m_nrdPrepassProfile = profile;
}

void RtPbrSurveyEngine::SetPathTracingReferenceComponentForDiagnostics(const std::string& component)
{
    if (m_width != 0 || m_height != 0)
        throw std::logic_error("Reference component must be selected before initialization.");
    UINT selected = 0;
    if (component == "diffuse")
        selected = 1;
    else if (component == "specular")
        selected = 2;
    else if (component == "stable")
        selected = 3;
    else if (component == "background")
        selected = 4;
    else
        throw std::invalid_argument("Unknown PT reference component.");
    m_pathTracingReferenceComponent = selected;
    m_pathTracingReferenceComponentName = component;
}
#endif

const RtPbrSurveyEngine::CameraState& RtPbrSurveyEngine::GetCamera() const
{
    return m_scene.camera;
}

void RtPbrSurveyEngine::ReloadSceneResources(const Scene& scene)
{
    const int previousDisplayInstanceCount = m_displayInstanceCount;
    const int sceneInstanceCount = static_cast<int>((std::min)(
        scene.instances.size(),
        static_cast<size_t>(kMaxInstanceCount)));

    WaitForGpu();
    InvalidateReflectionHistory();
    m_temporalUpscalerHistoryReset = true;
    m_temporalFrameIndex = 0;
    ReleaseSceneResources();
    SetScene(scene);
    const auto importedGuard = RtPbrSurvey::BuildImportedVolumeSceneGuard(m_scene, m_importedVolumeSceneError);
    m_importedVolumeBounds = importedGuard ? std::make_shared<RtPbrSurvey::ConvexVolumeBounds>(*importedGuard) : nullptr;
    RefreshImportedVolumeCameraStatus();
    InvalidatePathTracingHistory(PathTracingResetReason::Scene);
    // Empty editor documents have no GPU geometry until a visible mesh is added.
    if (scene.mesh == nullptr || scene.mesh->vertices.empty())
    {
        m_displayInstanceCount = 0;
        return;
    }
    m_displayInstanceCount = previousDisplayInstanceCount > 0 ?
        std::clamp(previousDisplayInstanceCount, 0, sceneInstanceCount) :
        sceneInstanceCount;

    ThrowIfFailed(m_frameResources[m_currentFrameIndex].commandAllocator->Reset());
    ThrowIfFailed(m_commandList->Reset(m_frameResources[m_currentFrameIndex].commandAllocator.Get(),
                                       GetPipelineState(PipelineId(Pipe::Forward))));

    // Keep staging resources alive through command submission and WaitForGpu below.
    std::vector<ComPtr<ID3D12Resource>> geometryUploads;
    CreateSceneGeometryBuffers(geometryUploads);

    std::vector<ComPtr<ID3D12Resource>> textureUploadHeap;
    CreateSceneTextureResources(textureUploadHeap);
    PrepareSceneInstanceData();
    CreateSceneMaterialResources();
    CreateInstanceBuffers();

    if (m_rayTracingSupport.IsSupported())
    {
        BuildAccelerationStructures();
    }

    UpdateCameraConstantBuffer();
    m_constantBufferData.prevViewProjection = m_constantBufferData.viewProjection;
    m_jitterFreePrevViewProjection = m_jitterFreeViewProjection;
    for (FrameResource& frameResource : m_frameResources)
    {
        memcpy(frameResource.cameraCB.mappedData, &m_constantBufferData, sizeof(m_constantBufferData));
    }

    ThrowIfFailed(m_commandList->Close());
    ID3D12CommandList* ppCommandLists[] = {m_commandList.Get()};
    m_graphicsDevice.ExecuteCommandLists(_countof(ppCommandLists), ppCommandLists);
    WaitForGpu();
}

void RtPbrSurveyEngine::CloseSceneResources()
{
    WaitForGpu();
    InvalidateReflectionHistory();
    InvalidatePathTracingHistory(PathTracingResetReason::Scene);
    ReleaseSceneResources();
}

void RtPbrSurveyEngine::SetDisplayInstanceCount(int count)
{
    const int clampedCount = std::clamp(count, 0, static_cast<int>(kMaxInstanceCount));
    if (m_displayInstanceCount != clampedCount)
    {
        InvalidatePathTracingHistory(PathTracingResetReason::Scene);
    }
    m_displayInstanceCount = clampedCount;
}

void RtPbrSurveyEngine::SetToneMapParams(const ToneMapParams& params)
{
    m_toneMapPass.settings.operatorIndex = params.operatorIndex;
    m_toneMapPass.settings.exposure = params.exposure;
    m_toneMapPass.settings.paperWhiteNits = params.paperWhiteNits;
    m_toneMapPass.settings.maxDisplayNits = params.maxDisplayNits;
}

void RtPbrSurveyEngine::SetRenderViewMode(RenderViewMode mode)
{
    m_debugViewSettings.renderViewMode = mode;
}

void RtPbrSurveyEngine::SetDepthVisualizationSettings(const Engine::DepthVisualizationSettings& settings)
{
    m_depthVisualizationSettings = settings;
}

Engine::DepthVisualizationSettings RtPbrSurveyEngine::GetDefaultDepthVisualizationSettings() const
{
    return Engine::DepthVisualizationSettings::CreateDefault(m_scene.camera.nearZ, m_scene.camera.farZ);
}

void RtPbrSurveyEngine::SetDebugTexturePreviewSettings(const Engine::DebugTexturePreviewSettings& settings)
{
    m_debugTexturePreviewSettings[0] = settings;
}

void RtPbrSurveyEngine::SetDebugTexturePreviewSemantic(Engine::DebugTexturePreviewSemantic semantic)
{
    m_debugTexturePreviewSettings[0].semantic = semantic;
}

void RtPbrSurveyEngine::SetDebugTexturePreviewChannel(Engine::DebugTexturePreviewChannel channel)
{
    m_debugTexturePreviewSettings[0].channel = channel;
}

void RtPbrSurveyEngine::SetDebugTexturePreviewExposure(float exposure)
{
    m_debugTexturePreviewSettings[0].exposure = exposure;
}

void RtPbrSurveyEngine::SetDebugTexturePreviewScale(float scale)
{
    m_debugTexturePreviewSettings[0].scale = scale;
}

void RtPbrSurveyEngine::SetDebugTexturePreviewOffset(float offset)
{
    m_debugTexturePreviewSettings[0].offset = offset;
}

void RtPbrSurveyEngine::SetDebugTexturePreviewNearestSampling(bool nearestSampling)
{
    m_debugTexturePreviewSettings[0].nearestSampling = nearestSampling;
}

void RtPbrSurveyEngine::SetDebugTexturePreviewEnabled(bool enabled)
{
    const UINT slotMask = enabled ? m_debugTexturePreviewActiveSlotMask | 1u : 0u;
    SetDebugTexturePreviewActiveSlots(slotMask);
    SetDebugTexturePreviewUpdateSlots(slotMask);
}

bool RtPbrSurveyEngine::IsDebugTexturePreviewEnabled() const
{
    return m_debugTexturePreviewActiveSlotMask != 0;
}

ID3D12Resource* RtPbrSurveyEngine::GetDebugTexturePreviewResource(UINT previewIndex) const
{
    return previewIndex < m_debugTexturePreviews.size() ? m_debugTexturePreviews[previewIndex].Get() : nullptr;
}

void RtPbrSurveyEngine::SetDebugTexturePreviewSource(const std::string& source)
{
    m_debugTexturePreviewSources[0] = source;
}

void RtPbrSurveyEngine::SetDebugTexturePreviewCount(UINT previewCount)
{
    const UINT clampedCount = (std::min)(previewCount, kMaxDebugTexturePreviewCount);
    const UINT activeSlotMask = clampedCount == 0 ? 0u : (1u << clampedCount) - 1u;
    SetDebugTexturePreviewActiveSlots(activeSlotMask);
    SetDebugTexturePreviewUpdateSlots(activeSlotMask);
}

void RtPbrSurveyEngine::SetDebugTexturePreviewActiveSlots(UINT activeSlotMask)
{
    const UINT validSlotMask = (1u << kMaxDebugTextureOutputCount) - 1u;
    const UINT newSlotMask = activeSlotMask & validSlotMask;
    const UINT removedSlotMask = m_debugTexturePreviewActiveSlotMask & ~newSlotMask;
    for (UINT i = 0; i < kMaxDebugTextureOutputCount; ++i)
    {
        if ((removedSlotMask & (1u << i)) == 0)
        {
            continue;
        }

        const auto transientResource =
            m_resourceRegistry.transientResources.find(kDebugTexturePreviewResourceNames[i]);
        if (transientResource != m_resourceRegistry.transientResources.end() &&
            transientResource->second.state == TransientResourceState::Created)
        {
            transientResource->second.state = TransientResourceState::PendingRelease1;
        }
    }
    m_debugTexturePreviewActiveSlotMask = newSlotMask;
    m_debugTexturePreviewUpdateSlotMask &= newSlotMask;
}

void RtPbrSurveyEngine::SetDebugTexturePreviewUpdateSlots(UINT updateSlotMask)
{
    m_debugTexturePreviewUpdateSlotMask = updateSlotMask & m_debugTexturePreviewActiveSlotMask;
}

UINT RtPbrSurveyEngine::GetDebugTexturePreviewCount() const
{
    UINT count = 0;
    for (UINT i = 0; i < kMaxDebugTextureOutputCount; ++i)
    {
        count += (m_debugTexturePreviewActiveSlotMask & (1u << i)) != 0 ? 1u : 0u;
    }
    return count;
}

void RtPbrSurveyEngine::ConfigureDebugTexturePreview(
    UINT previewIndex, const std::string& source, const Engine::DebugTexturePreviewSettings& settings)
{
    if (previewIndex >= kMaxDebugTextureOutputCount)
    {
        return;
    }

    m_debugTexturePreviewSources[previewIndex] = source;
    m_debugTexturePreviewBufferSources[previewIndex] = false;
    m_debugTexturePreviewSourceDescriptorNames[previewIndex].clear();
    m_debugTexturePreviewSettings[previewIndex] = settings;
}

void RtPbrSurveyEngine::ConfigureDebugBufferPreview(
    UINT previewIndex,
    const Engine::DebugResourceViewDescriptor& descriptor,
    const Engine::DebugTexturePreviewSettings& settings)
{
    if (previewIndex >= kMaxDebugTextureOutputCount ||
        !descriptor.imageLayout.IsValid(descriptor.elementCount, descriptor.elementStride) ||
        descriptor.sourceDescriptorName.empty())
    {
        return;
    }

    m_debugTexturePreviewSources[previewIndex] = descriptor.resourceName;
    m_debugTexturePreviewBufferSources[previewIndex] = true;
    m_debugTexturePreviewSourceDescriptorNames[previewIndex] = descriptor.sourceDescriptorName;
    m_debugTexturePreviewSettings[previewIndex] = settings;
}

void RtPbrSurveyEngine::SetRequestHdrDump(bool request)
{
    m_debugViewSettings.requestHdrDump = request;
}

void RtPbrSurveyEngine::RequestReflectionHdrDiagnosticCapture(const Engine::ReflectionHdrDiagnosticRoi& roi)
{
    if (m_reflectionHdrDiagnosticRequested || m_reflectionHdrDiagnosticPending)
    {
        throw std::logic_error("A reflection HDR diagnostic capture is already pending.");
    }
    if (m_renderingPath != RenderingPath::Deferred || !m_rayTracingSupport.IsSupported() ||
        !m_hybridReflectionSettings.enabled || !m_hybridReflectionSettings.contributionEnabled)
    {
        throw std::logic_error(
            "Reflection HDR diagnostics require Deferred Hybrid Reflection contribution.");
    }
    m_reflectionHdrDiagnosticRoi = roi;
    m_reflectionHdrDiagnosticRequested = true;
}

std::optional<Engine::ReflectionHdrDiagnosticFrame> RtPbrSurveyEngine::ConsumeReflectionHdrDiagnosticFrame()
{
    std::optional<Engine::ReflectionHdrDiagnosticFrame> frame = std::move(m_reflectionHdrDiagnosticFrame);
    m_reflectionHdrDiagnosticFrame.reset();
    return frame;
}

void RtPbrSurveyEngine::RequestScreenshot(RtPbrSurvey::ScreenshotRequest request)
{
    const std::uint64_t requestId = request.requestId;
    bool reserved = false;
    try
    {
        if (request.path.empty())
        {
            RtPbrSurvey::ScreenshotResult result = {request.path, false, "Screenshot output path is empty."};
            result.requestId = request.requestId;
            m_screenshotRequestQueue.AddResult(std::move(result));
            return;
        }
        request.path = std::filesystem::absolute(request.path);
        if (request.path.extension() == L".pfm" && m_renderingPath != RenderingPath::PathTracing)
        {
            RtPbrSurvey::ScreenshotResult result = {request.path, false, "PFM capture requires Path Tracing."};
            result.requestId = request.requestId;
            m_screenshotRequestQueue.AddResult(std::move(result));
            return;
        }
        if (request.path.extension() == L".exr" &&
            (request.outputFormat != RtPbrSurvey::ScreenshotOutputFormat::Exr ||
             request.source != RtPbrSurvey::ScreenshotCaptureSource::PreToneMapSceneColor))
        {
            RtPbrSurvey::ScreenshotResult result = {
                request.path, false, "EXR capture requires the pre-tone-map scene color request contract."};
            result.requestId = request.requestId;
            m_screenshotRequestQueue.AddResult(std::move(result));
            return;
        }
        if (request.outputFormat == RtPbrSurvey::ScreenshotOutputFormat::Mp4)
        {
            std::string error;
            if (!m_mp4Encoder.ReserveFrame(requestId, m_mp4CaptureFrameBytes, error))
            {
                m_screenshotRequestQueue.AddResult({request.path, false, error, 0, 0, requestId});
                return;
            }
            reserved = true;
        }
        m_screenshotRequestQueue.Enqueue(std::move(request));
    }
    catch (const std::exception& exception)
    {
        if (reserved)
            m_mp4Encoder.CancelReservation(requestId);
        RtPbrSurvey::ScreenshotResult result = {request.path, false, exception.what()};
        result.requestId = request.requestId;
        m_screenshotRequestQueue.AddResult(std::move(result));
    }
}

std::optional<RtPbrSurvey::ScreenshotResult> RtPbrSurveyEngine::ConsumeScreenshotResult()
{
    ProcessCompletedScreenshot();
    return m_screenshotRequestQueue.ConsumeResult();
}

std::optional<RtPbrSurvey::ScreenshotResult> RtPbrSurveyEngine::ConsumeScreenshotResult(std::uint64_t requestId)
{
    ProcessCompletedScreenshot();
    return m_screenshotRequestQueue.ConsumeResult(requestId);
}

std::optional<RtPbrSurvey::ScreenshotResult> RtPbrSurveyEngine::ConsumeScreenshotResultExcept(std::uint64_t requestId)
{
    ProcessCompletedScreenshot();
    return m_screenshotRequestQueue.ConsumeResultExcept(requestId);
}

bool RtPbrSurveyEngine::IsScreenshotCaptureIdle() const
{
    return m_screenshotRequestQueue.IsIdle();
}

std::optional<RtPbrSurvey::ScreenshotResult> RtPbrSurveyEngine::ConsumeScreenshotResultExcept(
    const std::vector<std::uint64_t>& requestIds)
{
    ProcessCompletedScreenshot();
    return m_screenshotRequestQueue.ConsumeResultExcept(requestIds);
}

bool RtPbrSurveyEngine::FinalizeAnimatedGif(std::string& error)
{
    return m_animatedGifEncoder.Finalize(error);
}

void RtPbrSurveyEngine::AbortAnimatedGif()
{
    m_animatedGifEncoder.Reset();
}

bool RtPbrSurveyEngine::BeginMp4Session(std::string& error, const std::optional<RtPbrSurvey::ScreenshotRegion>& region)
{
    if (!IsScreenshotCaptureIdle())
    {
        error = "Screenshot pipeline must drain before starting an MP4 session.";
        return false;
    }
    const UINT width = region ? region->width : m_width;
    const UINT height = region ? region->height : m_height;
    const std::size_t bytes = static_cast<std::size_t>(width) * height * 4;
    if (!Engine::IsScreenshotRegionValid(m_width, m_height, region) || width > 16384 || height > 16384 ||
        !m_mp4Encoder.CanFitFrame(bytes))
    {
        error = "MP4 capture dimensions or ROI exceed the output or encoder memory budget.";
        return false;
    }
    m_mp4CaptureFrameBytes = bytes;
    m_mp4OutputWidth = m_width;
    m_mp4OutputHeight = m_height;
    if (!m_mp4Encoder.BeginSession(error))
        return false;
    for (PendingScreenshotCapture& capture : m_screenshotCaptures)
        capture.readback.Reset();
    m_mp4ReadbackAllocations = 0;
    m_mp4ReadbackReuses = 0;
    return true;
}

Engine::ScreenshotReadbackPoolStatus RtPbrSurveyEngine::GetMp4ReadbackStatus() const
{
    Engine::ScreenshotReadbackPoolStatus status;
    status.allocations = m_mp4ReadbackAllocations;
    status.reuses = m_mp4ReadbackReuses;
    for (const PendingScreenshotCapture& capture : m_screenshotCaptures)
    {
        if (capture.active && capture.request.outputFormat == RtPbrSurvey::ScreenshotOutputFormat::Mp4)
            ++status.pendingFrames;
        if (capture.readback.resource)
            status.allocatedBytes += static_cast<std::size_t>(capture.readback.resource->GetDesc().Width);
    }
    return status;
}

bool RtPbrSurveyEngine::CanAcceptMp4Capture() const
{
    if (!m_screenshotRequestQueue.IsSubmissionIdle() ||
        std::all_of(m_screenshotCaptures.begin(),
                    m_screenshotCaptures.end(),
                    [](const PendingScreenshotCapture& capture) { return capture.active; }))
        return false;
    // A resize is reported by the next request rather than leaving a session waiting forever.
    return m_width != m_mp4OutputWidth || m_height != m_mp4OutputHeight ||
           m_mp4Encoder.CanAcceptFrame(m_mp4CaptureFrameBytes);
}

bool RtPbrSurveyEngine::PollFinalizeMp4(std::string& error, bool& completed,
                                      std::optional<std::uint64_t> endTimestamp100ns)
{
    m_mp4Encoder.RequestFinalize(endTimestamp100ns);
    const Engine::Mp4WorkerStatus status = m_mp4Encoder.GetStatus();
    completed = status.state == Engine::Mp4WorkerState::Completed || status.state == Engine::Mp4WorkerState::Failed;
    error = status.error;
    return status.state != Engine::Mp4WorkerState::Failed;
}

void RtPbrSurveyEngine::AbortMp4()
{
    m_mp4Encoder.RequestAbort();
}

void RtPbrSurveyEngine::RequestPixelPick(int screenX, int screenY)
{
    m_pixelPickRequested = true;
    m_specularDebugRayQueryRequested = false;
    m_specularDebugRayQueryPending = false;
    m_pixelPickScreenX = screenX;
    m_pixelPickScreenY = screenY;
    m_pixelPickResult = {};
}

void RtPbrSurveyEngine::SetSpecularDebugLineSettings(const SpecularDebugLineSettings& settings)
{
    m_specularDebugLineSettings = settings;
    m_specularDebugLineSettings.lineLength =
        (std::max)(0.01f, m_specularDebugLineSettings.lineLength);
    UpdateDebugLines();
}

RtPbrSurvey::DebugLineHandle RtPbrSurveyEngine::AddDebugLine(const RtPbrSurvey::DebugLineDesc& desc)
{
    const RtPbrSurvey::DebugLineHandle handle = m_debugLineRegistry.Add(desc);
    UpdateDebugLines();
    return handle;
}

bool RtPbrSurveyEngine::UpdateDebugLine(RtPbrSurvey::DebugLineHandle handle,
                                        const RtPbrSurvey::DebugLineDesc& desc)
{
    const bool updated = m_debugLineRegistry.Update(handle, desc);
    if (updated)
    {
        UpdateDebugLines();
    }
    if (!updated || desc.visible)
    {
        char message[256] = {};
        std::snprintf(
            message,
            sizeof(message),
            "[RtPbrSurvey DebugLine] Update: engine=%p registry=%p handle=%u updated=%d visible=%d depthVertices=%zu overlayVertices=%zu\n",
            static_cast<void*>(this),
            static_cast<void*>(&m_debugLineRegistry),
            handle,
            updated ? 1 : 0,
            desc.visible ? 1 : 0,
            m_debugLineVertices.depthTested.size(),
            m_debugLineVertices.overlay.size());
        OutputDebugStringA(message);
    }
    return updated;
}

void RtPbrSurveyEngine::RemoveDebugLine(RtPbrSurvey::DebugLineHandle handle)
{
    m_debugLineRegistry.Remove(handle);
    UpdateDebugLines();
}

void RtPbrSurveyEngine::ClearDebugLines()
{
    char message[160] = {};
    std::snprintf(
        message,
        sizeof(message),
        "[RtPbrSurvey DebugLine] Clear: engine=%p registry=%p\n",
        static_cast<void*>(this),
        static_cast<void*>(&m_debugLineRegistry));
    OutputDebugStringA(message);
    m_debugLineRegistry.Clear();
    UpdateDebugLines();
}

void RtPbrSurveyEngine::ReloadEnvironmentResources(const Engine::ProceduralEnvironmentSettings& settings)
{
    MyDx12Util::ScopedTimer _reloadTimer("ReloadEnvironmentResources total");

    m_environmentSettings = settings;
    InvalidateReflectionHistory();
    InvalidatePathTracingHistory(PathTracingResetReason::Lighting);

    WCHAR debugMessage[160] = {};
    swprintf_s(debugMessage, L"ReloadEnvironmentResources source=%s\n", EnvironmentSourceName(settings.source));
    OutputDebugStringW(debugMessage);

    if constexpr (Engine::kUseGpuProceduralEnvMap)
    {
        if (m_environmentSettings.source != Engine::EnvironmentSource::AssetHdr)
        {
            CollectDeferredGpuReleases();
            if (m_environmentMap.Resource() != nullptr)
            {
                const UINT64 retireFenceValue = SignalFenceForQueuedGpuWork();
                QueueActiveEnvironmentResourcesForRelease(retireFenceValue);
            }

            ComPtr<ID3D12CommandAllocator> proceduralEnvCommandAllocator;
            ThrowIfFailed(m_graphicsDevice.Device()->CreateCommandAllocator(
                D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&proceduralEnvCommandAllocator)));
            ThrowIfFailed(m_commandList->Reset(proceduralEnvCommandAllocator.Get(), nullptr));

            ComPtr<ID3D12Resource> diffuseIrradianceUploadHeap;
            ComPtr<ID3D12Resource> specularPrefilterUploadHeap;
            CreateEnvironmentMapResourcesGpu(diffuseIrradianceUploadHeap,
                                             specularPrefilterUploadHeap);

            ThrowIfFailed(m_commandList->Close());
            ID3D12CommandList* ppCommandLists[] = {m_commandList.Get()};
            m_graphicsDevice.ExecuteCommandLists(_countof(ppCommandLists), ppCommandLists);
            const UINT64 generationFenceValue = SignalFenceForQueuedGpuWork();
            QueueProceduralEnvGenerationResourcesForRelease(generationFenceValue, proceduralEnvCommandAllocator);
            return;
        }
    }

    {
        MyDx12Util::ScopedTimer _waitGpu("  WaitForGpu (before reload)");
        WaitForGpu();
    }
    CollectDeferredGpuReleases();
    ThrowIfFailed(m_frameResources[m_currentFrameIndex].commandAllocator->Reset());
    ThrowIfFailed(m_commandList->Reset(m_frameResources[m_currentFrameIndex].commandAllocator.Get(), nullptr));

    ReleaseEnvironmentMapResources();

    ComPtr<ID3D12Resource> environmentMapUploadHeap;
    ComPtr<ID3D12Resource> diffuseIrradianceUploadHeap;
    ComPtr<ID3D12Resource> specularPrefilterUploadHeap;
    {
        MyDx12Util::ScopedTimer _cpuPath("  CreateEnvironmentMapResources (CPU path)");
        CreateEnvironmentMapResources(environmentMapUploadHeap, diffuseIrradianceUploadHeap, specularPrefilterUploadHeap);
    }

    ThrowIfFailed(m_commandList->Close());
    ID3D12CommandList* ppCommandLists[] = {m_commandList.Get()};
    m_graphicsDevice.ExecuteCommandLists(_countof(ppCommandLists), ppCommandLists);
    {
        MyDx12Util::ScopedTimer _waitGpu("  WaitForGpu (CPU path)");
        WaitForGpu();
    }
}

XMFLOAT4X4 RtPbrSurveyEngine::GetDebugWireframeViewProjection() const
{
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
    if (m_renderingPath == RenderingPath::PathTracing && m_ptRrLive &&
        ResolvePathTracingReconstructionPresentation().output == Engine::PathTracingReconstructionBackend::Rr)
    {
        if (const auto* key = m_ptRrLive->PublishedKey())
        {
            XMFLOAT4X4 viewProjection;
            memcpy(&viewProjection, key->viewProjection.data(), sizeof(viewProjection));
            return viewProjection;
        }
    }
#endif
    return m_jitterFreeViewProjection;
}

const std::vector<RtPbrSurveyEngine::InstanceData>& RtPbrSurveyEngine::GetDebugWireframeInstances() const
{
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
    if (m_renderingPath == RenderingPath::PathTracing && m_ptRrLive &&
        ResolvePathTracingReconstructionPresentation().output == Engine::PathTracingReconstructionBackend::Rr)
    {
        const auto* key = m_ptRrLive->PublishedKey();
        const unsigned int slot = m_ptRrLive->PublishedSlot();
        if (key && m_rrInstancePoseFrameIds[slot] == key->frameId &&
            m_rrInstancePoses[slot].size() == m_scene.instances.size())
            return m_rrInstancePoses[slot];
    }
#endif
    return m_scene.instances;
}

void RtPbrSurveyEngine::UpdateCameraConstantBuffer()
{
    m_scene.camera.fov = std::clamp(m_scene.camera.fov, 0.1f, 179.0f);
    m_scene.camera.orthographicHeight = std::clamp(m_scene.camera.orthographicHeight, 0.001f, 1000000.0f);
    m_scene.camera.nearZ = std::clamp(m_scene.camera.nearZ, 0.001f, 100000.0f);
    m_scene.camera.farZ = std::clamp(m_scene.camera.farZ, m_scene.camera.nearZ + 0.001f, 1000000.0f);
    const bool cameraHistoryChanged =
        !m_cameraProjectionStateInitialized || m_previousCameraProjection != m_scene.camera.projection ||
        m_previousCameraFov != m_scene.camera.fov ||
        m_previousCameraOrthographicHeight != m_scene.camera.orthographicHeight ||
        m_previousCameraNearZ != m_scene.camera.nearZ || m_previousCameraFarZ != m_scene.camera.farZ ||
        m_previousCameraAspectRatio != m_aspectRatio || m_previousCameraUp.x != m_scene.camera.up.x ||
        m_previousCameraUp.y != m_scene.camera.up.y || m_previousCameraUp.z != m_scene.camera.up.z;
    if (cameraHistoryChanged)
    {
        InvalidateReflectionHistory();
        m_temporalUpscalerHistoryReset = true;
        m_temporalFrameIndex = 0;
        m_previousCameraProjection = m_scene.camera.projection;
        m_previousCameraFov = m_scene.camera.fov;
        m_previousCameraOrthographicHeight = m_scene.camera.orthographicHeight;
        m_previousCameraNearZ = m_scene.camera.nearZ;
        m_previousCameraFarZ = m_scene.camera.farZ;
        m_previousCameraAspectRatio = m_aspectRatio;
        m_previousCameraUp = m_scene.camera.up;
        m_cameraProjectionStateInitialized = true;
    }
    const XMMATRIX view = Engine::CreateCameraViewMatrix(m_scene.camera);
    const XMMATRIX projection = Engine::CreateCameraProjectionMatrix(m_scene.camera, m_aspectRatio);
    const XMMATRIX jitterFreeViewProjection = XMMatrixMultiply(view, projection);
    XMStoreFloat4x4(&m_jitterFreeViewProjection, jitterFreeViewProjection);

    XMMATRIX jitteredProjection = projection;
    if (IsTemporalJitterEnabled())
    {
        const UINT sampleIndex = static_cast<UINT>((IsPtRrFrameJitterEnabled() ? m_pathTracingProductionFrameId :
                                                                                  m_temporalFrameIndex) %
                                                   kTemporalJitterSampleCount) + 1;
        m_temporalJitterSampleIndex = sampleIndex;
        m_temporalJitterHalton.x = Halton(sampleIndex, 3) - 0.5f;
        m_temporalJitterHalton.y = Halton(sampleIndex, 2) - 0.5f;
        const std::array<float, 2> jitterScale = IsPtRrFrameJitterEnabled() ? std::array<float, 2>{1, 1} :
                                                                          m_temporalUpscalerSettings.ClampedJitterScale();
        m_jitterOffsetPixels.x = m_temporalJitterHalton.x * jitterScale[0];
        m_jitterOffsetPixels.y = m_temporalJitterHalton.y * jitterScale[1];
        const float jitterNdcX = 2.0f * m_jitterOffsetPixels.x / static_cast<float>(m_renderWidth);
        const float jitterNdcY = -2.0f * m_jitterOffsetPixels.y / static_cast<float>(m_renderHeight);
        const size_t jitterRow =
            m_scene.camera.projection == Engine::CameraProjection::Orthographic ? size_t{3} : size_t{2};
        jitteredProjection.r[jitterRow] =
            XMVectorAdd(jitteredProjection.r[jitterRow], XMVectorSet(jitterNdcX, jitterNdcY, 0.0f, 0.0f));
    }
    else
    {
        m_temporalJitterSampleIndex = 0;
        m_temporalJitterHalton = {};
        m_jitterOffsetPixels = {};
        m_temporalFrameIndex = 0;
    }

    if (m_temporalUpscalerHistoryReset && m_temporalFrameIndex == 0)
    {
        m_previousJitterOffsetPixels = m_jitterOffsetPixels;
    }

    const XMMATRIX viewProjection = XMMatrixMultiply(view, jitteredProjection);
    XMStoreFloat4x4(&m_constantBufferData.viewProjection, XMMatrixTranspose(viewProjection));
    XMStoreFloat4x4(&m_constantBufferData.invViewProjection,
                    XMMatrixTranspose(XMMatrixInverse(nullptr, viewProjection)));
    m_constantBufferData.cameraPosition = m_scene.camera.pos;
    m_constantBufferData.motionVectorValueOffset = {
        m_temporalUpscalerSettings.motionVectorValueOffset[0],
        m_temporalUpscalerSettings.motionVectorValueOffset[1]};
    m_constantBufferData.motionVectorJitterCancellationNdc = {
        2.0f * (m_jitterOffsetPixels.x - m_previousJitterOffsetPixels.x) /
            static_cast<float>((std::max)(m_renderWidth, 1u)),
        -2.0f * (m_jitterOffsetPixels.y - m_previousJitterOffsetPixels.y) /
            static_cast<float>((std::max)(m_renderHeight, 1u))};
}

void RtPbrSurveyEngine::InvalidateReflectionHistory()
{
    m_reflectionHistoryState.valid = false;
    m_reflectionTemporalFrameIndex = 0;
    m_reflectionSamplingFrameIndex = 0;
}

bool RtPbrSurveyEngine::CanPreservePtRrCameraHistory(const CameraState& camera) const
{
    // Projection changes are discontinuities. Camera pose changes use dense
    // primary motion plus hit distance for SDK specular reprojection.
    const bool transmission = m_sceneHasThinTransmission || m_sceneHasVolumeTransmission;
    return CanRunPtRrNative() && (!transmission || m_pathTracingSettings.rrTransmissionMotionExperiment) &&
           m_pathTracingSettings.rrContinuous &&
           m_scene.camera.projection == camera.projection && m_scene.camera.fov == camera.fov &&
           m_scene.camera.orthographicHeight == camera.orthographicHeight && m_scene.camera.nearZ == camera.nearZ &&
           m_scene.camera.farZ == camera.farZ && m_scene.camera.lensShiftX == camera.lensShiftX &&
           m_scene.camera.lensShiftY == camera.lensShiftY;
}

void RtPbrSurveyEngine::InvalidatePathTracingHistory(PathTracingResetReason reason,
                                                     bool preserveNrdCameraHistory,
                                                     bool preserveRrCameraHistory)
{
    const bool preserveCamera = preserveNrdCameraHistory && reason == PathTracingResetReason::Camera;
    const bool preserveRr = preserveRrCameraHistory &&
        (reason == PathTracingResetReason::Camera || reason == PathTracingResetReason::Scene);
    {
        // SVGF reprojects with motion vectors, so camera motion alone keeps
        // its history; scene/settings changes still reset it.
        std::array<Engine::PathTracingReconstructionBackend, 3> preserved = {
            Engine::PathTracingReconstructionBackend::Native, Engine::PathTracingReconstructionBackend::Native,
            Engine::PathTracingReconstructionBackend::Native};
        size_t preservedCount = 0;
        if (preserveRr)
            preserved[preservedCount++] = Engine::PathTracingReconstructionBackend::Rr;
        if (preserveCamera)
            preserved[preservedCount++] = Engine::PathTracingReconstructionBackend::Nrd;
        if (reason == PathTracingResetReason::Camera)
            preserved[preservedCount++] = Engine::PathTracingReconstructionBackend::Svgf;
        m_pathTracingReconstructionHistory.InvalidatePreserving(
            std::span<const Engine::PathTracingReconstructionBackend>(preserved.data(), preservedCount));
        if (reason != PathTracingResetReason::Camera)
        {
            m_svgfOutputValid = false;
            m_svgfHistoryFrameCount = 0;
        }
    }
#ifdef RTPBRSURVEY_NRD_SDK_DIAGNOSTICS
    m_nrdComposedOutputValid = false;
    if (!preserveCamera)
    {
        m_nrdFrameIndex = 0;
    }
#endif
    m_pathTracingRuntimeState.accumulatedSampleCount = 0;
    // Reset image accumulation without repeating the same per-pixel samples
    // when the temporal denoiser keeps its history across camera motion.
    const auto backend = Engine::EffectivePathTracingBackend(m_pathTracingSettings.reconstructionBackend,
                                                           m_pathTracingSettings.nrdPreview);
    const bool preserveSampling = reason == PathTracingResetReason::Camera &&
        !m_pathTracingSettings.resetSamplingSequenceOnCameraMotion &&
        (backend == Engine::PathTracingReconstructionBackend::Native ||
         (backend == Engine::PathTracingReconstructionBackend::Nrd && preserveCamera));
    if (!preserveRr && !preserveSampling)
    {
        m_pathTracingRuntimeState.frameSampleIndex = 0;
    }
    m_pathTracingRuntimeState.historyValid = false;
    m_pathTracingRuntimeState.lastResetReason = reason;
    // Retained RR inputs/output may still be executing. Pose changes must not
    // clear those allocations or cancel the immutable packet in flight.
    if (!preserveRr)
    {
        m_ptGuidesCurrent = false;
        m_pathTracingHistoryClearRequired = true;
    }
    m_pathTracingSampleCommitPending = false;
}

void RtPbrSurveyEngine::CommitPathTracingFrame()
{
    if (!m_pathTracingSampleCommitPending)
    {
        return;
    }

    if (m_pathTracingPendingAccumulate)
    {
        m_pathTracingRuntimeState.accumulatedSampleCount += m_pathTracingPendingSampleCount;
        m_pathTracingRuntimeState.historyValid = true;
    }
    else
    {
        m_pathTracingRuntimeState.accumulatedSampleCount = m_pathTracingPendingSampleCount;
        m_pathTracingRuntimeState.historyValid = false;
    }
    m_pathTracingRuntimeState.frameSampleIndex += m_pathTracingPendingSampleCount;
    // A committed RR input can finish asynchronously without starting another PT frame.
    m_pathTracingRuntimeState.stepPending = false;
    m_pathTracingSampleCommitPending = false;
}

void RtPbrSurveyEngine::CommitReflectionHistoryFrame()
{
    if (!m_reflectionHistoryCommitPending)
    {
        return;
    }

    m_reflectionHistoryState.readIndex ^= 1u;
    m_reflectionHistoryState.valid = true;
    ++m_reflectionTemporalFrameIndex;
    m_reflectionHistoryCommitPending = false;
}

void RtPbrSurveyEngine::CommitReflectionSamplingFrame()
{
    if (!m_reflectionSamplingCommitPending)
    {
        return;
    }

    ++m_reflectionSamplingFrameIndex;
    m_reflectionSamplingCommitPending = false;
}

// Load the rendering pipeline dependencies.
void RtPbrSurveyEngine::LoadPipeline()
{
    assert(m_graphicsDevice.Device() != nullptr);
    assert(m_graphicsDevice.HasSwapChain());

    UpdateHdr10DisplayMode();
    m_currentFrameIndex = m_graphicsDevice.CurrentBackBufferIndex();

    // Create descriptor heaps.
    {
        // Describe and create a render target view (RTV) descriptor heap.
        D3D12_DESCRIPTOR_HEAP_DESC rtvHeapDesc = {};
        rtvHeapDesc.NumDescriptors = kRTVDescriptorCount;
        rtvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        rtvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        ThrowIfFailed(m_graphicsDevice.Device()->CreateDescriptorHeap(&rtvHeapDesc, IID_PPV_ARGS(&m_rtvHeap)));

        m_rtvDescriptorSize =
            m_graphicsDevice.Device()->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

        // Describe and create a single shader-visible heap for CBV/SRV/UAV.
        // The heap is sized to hold both the regular descriptors (managed by
        // SimpleDescriptorHeapAllocator) and a reserved tail region for staging
        // copies (managed by StagedDescriptorAllocator).
        D3D12_DESCRIPTOR_HEAP_DESC heapDesc = {};
        // Total heap = regular descriptors + per-frame staged chunks.
        heapDesc.NumDescriptors = kMainHeapDescriptorCount + kStagedDescriptorReservedCount * kFrameCount;
        heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        heapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        ThrowIfFailed(m_graphicsDevice.Device()->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&m_heap)));

        D3D12_DESCRIPTOR_HEAP_DESC pathTracingClearUavHeapDesc = {};
        pathTracingClearUavHeapDesc.NumDescriptors = 2 + PathTracingGuideTextureCount;
        pathTracingClearUavHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        pathTracingClearUavHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        ThrowIfFailed(m_graphicsDevice.Device()->CreateDescriptorHeap(
            &pathTracingClearUavHeapDesc, IID_PPV_ARGS(&m_pathTracingClearUavHeap)));
        m_pathTracingAccumulationClearUav = m_pathTracingClearUavHeap->GetCPUDescriptorHandleForHeapStart();
        m_pathTracingSceneColorClearUav = m_pathTracingAccumulationClearUav;
        m_pathTracingSceneColorClearUav.ptr += m_graphicsDevice.Device()->GetDescriptorHandleIncrementSize(
            D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        const UINT pathTracingClearUavDescriptorSize =
            m_graphicsDevice.Device()->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        for (UINT i = 0; i < PathTracingGuideTextureCount; ++i)
        {
            m_pathTracingGuideTextureClearUavs[i] = m_pathTracingSceneColorClearUav;
            m_pathTracingGuideTextureClearUavs[i].ptr += static_cast<SIZE_T>(i + 1) * pathTracingClearUavDescriptorSize;
        }

        // Create a descriptor allocator limited to the regular (non-staged) region.
        m_descriptorHeapAllocator.Init(m_graphicsDevice.Device(), m_heap.Get(), kMainHeapDescriptorCount);

        // Initialize staged descriptor allocator for ShadowMask (and future transient descriptors).
        // The allocator owns a CPU heap and copies into a reserved range of the main GPU heap.
        {
            D3D12_CPU_DESCRIPTOR_HANDLE mainCpuStart = m_heap->GetCPUDescriptorHandleForHeapStart();
            D3D12_GPU_DESCRIPTOR_HANDLE mainGpuStart = m_heap->GetGPUDescriptorHandleForHeapStart();
            m_stageAllocator.Init(m_graphicsDevice.Device(),
                                  D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,
                                  kShadowMaskDescriptorCount + 2,
                                  mainCpuStart,
                                  mainGpuStart,
                                  kMainHeapDescriptorCount,
                                  kStagedDescriptorReservedCount);
        }
    }

    // create render target views (RTVs) for the swap chain back buffers.
    {
        CD3DX12_CPU_DESCRIPTOR_HANDLE rtvHandle(m_rtvHeap->GetCPUDescriptorHandleForHeapStart());

        // Create a RTV for each frame.
        for (UINT n = 0; n < kFrameCount; n++)
        {
            m_graphicsDevice.GetBackBuffer(n, IID_PPV_ARGS(&m_renderTargets[n]));
            m_graphicsDevice.Device()->CreateRenderTargetView(m_renderTargets[n].Get(), nullptr, rtvHandle);
            rtvHandle.Offset(1, m_rtvDescriptorSize);
        }
    }

    // Create the depth stencil view.
    {
        CreateDsvHeap();
        RegisterDepthStencil();
        RegisterLightPassRenderTarget();
        RegisterReflectionEvaluatedRadiance();
        RegisterReflectionSpecularEstimate();
        RegisterReflectionRoughness();
        RegisterReflectionSpecularAlbedo();
        RegisterReflectionSpecularHitDistance();
        RegisterReflectionResolvedRadiance();
        RegisterReflectionAuxiliaryHistory();
        RegisterReflectionEstimatorHistory();
        RegisterReflectionDenoisedRadiance();
        RegisterTemporalUpscalerSceneColor();
        RegisterPathTracingResources();
        RegisterDebugTexturePreview();
    }

    // create command allocators.
    for (UINT n = 0; n < kFrameCount; n++)
    {
        ThrowIfFailed(m_graphicsDevice.Device()->CreateCommandAllocator(
            D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&m_frameResources[n].commandAllocator)));
    }

    //
    m_gpuWorkMeter.Init(m_graphicsDevice.Device(),
                        kGpuWorkMeterQueryCount,
                        kFrameCount); // Initialize GPU work meter with a maximum of 100 timestamp queries per frame.

}

void RtPbrSurveyEngine::UpdateHdr10DisplayMode()
{
    m_graphicsDevice.EnsureCurrentDxgiFactory();
    m_hdrOutputPolicy.Update(m_graphicsDevice.DxgiFactory(), m_graphicsDevice.SwapChain(), m_graphicsDevice.Hwnd());
}

DescriptorAllocation RtPbrSurveyEngine::CreateTextureFromRGBA8(
    const UINT8* pixels,
    UINT width,
    UINT height,
    bool generateMipmaps,
    Engine::TextureColorSpace colorSpace,
    ComPtr<ID3D12Resource>& texture,
    ComPtr<ID3D12Resource>& uploadHeap)
{
    const std::span<const UINT8> basePixels(pixels, static_cast<size_t>(width) * height * kTexturePixelSize);
    const std::vector<Engine::Rgba8MipLevel> mipLevels =
        Engine::GenerateRgba8MipChain(basePixels, width, height, generateMipmaps, colorSpace);

    D3D12_RESOURCE_DESC textureDesc = {};
    textureDesc.MipLevels = static_cast<UINT16>(mipLevels.size());
    textureDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    textureDesc.Width = width;
    textureDesc.Height = height;
    textureDesc.Flags = D3D12_RESOURCE_FLAG_NONE;
    textureDesc.DepthOrArraySize = 1;
    textureDesc.SampleDesc.Count = 1;
    textureDesc.SampleDesc.Quality = 0;
    textureDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;

    // Create the GPU resource for the texture.
    ThrowIfFailed(m_graphicsDevice.Device()->CreateCommittedResource(&CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT),
                                                                     D3D12_HEAP_FLAG_NONE,
                                                                     &textureDesc,
                                                                     D3D12_RESOURCE_STATE_COPY_DEST,
                                                                     nullptr,
                                                                     IID_PPV_ARGS(&texture)));

    const UINT subresourceCount = static_cast<UINT>(mipLevels.size());
    const UINT64 uploadBufferSize = GetRequiredIntermediateSize(texture.Get(), 0, subresourceCount);

    // Create the GPU upload buffer.
    ThrowIfFailed(m_graphicsDevice.Device()->CreateCommittedResource(&CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD),
                                                                     D3D12_HEAP_FLAG_NONE,
                                                                     &CD3DX12_RESOURCE_DESC::Buffer(uploadBufferSize),
                                                                     D3D12_RESOURCE_STATE_GENERIC_READ,
                                                                     nullptr,
                                                                     IID_PPV_ARGS(&uploadHeap)));

    std::vector<D3D12_SUBRESOURCE_DATA> textureData(subresourceCount);
    for (UINT mipIndex = 0; mipIndex < subresourceCount; ++mipIndex)
    {
        const Engine::Rgba8MipLevel& mip = mipLevels[mipIndex];
        textureData[mipIndex].pData = mip.pixels.data();
        textureData[mipIndex].RowPitch = static_cast<LONG_PTR>(mip.width) * kTexturePixelSize;
        textureData[mipIndex].SlicePitch = textureData[mipIndex].RowPitch * mip.height;
    }

    UpdateSubresources(
        m_commandList.Get(), texture.Get(), uploadHeap.Get(), 0, 0, subresourceCount, textureData.data());

    m_commandList->ResourceBarrier(1,
                                   &CD3DX12_RESOURCE_BARRIER::Transition(texture.Get(),
                                                                         D3D12_RESOURCE_STATE_COPY_DEST,
                                                                         D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE |
                                                                             D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE));
    return AllocateTextureSRV(texture.Get());
}

void RtPbrSurveyEngine::CreateEnvironmentMapResources(ComPtr<ID3D12Resource>& environmentMapUploadHeap,
                                                       ComPtr<ID3D12Resource>& diffuseIrradianceUploadHeap,
                                                       ComPtr<ID3D12Resource>& specularPrefilterUploadHeap)
{
    if (m_environmentSettings.source == Engine::EnvironmentSource::AssetHdr)
    {
        const std::wstring hdrPath = GetAssetFullPath(L"Environment\\default_environment.hdr");
        Engine::HdrImage hdrImage = {};
        if (Engine::TryLoadHdrImage(hdrPath.c_str(), hdrImage))
        {
            WCHAR debugMessage[256] = {};
            swprintf_s(debugMessage, L"Loaded HDRI: %s (%u x %u)\n", hdrPath.c_str(), hdrImage.width, hdrImage.height);
            OutputDebugStringW(debugMessage);

            const bool environmentMapCreated =
                m_environmentMap.TryCreateFromHdrEquirectangular(m_graphicsDevice.Device(),
                                                                 m_commandList.Get(),
                                                                 m_descriptorHeapAllocator,
                                                                 hdrImage,
                                                                 kEnvironmentMapCubeSize,
                                                                 false,
                                                                 environmentMapUploadHeap);
            const bool diffuseIrradianceCreated =
                m_diffuseIrradianceMap.TryCreateFromHdrEquirectangular(m_graphicsDevice.Device(),
                                                                       m_commandList.Get(),
                                                                       m_descriptorHeapAllocator,
                                                                       hdrImage,
                                                                       kDiffuseIrradianceCubeSize,
                                                                       true,
                                                                       diffuseIrradianceUploadHeap);
            const bool specularPrefilterCreated =
                m_specularPrefilterMap.TryCreateSpecularPrefilterFromHdrEquirectangular(m_graphicsDevice.Device(),
                                                                                        m_commandList.Get(),
                                                                                        m_descriptorHeapAllocator,
                                                                                        hdrImage,
                                                                                        kSpecularPrefilterCubeSize,
                                                                                        kSpecularPrefilterMipCount,
                                                                                        specularPrefilterUploadHeap);
            if (environmentMapCreated && diffuseIrradianceCreated && specularPrefilterCreated)
            {
                return;
            }
        }

        WCHAR fallbackMessage[256] = {};
        swprintf_s(fallbackMessage, L"Falling back to procedural envmap: %s\n", hdrPath.c_str());
        OutputDebugStringW(fallbackMessage);
    }

    Engine::ProceduralEnvironmentSettings fallbackSettings = m_environmentSettings;
    if (fallbackSettings.source == Engine::EnvironmentSource::AssetHdr)
    {
        fallbackSettings.source = Engine::EnvironmentSource::ProceduralSun;
    }

    WCHAR debugMessage[160] = {};
    swprintf_s(
        debugMessage, L"Creating procedural environment source=%s\n", EnvironmentSourceName(fallbackSettings.source));
    OutputDebugStringW(debugMessage);

    m_environmentMap.CreateProcedural(m_graphicsDevice.Device(),
                                      m_commandList.Get(),
                                      m_descriptorHeapAllocator,
                                      fallbackSettings,
                                      kEnvironmentMapCubeSize,
                                      false,
                                      environmentMapUploadHeap);
    m_diffuseIrradianceMap.CreateProcedural(m_graphicsDevice.Device(),
                                            m_commandList.Get(),
                                            m_descriptorHeapAllocator,
                                            fallbackSettings,
                                            kDiffuseIrradianceCubeSize,
                                            true,
                                            diffuseIrradianceUploadHeap);
    m_specularPrefilterMap.CreateSpecularPrefilterProcedural(m_graphicsDevice.Device(),
                                                             m_commandList.Get(),
                                                             m_descriptorHeapAllocator,
                                                             fallbackSettings,
                                                             kSpecularPrefilterCubeSize,
                                                             kSpecularPrefilterMipCount,
                                                             specularPrefilterUploadHeap);
}

void RtPbrSurveyEngine::ReleaseEnvironmentMapResources()
{
    if (m_environmentDescriptorTable.IsValid())
    {
        ComPtr<ID3D12Resource> resource;
        DescriptorHeapHandle srv;
        m_specularPrefilterMap.Detach(resource, srv);
        m_diffuseIrradianceMap.Detach(resource, srv);
        m_environmentMap.Detach(resource, srv);
        FreeEnvironmentDescriptorTable(m_environmentDescriptorTable);
        m_environmentDescriptorTable = {};
        return;
    }

    m_specularPrefilterMap.Release(m_descriptorHeapAllocator);
    m_diffuseIrradianceMap.Release(m_descriptorHeapAllocator);
    m_environmentMap.Release(m_descriptorHeapAllocator);
}

UINT64 RtPbrSurveyEngine::SignalFenceForQueuedGpuWork()
{
    const UINT64 fenceValue = m_frameResources[m_currentFrameIndex].fenceValue;
    m_graphicsDevice.SignalFence(fenceValue);
    m_frameResources[m_currentFrameIndex].fenceValue++;
    return fenceValue;
}

Engine::DeferredGpuRelease RtPbrSurveyEngine::CreateActiveEnvironmentRelease(UINT64 retireFenceValue)
{
    Engine::DeferredGpuRelease release = {};
    release.retireFenceValue = retireFenceValue;

    ComPtr<ID3D12Resource> environmentMap;
    ComPtr<ID3D12Resource> diffuseIrradianceMap;
    ComPtr<ID3D12Resource> specularPrefilterMap;
    DescriptorHeapHandle environmentSrv;
    DescriptorHeapHandle diffuseIrradianceSrv;
    DescriptorHeapHandle specularPrefilterSrv;

    m_environmentMap.Detach(environmentMap, environmentSrv);
    m_diffuseIrradianceMap.Detach(diffuseIrradianceMap, diffuseIrradianceSrv);
    m_specularPrefilterMap.Detach(specularPrefilterMap, specularPrefilterSrv);

    release.resources.push_back(std::move(environmentMap));
    release.resources.push_back(std::move(diffuseIrradianceMap));
    release.resources.push_back(std::move(specularPrefilterMap));

    release.descriptorHandles = CreateEnvironmentDescriptorHandles(m_environmentDescriptorTable,
                                                                   environmentSrv,
                                                                   diffuseIrradianceSrv,
                                                                   specularPrefilterSrv);

    return release;
}

void RtPbrSurveyEngine::QueueActiveEnvironmentResourcesForRelease(UINT64 retireFenceValue)
{
    Engine::DeferredGpuRelease release = CreateActiveEnvironmentRelease(retireFenceValue);
    m_environmentDescriptorTable = {};

    m_deferredGpuReleaseQueue.Retire(std::move(release));
}

Engine::DeferredGpuRelease RtPbrSurveyEngine::CreateProceduralEnvGenerationRelease(
    UINT64 retireFenceValue,
    ComPtr<ID3D12CommandAllocator> proceduralEnvCommandAllocator)
{
    Engine::DeferredGpuRelease release = {};
    release.retireFenceValue = retireFenceValue;
    release.commandAllocators.push_back(std::move(proceduralEnvCommandAllocator));
    release.descriptorHeaps.push_back(std::move(m_proceduralEnvUavHeap));
    release.resources.push_back(std::move(m_proceduralEnvSettingsBuffer));

    return release;
}

void RtPbrSurveyEngine::QueueProceduralEnvGenerationResourcesForRelease(
    UINT64 retireFenceValue,
    ComPtr<ID3D12CommandAllocator> proceduralEnvCommandAllocator)
{
    Engine::DeferredGpuRelease release =
        CreateProceduralEnvGenerationRelease(retireFenceValue, std::move(proceduralEnvCommandAllocator));
    m_deferredGpuReleaseQueue.Retire(std::move(release));
}

void RtPbrSurveyEngine::CollectDeferredGpuReleases()
{
    const UINT64 completedFenceValue = m_graphicsDevice.CompletedFenceValue();
    m_deferredGpuReleaseQueue.Collect(completedFenceValue, m_descriptorHeapAllocator);
}

std::vector<DescriptorHeapHandle> RtPbrSurveyEngine::CreateEnvironmentDescriptorHandles(
    const EnvironmentDescriptorTable& table,
    DescriptorHeapHandle environmentSrv,
    DescriptorHeapHandle diffuseIrradianceSrv,
    DescriptorHeapHandle specularPrefilterSrv) const
{
    if (table.IsValid())
    {
        return {table.environment, table.diffuseIrradiance, table.specularPrefilter, table.brdfLut};
    }

    return {environmentSrv, diffuseIrradianceSrv, specularPrefilterSrv};
}

auto RtPbrSurveyEngine::AllocateEnvironmentDescriptorTable() -> EnvironmentDescriptorTable
{
    CollectDeferredGpuReleases();
    if (!m_descriptorHeapAllocator.CanAllocContiguous(kEnvironmentDescriptorTableSize))
    {
        WaitForGpu();
        CollectDeferredGpuReleases();
    }
    if (!m_descriptorHeapAllocator.CanAllocContiguous(kEnvironmentDescriptorTableSize))
    {
        ThrowIfFailed(E_OUTOFMEMORY);
    }

    EnvironmentDescriptorTable table = {};
    table.environment = m_descriptorHeapAllocator.AllocContiguous(kEnvironmentDescriptorTableSize);
    table.diffuseIrradiance = m_descriptorHeapAllocator.HandleFromIndex(table.environment.Index + 1);
    table.specularPrefilter = m_descriptorHeapAllocator.HandleFromIndex(table.environment.Index + 2);
    table.brdfLut = m_descriptorHeapAllocator.HandleFromIndex(table.environment.Index + 3);
    return table;
}

void RtPbrSurveyEngine::FreeEnvironmentDescriptorTable(const EnvironmentDescriptorTable& table)
{
    if (!table.IsValid())
    {
        return;
    }

    m_descriptorHeapAllocator.Free(table.brdfLut);
    m_descriptorHeapAllocator.Free(table.specularPrefilter);
    m_descriptorHeapAllocator.Free(table.diffuseIrradiance);
    m_descriptorHeapAllocator.Free(table.environment);
}

void RtPbrSurveyEngine::CreateEnvironmentDescriptorTableSrvs(ID3D12Resource* environmentMap,
                                                              ID3D12Resource* diffuseIrradianceMap,
                                                              ID3D12Resource* specularPrefilterMap,
                                                              const EnvironmentDescriptorTable& table)
{
    auto* device = m_graphicsDevice.Device();

    D3D12_SHADER_RESOURCE_VIEW_DESC cubeSrvDesc = {};
    cubeSrvDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    cubeSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
    cubeSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    cubeSrvDesc.TextureCube.MostDetailedMip = 0;

    cubeSrvDesc.TextureCube.MipLevels = 1;
    device->CreateShaderResourceView(environmentMap, &cubeSrvDesc, table.environment.cpu);
    device->CreateShaderResourceView(diffuseIrradianceMap, &cubeSrvDesc, table.diffuseIrradiance.cpu);

    cubeSrvDesc.TextureCube.MipLevels = kSpecularPrefilterMipCount;
    device->CreateShaderResourceView(specularPrefilterMap, &cubeSrvDesc, table.specularPrefilter.cpu);

    CreateEnvironmentBrdfLutSrv(table);
}

void RtPbrSurveyEngine::CreateEnvironmentBrdfLutSrv(const EnvironmentDescriptorTable& table)
{
    if (!table.IsValid() || m_brdfLut.Resource() == nullptr)
    {
        return;
    }

    D3D12_SHADER_RESOURCE_VIEW_DESC brdfSrvDesc = {};
    brdfSrvDesc.Format = DXGI_FORMAT_R16G16_FLOAT;
    brdfSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    brdfSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    brdfSrvDesc.Texture2D.MipLevels = 1;
    m_graphicsDevice.Device()->CreateShaderResourceView(m_brdfLut.Resource(), &brdfSrvDesc, table.brdfLut.cpu);
}

void RtPbrSurveyEngine::CreateEnvironmentMapResourcesGpu(ComPtr<ID3D12Resource>& diffuseIrradianceUploadHeap,
                                                          ComPtr<ID3D12Resource>& specularPrefilterUploadHeap)
{
    MyDx12Util::ScopedTimer _total("  CreateEnvironmentMapResourcesGpu total");
    (void)diffuseIrradianceUploadHeap;
    (void)specularPrefilterUploadHeap;

    auto* device = m_graphicsDevice.Device();
    auto* commandList = m_commandList.Get();

    Engine::ProceduralEnvironmentSettings settings = m_environmentSettings;
    if (settings.source == Engine::EnvironmentSource::AssetHdr)
    {
        settings.source = Engine::EnvironmentSource::ProceduralSun;
    }

    static constexpr UINT kEnvironmentMapFaceCount = 6;
    static constexpr int kGenerateEnvironment = 0;
    static constexpr int kGenerateDiffuseIrradiance = 1;
    static constexpr int kGenerateSpecularPrefilter = 2;

    ComPtr<ID3D12Resource> environmentMap;
    ComPtr<ID3D12Resource> diffuseIrradianceMap;
    ComPtr<ID3D12Resource> specularPrefilterMap;
    {
        MyDx12Util::ScopedTimer _createRes("    Create texture resources");

        auto createUavCubeResource = [device](UINT size, UINT mipCount, ComPtr<ID3D12Resource>& resource)
        {
            D3D12_RESOURCE_DESC textureDesc = {};
            textureDesc.MipLevels = static_cast<UINT16>(mipCount);
            textureDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            textureDesc.Width = size;
            textureDesc.Height = size;
            textureDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            textureDesc.DepthOrArraySize = kEnvironmentMapFaceCount;
            textureDesc.SampleDesc.Count = 1;
            textureDesc.SampleDesc.Quality = 0;
            textureDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;

            ThrowIfFailed(device->CreateCommittedResource(&CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT),
                                                          D3D12_HEAP_FLAG_NONE,
                                                          &textureDesc,
                                                          D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                                                          nullptr,
                                                          IID_PPV_ARGS(&resource)));
        };

        createUavCubeResource(kEnvironmentMapCubeSize, 1, environmentMap);
        createUavCubeResource(kDiffuseIrradianceCubeSize, 1, diffuseIrradianceMap);
        createUavCubeResource(kSpecularPrefilterCubeSize, kSpecularPrefilterMipCount, specularPrefilterMap);
    }

    struct alignas(16) GpuSettings
    {
        int source;
        int pad0[3];
        DirectX::XMFLOAT4 skyColor;
        DirectX::XMFLOAT4 groundColor;
        DirectX::XMFLOAT4 lightColor;
        DirectX::XMFLOAT4 lightDirection;
        float backgroundIntensity;
        float lightIntensity;
        float lightSize;
        float fillIntensity;
        float colorPanelIntensity;
        float horizonSharpness;
        int outputSize;
        int generationMode;
        float roughness;
        int pad2;
    };

    static_assert(sizeof(GpuSettings) % 16 == 0);
    const UINT gpuSettingsStride = (sizeof(GpuSettings) + 255u) & ~255u;
    const UINT dispatchCount = 2 + kSpecularPrefilterMipCount;
    std::vector<GpuSettings> gpuSettings(dispatchCount);

    auto makeGpuSettings = [&settings](int generationMode, UINT outputSize, float roughness)
    {
        GpuSettings result = {};
        result.source = static_cast<int>(settings.source);
        result.skyColor = DirectX::XMFLOAT4(settings.skyColor.x, settings.skyColor.y, settings.skyColor.z, 0.0f);
        result.groundColor =
            DirectX::XMFLOAT4(settings.groundColor.x, settings.groundColor.y, settings.groundColor.z, 0.0f);
        result.lightColor =
            DirectX::XMFLOAT4(settings.lightColor.x, settings.lightColor.y, settings.lightColor.z, 0.0f);
        result.lightDirection =
            DirectX::XMFLOAT4(settings.lightDirection.x, settings.lightDirection.y, settings.lightDirection.z, 0.0f);
        result.backgroundIntensity = settings.backgroundIntensity;
        result.lightIntensity = settings.lightIntensity;
        result.lightSize = settings.lightSize;
        result.fillIntensity = settings.fillIntensity;
        result.colorPanelIntensity = settings.colorPanelIntensity;
        result.horizonSharpness = settings.horizonSharpness;
        result.outputSize = static_cast<int>(outputSize);
        result.generationMode = generationMode;
        result.roughness = roughness;
        return result;
    };

    gpuSettings[0] = makeGpuSettings(kGenerateEnvironment, kEnvironmentMapCubeSize, 0.0f);
    gpuSettings[1] = makeGpuSettings(kGenerateDiffuseIrradiance, kDiffuseIrradianceCubeSize, 0.0f);
    for (UINT mip = 0; mip < kSpecularPrefilterMipCount; ++mip)
    {
        const UINT mipSize = (std::max)(1u, kSpecularPrefilterCubeSize >> mip);
        const float roughness = kSpecularPrefilterMipCount > 1
                                    ? static_cast<float>(mip) / static_cast<float>(kSpecularPrefilterMipCount - 1)
                                    : 0.0f;
        gpuSettings[2 + mip] = makeGpuSettings(kGenerateSpecularPrefilter, mipSize, roughness);
    }

    {
        MyDx12Util::ScopedTimer _createCb("    Create cbuffer");

        const UINT cbSize = gpuSettingsStride * dispatchCount;
        ThrowIfFailed(device->CreateCommittedResource(&CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD),
                                                      D3D12_HEAP_FLAG_NONE,
                                                      &CD3DX12_RESOURCE_DESC::Buffer(cbSize),
                                                      D3D12_RESOURCE_STATE_GENERIC_READ,
                                                      nullptr,
                                                      IID_PPV_ARGS(&m_proceduralEnvSettingsBuffer)));

        void* mappedData = nullptr;
        ThrowIfFailed(m_proceduralEnvSettingsBuffer->Map(0, nullptr, &mappedData));
        auto* mappedBytes = static_cast<UINT8*>(mappedData);
        for (UINT i = 0; i < dispatchCount; ++i)
        {
            memcpy(mappedBytes + gpuSettingsStride * i, &gpuSettings[i], sizeof(GpuSettings));
        }
        m_proceduralEnvSettingsBuffer->Unmap(0, nullptr);
    }

    D3D12_DESCRIPTOR_HEAP_DESC uavHeapDesc = {};
    uavHeapDesc.NumDescriptors = dispatchCount;
    uavHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    uavHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    ThrowIfFailed(device->CreateDescriptorHeap(&uavHeapDesc, IID_PPV_ARGS(&m_proceduralEnvUavHeap)));

    const UINT uavDescriptorSize = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    const CD3DX12_CPU_DESCRIPTOR_HANDLE uavCpuStart(m_proceduralEnvUavHeap->GetCPUDescriptorHandleForHeapStart());
    const CD3DX12_GPU_DESCRIPTOR_HANDLE uavGpuStart(m_proceduralEnvUavHeap->GetGPUDescriptorHandleForHeapStart());

    auto createTextureCubeUav =
        [device, uavCpuStart, uavDescriptorSize](ID3D12Resource* resource, UINT mip, UINT descriptorIndex)
    {
        D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc = {};
        uavDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        uavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2DARRAY;
        uavDesc.Texture2DArray.MipSlice = mip;
        uavDesc.Texture2DArray.FirstArraySlice = 0;
        uavDesc.Texture2DArray.ArraySize = kEnvironmentMapFaceCount;
        device->CreateUnorderedAccessView(
            resource,
            nullptr,
            &uavDesc,
            CD3DX12_CPU_DESCRIPTOR_HANDLE(uavCpuStart, descriptorIndex, uavDescriptorSize));
    };

    createTextureCubeUav(environmentMap.Get(), 0, 0);
    createTextureCubeUav(diffuseIrradianceMap.Get(), 0, 1);
    for (UINT mip = 0; mip < kSpecularPrefilterMipCount; ++mip)
    {
        createTextureCubeUav(specularPrefilterMap.Get(), mip, 2 + mip);
    }

    ID3D12DescriptorHeap* const descriptorHeaps[] = {m_proceduralEnvUavHeap.Get()};
    commandList->SetComputeRootSignature(m_proceduralEnvRootSignature.Get());
    commandList->SetPipelineState(m_proceduralEnvPipeline.Get());
    commandList->SetDescriptorHeaps(1, descriptorHeaps);

    {
        MyDx12Util::ScopedTimer _dispatch("    Dispatch environment + irradiance + prefilter");

        auto dispatchProceduralEnv = [commandList,
                                      uavGpuStart,
                                      uavDescriptorSize,
                                      settingsBuffer = m_proceduralEnvSettingsBuffer.Get(),
                                      gpuSettingsStride](UINT descriptorIndex, UINT settingsIndex, UINT outputSize)
        {
            const UINT dispatchX = (outputSize + 7) / 8;
            const UINT dispatchY = (outputSize + 7) / 8;
            commandList->SetComputeRootDescriptorTable(
                0, CD3DX12_GPU_DESCRIPTOR_HANDLE(uavGpuStart, descriptorIndex, uavDescriptorSize));
            commandList->SetComputeRootConstantBufferView(
                1, settingsBuffer->GetGPUVirtualAddress() + gpuSettingsStride * settingsIndex);
            commandList->Dispatch(dispatchX, dispatchY, kEnvironmentMapFaceCount);
        };

        dispatchProceduralEnv(0, 0, kEnvironmentMapCubeSize);
        dispatchProceduralEnv(1, 1, kDiffuseIrradianceCubeSize);
        for (UINT mip = 0; mip < kSpecularPrefilterMipCount; ++mip)
        {
            const UINT mipSize = (std::max)(1u, kSpecularPrefilterCubeSize >> mip);
            dispatchProceduralEnv(2 + mip, 2 + mip, mipSize);
        }

        CD3DX12_RESOURCE_BARRIER barriers[] = {
            CD3DX12_RESOURCE_BARRIER::Transition(environmentMap.Get(),
                                                 D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                                                 D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE),
            CD3DX12_RESOURCE_BARRIER::Transition(diffuseIrradianceMap.Get(),
                                                 D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                                                 D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE),
            CD3DX12_RESOURCE_BARRIER::Transition(specularPrefilterMap.Get(),
                                                 D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                                                 D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE),
        };
        commandList->ResourceBarrier(_countof(barriers), barriers);
    }

    m_environmentDescriptorTable = AllocateEnvironmentDescriptorTable();
    CreateEnvironmentDescriptorTableSrvs(environmentMap.Get(),
                                         diffuseIrradianceMap.Get(),
                                         specularPrefilterMap.Get(),
                                         m_environmentDescriptorTable);

    m_environmentMap.Attach(std::move(environmentMap), m_environmentDescriptorTable.environment);
    m_diffuseIrradianceMap.Attach(std::move(diffuseIrradianceMap), m_environmentDescriptorTable.diffuseIrradiance);
    m_specularPrefilterMap.Attach(std::move(specularPrefilterMap), m_environmentDescriptorTable.specularPrefilter);
}

void RtPbrSurveyEngine::ValidateEnvironmentMapDescriptorTable() const
{
    const UINT environmentMapIndex = m_environmentMap.Srv().Index;
    const UINT diffuseIrradianceMapIndex = m_diffuseIrradianceMap.Srv().Index;
    const UINT specularPrefilterMapIndex = m_specularPrefilterMap.Srv().Index;
    const UINT brdfLutIndex =
        m_environmentDescriptorTable.IsValid() ? m_environmentDescriptorTable.brdfLut.Index : m_brdfLut.Srv().Index;
    const bool descriptorsAreContiguous = diffuseIrradianceMapIndex == environmentMapIndex + 1 &&
                                          specularPrefilterMapIndex == diffuseIrradianceMapIndex + 1 &&
                                          brdfLutIndex == specularPrefilterMapIndex + 1;

    WCHAR message[160] = {};
    swprintf_s(message,
               L"Environment descriptor table: env=%u diffuse=%u specular=%u brdf=%u contiguous=%s\n",
               environmentMapIndex,
               diffuseIrradianceMapIndex,
               specularPrefilterMapIndex,
               brdfLutIndex,
               descriptorsAreContiguous ? L"true" : L"false");
    OutputDebugStringW(message);

    assert(descriptorsAreContiguous &&
           "Environment, diffuse irradiance, specular prefilter, and BRDF LUT descriptors must be contiguous.");
}

// Load the sample assets.
void RtPbrSurveyEngine::LoadAssets()
{
    CreateRootSignature();
    CreateProceduralEnvRootSignature();
    CreateHybridReflectionRootSignature();
    CreatePathTracingRootSignature();
    CreateRayQueryShadowRootSignature();
    if (m_rayTracingSupport.IsSupported())
    {
        const ShaderBytecode shader = LoadShaderBytecode(L"shaders_DiffuseEnvironmentVisibility_CSMain.cso");
        m_diffuseEnvironmentVisibilityPass.Create(m_graphicsDevice.Device(),
            CD3DX12_SHADER_BYTECODE(shader.data, shader.size));
    }
    CreateSpecularDebugRayQueryRootSignature();
    CreateRayQueryTlasDebugRootSignature();
    {
        const ShaderBytecode debugLineVs = LoadShaderBytecode(L"shaders_DebugLine_VSMain.cso");
        const ShaderBytecode debugLinePs = LoadShaderBytecode(L"shaders_DebugLine_PSMain.cso");
        m_debugLinePass.Create(
            m_graphicsDevice.Device(),
            CD3DX12_SHADER_BYTECODE(debugLineVs.data, debugLineVs.size),
            CD3DX12_SHADER_BYTECODE(debugLinePs.data, debugLinePs.size), m_backBufferFormat, kFrameCount);
    }
    {
        const ShaderBytecode particleVs = LoadShaderBytecode(L"shaders_Particle_VSMain.cso");
        const ShaderBytecode particlePs = LoadShaderBytecode(L"shaders_Particle_PSMain.cso");
        m_particlePass.Create(
            m_graphicsDevice.Device(),
            CD3DX12_SHADER_BYTECODE(particleVs.data, particleVs.size),
            CD3DX12_SHADER_BYTECODE(particlePs.data, particlePs.size));
#ifdef RTPBRSURVEY_WATER_SURFACE
        m_waterDensityPass.Create(m_graphicsDevice.Device(),
            {particleVs.data, particleVs.size}, {particlePs.data, particlePs.size}, m_backBufferFormat);
#endif
    }
#ifdef RTPBRSURVEY_WATER_SURFACE
    {
        const auto splatVs = LoadShaderBytecode(L"shaders_WaterSurface_SplatVS.cso");
        const auto splatPs = LoadShaderBytecode(L"shaders_WaterSurface_SplatPS.cso");
        const auto fullscreenVs = LoadShaderBytecode(L"shaders_WaterSurface_FullscreenVS.cso");
        const auto filterPs = LoadShaderBytecode(L"shaders_WaterSurface_FilterPS.cso");
        const auto compositePs = LoadShaderBytecode(L"shaders_WaterSurface_CompositePS.cso");
        m_waterSurface.Create(m_graphicsDevice.Device(),
            {splatVs.data, splatVs.size}, {splatPs.data, splatPs.size},
            {fullscreenVs.data, fullscreenVs.size}, {filterPs.data, filterPs.size},
            {compositePs.data, compositePs.size});
        const auto clear = LoadShaderBytecode(L"shaders_WaterMesh_Clear.cso");
        const auto deposit = LoadShaderBytecode(L"shaders_WaterMesh_Deposit.cso");
        const auto clearVertices = LoadShaderBytecode(L"shaders_WaterMesh_ClearVertices.cso");
        const auto marching = LoadShaderBytecode(L"shaders_WaterMesh_MarchingCubes.cso");
        const auto smoothDensity = LoadShaderBytecode(L"shaders_WaterMesh_SmoothDensityPass.cso");
        const auto debugNodes = LoadShaderBytecode(L"shaders_WaterMesh_DebugNodes.cso");
        m_waterMesh.Create(m_graphicsDevice.Device(),
            {clear.data, clear.size}, {deposit.data, deposit.size},
            {clearVertices.data, clearVertices.size}, {marching.data, marching.size},
            {smoothDensity.data, smoothDensity.size}, {debugNodes.data, debugNodes.size});
    }
#endif
    {
        const ShaderBytecode gridVs = LoadShaderBytecode(L"shaders_ProceduralGrid_VSMain.cso");
        const ShaderBytecode gridPs = LoadShaderBytecode(L"shaders_ProceduralGrid_PSMain.cso");
        m_proceduralGridPass.Create(
            m_graphicsDevice.Device(),
            CD3DX12_SHADER_BYTECODE(gridVs.data, gridVs.size),
            CD3DX12_SHADER_BYTECODE(gridPs.data, gridPs.size), m_backBufferFormat);
    }
    {
        const ShaderBytecode svgfTemporal = LoadShaderBytecode(L"shaders_SvgfDenoiser_TemporalMain.cso");
        const ShaderBytecode svgfAtrous = LoadShaderBytecode(L"shaders_SvgfDenoiser_AtrousMain.cso");
        m_svgfDenoiser.Create(m_graphicsDevice.Device(),
                              CD3DX12_SHADER_BYTECODE(svgfTemporal.data, svgfTemporal.size),
                              CD3DX12_SHADER_BYTECODE(svgfAtrous.data, svgfAtrous.size));
    }
    CreateSpecularDebugRayQueryResources();
    CreatePipelineStates();
    CreateGBuffer();
    CreateShadowMask();
    CreateDiffuseEnvironmentVisibility();
    CreateReflectionRayHit();
    CreateReflectionRayColor();
    CreateReflectionRayMaterial();
    CreateReflectionRayEmission();
    CreateInitialCommandList();

    // Close the initial command list so ReloadEnvironmentResources can reset it.
    ThrowIfFailed(m_commandList->Close());

    // Create fence early so WaitForGpu() can be called during resource creation.
    m_graphicsDevice.CreateFence(0);
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
    if (m_rrSeparateCompletionFence)
    {
        ThrowIfFailed(m_graphicsDevice.Device()->CreateFence(
            0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_rrCompletionFence)));
        ThrowIfFailed(m_graphicsDevice.Device()->CreateCommandAllocator(
            D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&m_rrProductionAllocator)));
        ThrowIfFailed(m_graphicsDevice.Device()->CreateCommandList(
            0, D3D12_COMMAND_LIST_TYPE_DIRECT, m_rrProductionAllocator.Get(), nullptr,
            IID_PPV_ARGS(&m_rrProductionCommandList)));
        ThrowIfFailed(m_rrProductionCommandList->Close());
        if (m_rrVerifiedPresent)
        {
            m_rrProductionEvent.reset(CreateEventW(nullptr, FALSE, FALSE, nullptr));
            if (!m_rrProductionEvent)
            {
                ThrowIfFailed(HRESULT_FROM_WIN32(GetLastError()));
            }
        }
    }
#endif
    m_frameResources[m_currentFrameIndex].fenceValue = 1;

    ReloadEnvironmentResources(m_environmentSettings);

    // ReloadEnvironmentResources closes the command list after execution.
    // Reopen for remaining setup commands.
    ThrowIfFailed(m_commandList->Reset(m_frameResources[m_currentFrameIndex].commandAllocator.Get(), nullptr));

    ComPtr<ID3D12Resource> brdfLutUploadHeap;
    m_brdfLut.Create(
        m_graphicsDevice.Device(), m_commandList.Get(), m_descriptorHeapAllocator, kBrdfLutSize, brdfLutUploadHeap);
    CreateEnvironmentBrdfLutSrv(m_environmentDescriptorTable);
    ValidateEnvironmentMapDescriptorTable();
    CreateFrameConstantBuffers();
    ExecuteInitialGpuSetup();
}

void RtPbrSurveyEngine::CreateRootSignature()
{
    Engine::CreateRootSignature(
        m_graphicsDevice.Device(), kTextureDescriptorCapacity, Engine::GBuffer::kCount + 1, m_rootSignature);
}

void RtPbrSurveyEngine::CreateProceduralEnvRootSignature()
{
    CD3DX12_DESCRIPTOR_RANGE1 uavRange = {};
    uavRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0);

    CD3DX12_ROOT_PARAMETER1 rootParameters[2] = {};
    rootParameters[0].InitAsDescriptorTable(1, &uavRange); // g_output (RWTexture2DArray)
    rootParameters[1].InitAsConstantBufferView(0);         // g_settings (b0)

    CD3DX12_VERSIONED_ROOT_SIGNATURE_DESC rootSignatureDesc = {};
    rootSignatureDesc.Init_1_1(_countof(rootParameters), rootParameters, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE);

    ComPtr<ID3DBlob> signature;
    ComPtr<ID3DBlob> error;
    ThrowIfFailed(D3D12SerializeVersionedRootSignature(&rootSignatureDesc, &signature, &error));
    ThrowIfFailed(m_graphicsDevice.Device()->CreateRootSignature(
        0, signature->GetBufferPointer(), signature->GetBufferSize(), IID_PPV_ARGS(&m_proceduralEnvRootSignature)));
}

void RtPbrSurveyEngine::CreateHybridReflectionRootSignature()
{
    static constexpr UINT kHybridReflectionTextureSrvSpace = 8;

    CD3DX12_DESCRIPTOR_RANGE1 uavRange = {};
    uavRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0);

    CD3DX12_DESCRIPTOR_RANGE1 colorUavRange = {};
    colorUavRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 1, 0);

    CD3DX12_DESCRIPTOR_RANGE1 materialUavRange = {};
    materialUavRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 2, 0);

    CD3DX12_DESCRIPTOR_RANGE1 emissionUavRange = {};
    emissionUavRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 3, 0);

    CD3DX12_DESCRIPTOR_RANGE1 tlasSrvRange = {};
    tlasSrvRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0);

    CD3DX12_DESCRIPTOR_RANGE1 depthSrvRange = {};
    depthSrvRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 1, 0);

    CD3DX12_DESCRIPTOR_RANGE1 normalSrvRange = {};
    normalSrvRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 2, 0);

    CD3DX12_DESCRIPTOR_RANGE1 pbrParamsSrvRange = {};
    pbrParamsSrvRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 3, 0);

    CD3DX12_DESCRIPTOR_RANGE1 cameraCbvRange = {};
    cameraCbvRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_CBV, 1, 0, 0);

    CD3DX12_DESCRIPTOR_RANGE1 materialSrvRange = {};
    materialSrvRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 7, 0);

    CD3DX12_DESCRIPTOR_RANGE1 textureSrvRange = {};
    textureSrvRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV,
                         kTextureDescriptorCapacity,
                         0,
                         kHybridReflectionTextureSrvSpace,
                         D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE |
                             D3D12_DESCRIPTOR_RANGE_FLAG_DATA_VOLATILE);

    CD3DX12_DESCRIPTOR_RANGE1 environmentSrvRange = {};
    environmentSrvRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 9, 0);
    CD3DX12_DESCRIPTOR_RANGE1 albedoSrvRange = {};
    albedoSrvRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 10, 0);
    CD3DX12_DESCRIPTOR_RANGE1 roughEnvironmentRgbUavRange = {};
    roughEnvironmentRgbUavRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 4, 0);
    CD3DX12_ROOT_PARAMETER1 rootParameters[19] = {};
    rootParameters[0].InitAsDescriptorTable(1, &uavRange);          // g_reflectionRayHit (u0)
    rootParameters[1].InitAsDescriptorTable(1, &colorUavRange);     // g_reflectionRayColor (u1)
    rootParameters[2].InitAsDescriptorTable(1, &materialUavRange);  // g_reflectionRayMaterial (u2)
    rootParameters[3].InitAsDescriptorTable(1, &emissionUavRange);  // g_reflectionRayEmission (u3)
    rootParameters[4].InitAsDescriptorTable(1, &tlasSrvRange);      // g_tlas (t0)
    rootParameters[5].InitAsDescriptorTable(1, &depthSrvRange);     // g_depth (t1)
    rootParameters[6].InitAsDescriptorTable(1, &normalSrvRange);    // g_normal (t2)
    rootParameters[7].InitAsDescriptorTable(1, &pbrParamsSrvRange); // g_pbrParams (t3)
    rootParameters[8].InitAsDescriptorTable(1, &cameraCbvRange);    // CameraCB (b0)
    rootParameters[9].InitAsShaderResourceView(4, 0);               // g_sceneVertices (t4)
    rootParameters[10].InitAsShaderResourceView(5, 0);              // g_sceneIndices (t5)
    rootParameters[11].InitAsShaderResourceView(6, 0);              // g_instanceData (t6)
    rootParameters[12].InitAsDescriptorTable(1, &materialSrvRange); // g_materialData (t7)
    rootParameters[13].InitAsDescriptorTable(1, &textureSrvRange);  // g_texture[] (t0, space8)
    rootParameters[14].InitAsShaderResourceView(8, 0);              // g_meshRanges (t8)
    rootParameters[15].InitAsConstants(15, 1, 0);                   // ReflectionConstants (b1)
    rootParameters[16].InitAsDescriptorTable(1, &environmentSrvRange);
    rootParameters[17].InitAsDescriptorTable(1, &albedoSrvRange);
    rootParameters[18].InitAsDescriptorTable(1, &roughEnvironmentRgbUavRange);

    D3D12_FEATURE_DATA_ROOT_SIGNATURE featureData = {};
    featureData.HighestVersion = D3D_ROOT_SIGNATURE_VERSION_1_1;
    if (FAILED(m_graphicsDevice.Device()->CheckFeatureSupport(D3D12_FEATURE_ROOT_SIGNATURE, &featureData, sizeof(featureData))))
    {
        featureData.HighestVersion = D3D_ROOT_SIGNATURE_VERSION_1_0;
    }
    const D3D_ROOT_SIGNATURE_VERSION rootSignatureVersion = featureData.HighestVersion;

    CD3DX12_VERSIONED_ROOT_SIGNATURE_DESC rootSignatureDesc = {};
    D3D12_STATIC_SAMPLER_DESC sampler = {};
    sampler.Filter = D3D12_FILTER_ANISOTROPIC;
    sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    sampler.MipLODBias = 0;
    sampler.MaxAnisotropy = 8;
    sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
    sampler.BorderColor = D3D12_STATIC_BORDER_COLOR_TRANSPARENT_BLACK;
    sampler.MinLOD = 0.0f;
    sampler.MaxLOD = D3D12_FLOAT32_MAX;
    sampler.ShaderRegister = 0;
    sampler.RegisterSpace = 0;
    sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    rootSignatureDesc.Init_1_1(
        _countof(rootParameters), rootParameters, 1, &sampler, D3D12_ROOT_SIGNATURE_FLAG_NONE);

    ComPtr<ID3DBlob> signature;
    ComPtr<ID3DBlob> error;
    ThrowIfFailed(D3DX12SerializeVersionedRootSignature(&rootSignatureDesc, rootSignatureVersion, &signature, &error));
    ThrowIfFailed(m_graphicsDevice.Device()->CreateRootSignature(
        0,
        signature->GetBufferPointer(),
        signature->GetBufferSize(),
        IID_PPV_ARGS(&m_hybridReflectionRootSignature)));
}

void RtPbrSurveyEngine::CreatePathTracingRootSignature()
{
    static constexpr UINT kPathTracingTextureSrvSpace = 8;

    CD3DX12_DESCRIPTOR_RANGE1 sceneColorUavRange = {};
    sceneColorUavRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0);
    CD3DX12_DESCRIPTOR_RANGE1 accumulationUavRange = {};
    accumulationUavRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 1, 0);
    CD3DX12_DESCRIPTOR_RANGE1 normalRoughnessUavRange = {};
    normalRoughnessUavRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 2, 0);
    CD3DX12_DESCRIPTOR_RANGE1 viewZUavRange = {};
    viewZUavRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 3, 0);
    CD3DX12_DESCRIPTOR_RANGE1 motionVectorsUavRange = {};
    motionVectorsUavRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 4, 0);
    CD3DX12_DESCRIPTOR_RANGE1 albedoUavRange = {};
    albedoUavRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 5, 0);
    CD3DX12_DESCRIPTOR_RANGE1 diffuseRadianceHitTUavRange = {};
    diffuseRadianceHitTUavRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 6, 0);
    CD3DX12_DESCRIPTOR_RANGE1 specularRadianceHitTUavRange = {};
    specularRadianceHitTUavRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 7, 0);
    CD3DX12_DESCRIPTOR_RANGE1 additionalGuideUavRanges[5] = {};
    for (UINT i = 0; i < _countof(additionalGuideUavRanges); ++i)
    {
        additionalGuideUavRanges[i].Init(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 8 + i, 0);
    }
    CD3DX12_DESCRIPTOR_RANGE1 tlasSrvRange = {};
    tlasSrvRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0);
    CD3DX12_DESCRIPTOR_RANGE1 cameraCbvRange = {};
    cameraCbvRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_CBV, 1, 0, 0);
    CD3DX12_DESCRIPTOR_RANGE1 materialSrvRange = {};
    materialSrvRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 4, 0);
    CD3DX12_DESCRIPTOR_RANGE1 textureSrvRange = {};
    textureSrvRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV,
                         kTextureDescriptorCapacity,
                         0,
                         kPathTracingTextureSrvSpace,
                         D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE |
                             D3D12_DESCRIPTOR_RANGE_FLAG_DATA_VOLATILE);
    CD3DX12_DESCRIPTOR_RANGE1 environmentSrvRange = {};
    environmentSrvRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 6, 0);

    CD3DX12_DESCRIPTOR_RANGE1 lightCbvRange = {};
    lightCbvRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_CBV, 1, 2, 0);

    CD3DX12_DESCRIPTOR_RANGE1 physicalSignalRanges[PathTracingGuideTextureCount - PathTracingGuidePhysicalDiffuse] = {};
    for (UINT i = 0; i < _countof(physicalSignalRanges); ++i)
    {
        // Guide descriptors are allocated as SRV/UAV pairs.
        physicalSignalRanges[i].Init(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 13 + i, 0,
                                     D3D12_DESCRIPTOR_RANGE_FLAG_NONE, 2 * i);
    }
    CD3DX12_ROOT_PARAMETER1 rootParameters[29] = {};
    rootParameters[0].InitAsDescriptorTable(1, &sceneColorUavRange);
    rootParameters[1].InitAsDescriptorTable(1, &accumulationUavRange);
    rootParameters[2].InitAsDescriptorTable(1, &normalRoughnessUavRange);
    rootParameters[3].InitAsDescriptorTable(1, &viewZUavRange);
    rootParameters[4].InitAsDescriptorTable(1, &motionVectorsUavRange);
    rootParameters[5].InitAsDescriptorTable(1, &albedoUavRange);
    rootParameters[6].InitAsDescriptorTable(1, &diffuseRadianceHitTUavRange);
    rootParameters[7].InitAsDescriptorTable(1, &specularRadianceHitTUavRange);
    rootParameters[8].InitAsDescriptorTable(1, &tlasSrvRange);
    rootParameters[9].InitAsDescriptorTable(1, &cameraCbvRange);
    rootParameters[10].InitAsShaderResourceView(1, 0);
    rootParameters[11].InitAsShaderResourceView(2, 0);
    rootParameters[12].InitAsShaderResourceView(3, 0);
    rootParameters[13].InitAsDescriptorTable(1, &materialSrvRange);
    rootParameters[14].InitAsDescriptorTable(1, &textureSrvRange);
    rootParameters[15].InitAsShaderResourceView(5, 0);
    rootParameters[16].InitAsDescriptorTable(1, &environmentSrvRange);
    rootParameters[17].InitAsConstants(26, 1, 0);
    rootParameters[18].InitAsDescriptorTable(1, &lightCbvRange);
    rootParameters[19].InitAsShaderResourceView(7, 0);
    for (UINT i = 0; i < _countof(additionalGuideUavRanges); ++i)
    {
        rootParameters[20 + i].InitAsDescriptorTable(1, &additionalGuideUavRanges[i]);
    }
    rootParameters[25].InitAsDescriptorTable(_countof(physicalSignalRanges), physicalSignalRanges);
    rootParameters[26].InitAsShaderResourceView(8, 0);
    rootParameters[27].InitAsShaderResourceView(9, 0);
    rootParameters[28].InitAsShaderResourceView(10, 0);

    UINT rootSignatureDwords = 0;
    for (const CD3DX12_ROOT_PARAMETER1& parameter : rootParameters)
    {
        switch (parameter.ParameterType)
        {
        case D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE:
            rootSignatureDwords += 1;
            break;
        case D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS:
            rootSignatureDwords += parameter.Constants.Num32BitValues;
            break;
        case D3D12_ROOT_PARAMETER_TYPE_CBV:
        case D3D12_ROOT_PARAMETER_TYPE_SRV:
        case D3D12_ROOT_PARAMETER_TYPE_UAV:
            rootSignatureDwords += 2;
            break;
        default:
            throw std::logic_error("Unknown path tracing root parameter type.");
        }
    }
    if (rootSignatureDwords > 64)
    {
        throw std::logic_error("Path tracing root signature exceeds the 64-DWORD budget.");
    }

    D3D12_STATIC_SAMPLER_DESC sampler = {};
    sampler.Filter = D3D12_FILTER_ANISOTROPIC;
    sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    sampler.MaxAnisotropy = 8;
    sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
    sampler.BorderColor = D3D12_STATIC_BORDER_COLOR_TRANSPARENT_BLACK;
    sampler.MaxLOD = D3D12_FLOAT32_MAX;
    sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    D3D12_FEATURE_DATA_ROOT_SIGNATURE featureData = {};
    featureData.HighestVersion = D3D_ROOT_SIGNATURE_VERSION_1_1;
    if (FAILED(m_graphicsDevice.Device()->CheckFeatureSupport(
            D3D12_FEATURE_ROOT_SIGNATURE, &featureData, sizeof(featureData))))
    {
        featureData.HighestVersion = D3D_ROOT_SIGNATURE_VERSION_1_0;
    }

    CD3DX12_VERSIONED_ROOT_SIGNATURE_DESC rootSignatureDesc = {};
    rootSignatureDesc.Init_1_1(
        _countof(rootParameters), rootParameters, 1, &sampler, D3D12_ROOT_SIGNATURE_FLAG_NONE);
    ComPtr<ID3DBlob> signature;
    ComPtr<ID3DBlob> error;
    ThrowIfFailed(D3DX12SerializeVersionedRootSignature(
        &rootSignatureDesc, featureData.HighestVersion, &signature, &error));
    ThrowIfFailed(m_graphicsDevice.Device()->CreateRootSignature(
        0, signature->GetBufferPointer(), signature->GetBufferSize(), IID_PPV_ARGS(&m_pathTracingRootSignature)));
}

void RtPbrSurveyEngine::CreateRayQueryShadowRootSignature()
{
    CD3DX12_DESCRIPTOR_RANGE1 uavRange = {};
    uavRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0);

    CD3DX12_DESCRIPTOR_RANGE1 tlasSrvRange = {};
    tlasSrvRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0);

    CD3DX12_DESCRIPTOR_RANGE1 depthSrvRange = {};
    depthSrvRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 1, 0);

    CD3DX12_DESCRIPTOR_RANGE1 normalSrvRange = {};
    normalSrvRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 2, 0);

    CD3DX12_DESCRIPTOR_RANGE1 cameraCbvRange = {};
    cameraCbvRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_CBV, 1, 0, 0);

    CD3DX12_ROOT_PARAMETER1 rootParameters[6] = {};
    rootParameters[0].InitAsDescriptorTable(1, &uavRange);       // g_shadowMask (u0)
    rootParameters[1].InitAsDescriptorTable(1, &tlasSrvRange);   // g_tlas (t0)
    rootParameters[2].InitAsDescriptorTable(1, &depthSrvRange);  // g_depth (t1)
    rootParameters[3].InitAsDescriptorTable(1, &normalSrvRange); // g_normal (t2)
    rootParameters[4].InitAsDescriptorTable(1, &cameraCbvRange); // CameraCB (b0)
    rootParameters[5].InitAsConstants(11, 1, 0);                 // ShadowConstants (b1): lightDirection, normalBias, rayTMin, rayTMax, enabled,
                                                                 //                      softShadowEnabled, sampleCount, lightAngularRadius, jitterStrength

    D3D12_FEATURE_DATA_ROOT_SIGNATURE featureData = {};
    featureData.HighestVersion = D3D_ROOT_SIGNATURE_VERSION_1_1;
    if (FAILED(m_graphicsDevice.Device()->CheckFeatureSupport(D3D12_FEATURE_ROOT_SIGNATURE, &featureData, sizeof(featureData))))
    {
        featureData.HighestVersion = D3D_ROOT_SIGNATURE_VERSION_1_0;
    }
    const D3D_ROOT_SIGNATURE_VERSION rootSignatureVersion = featureData.HighestVersion;

    CD3DX12_VERSIONED_ROOT_SIGNATURE_DESC rootSignatureDesc = {};
    rootSignatureDesc.Init_1_1(_countof(rootParameters), rootParameters, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE);

    ComPtr<ID3DBlob> signature;
    ComPtr<ID3DBlob> error;
    ThrowIfFailed(D3DX12SerializeVersionedRootSignature(&rootSignatureDesc, rootSignatureVersion, &signature, &error));
    ThrowIfFailed(m_graphicsDevice.Device()->CreateRootSignature(
        0, signature->GetBufferPointer(), signature->GetBufferSize(), IID_PPV_ARGS(&m_rayQueryShadowRootSignature)));
}

void RtPbrSurveyEngine::CreateSpecularDebugRayQueryRootSignature()
{
    CD3DX12_DESCRIPTOR_RANGE1 tlasSrvRange = {};
    tlasSrvRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0);

    CD3DX12_ROOT_PARAMETER1 rootParameters[3] = {};
    rootParameters[0].InitAsUnorderedAccessView(0);            // g_result (u0)
    rootParameters[1].InitAsDescriptorTable(1, &tlasSrvRange); // g_tlas (t0)
    rootParameters[2].InitAsConstants(8, 0, 0);                // ray origin/tmin, direction/tmax (b0)

    D3D12_FEATURE_DATA_ROOT_SIGNATURE featureData = {};
    featureData.HighestVersion = D3D_ROOT_SIGNATURE_VERSION_1_1;
    if (FAILED(m_graphicsDevice.Device()->CheckFeatureSupport(D3D12_FEATURE_ROOT_SIGNATURE, &featureData, sizeof(featureData))))
    {
        featureData.HighestVersion = D3D_ROOT_SIGNATURE_VERSION_1_0;
    }
    const D3D_ROOT_SIGNATURE_VERSION rootSignatureVersion = featureData.HighestVersion;

    CD3DX12_VERSIONED_ROOT_SIGNATURE_DESC rootSignatureDesc = {};
    rootSignatureDesc.Init_1_1(_countof(rootParameters), rootParameters, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE);

    ComPtr<ID3DBlob> signature;
    ComPtr<ID3DBlob> error;
    ThrowIfFailed(D3DX12SerializeVersionedRootSignature(&rootSignatureDesc, rootSignatureVersion, &signature, &error));
    ThrowIfFailed(m_graphicsDevice.Device()->CreateRootSignature(0,
                                                                 signature->GetBufferPointer(),
                                                                 signature->GetBufferSize(),
                                                                 IID_PPV_ARGS(&m_specularDebugRayQueryRootSignature)));
}

void RtPbrSurveyEngine::CreateRayQueryTlasDebugRootSignature()
{
    CD3DX12_DESCRIPTOR_RANGE1 uavRange = {};
    uavRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0);

    CD3DX12_DESCRIPTOR_RANGE1 tlasSrvRange = {};
    tlasSrvRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0);

    CD3DX12_DESCRIPTOR_RANGE1 depthSrvRange = {};
    depthSrvRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 1, 0);

    CD3DX12_DESCRIPTOR_RANGE1 normalSrvRange = {};
    normalSrvRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 2, 0);

    CD3DX12_DESCRIPTOR_RANGE1 cameraCbvRange = {};
    cameraCbvRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_CBV, 1, 0, 0);

    CD3DX12_ROOT_PARAMETER1 rootParameters[6] = {};
    rootParameters[0].InitAsDescriptorTable(1, &uavRange);       // g_tlasDebug (u0)
    rootParameters[1].InitAsDescriptorTable(1, &tlasSrvRange);   // g_tlas (t0)
    rootParameters[2].InitAsDescriptorTable(1, &depthSrvRange);  // g_depth (t1)
    rootParameters[3].InitAsDescriptorTable(1, &normalSrvRange); // g_normal (t2)
    rootParameters[4].InitAsDescriptorTable(1, &cameraCbvRange); // CameraCB (b0)
    rootParameters[5].InitAsConstants(3, 1, 0);                  // ShadowConstants lightDirection (b1, 3 floats)

    D3D12_FEATURE_DATA_ROOT_SIGNATURE featureData = {};
    featureData.HighestVersion = D3D_ROOT_SIGNATURE_VERSION_1_1;
    if (FAILED(m_graphicsDevice.Device()->CheckFeatureSupport(D3D12_FEATURE_ROOT_SIGNATURE, &featureData, sizeof(featureData))))
    {
        featureData.HighestVersion = D3D_ROOT_SIGNATURE_VERSION_1_0;
    }
    const D3D_ROOT_SIGNATURE_VERSION rootSignatureVersion = featureData.HighestVersion;

    CD3DX12_VERSIONED_ROOT_SIGNATURE_DESC rootSignatureDesc = {};
    rootSignatureDesc.Init_1_1(_countof(rootParameters), rootParameters, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE);

    ComPtr<ID3DBlob> signature;
    ComPtr<ID3DBlob> error;
    ThrowIfFailed(D3DX12SerializeVersionedRootSignature(&rootSignatureDesc, rootSignatureVersion, &signature, &error));
    ThrowIfFailed(m_graphicsDevice.Device()->CreateRootSignature(
        0, signature->GetBufferPointer(), signature->GetBufferSize(), IID_PPV_ARGS(&m_rayQueryTlasDebugRootSignature)));
}

void RtPbrSurveyEngine::CreateSpecularDebugRayQueryResources()
{
    static constexpr UINT64 kResultBufferSize = 32;

    ThrowIfFailed(m_graphicsDevice.Device()->CreateCommittedResource(
        &CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT),
        D3D12_HEAP_FLAG_NONE,
        &CD3DX12_RESOURCE_DESC::Buffer(kResultBufferSize, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS),
        D3D12_RESOURCE_STATE_COMMON,
        nullptr,
        IID_PPV_ARGS(&m_specularDebugRayQueryResult)));
    m_specularDebugRayQueryResult->SetName(L"SpecularDebugRayQuery.Result");

    ThrowIfFailed(m_graphicsDevice.Device()->CreateCommittedResource(
        &CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_READBACK),
        D3D12_HEAP_FLAG_NONE,
        &CD3DX12_RESOURCE_DESC::Buffer(kResultBufferSize),
        D3D12_RESOURCE_STATE_COPY_DEST,
        nullptr,
        IID_PPV_ARGS(&m_specularDebugRayQueryReadback)));
    m_specularDebugRayQueryReadback->SetName(L"SpecularDebugRayQuery.Readback");
}

auto RtPbrSurveyEngine::LoadShaderBytecode(LPCWSTR assetName) -> ShaderBytecode
{
    UINT8* data = nullptr;
    UINT size = 0;
    ThrowIfFailed(ReadDataFromFile(GetShaderFullPath(assetName).c_str(), &data, &size));
    return {data, size};
}

auto RtPbrSurveyEngine::LoadPipelineShaderBytecode() -> PipelineShaderBytecode
{
    PipelineShaderBytecode shaders = {};
    shaders.forward = {LoadShaderBytecode(L"shaders_VSMain.cso"), LoadShaderBytecode(L"shaders_PSMain.cso")};
    shaders.depthPrePass = {LoadShaderBytecode(L"shaders_DepthOnlyVS_VSMain.cso"), {}};
    shaders.gbuffer = {LoadShaderBytecode(L"shaders_GBuffer_VSMain.cso"),
                       LoadShaderBytecode(m_constantGBufferBenchmark ? L"shaders_GBuffer_PSConstant.cso" :
                                                                      L"shaders_GBuffer_PSMain.cso")};
    shaders.gbufferDebug = {LoadShaderBytecode(L"shaders_GBufferDebug_VSMain.cso"),
                            LoadShaderBytecode(L"shaders_GBufferDebug_PSMain.cso")};
    shaders.shadowMaskDebug = {LoadShaderBytecode(L"shaders_ShadowMaskDebug_VSMain.cso"),
                               LoadShaderBytecode(L"shaders_ShadowMaskDebug_PSMain.cso")};
    shaders.diffuseEnvironmentVisibilityDebug = {
        LoadShaderBytecode(L"shaders_DiffuseEnvironmentVisibilityDebug_VSMain.cso"),
        LoadShaderBytecode(L"shaders_DiffuseEnvironmentVisibilityDebug_PSMain.cso")};
    shaders.reflectionRayHitDebug = {LoadShaderBytecode(L"shaders_ReflectionRayHitDebug_VSMain.cso"),
                                     LoadShaderBytecode(L"shaders_ReflectionRayHitDebug_PSMain.cso")};
    shaders.lighting = {LoadShaderBytecode(L"shaders_LightPass_VSMain.cso"),
                        LoadShaderBytecode(L"shaders_LightPass_PSMain.cso")};
    shaders.lightingDebugGradient = {LoadShaderBytecode(L"shaders_LightPassDebugGradient_VSMain.cso"),
                                     LoadShaderBytecode(L"shaders_LightPassDebugGradient_PSMain.cso")};
    shaders.reflectionEvaluate = {LoadShaderBytecode(L"shaders_ReflectionEvaluate_VSMain.cso"),
                                  LoadShaderBytecode(L"shaders_ReflectionEvaluate_PSMain.cso")};
    shaders.rayReconstructionRoughness = {
        LoadShaderBytecode(L"shaders_RayReconstructionRoughness_VSMain.cso"),
        LoadShaderBytecode(L"shaders_RayReconstructionRoughness_PSMain.cso")};
    shaders.rayReconstructionSpecularAlbedo = {
        LoadShaderBytecode(L"shaders_RayReconstructionSpecularAlbedo_VSMain.cso"),
        LoadShaderBytecode(L"shaders_RayReconstructionSpecularAlbedo_PSMain.cso")};
    shaders.rayReconstructionSpecularHitDistance = {
        LoadShaderBytecode(L"shaders_RayReconstructionSpecularHitDistance_VSMain.cso"),
        LoadShaderBytecode(L"shaders_RayReconstructionSpecularHitDistance_PSMain.cso")};
    shaders.temporalReflection = {LoadShaderBytecode(L"shaders_TemporalReflection_VSMain.cso"),
                                  LoadShaderBytecode(L"shaders_TemporalReflection_PSMain.cso")};
    shaders.edgeAwareSpatialReflection = {
        LoadShaderBytecode(L"shaders_EdgeAwareSpatialReflection_VSMain.cso"),
        LoadShaderBytecode(L"shaders_EdgeAwareSpatialReflection_PSMain.cso")};
    shaders.toneMap = {LoadShaderBytecode(L"shaders_ToneMap_VSMain.cso"),
                       LoadShaderBytecode(L"shaders_ToneMap_PSMain.cso")};
    shaders.debugTexturePreview = {LoadShaderBytecode(L"shaders_DebugTexturePreview_VSMain.cso"),
                                   LoadShaderBytecode(L"shaders_DebugTexturePreview_PSMain.cso")};
    shaders.debugBufferPreview = {LoadShaderBytecode(L"shaders_DebugBufferPreview_VSMain.cso"),
                                  LoadShaderBytecode(L"shaders_DebugBufferPreview_PSMain.cso")};
    shaders.hybridReflection = LoadShaderBytecode(L"shaders_HybridReflection_CSMain.cso");
    shaders.pathTracing = LoadShaderBytecode(m_pathTracingClassifiedPathRays
        ? L"shaders_PathTracingClassified_CSMain.cso" : L"shaders_PathTracing_CSMain.cso");
    shaders.pathTracingThinShadows = LoadShaderBytecode(m_pathTracingClassifiedPathRays
        ? L"shaders_PathTracingThinShadowsClassified_CSMain.cso" : L"shaders_PathTracingThinShadows_CSMain.cso");
    shaders.pathTracingNative = LoadShaderBytecode(m_pathTracingClassifiedPathRays
        ? L"shaders_PathTracingNativeClassified_CSMain.cso" : L"shaders_PathTracingNative_CSMain.cso");
    shaders.pathTracingNativeThinShadows = LoadShaderBytecode(m_pathTracingClassifiedPathRays
        ? L"shaders_PathTracingThinShadowsNativeClassified_CSMain.cso" : L"shaders_PathTracingThinShadowsNative_CSMain.cso");
    shaders.proceduralEnv = LoadShaderBytecode(L"shaders_ProceduralEnvMap_CSMain.cso");
    shaders.rayQueryShadow = LoadShaderBytecode(L"shaders_RayQueryShadow_CSMain.cso");
    shaders.specularDebugRayQuery = LoadShaderBytecode(L"shaders_SpecularDebugRayQuery_CSMain.cso");
    shaders.rayQueryTlasDebug = LoadShaderBytecode(L"shaders_RayQueryTlasDebug_CSMain.cso");
    return shaders;
}

#ifdef RTPBRSURVEY_PT_VERTEX_BENCHMARK
void RtPbrSurveyEngine::ConfigurePtVertexBenchmark(bool logEveryFrame)
{
    char order[81] = {};
    const DWORD length = GetEnvironmentVariableA("RTPBRSURVEY_PT_VERTEX_BENCHMARK_ORDER", order, sizeof(order));
    if (length == 0)
    {
        return;
    }
    if (length >= sizeof(order) || !logEveryFrame || !m_pathTracingClassifiedPathRays ||
        !m_pathTracingClassifiedShadows || m_vSyncEnabled)
    {
        throw std::invalid_argument("PT vertex comparison requires a valid order, classified rays and shadows, VSync off, and -LogFPS 1.");
    }

    for (size_t i = 0; i < length; ++i)
    {
        if (order[i] < 'A' || order[i] > 'D')
        {
            throw std::invalid_argument("PT vertex comparison order accepts only A, B, C, and D.");
        }
    }
    m_ptVertexBenchmarkOrder.assign(order, length);
}

bool RtPbrSurveyEngine::FinishPtVertexBenchmarkBlock()
{
    if (m_ptVertexBenchmarkOrder.empty() || m_ptVertexBenchmarkFrame < kPtVertexBlockFrames)
    {
        return false;
    }

    if (m_ptVertexBenchmarkFrame == kPtVertexBlockFrames)
    {
        FlushGpu();
        const auto time = std::chrono::system_clock::now().time_since_epoch();
        std::fprintf(stderr, "[PT Vertex Bench End] block=%zu epochMs=%lld\n",
                     m_ptVertexBenchmarkBlock,
                     static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(time).count()));
        if (m_ptVertexBenchmarkBlock + 1 < m_ptVertexBenchmarkOrder.size())
        {
            ++m_ptVertexBenchmarkBlock;
            m_ptVertexBenchmarkFrame = 0;
        }
    }

    // Ordinary frames retire all outstanding GPU timestamp queries before the app exits.
    return m_ptVertexBenchmarkFrame >= kPtVertexBlockFrames + kFrameCount;
}
#endif

void RtPbrSurveyEngine::CreatePipelineStates()
{
    const PipelineShaderBytecode shaders = LoadPipelineShaderBytecode();
    RegisterPipelineStates(shaders);
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
    m_ptRrLive = std::make_unique<Engine::PathTracingRrLive>();
    const auto validationShader = LoadShaderBytecode(L"shaders_PathTracingRrValidation_CSMain.cso");
    m_ptRrLive->Initialize(m_graphicsDevice.Device(), {validationShader.data, validationShader.size});
#endif
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
    {
        CD3DX12_DESCRIPTOR_RANGE1 reads[Engine::kPathTracingRrLiveSignals.size()], writes[9];
        for (UINT i = 0; i < _countof(reads); ++i)
        {
            reads[i].Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV,
                          1,
                          i,
                          0,
                          D3D12_DESCRIPTOR_RANGE_FLAG_NONE,
                          2 * GetPathTracingGuideIndex(Engine::kPathTracingRrLiveSignals[i]));
        }
        for (UINT i = 0; i < _countof(writes); ++i)
        {
            writes[i].Init(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, i, 0, D3D12_DESCRIPTOR_RANGE_FLAG_NONE, 2 * i);
        }
        CD3DX12_ROOT_PARAMETER1 parameters[3];
        parameters[0].InitAsDescriptorTable(_countof(reads), reads);
        parameters[1].InitAsDescriptorTable(_countof(writes), writes);
        parameters[2].InitAsConstants(41, 0);
        CD3DX12_VERSIONED_ROOT_SIGNATURE_DESC desc;
        desc.Init_1_1(_countof(parameters), parameters);
        ComPtr<ID3DBlob> signature, error;
        ThrowIfFailed(D3DX12SerializeVersionedRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1_0, &signature, &error));
        ThrowIfFailed(m_graphicsDevice.Device()->CreateRootSignature(
            0, signature->GetBufferPointer(), signature->GetBufferSize(), IID_PPV_ARGS(&m_rrConversionRootSignature)));
        const ShaderBytecode shader = LoadShaderBytecode(L"shaders_PathTracingRrConversion_CSMain.cso");
        D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline = {};
        pipeline.pRootSignature = m_rrConversionRootSignature.Get();
        pipeline.CS = CD3DX12_SHADER_BYTECODE(shader.data, shader.size);
        ThrowIfFailed(
            m_graphicsDevice.Device()->CreateComputePipelineState(&pipeline, IID_PPV_ARGS(&m_rrConversionPipeline)));
    }
#endif
#ifdef RTPBRSURVEY_NRD_SDK_DIAGNOSTICS
    try
    {
#endif
#ifdef RTPBRSURVEY_NRD_CONVERSION_DIAGNOSTICS
        const auto& inputs = Engine::kNrdRelaxConversionSignals;
#ifdef RTPBRSURVEY_NRD_SDK_DIAGNOSTICS
        constexpr UINT outputCount = 9;
#elif defined(RTPBRSURVEY_NRD_RECONSTRUCTION_DIAGNOSTICS)
    constexpr UINT outputCount = 7;
#else
    constexpr UINT outputCount = 6;
#endif
    CD3DX12_DESCRIPTOR_RANGE1 inputRanges[Engine::kNrdRelaxConversionSignals.size()],
        outputRanges[outputCount], cameraRange;
    for (UINT i = 0; i < inputs.size(); ++i)
    {
        inputRanges[i].Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, i, 0, D3D12_DESCRIPTOR_RANGE_FLAG_NONE,
                             2 * GetPathTracingGuideIndex(inputs[i]));
    }
    for (UINT i = 0; i < _countof(outputRanges); ++i)
    {
        outputRanges[i].Init(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, i, 0, D3D12_DESCRIPTOR_RANGE_FLAG_NONE, 2 * i);
    }
#ifdef RTPBRSURVEY_NRD_SDK_DIAGNOSTICS
    outputRanges[7].Init(D3D12_DESCRIPTOR_RANGE_TYPE_UAV,
                         1,
                         7,
                         0,
                         D3D12_DESCRIPTOR_RANGE_FLAG_NONE,
                         2 * (PathTracingGuideNrdDiffuseFactor - PathTracingGuideNrdDiffuseCandidate));
    outputRanges[8].Init(D3D12_DESCRIPTOR_RANGE_TYPE_UAV,
                         1,
                         8,
                         0,
                         D3D12_DESCRIPTOR_RANGE_FLAG_NONE,
                         2 * (PathTracingGuideNrdSpecularFactor - PathTracingGuideNrdDiffuseCandidate));
#endif
    cameraRange.Init(D3D12_DESCRIPTOR_RANGE_TYPE_CBV, 1, 0);
    CD3DX12_ROOT_PARAMETER1 parameters[4];
    parameters[0].InitAsDescriptorTable(_countof(inputRanges), inputRanges);
    parameters[1].InitAsDescriptorTable(_countof(outputRanges), outputRanges);
    parameters[2].InitAsDescriptorTable(1, &cameraRange);
    parameters[3].InitAsConstants(12, 1);
    CD3DX12_VERSIONED_ROOT_SIGNATURE_DESC signatureDesc;
    signatureDesc.Init_1_1(4, parameters);
    ComPtr<ID3DBlob> signature, error;
    ThrowIfFailed(
        D3DX12SerializeVersionedRootSignature(&signatureDesc, D3D_ROOT_SIGNATURE_VERSION_1_0, &signature, &error));
    ThrowIfFailed(m_graphicsDevice.Device()->CreateRootSignature(
        0, signature->GetBufferPointer(), signature->GetBufferSize(), IID_PPV_ARGS(&m_nrdConversionRootSignature)));
    const ShaderBytecode conversion = LoadShaderBytecode(L"shaders_NrdConversion_CSMain.cso");
    D3D12_COMPUTE_PIPELINE_STATE_DESC conversionDesc = {};
    conversionDesc.pRootSignature = m_nrdConversionRootSignature.Get();
    conversionDesc.CS = CD3DX12_SHADER_BYTECODE(conversion.data, conversion.size);
    ThrowIfFailed(
        m_graphicsDevice.Device()->CreateComputePipelineState(&conversionDesc, IID_PPV_ARGS(&m_nrdConversionPipeline)));
#endif
#ifdef RTPBRSURVEY_NRD_RECONSTRUCTION_DIAGNOSTICS
    const UINT reconstructionInputs[] = {PathTracingGuideNrdTiles,
                                         PathTracingGuideNrdNormalRoughness,
                                         PathTracingGuideNrdViewZ,
                                         PathTracingGuideNrdSpecularCandidate,
                                         PathTracingGuideNrdDiffuseCandidate};
    CD3DX12_DESCRIPTOR_RANGE1 reconstructionReads[5], reconstructionWrites[2];
    for (UINT i = 0; i < _countof(reconstructionReads); ++i)
    {
        reconstructionReads[i].Init(
            D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, i, 0, D3D12_DESCRIPTOR_RANGE_FLAG_NONE, 2 * reconstructionInputs[i]);
    }
    for (UINT i = 0; i < _countof(reconstructionWrites); ++i)
    {
        reconstructionWrites[i].Init(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, i, 0, D3D12_DESCRIPTOR_RANGE_FLAG_NONE, 2 * i);
    }
    CD3DX12_ROOT_PARAMETER1 reconstructionParameters[3];
    reconstructionParameters[0].InitAsDescriptorTable(5, reconstructionReads);
    reconstructionParameters[1].InitAsDescriptorTable(2, reconstructionWrites);
    reconstructionParameters[2].InitAsConstantBufferView(0, 1);
    CD3DX12_VERSIONED_ROOT_SIGNATURE_DESC reconstructionSignatureDesc;
    reconstructionSignatureDesc.Init_1_1(3, reconstructionParameters);
    ComPtr<ID3DBlob> reconstructionSignature, reconstructionError;
    ThrowIfFailed(D3DX12SerializeVersionedRootSignature(
        &reconstructionSignatureDesc, D3D_ROOT_SIGNATURE_VERSION_1_0, &reconstructionSignature, &reconstructionError));
    ThrowIfFailed(m_graphicsDevice.Device()->CreateRootSignature(0,
                                                                 reconstructionSignature->GetBufferPointer(),
                                                                 reconstructionSignature->GetBufferSize(),
                                                                 IID_PPV_ARGS(&m_nrdReconstructionRootSignature)));
    const ShaderBytecode reconstruction = LoadShaderBytecode(L"shaders_NrdReconstruction_main.cso");
    D3D12_COMPUTE_PIPELINE_STATE_DESC reconstructionDesc = {};
    reconstructionDesc.pRootSignature = m_nrdReconstructionRootSignature.Get();
    reconstructionDesc.CS = CD3DX12_SHADER_BYTECODE(reconstruction.data, reconstruction.size);
    ThrowIfFailed(m_graphicsDevice.Device()->CreateComputePipelineState(&reconstructionDesc,
                                                                        IID_PPV_ARGS(&m_nrdReconstructionPipeline)));
    const UINT admissionInputs[] = {PathTracingGuideNrdReconstructedDiffuse,
                                    PathTracingGuideNrdReconstructedSpecular,
                                    PathTracingGuideDenoiserDiffuseDistance,
                                    PathTracingGuideDenoiserSpecularDistance,
                                    PathTracingGuideNrdValidity,
                                    PathTracingGuideNrdViewZ};
    CD3DX12_DESCRIPTOR_RANGE1 admissionReads[6], admissionWrites[4];
    for (UINT i = 0; i < _countof(admissionReads); ++i)
    {
        admissionReads[i].Init(
            D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, i, 0, D3D12_DESCRIPTOR_RANGE_FLAG_NONE, 2 * admissionInputs[i]);
    }
    for (UINT i = 0; i < _countof(admissionWrites); ++i)
    {
        admissionWrites[i].Init(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, i, 0, D3D12_DESCRIPTOR_RANGE_FLAG_NONE, 2 * i);
    }
    CD3DX12_ROOT_PARAMETER1 admissionParameters[3];
    admissionParameters[0].InitAsDescriptorTable(6, admissionReads);
    admissionParameters[1].InitAsDescriptorTable(4, admissionWrites);
    admissionParameters[2].InitAsConstants(2, 0);
    CD3DX12_VERSIONED_ROOT_SIGNATURE_DESC admissionSignatureDesc;
    admissionSignatureDesc.Init_1_1(3, admissionParameters);
    ComPtr<ID3DBlob> admissionSignature, admissionError;
    ThrowIfFailed(D3DX12SerializeVersionedRootSignature(
        &admissionSignatureDesc, D3D_ROOT_SIGNATURE_VERSION_1_0, &admissionSignature, &admissionError));
    ThrowIfFailed(m_graphicsDevice.Device()->CreateRootSignature(0,
                                                                 admissionSignature->GetBufferPointer(),
                                                                 admissionSignature->GetBufferSize(),
                                                                 IID_PPV_ARGS(&m_nrdAdmissionRootSignature)));
    const ShaderBytecode admission = LoadShaderBytecode(L"shaders_NrdAdmission_CSMain.cso");
    D3D12_COMPUTE_PIPELINE_STATE_DESC admissionDesc = {};
    admissionDesc.pRootSignature = m_nrdAdmissionRootSignature.Get();
    admissionDesc.CS = CD3DX12_SHADER_BYTECODE(admission.data, admission.size);
    ThrowIfFailed(
        m_graphicsDevice.Device()->CreateComputePipelineState(&admissionDesc, IID_PPV_ARGS(&m_nrdAdmissionPipeline)));
#ifdef RTPBRSURVEY_NRD_SDK_DIAGNOSTICS
    m_nrdGpu = std::make_unique<Engine::NrdRelaxD3D12>();
    m_nrdGpu->Initialize(m_graphicsDevice.Device(),
                         m_nrdInjectInitializationFailure
                             ? std::filesystem::path(L"nrd-missing-manifest-for-validation")
                             : std::filesystem::path(GetShaderFullPath(L"nrd-relax-manifest.txt")).parent_path(),
                         kFrameCount, m_nrdPrepass, m_nrdAntilagDisabled);
    const UINT compositionInputs[] = {PathTracingGuideNrdOutputDiffuse,
                                      PathTracingGuideNrdOutputSpecular,
                                      PathTracingGuideNrdDiffuseFactor,
                                      PathTracingGuideNrdSpecularFactor,
                                      PathTracingGuideStableRadiance,
                                      PathTracingGuideBackgroundRadiance,
                                      UINT_MAX,
                                      PathTracingGuideNrdInputAdmission};
    CD3DX12_DESCRIPTOR_RANGE1 compositionReads[8], compositionWrites[2];
    for (UINT i = 0; i < _countof(compositionInputs); ++i)
    {
        const UINT offset = compositionInputs[i] == UINT_MAX ? 2 : 2 * (2 + compositionInputs[i]);
        compositionReads[i].Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, i, 0, D3D12_DESCRIPTOR_RANGE_FLAG_NONE, offset);
    }
    for (UINT i = 0; i < 2; ++i)
    {
        compositionWrites[i].Init(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, i, 0, D3D12_DESCRIPTOR_RANGE_FLAG_NONE, 2 * i);
    }
    CD3DX12_ROOT_PARAMETER1 compositionParameters[3];
    compositionParameters[0].InitAsDescriptorTable(8, compositionReads);
    compositionParameters[1].InitAsDescriptorTable(2, compositionWrites);
    compositionParameters[2].InitAsConstants(3, 0);
    CD3DX12_VERSIONED_ROOT_SIGNATURE_DESC compositionRoot;
    compositionRoot.Init_1_1(3, compositionParameters);
    ComPtr<ID3DBlob> compositionSignature, compositionError;
    ThrowIfFailed(D3DX12SerializeVersionedRootSignature(
        &compositionRoot, D3D_ROOT_SIGNATURE_VERSION_1_0, &compositionSignature, &compositionError));
    ThrowIfFailed(m_graphicsDevice.Device()->CreateRootSignature(0,
                                                                 compositionSignature->GetBufferPointer(),
                                                                 compositionSignature->GetBufferSize(),
                                                                 IID_PPV_ARGS(&m_nrdCompositionRootSignature)));
    const ShaderBytecode composition = LoadShaderBytecode(L"shaders_NrdComposition_CSMain.cso");
    D3D12_COMPUTE_PIPELINE_STATE_DESC compositionDesc = {};
    compositionDesc.pRootSignature = m_nrdCompositionRootSignature.Get();
    compositionDesc.CS = CD3DX12_SHADER_BYTECODE(composition.data, composition.size);
    ThrowIfFailed(m_graphicsDevice.Device()->CreateComputePipelineState(&compositionDesc,
                                                                        IID_PPV_ARGS(&m_nrdCompositionPipeline)));
#endif
#endif
#ifdef RTPBRSURVEY_NRD_SDK_DIAGNOSTICS
    }
    catch (const std::exception& error)
    {
        const auto* deviceError = dynamic_cast<const HrException*>(&error);
        if (deviceError != nullptr && Engine::IsNrdFatalDeviceResult(deviceError->Error()))
            throw;
        ThrowIfFailed(m_graphicsDevice.Device()->GetDeviceRemovedReason());
        m_nrdFailureReason = std::string("initialization: ") + error.what();
        ++m_nrdFailureCount;
        m_nrdGpu.reset();
        m_nrdConversionPipeline.Reset();
        m_nrdReconstructionPipeline.Reset();
        m_nrdAdmissionPipeline.Reset();
        m_nrdCompositionPipeline.Reset();
        OutputDebugStringA(("[NRD fallback] " + m_nrdFailureReason + "\n").c_str());
    }
#endif

    D3D12_COMPUTE_PIPELINE_STATE_DESC computeDesc = {};
    computeDesc.pRootSignature = m_proceduralEnvRootSignature.Get();
    computeDesc.CS = CD3DX12_SHADER_BYTECODE(shaders.proceduralEnv.data, shaders.proceduralEnv.size);
    ThrowIfFailed(
        m_graphicsDevice.Device()->CreateComputePipelineState(&computeDesc, IID_PPV_ARGS(&m_proceduralEnvPipeline)));

    D3D12_COMPUTE_PIPELINE_STATE_DESC hybridReflectionDesc = {};
    hybridReflectionDesc.pRootSignature = m_hybridReflectionRootSignature.Get();
    hybridReflectionDesc.CS = CD3DX12_SHADER_BYTECODE(shaders.hybridReflection.data, shaders.hybridReflection.size);
    ThrowIfFailed(m_graphicsDevice.Device()->CreateComputePipelineState(
        &hybridReflectionDesc,
        IID_PPV_ARGS(&m_hybridReflectionPipeline)));

    if (m_rayTracingSupport.Tier() >= D3D12_RAYTRACING_TIER_1_1)
    {
        D3D12_COMPUTE_PIPELINE_STATE_DESC pathTracingDesc = {};
        pathTracingDesc.pRootSignature = m_pathTracingRootSignature.Get();
        pathTracingDesc.CS = CD3DX12_SHADER_BYTECODE(shaders.pathTracing.data, shaders.pathTracing.size);
        ThrowIfFailed(m_graphicsDevice.Device()->CreateComputePipelineState(
            &pathTracingDesc, IID_PPV_ARGS(&m_pathTracingPipeline)));
        pathTracingDesc.CS = CD3DX12_SHADER_BYTECODE(shaders.pathTracingThinShadows.data, shaders.pathTracingThinShadows.size);
        ThrowIfFailed(m_graphicsDevice.Device()->CreateComputePipelineState(
            &pathTracingDesc, IID_PPV_ARGS(&m_pathTracingThinShadowPipeline)));
        pathTracingDesc.CS = CD3DX12_SHADER_BYTECODE(shaders.pathTracingNative.data, shaders.pathTracingNative.size);
        ThrowIfFailed(m_graphicsDevice.Device()->CreateComputePipelineState(
            &pathTracingDesc, IID_PPV_ARGS(&m_pathTracingNativePipeline)));
        pathTracingDesc.CS = CD3DX12_SHADER_BYTECODE(
            shaders.pathTracingNativeThinShadows.data, shaders.pathTracingNativeThinShadows.size);
        ThrowIfFailed(m_graphicsDevice.Device()->CreateComputePipelineState(
            &pathTracingDesc, IID_PPV_ARGS(&m_pathTracingNativeThinShadowPipeline)));
#ifdef RTPBRSURVEY_PT_VERTEX_BENCHMARK
        if (!m_ptVertexBenchmarkOrder.empty())
        {
            m_ptVertexBenchmarkVariants[0].native = m_pathTracingNativePipeline;
            m_ptVertexBenchmarkVariants[0].thinShadows = m_pathTracingNativeThinShadowPipeline;
            const auto createVariant = [&](LPCWSTR name, ComPtr<ID3D12PipelineState>& pipeline)
            {
                const ShaderBytecode shader = LoadShaderBytecode(name);
                pathTracingDesc.CS = CD3DX12_SHADER_BYTECODE(shader.data, shader.size);
                const HRESULT result = m_graphicsDevice.Device()->CreateComputePipelineState(
                    &pathTracingDesc, IID_PPV_ARGS(&pipeline));
                std::free(const_cast<uint8_t*>(shader.data));
                ThrowIfFailed(result);
            };
            createVariant(L"PtPackSnorm16NativeClassified.cso", m_ptVertexBenchmarkVariants[1].native);
            createVariant(L"PtPackSnorm16ThinNativeClassified.cso", m_ptVertexBenchmarkVariants[1].thinShadows);
            createVariant(L"PtPackSnorm8NativeClassified.cso", m_ptVertexBenchmarkVariants[2].native);
            createVariant(L"PtPackSnorm8ThinNativeClassified.cso", m_ptVertexBenchmarkVariants[2].thinShadows);
            std::fprintf(stderr, "[PT Vertex Bench PSO] shaders=6 psos=6 classified=1\n");
        }
#endif
    }

    D3D12_COMPUTE_PIPELINE_STATE_DESC rayQueryShadowDesc = {};
    rayQueryShadowDesc.pRootSignature = m_rayQueryShadowRootSignature.Get();
    rayQueryShadowDesc.CS = CD3DX12_SHADER_BYTECODE(shaders.rayQueryShadow.data, shaders.rayQueryShadow.size);
    ThrowIfFailed(m_graphicsDevice.Device()->CreateComputePipelineState(&rayQueryShadowDesc,
                                                                         IID_PPV_ARGS(&m_rayQueryShadowPipeline)));

    D3D12_COMPUTE_PIPELINE_STATE_DESC specularDebugRayQueryDesc = {};
    specularDebugRayQueryDesc.pRootSignature = m_specularDebugRayQueryRootSignature.Get();
    specularDebugRayQueryDesc.CS =
        CD3DX12_SHADER_BYTECODE(shaders.specularDebugRayQuery.data, shaders.specularDebugRayQuery.size);
    ThrowIfFailed(m_graphicsDevice.Device()->CreateComputePipelineState(
        &specularDebugRayQueryDesc,
        IID_PPV_ARGS(&m_specularDebugRayQueryPipeline)));

    D3D12_COMPUTE_PIPELINE_STATE_DESC rayQueryTlasDebugDesc = {};
    rayQueryTlasDebugDesc.pRootSignature = m_rayQueryTlasDebugRootSignature.Get();
    rayQueryTlasDebugDesc.CS = CD3DX12_SHADER_BYTECODE(shaders.rayQueryTlasDebug.data, shaders.rayQueryTlasDebug.size);
    ThrowIfFailed(m_graphicsDevice.Device()->CreateComputePipelineState(&rayQueryTlasDebugDesc,
                                                                         IID_PPV_ARGS(&m_rayQueryTlasDebugPipeline)));
}

void RtPbrSurveyEngine::RegisterPipelineStates(const PipelineShaderBytecode& shaders)
{
    // Define the vertex input layout.
    D3D12_INPUT_ELEMENT_DESC inputElementDescs[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 20, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TANGENT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 32, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"MATERIALID", 0, DXGI_FORMAT_R32_UINT, 0, 48, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0}};

    D3D12_INPUT_ELEMENT_DESC depthLayout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0}};
    const InputLayoutDefinition meshInputLayout = {inputElementDescs, _countof(inputElementDescs)};
    const InputLayoutDefinition depthInputLayout = {depthLayout, _countof(depthLayout)};

    //
    // Forward Pass PSO
    //
    D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc = {};
    RegisterForwardPipeline(
        psoDesc,
        {Pipe::Forward, meshInputLayout, shaders.forward, DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_D32_FLOAT});

    //
    // GBuffer PSO
    //
    RegisterGBufferPipeline(psoDesc, {Pipe::GBuffer, meshInputLayout, shaders.gbuffer});
    {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC maskBase = psoDesc;
        maskBase.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        maskBase.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
        RegisterGBufferPipeline(maskBase,
            {"MaterialHighlightMask", meshInputLayout,
             {LoadShaderBytecode(L"shaders_MaterialHighlightMask_VSMain.cso"),
              LoadShaderBytecode(L"shaders_MaterialHighlightMask_PSMain.cso")}});
    }

    // Light Pass PSO, ToneMap PSO, GBuffer Debug PSO
    RegisterFullscreenPipelines(
        psoDesc,
        {{Pipe::Lighting, shaders.lighting, DXGI_FORMAT_R16G16B16A16_FLOAT},
         {Pipe::LightingDebugGradient, shaders.lightingDebugGradient, DXGI_FORMAT_R16G16B16A16_FLOAT},
         {Pipe::ReflectionEvaluate,
          shaders.reflectionEvaluate,
          DXGI_FORMAT_R16G16B16A16_FLOAT,
          {DXGI_FORMAT_R16G16B16A16_FLOAT},
          1},
         {Pipe::RayReconstructionRoughness, shaders.rayReconstructionRoughness, DXGI_FORMAT_R8_UNORM},
         {Pipe::RayReconstructionSpecularAlbedo,
          shaders.rayReconstructionSpecularAlbedo,
          DXGI_FORMAT_R16G16B16A16_FLOAT},
         {Pipe::RayReconstructionSpecularHitDistance,
          shaders.rayReconstructionSpecularHitDistance,
          DXGI_FORMAT_R16_FLOAT},
         {Pipe::TemporalReflection,
          shaders.temporalReflection,
          DXGI_FORMAT_R16G16B16A16_FLOAT,
          {DXGI_FORMAT_R32_FLOAT,
           DXGI_FORMAT_R16G16B16A16_FLOAT,
           DXGI_FORMAT_R16G16B16A16_FLOAT,
           DXGI_FORMAT_R32G32_FLOAT,
           DXGI_FORMAT_R16_FLOAT},
          5},
         {Pipe::EdgeAwareSpatialReflection,
          shaders.edgeAwareSpatialReflection,
          DXGI_FORMAT_R16G16B16A16_FLOAT},
         {Pipe::ToneMap, shaders.toneMap, m_backBufferFormat},
         {Pipe::GBufferDebug, shaders.gbufferDebug, DXGI_FORMAT_R16G16B16A16_FLOAT},
         {Pipe::ReflectionRayHitDebug, shaders.reflectionRayHitDebug, DXGI_FORMAT_R16G16B16A16_FLOAT},
         {Pipe::ShadowMaskDebug, shaders.shadowMaskDebug, DXGI_FORMAT_R16G16B16A16_FLOAT},
         {Pipe::DiffuseEnvironmentVisibilityDebug, shaders.diffuseEnvironmentVisibilityDebug, DXGI_FORMAT_R16G16B16A16_FLOAT},
         {Pipe::DebugTexturePreview, shaders.debugTexturePreview, DXGI_FORMAT_R16G16B16A16_FLOAT},
         {Pipe::DebugBufferPreview, shaders.debugBufferPreview, DXGI_FORMAT_R16G16B16A16_FLOAT}});

    //
    // Depth PrePass PSO
    //
    RegisterDepthPrePassPipeline(psoDesc, {Pipe::DepthPrePass, depthInputLayout, shaders.depthPrePass});
}

void RtPbrSurveyEngine::CreateInitialCommandList()
{
    for (FrameResource& frame : m_frameResources)
    {
        ThrowIfFailed(m_graphicsDevice.Device()->CreateCommandList(
            0, D3D12_COMMAND_LIST_TYPE_DIRECT, frame.commandAllocator.Get(), nullptr,
            IID_PPV_ARGS(&frame.commandList)));
        ThrowIfFailed(frame.commandList->Close());
    }
    ThrowIfFailed(
        m_graphicsDevice.Device()->CreateCommandList(0,
                                                     D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                     m_frameResources[m_currentFrameIndex].commandAllocator.Get(),
                                                     GetPipelineState(PipelineId(Pipe::Forward)),
                                                     IID_PPV_ARGS(&m_commandList)));
}

void RtPbrSurveyEngine::CreateSceneGeometryBuffers(std::vector<ComPtr<ID3D12Resource>>& uploads)
{
    m_emissiveSourceMesh = nullptr;
    assert(m_scene.mesh != nullptr);
    const Engine::SceneMesh& mesh = m_nrdGeometrySnapshot.CaptureUpload(*m_scene.mesh);
    assert(!mesh.vertices.empty());

    m_indexCountPerInstance = static_cast<UINT>(mesh.indices.size());
    m_vertexCountPerInstance = static_cast<UINT>(mesh.vertices.size());
    m_usesIndexedDraw = m_indexCountPerInstance > 0;
    m_sceneHasMaterials = !m_scene.mesh->materials.empty();
    m_sceneMeshRanges = mesh.ranges;
    if (m_sceneMeshRanges.empty())
    {
        m_sceneMeshRanges.push_back(
            {0, static_cast<UINT>(mesh.vertices.size()), 0, static_cast<UINT>(mesh.indices.size())});
    }
    m_accelerationStructureMeshes.clear();
    m_accelerationStructureMeshes.reserve(m_sceneMeshRanges.size());
    const auto& materials = m_scene.mesh->materials;
    const bool classifyOpacity = (m_pathTracingClassifiedShadows || m_pathTracingClassifiedPathRays) &&
        std::any_of(materials.begin(), materials.end(),
            [](const Engine::SceneMaterial& material) { return material.alphaMask; });
    for (const Engine::SceneMesh::Range& range : m_sceneMeshRanges)
    {
        if (static_cast<size_t>(range.firstVertex) + range.vertexCount > mesh.vertices.size() ||
            static_cast<size_t>(range.firstIndex) + range.indexCount > mesh.indices.size())
        {
            throw std::out_of_range("Scene mesh range exceeds packed geometry buffers.");
        }
        m_accelerationStructureMeshes.push_back(Engine::BuildAccelerationStructureMesh(
            *m_scene.mesh, {range.firstVertex, range.vertexCount, range.firstIndex, range.indexCount}, classifyOpacity));
    }
    const UINT vertexBufferSize = static_cast<UINT>(sizeof(Engine::SceneVertex) * mesh.vertices.size());

    const auto createStaticBuffer = [this, &uploads](const void* data, UINT bytes, ComPtr<ID3D12Resource>& destination)
    {
        ComPtr<ID3D12Resource> staging;
        MyDx12Util::CreateUploadBuffer(m_graphicsDevice.Device(), bytes, staging);
        void* mapped = nullptr;
        const CD3DX12_RANGE noRead(0, 0);
        ThrowIfFailed(staging->Map(0, &noRead, &mapped));
        memcpy(mapped, data, bytes);
        staging->Unmap(0, nullptr);
        const CD3DX12_HEAP_PROPERTIES heap(D3D12_HEAP_TYPE_DEFAULT);
        const auto desc = CD3DX12_RESOURCE_DESC::Buffer(bytes);
        ThrowIfFailed(m_graphicsDevice.Device()->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE,
            &desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&destination)));
        m_commandList->CopyBufferRegion(destination.Get(), 0, staging.Get(), 0, bytes);
        // GENERIC_READ covers IA vertex/index input and DXR/shader geometry reads.
        const auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(destination.Get(),
            D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_GENERIC_READ);
        m_commandList->ResourceBarrier(1, &barrier);
        uploads.push_back(std::move(staging));
    };
    createStaticBuffer(mesh.vertices.data(), vertexBufferSize, m_vertexBuffer);
    const CD3DX12_RANGE readRange(0, 0);

    // Initialize the vertex buffer view.
    m_vertexBufferView.BufferLocation = m_vertexBuffer->GetGPUVirtualAddress();
    m_vertexBufferView.StrideInBytes = sizeof(Engine::SceneVertex);
    m_vertexBufferView.SizeInBytes = vertexBufferSize;

    if (m_usesIndexedDraw)
    {
        const UINT indexBufferSize = static_cast<UINT>(mesh.indices.size() * sizeof(uint32_t));

        createStaticBuffer(mesh.indices.data(), indexBufferSize, m_indexBuffer);

        m_indexBufferView.BufferLocation = m_indexBuffer->GetGPUVirtualAddress();
        m_indexBufferView.Format = DXGI_FORMAT_R32_UINT;
        m_indexBufferView.SizeInBytes = indexBufferSize;
    }

    // SceneRayQuery.hlsli reads five DWORDs per mesh, followed by the primitive bases for its extra geometries.
    struct RayQueryMeshRange
    {
        Engine::SceneMesh::Range range;
        UINT primitiveBasesByteOffset;
    };
    static_assert(sizeof(RayQueryMeshRange) == 5 * sizeof(UINT));
    const size_t meshHeaderBytes = sizeof(RayQueryMeshRange) * m_sceneMeshRanges.size();
    std::vector<RayQueryMeshRange> meshHeaders;
    meshHeaders.reserve(m_sceneMeshRanges.size());
    std::vector<UINT> primitiveBases;
    for (size_t meshIndex = 0; meshIndex < m_sceneMeshRanges.size(); ++meshIndex)
    {
        const auto& geometries = m_accelerationStructureMeshes[meshIndex].geometries;
        const size_t offset = meshHeaderBytes + primitiveBases.size() * sizeof(UINT);
        if (offset > (std::numeric_limits<UINT>::max)())
        {
            throw std::overflow_error("Ray query mesh ranges exceed upload buffer capacity.");
        }
        meshHeaders.push_back({m_sceneMeshRanges[meshIndex], static_cast<UINT>(offset)});
        for (size_t geometryIndex = 1; geometryIndex < geometries.size(); ++geometryIndex)
        {
            primitiveBases.push_back(geometries[geometryIndex].primitiveBase);
        }
    }
    const size_t meshRangeBufferSize = meshHeaderBytes + primitiveBases.size() * sizeof(UINT);
    if (meshRangeBufferSize > (std::numeric_limits<UINT>::max)())
    {
        throw std::overflow_error("Ray query mesh ranges exceed upload buffer capacity.");
    }
    MyDx12Util::CreateUploadBuffer(
        m_graphicsDevice.Device(), static_cast<UINT>(meshRangeBufferSize), m_meshRangeBuffer);
    UINT8* meshRangeData = nullptr;
    ThrowIfFailed(m_meshRangeBuffer->Map(0, &readRange, reinterpret_cast<void**>(&meshRangeData)));
    memcpy(meshRangeData, meshHeaders.data(), meshHeaderBytes);
    if (!primitiveBases.empty())
    {
        memcpy(meshRangeData + meshHeaderBytes, primitiveBases.data(), primitiveBases.size() * sizeof(UINT));
    }
    m_meshRangeBuffer->Unmap(0, nullptr);

    m_pathTracingVertexBuffer.Reset();
    m_pathTracingIndexBuffer.Reset();
    m_pathTracingVertexCount = 0;
#ifdef RTPBRSURVEY_PT_VERTEX_BENCHMARK
    for (auto& variant : m_ptVertexBenchmarkVariants)
    {
        variant.vertices.Reset();
    }
#endif
    const auto ptGeometry = Engine::BuildPathTracingTangentGeometry(*m_scene.mesh);
    const bool useCornerTangents = ptGeometry.generatedCornerCount > 0;
    if constexpr (RTPBRSURVEY_PT_VERTEX_FORMAT == RTPBRSURVEY_PT_VERTEX_SHIPPING)
    {
        if (useCornerTangents)
        {
            const auto upload = [this](const void* data, size_t bytes, ComPtr<ID3D12Resource>& resource)
            {
                if (bytes > (std::numeric_limits<UINT>::max)())
                {
                    throw std::overflow_error("PT tangent geometry exceeds upload buffer capacity.");
                }
                MyDx12Util::CreateUploadBuffer(m_graphicsDevice.Device(), static_cast<UINT>(bytes), resource);
                void* mapped = nullptr;
                const CD3DX12_RANGE noRead(0, 0);
                ThrowIfFailed(resource->Map(0, &noRead, &mapped));
                memcpy(mapped, data, bytes);
                resource->Unmap(0, nullptr);
            };
            upload(ptGeometry.vertices.data(), ptGeometry.vertices.size() * sizeof(Engine::SceneVertex),
                   m_pathTracingVertexBuffer);
            upload(ptGeometry.indices.data(), ptGeometry.indices.size() * sizeof(uint32_t), m_pathTracingIndexBuffer);
            m_pathTracingVertexCount = static_cast<UINT>(ptGeometry.vertices.size());
        }
        return;
    }

    const auto& ptVertices = useCornerTangents ? ptGeometry.vertices : mesh.vertices;
    const auto uploadDefault = [&createStaticBuffer](const auto& data, ComPtr<ID3D12Resource>& resource)
    {
        using Element = typename std::decay_t<decltype(data)>::value_type;
        const size_t bytes = data.size() * sizeof(Element);
        if (bytes > (std::numeric_limits<UINT>::max)())
        {
            throw std::overflow_error("PT vertex experiment buffer exceeds capacity.");
        }
        createStaticBuffer(data.data(), static_cast<UINT>(bytes), resource);
    };

    const auto uploadSnorm8 = [&](ComPtr<ID3D12Resource>& buffer)
    {
        std::vector<Snorm8PathTracingVertex> packed;
        packed.reserve(ptVertices.size());
        for (const auto& vertex : ptVertices)
        {
            const uint32_t normal = PackPathTracingSnorm(vertex.normal.x, 8)
                | (PackPathTracingSnorm(vertex.normal.y, 8) << 8)
                | (PackPathTracingSnorm(vertex.normal.z, 8) << 16);
            const uint32_t tangent = PackPathTracingSnorm(vertex.tangent.x, 8)
                | (PackPathTracingSnorm(vertex.tangent.y, 8) << 8)
                | (PackPathTracingSnorm(vertex.tangent.z, 8) << 16)
                | (PackPathTracingSnorm(vertex.tangent.w, 8) << 24);
            packed.push_back({vertex.position, vertex.uv, normal, tangent, vertex.materialId});
        }
        uploadDefault(packed, buffer);
    };
    const auto uploadSnorm16 = [&](ComPtr<ID3D12Resource>& buffer)
    {
        std::vector<Snorm16PathTracingVertex> packed;
        packed.reserve(ptVertices.size());
        for (const auto& vertex : ptVertices)
        {
            packed.push_back({
                vertex.position, vertex.uv,
                {PackSnorm16Pair(vertex.normal.x, vertex.normal.y), PackSnorm16Pair(vertex.normal.z, 0.0f)},
                {PackSnorm16Pair(vertex.tangent.x, vertex.tangent.y),
                 PackSnorm16Pair(vertex.tangent.z, vertex.tangent.w)},
                vertex.materialId});
        }
#if RTPBRSURVEY_PT_VERTEX_FORMAT == RTPBRSURVEY_PT_VERTEX_SNORM16
        if (GetEnvironmentVariableW(L"RTPBRSURVEY_PT_VERTEX_ANGLE_DIAGNOSTICS", nullptr, 0) != 0)
        {
            PathTracingVertexAngleError normals;
            PathTracingVertexAngleError tangents;
            size_t handednessMismatch = 0;
            for (size_t i = 0; i < packed.size(); ++i)
            {
                const auto& source = ptVertices[i];
                const auto& encoded = packed[i];
                normals.Add(source.normal.x, source.normal.y, source.normal.z, encoded.normal);
                tangents.Add(source.tangent.x, source.tangent.y, source.tangent.z, encoded.tangent);
                if (source.tangent.w == -1.0f || source.tangent.w == 1.0f)
                {
                    handednessMismatch += UnpackPathTracingSnorm16(encoded.tangent[1] >> 16) != source.tangent.w ? 1u : 0u;
                }
            }
            normals.Log("normal");
            tangents.Log("tangent");
            std::fprintf(stderr, "[PT Vertex Angle] handednessMismatch=%zu\n", handednessMismatch);
        }
#endif
        uploadDefault(packed, buffer);
    };

    if constexpr (RTPBRSURVEY_PT_VERTEX_FORMAT == RTPBRSURVEY_PT_VERTEX_SNORM8)
    {
        uploadSnorm8(m_pathTracingVertexBuffer);
    }
    else if constexpr (RTPBRSURVEY_PT_VERTEX_FORMAT == RTPBRSURVEY_PT_VERTEX_SNORM16)
    {
        uploadSnorm16(m_pathTracingVertexBuffer);
    }
    else if (useCornerTangents || RTPBRSURVEY_PT_VERTEX_FORMAT == RTPBRSURVEY_PT_VERTEX_FP32)
    {
        uploadDefault(ptVertices, m_pathTracingVertexBuffer);
    }

    if (useCornerTangents)
    {
        uploadDefault(ptGeometry.indices, m_pathTracingIndexBuffer);
    }
    m_pathTracingVertexCount = static_cast<UINT>(ptVertices.size());

    const auto describe = [this](ID3D12Resource* resource)
    {
        if (resource == nullptr)
        {
            return D3D12_RESOURCE_ALLOCATION_INFO{};
        }
        const auto desc = resource->GetDesc();
        return m_graphicsDevice.Device()->GetResourceAllocationInfo(0, 1, &desc);
    };
#ifdef RTPBRSURVEY_PT_VERTEX_BENCHMARK
    if (!m_ptVertexBenchmarkOrder.empty())
    {
        uploadDefault(ptVertices, m_ptVertexBenchmarkVariants[0].vertices);
        uploadSnorm16(m_ptVertexBenchmarkVariants[1].vertices);
        uploadSnorm8(m_ptVertexBenchmarkVariants[2].vertices);
        const auto logBuffer = [&](char mode, ID3D12Resource* resource, UINT stride)
        {
            D3D12_HEAP_PROPERTIES heap = {};
            ThrowIfFailed(resource->GetHeapProperties(&heap, nullptr));
            if (heap.Type != D3D12_HEAP_TYPE_DEFAULT)
            {
                throw std::logic_error("PT vertex benchmark requires DEFAULT heap geometry.");
            }
            std::fprintf(stderr, "[PT Vertex Bench Buffer] mode=%c heap=DEFAULT stride=%u bytes=%llu allocation=%llu\n",
                         mode, stride, resource->GetDesc().Width, describe(resource).SizeInBytes);
        };
        logBuffer('A', m_pathTracingVertexBuffer ? m_pathTracingVertexBuffer.Get() : m_vertexBuffer.Get(),
                  static_cast<UINT>(sizeof(Engine::SceneVertex)));
        logBuffer('B', m_ptVertexBenchmarkVariants[0].vertices.Get(), static_cast<UINT>(sizeof(Engine::SceneVertex)));
        logBuffer('C', m_ptVertexBenchmarkVariants[1].vertices.Get(), RTPBRSURVEY_PT_SNORM16_STRIDE);
        logBuffer('D', m_ptVertexBenchmarkVariants[2].vertices.Get(), RTPBRSURVEY_PT_SNORM8_STRIDE);
    }
#endif
    constexpr uint32_t stride = RTPBRSURVEY_PT_VERTEX_FORMAT == RTPBRSURVEY_PT_VERTEX_SNORM8
        ? RTPBRSURVEY_PT_SNORM8_STRIDE
        : RTPBRSURVEY_PT_VERTEX_FORMAT == RTPBRSURVEY_PT_VERTEX_SNORM16
            ? RTPBRSURVEY_PT_SNORM16_STRIDE : sizeof(Engine::SceneVertex);
    std::fprintf(stderr,
        "[PT Vertex] format=%d heap=DEFAULT stride=%u vertices=%u cornerTangents=%u vertexBinding=%s indexBinding=%s "
        "ptVertexBytes=%llu ptVertexAllocation=%llu ptIndexAllocation=%llu originalVertexAllocation=%llu\n",
        RTPBRSURVEY_PT_VERTEX_FORMAT, stride, m_pathTracingVertexCount, useCornerTangents ? 1u : 0u,
        m_pathTracingVertexBuffer ? "dedicated" : "shared", m_pathTracingIndexBuffer ? "dedicated" : "shared",
        static_cast<unsigned long long>(m_pathTracingVertexCount) * stride,
        static_cast<unsigned long long>(describe(m_pathTracingVertexBuffer.Get()).SizeInBytes),
        static_cast<unsigned long long>(describe(m_pathTracingIndexBuffer.Get()).SizeInBytes),
        static_cast<unsigned long long>(describe(m_vertexBuffer.Get()).SizeInBytes));
}

void RtPbrSurveyEngine::CreateSceneTextureResources(std::vector<ComPtr<ID3D12Resource>>& textureUploadHeap)
{
    m_emissiveSourceMesh = nullptr;
    assert(m_scene.mesh != nullptr);
    const Engine::SceneMesh& mesh = *m_scene.mesh;

    // Note: ComPtr's are CPU objects but this resource needs to stay in scope until
    // the command list that references it has finished executing on the GPU.
    // We will flush the GPU at the end of this method to ensure the resource is not
    // prematurely destroyed.

    m_sceneTextureCount = static_cast<UINT>(mesh.textures.size());
    const UINT semanticFallbackBaseIndex = m_sceneTextureCount;
    const UINT textureResourceCount = m_sceneTextureCount + Engine::kTextureSemanticCount;
    if (textureResourceCount > kTextureDescriptorCapacity)
    {
        throw std::out_of_range("Scene textures exceed the texture descriptor capacity.");
    }

    // [0, m_sceneTextureCount)              : Scene textures (from glTF)
    // [m_sceneTextureCount, textureResourceCount) : Semantic fallback (5 types)
    // [textureResourceCount, kTextureDescriptorCapacity) : Unused -> BaseColor fallback

    textureUploadHeap.resize(textureResourceCount);

    m_texture.resize(textureResourceCount);
    m_textureSrvs.resize(kTextureDescriptorCapacity);
    m_texIndex.resize(textureResourceCount);

    std::vector<std::vector<UINT8>> texture(textureResourceCount);

    DBG_PRINT("m_sceneTextureCount = %d\n", m_sceneTextureCount);
    DBG_PRINT("textureResourceCount = %d\n", textureResourceCount);

    // ------------------------------------------------------------
    // Region 1: Scene textures [0, m_sceneTextureCount)
    // ------------------------------------------------------------
    for (UINT i = 0; i < m_sceneTextureCount; ++i)
    {
        const auto& tex = mesh.textures[i];
        UINT8* pixels = (UINT8*)tex.pixels.data();
        UINT width = tex.width;
        UINT height = tex.height;

        DBG_PRINT("[%d] sceneTexture :width %d height %d\n", i, width, height);

        DescriptorAllocation srv = CreateTextureFromRGBA8(pixels, width, height, tex.generateMipmaps, tex.colorSpace,
                                                           m_texture[i], textureUploadHeap[i]);
        m_textureSrvs[i] = std::move(srv);
        if (i == 0)
        {
            m_textureTableStart = m_textureSrvs[i].Handle();
        }
        m_texIndex[i] = m_textureSrvs[i].Handle().Index - m_textureTableStart.Index;
        DBG_PRINT("Texture %d SRV index: %d\n", i, m_texIndex[i]);
    }

    // ------------------------------------------------------------
    // Region 2: Semantic fallback textures [m_sceneTextureCount, textureResourceCount)
    // ------------------------------------------------------------
    for (UINT i = 0; i < Engine::kTextureSemanticCount; ++i)
    {
        const UINT idx = semanticFallbackBaseIndex + i;
        const auto semantic = static_cast<Engine::TextureSemantic>(i);
        texture[idx] = GenerateSemanticFallbackTextureData(semantic);

        UINT8* pixels = texture[idx].data();
        UINT width = kTextureWidth;
        UINT height = kTextureHeight;

        DBG_PRINT("[%d] fallback texture (%s) :width %d height %d\n",
                  idx, GetSemanticName(semantic), width, height);

        DescriptorAllocation srv =
            CreateTextureFromRGBA8(pixels, width, height, false, Engine::TextureColorSpace::Srgb,
                                                           m_texture[idx], textureUploadHeap[idx]);
        m_textureSrvs[idx] = std::move(srv);
        m_texIndex[idx] = m_textureSrvs[idx].Handle().Index - m_textureTableStart.Index;
        DBG_PRINT("Texture %d SRV index: %d\n", idx, m_texIndex[idx]);

        m_semanticFallbackTexIndex[i] = m_texIndex[idx];
    }

    // ------------------------------------------------------------
    // Region 3: Unused slots [textureResourceCount, kTextureDescriptorCapacity)
    // Fill with BaseColor fallback (white)
    // ------------------------------------------------------------
    const UINT baseColorFallbackIndex = semanticFallbackBaseIndex + static_cast<UINT>(Engine::TextureSemantic::BaseColor);
    assert(baseColorFallbackIndex < textureResourceCount);

    for (UINT i = textureResourceCount; i < kTextureDescriptorCapacity; ++i)
    {
        m_textureSrvs[i] = AllocateTextureSRV(m_texture[baseColorFallbackIndex].Get());
    }
}

void RtPbrSurveyEngine::PrepareSceneInstanceData()
{
    // Instance data is provided by the application via SetScene().
    // Pre-allocate the buffer for kMaxInstanceCount entries.
    if (m_scene.instances.empty())
    {
        m_scene.instances.resize(kMaxInstanceCount);
    }
}

void RtPbrSurveyEngine::CreateSceneMaterialResources()
{
    m_emissiveSourceMesh = nullptr;
    assert(m_scene.mesh != nullptr);
    const Engine::SceneMesh& mesh = *m_scene.mesh;

    // Generate the material data.
    m_materialData.clear();
    m_sceneHasThinTransmission = false;
    m_sceneHasAlphaMask = false;
    m_sceneHasVolumeTransmission = false;
    m_sceneHasDoubleSided = false;
    const auto resolveTextureIndex = [this](int sceneTextureIndex, Engine::TextureSemantic fallbackSemantic) -> UINT
    {
        if (sceneTextureIndex >= 0 && sceneTextureIndex < static_cast<int>(m_sceneTextureCount))
        {
            return m_texIndex[sceneTextureIndex];
        }
        return m_semanticFallbackTexIndex[static_cast<UINT>(fallbackSemantic)];
    };

    for (int i = 0; i < Engine::kMaterialCount; i++)
    {
        Engine::Material m = {};
        m.albedoTexIndex = resolveTextureIndex(-1, Engine::TextureSemantic::BaseColor);
        m.metallicRoughnessTexIndex = resolveTextureIndex(-1, Engine::TextureSemantic::MetallicRoughness);
        m.emissiveTexIndex = resolveTextureIndex(-1, Engine::TextureSemantic::Emissive);
        m.occlusionTexIndex = resolveTextureIndex(-1, Engine::TextureSemantic::Occlusion);
        m.normalTexIndex = resolveTextureIndex(-1, Engine::TextureSemantic::Normal);
        m.transmissionTexIndex = resolveTextureIndex(-1, Engine::TextureSemantic::Occlusion);
        m.transmissionTintTexIndex = resolveTextureIndex(-1, Engine::TextureSemantic::BaseColor);
        m.roughnessFactor = 0.2f + 0.6f * static_cast<float>(i % 16) / 15.0f;
        m.metallicFactor = (i % 8 == 0) ? 1.0f : 0.0f;
        m.occlusionStrength = 1.0f;
        m.ambientOcclusionFactor = 1.0f;
        m.emissiveScale = 1.0f;
        for (float& channel : m.baseColorFactor)
        {
            channel = 1.0f;
        }
        for (float& channel : m.emissiveFactor)
        {
            channel = 1.0f;
        }
        m.normalTextureScale = 1.0f;
        m.flags = 0;
        m.uvScale[0] = 1.0f;
        m.uvScale[1] = 1.0f;
        m.uvOffset[0] = 0.0f;
        m.uvOffset[1] = 0.0f;

        if (m_sceneHasMaterials)
        {
            if (i < static_cast<int>(mesh.materials.size()))
            {
                const auto& gltfMaterial = mesh.materials[i];
                m.albedoTexIndex =
                    resolveTextureIndex(gltfMaterial.albedoTexIndex, Engine::TextureSemantic::BaseColor);
                m.metallicRoughnessTexIndex =
                    resolveTextureIndex(gltfMaterial.metallicRoughnessTexIndex,
                                        Engine::TextureSemantic::Occlusion);
                m.emissiveTexIndex =
                    resolveTextureIndex(gltfMaterial.emissiveTexIndex, Engine::TextureSemantic::Emissive);
                m.occlusionTexIndex =
                    resolveTextureIndex(gltfMaterial.occlusionTexIndex, Engine::TextureSemantic::Occlusion);
                m.normalTexIndex = resolveTextureIndex(gltfMaterial.normalTexIndex, Engine::TextureSemantic::Normal);
                if (gltfMaterial.normalTexIndex >= 0)
                {
                    m.flags |= Engine::kMaterialFlagHasNormalTexture;
                }
                m.roughnessFactor = gltfMaterial.roughnessFactor;
                m.metallicFactor = gltfMaterial.metallicFactor;
                m.occlusionStrength = gltfMaterial.occlusionStrength;
                m.ambientOcclusionFactor = gltfMaterial.ambientOcclusionFactor;
                m.emissiveScale = gltfMaterial.emissiveTexIndex >= 0 ? gltfMaterial.emissiveScale : 0.0f;
                if (gltfMaterial.unlit)
                {
                    m.flags |= Engine::kMaterialFlagUnlit;
                    m.emissiveScale = 0.0f;
                }
                m.baseColorFactor[0] = gltfMaterial.baseColorFactor.x;
                m.baseColorFactor[1] = gltfMaterial.baseColorFactor.y;
                m.baseColorFactor[2] = gltfMaterial.baseColorFactor.z;
                m.baseColorFactor[3] = gltfMaterial.baseColorFactor.w;
                m.emissiveFactor[0] = gltfMaterial.emissiveFactor.x;
                m.emissiveFactor[1] = gltfMaterial.emissiveFactor.y;
                m.emissiveFactor[2] = gltfMaterial.emissiveFactor.z;
                m.normalTextureScale = gltfMaterial.normalTextureScale;
                m.alphaCutoff = gltfMaterial.alphaCutoff;
                if (gltfMaterial.specularGlossiness)
                {
                    m.flags |= Engine::kMaterialFlagSpecularGlossiness;
                    m.specularFactor[0] = gltfMaterial.specularFactor.x;
                    m.specularFactor[1] = gltfMaterial.specularFactor.y;
                    m.specularFactor[2] = gltfMaterial.specularFactor.z;
                    m.glossinessFactor = gltfMaterial.glossinessFactor;
                    if (gltfMaterial.specularGlossinessTexIndex >= 0)
                    {
                        m.specularGlossinessTexIndex =
                            resolveTextureIndex(gltfMaterial.specularGlossinessTexIndex, Engine::TextureSemantic::BaseColor);
                    }
                }
                if (gltfMaterial.volumeTransmission)
                {
                    m.flags |= Engine::kMaterialFlagVolumeTransmission;
                    m.volumeAbsorption = gltfMaterial.volumeAbsorption;
                    m.transmissionIor = gltfMaterial.transmissionIor;
                    m_sceneHasVolumeTransmission = true;
                }
                if (gltfMaterial.alphaMask)
                {
                    m.flags |= Engine::kMaterialFlagAlphaMask;
                    m_sceneHasAlphaMask = true;
                }
                if (gltfMaterial.doubleSided)
                {
                    m.flags |= Engine::kMaterialFlagDoubleSided;
                    m_sceneHasDoubleSided = true;
                }
                if (gltfMaterial.thinTransmission && gltfMaterial.transmissionFactor > 0.0f)
                {
                    m.flags |= Engine::kMaterialFlagThinTransmission;
                    m.transmissionFactor = gltfMaterial.transmissionFactor;
                    m.transmissionTint[0] = gltfMaterial.transmissionTint.x;
                    m.transmissionTint[1] = gltfMaterial.transmissionTint.y;
                    m.transmissionTint[2] = gltfMaterial.transmissionTint.z;
                    m.transmissionIor = gltfMaterial.transmissionIor;
                    m.transmissionTexIndex = resolveTextureIndex(gltfMaterial.transmissionTexIndex, Engine::TextureSemantic::Occlusion);
                    m.transmissionTintTexIndex = resolveTextureIndex(gltfMaterial.transmissionTintTexIndex, Engine::TextureSemantic::BaseColor);
                    m_sceneHasThinTransmission = true;
                }
                m.uvScale[0] = gltfMaterial.uvScale.x;
                m.uvScale[1] = gltfMaterial.uvScale.y;
                m.uvOffset[0] = gltfMaterial.uvOffset.x;
                m.uvOffset[1] = gltfMaterial.uvOffset.y;
                m.baseColorFactor[0] = gltfMaterial.baseColorFactor.x;
                m.baseColorFactor[1] = gltfMaterial.baseColorFactor.y;
                m.baseColorFactor[2] = gltfMaterial.baseColorFactor.z;
                m.baseColorFactor[3] = gltfMaterial.baseColorFactor.w;
            }
        }

        m_materialData.push_back(m);
    }

    ResolveEmissiveOverrides();
    m_materialBuffer.Create(m_graphicsDevice.Device(), m_descriptorHeapAllocator, m_materialData,
                            m_lightingParams.emissiveMultiplier, m_resolvedEmissiveOverrides);
}

void RtPbrSurveyEngine::ResolveEmissiveOverrides()
{
    m_resolvedEmissiveOverrides.clear();
    const Engine::SceneMesh* mesh = m_scene.mesh;
    if (mesh == nullptr || m_lightingParams.emissiveOverrides.empty())
    {
        return;
    }
    const auto findMaterialIndex = [&mesh](const std::string& name) -> int
    {
        const size_t count = (std::min)(mesh->materialNames.size(), mesh->materials.size());
        for (size_t index = 0; index < count; ++index)
        {
            if (mesh->materialNames[index] == name)
            {
                return static_cast<int>(index);
            }
        }
        return -1;
    };
    for (const LightingParams::EmissiveOverride& emissiveOverride : m_lightingParams.emissiveOverrides)
    {
        const int materialIndex = findMaterialIndex(emissiveOverride.materialName);
        if (materialIndex < 0 || materialIndex >= static_cast<int>(m_materialData.size()))
        {
            continue;
        }
        int textureMaterialIndex = materialIndex;
        if (!emissiveOverride.emissiveTextureFromMaterial.empty())
        {
            const int donorIndex = findMaterialIndex(emissiveOverride.emissiveTextureFromMaterial);
            if (donorIndex >= 0 && donorIndex < static_cast<int>(m_materialData.size()))
            {
                textureMaterialIndex = donorIndex;
            }
        }
        Engine::EmissiveMaterialOverride resolved;
        resolved.materialIndex = static_cast<uint32_t>(materialIndex);
        resolved.emissiveFactor[0] = emissiveOverride.emissiveFactor[0];
        resolved.emissiveFactor[1] = emissiveOverride.emissiveFactor[1];
        resolved.emissiveFactor[2] = emissiveOverride.emissiveFactor[2];
        resolved.emissiveScale = emissiveOverride.emissiveScale;
        resolved.emissiveTexIndex = m_materialData[textureMaterialIndex].emissiveTexIndex;
        resolved.emissiveSceneTexIndex = mesh->materials[textureMaterialIndex].emissiveTexIndex;
        m_resolvedEmissiveOverrides.push_back(resolved);
    }
}

void RtPbrSurveyEngine::UpdateEmissiveTriangleBuffer()
{
    const size_t instanceCount = (std::min)(m_scene.instances.size(),
        static_cast<size_t>((std::min)(GetVisibleCubeCount(), kMaxInstanceCount)));
    const Engine::SceneMesh* mesh = m_scene.mesh;
    std::vector<Engine::SceneMaterial> effectiveMaterials = mesh != nullptr ?
        mesh->materials : std::vector<Engine::SceneMaterial>{};
    for (size_t index = 0; index < effectiveMaterials.size(); ++index)
    {
        if (index >= m_materialData.size() || (m_materialData[index].flags & Engine::kMaterialFlagUnlit) != 0)
        {
            effectiveMaterials[index].emissiveScale = 0.0f;
            continue;
        }
        effectiveMaterials[index].emissiveScale =
            m_materialData[index].emissiveScale * m_lightingParams.emissiveMultiplier;
        effectiveMaterials[index].emissiveFactor = {m_materialData[index].emissiveFactor[0],
            m_materialData[index].emissiveFactor[1], m_materialData[index].emissiveFactor[2]};
    }
    // Keep the sampling table consistent with the material buffer: the same
    // resolved overrides, including the borrowed emissive texture the table
    // requires before a material can emit at all.
    for (const Engine::EmissiveMaterialOverride& emissiveOverride : m_resolvedEmissiveOverrides)
    {
        if (emissiveOverride.materialIndex >= effectiveMaterials.size() ||
            emissiveOverride.materialIndex >= m_materialData.size() ||
            (m_materialData[emissiveOverride.materialIndex].flags & Engine::kMaterialFlagUnlit) != 0)
        {
            continue;
        }
        Engine::SceneMaterial& material = effectiveMaterials[emissiveOverride.materialIndex];
        material.emissiveScale = emissiveOverride.emissiveScale * m_lightingParams.emissiveMultiplier;
        material.emissiveFactor = {emissiveOverride.emissiveFactor[0], emissiveOverride.emissiveFactor[1],
            emissiveOverride.emissiveFactor[2]};
        material.emissiveTexIndex = emissiveOverride.emissiveSceneTexIndex;
    }
    bool changed = m_emissiveTriangleVersion == 0 || mesh != m_emissiveSourceMesh ||
        instanceCount != m_emissiveSourceInstances.size() ||
        (mesh != nullptr && mesh->materials.size() != m_emissiveSourceMaterials.size());
    if (!changed)
    {
        for (size_t index = 0; index < instanceCount; ++index)
        {
            const InstanceData& current = m_scene.instances[index];
            const InstanceData& previous = m_emissiveSourceInstances[index];
            if (memcmp(&current.world, &previous.world, sizeof(current.world)) != 0 ||
                current.meshId != previous.meshId || current.materialId != previous.materialId)
            {
                changed = true;
                break;
            }
        }
        if (mesh != nullptr && !changed && !mesh->materials.empty())
        {
            changed = memcmp(effectiveMaterials.data(), m_emissiveSourceMaterials.data(),
                mesh->materials.size() * sizeof(Engine::SceneMaterial)) != 0;
        }
    }
    if (changed)
    {
        const bool hadEmissiveTriangles = !m_emissiveTriangles.empty();
        m_emissiveSourceMesh = mesh;
        m_emissiveSourceInstances.assign(m_scene.instances.begin(), m_scene.instances.begin() + instanceCount);
        m_emissiveSourceMaterials = std::move(effectiveMaterials);
        try
        {
            Engine::Scene source;
            source.mesh = mesh;
            source.instances = m_emissiveSourceInstances;
            m_emissiveTriangles = Engine::SerializeEmissiveTriangleTable(
                Engine::BuildEmissiveTriangleTable(source, m_emissiveSourceMaterials));
            if (m_emissiveTriangles.size() > UINT_MAX / sizeof(Engine::EmissiveTriangleGpu))
            {
                throw std::overflow_error("Emitter upload exceeds supported buffer size.");
            }
            m_emissiveTableStatus = "ready";
        }
        catch (const std::exception& error)
        {
            m_emissiveTriangles.clear();
            m_emissiveTableStatus = std::string("unavailable: ") + error.what();
            OutputDebugStringA(("[PathTracing] " + m_emissiveTableStatus + "\n").c_str());
        }
        if (m_emissiveTriangleVersion != 0)
        {
            const bool emptyEmitterTables = m_pathTracingSettings.rrTransmissionMotionExperiment &&
                !hadEmissiveTriangles && m_emissiveTriangles.empty() && m_emissiveTableStatus == "ready";
            const bool preserveRr = CanPreservePtRrCameraHistory(m_scene.camera) &&
                (!m_pathTracingSettings.emissiveEnabled || !m_lightingParams.emissiveEnabled || emptyEmitterTables);
            InvalidatePathTracingHistory(PathTracingResetReason::Scene, false, preserveRr);
        }
        ++m_emissiveTriangleVersion;
    }

    FrameResource& frame = m_frameResources[m_currentFrameIndex];
    if (frame.emissiveTriangleVersion == m_emissiveTriangleVersion && frame.emissiveTriangleBuffer != nullptr)
    {
        return;
    }
    const UINT count = (std::max)(static_cast<UINT>(m_emissiveTriangles.size()), 1u);
    if (frame.emissiveTriangleCapacity < count || frame.emissiveTriangleBuffer == nullptr)
    {
        MyDx12Util::CreateUploadBuffer(m_graphicsDevice.Device(), count * sizeof(Engine::EmissiveTriangleGpu),
            frame.emissiveTriangleBuffer);
        frame.emissiveTriangleCapacity = count;
    }
    void* mapped = nullptr;
    const D3D12_RANGE readRange = {0, 0};
    ThrowIfFailed(frame.emissiveTriangleBuffer->Map(0, &readRange, &mapped));
    if (m_emissiveTriangles.empty())
    {
        const Engine::EmissiveTriangleGpu empty = {};
        memcpy(mapped, &empty, sizeof(empty));
    }
    else
    {
        memcpy(mapped, m_emissiveTriangles.data(), m_emissiveTriangles.size() * sizeof(Engine::EmissiveTriangleGpu));
    }
    frame.emissiveTriangleBuffer->Unmap(0, nullptr);
    frame.emissiveTriangleVersion = m_emissiveTriangleVersion;
}

void RtPbrSurveyEngine::CreateInstanceBuffers()
{
    // Create the instance buffer.
    for (int n = 0; n < kFrameCount; n++)
    {
        const UINT instanceBufferSize = sizeof(InstanceData) * kMaxInstanceCount;

        MyDx12Util::CreateUploadBuffer(
            m_graphicsDevice.Device(), instanceBufferSize, m_frameResources[n].instanceBuffer);

        D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};

        srvDesc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
        srvDesc.Format = DXGI_FORMAT_UNKNOWN;
        srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srvDesc.Buffer.NumElements = kMaxInstanceCount;
        srvDesc.Buffer.StructureByteStride = sizeof(InstanceData);

        m_frameResources[n].instanceBufferSrv = m_descriptorHeapAllocator.Allocate();
        m_graphicsDevice.Device()->CreateShaderResourceView(
            m_frameResources[n].instanceBuffer.Get(), &srvDesc, m_frameResources[n].instanceBufferSrv.Cpu());

        m_frameResources[n].instanceBuffer->Map(
            0, nullptr, reinterpret_cast<void**>(&m_frameResources[n].pSrvDataBegin));
        memset(m_frameResources[n].pSrvDataBegin, 0, instanceBufferSize);
        const UINT sceneInstanceCount = (std::min)(static_cast<UINT>(m_scene.instances.size()), kMaxInstanceCount);
        if (sceneInstanceCount > 0)
        {
            memcpy(m_frameResources[n].pSrvDataBegin,
                   m_scene.instances.data(),
                   sizeof(InstanceData) * sceneInstanceCount);
        }
        m_frameResources[n].instanceBuffer->Unmap(0, nullptr);

        // Create per-frame TLAS instance upload buffer.
        {
            const UINT tlasInstanceBufferSize = sizeof(D3D12_RAYTRACING_INSTANCE_DESC) * kMaxInstanceCount;
            MyDx12Util::CreateUploadBuffer(
                m_graphicsDevice.Device(), tlasInstanceBufferSize, m_frameResources[n].tlasInstanceBuffer);
        }
    }

    m_sceneResourcesAvailable = true;
}

void RtPbrSurveyEngine::BuildAccelerationStructures()
{
    if (m_rasterBenchmarkMode)
    {
        return;
    }
    m_nrdGeometrySnapshot.Invalidate();
    const UINT instanceCount = (std::min)(
        static_cast<UINT>(m_scene.instances.size()),
        kMaxInstanceCount);

    const bool recorded = m_accelerationStructures.Build(
        m_graphicsDevice.Device(),
        m_commandList.Get(),
        m_vertexBuffer.Get(),
        m_indexBuffer.Get(),
        m_vertexCountPerInstance,
        m_accelerationStructureMeshes,
        m_scene.instances.data(),
        m_materialData,
        instanceCount,
        m_frameResources[m_currentFrameIndex].tlasInstanceBuffer.Get(),
        m_descriptorHeapAllocator);
    if (recorded && m_renderingPath == RenderingPath::PathTracing &&
        MakePathTracingReconstructionPlan().runNrd)
    {
        RtPbrSurvey::ScopedRendererCpuPhase timing(m_cpuFrameTimer, RtPbrSurvey::RendererCpuPhase::NrdBounds);
        m_nrdGeometrySnapshot.RecordTlas({m_scene.instances.data(), instanceCount});
    }
}

void RtPbrSurveyEngine::RebuildAccelerationStructures()
{
    if (m_rasterBenchmarkMode)
    {
        return;
    }
    m_nrdGeometrySnapshot.Invalidate();
    if (!m_sceneResourcesAvailable || !m_rayTracingSupport.IsSupported())
    {
        return;
    }

    const UINT instanceCount = (std::min)(
        GetVisibleCubeCount(),
        static_cast<UINT>(m_scene.instances.size()));

    const bool recorded = m_accelerationStructures.RebuildTlas(
        m_graphicsDevice.Device(),
        m_commandList.Get(),
        m_accelerationStructureMeshes,
        m_scene.instances.data(),
        m_materialData,
        instanceCount,
        m_frameResources[m_currentFrameIndex].tlasInstanceBuffer.Get());
    if (recorded && m_renderingPath == RenderingPath::PathTracing &&
        MakePathTracingReconstructionPlan().runNrd)
    {
        RtPbrSurvey::ScopedRendererCpuPhase timing(m_cpuFrameTimer, RtPbrSurvey::RendererCpuPhase::NrdBounds);
        m_nrdGeometrySnapshot.RecordTlas({m_scene.instances.data(), instanceCount});
    }
}

void RtPbrSurveyEngine::ReleaseSceneResources()
{
    m_nrdGeometrySnapshot.Reset();
    m_emissiveTriangles.clear();
    m_emissiveSourceInstances.clear();
    m_emissiveSourceMaterials.clear();
    m_emissiveSourceMesh = nullptr;
    m_emissiveTriangleVersion = 0;
    m_emissiveTableStatus = "not-built";
    for (FrameResource& frame : m_frameResources)
    {
        frame.emissiveTriangleBuffer.Reset();
        frame.emissiveTriangleCapacity = 0;
        frame.emissiveTriangleVersion = 0;
    }
    m_displayInstanceCount = 0;
    m_sceneResourcesAvailable = false;

    m_vertexBuffer.Reset();
    m_indexBuffer.Reset();
    m_meshRangeBuffer.Reset();
    m_pathTracingVertexBuffer.Reset();
    m_pathTracingIndexBuffer.Reset();
    m_pathTracingVertexCount = 0;
#ifdef RTPBRSURVEY_PT_VERTEX_BENCHMARK
    for (auto& variant : m_ptVertexBenchmarkVariants)
    {
        variant.vertices.Reset();
    }
#endif
    m_vertexBufferView = {};
    m_indexBufferView = {};
    m_sceneMeshRanges.clear();
    m_accelerationStructureMeshes.clear();
    m_sceneGeometryDraws.clear();

    m_vertexCountPerInstance = 0;
    m_indexCountPerInstance = 0;
    m_usesIndexedDraw = false;
    m_sceneHasMaterials = false;
    m_sceneTextureCount = 0;
    m_pixelPickRequested = false;
    m_pixelPickPending = false;
    m_pixelPickScreenX = 0;
    m_pixelPickScreenY = 0;
    m_pixelPickResult = {};
    m_specularDebugRayQueryRequested = false;
    m_specularDebugRayQueryPending = false;
    m_debugLineVertices = {};
    ResetPixelPickReadbacks();

    m_materialBuffer.Reset();
    for (FrameResource& frameResource : m_frameResources)
    {
        frameResource.instanceBufferSrv.Reset();
    }

    for (auto it = m_textureSrvs.rbegin(); it != m_textureSrvs.rend(); ++it)
    {
        it->Reset();
    }

    m_texture.clear();
    m_textureSrvs.clear();
    m_materialData.clear();
    m_textureTableStart = {};
    m_texIndex.clear();
    m_semanticFallbackTexIndex.fill(0);

    for (FrameResource& frameResource : m_frameResources)
    {
        frameResource.instanceBuffer.Reset();
        frameResource.pSrvDataBegin = nullptr;
        frameResource.tlasInstanceBuffer.Reset();
    }
}

void RtPbrSurveyEngine::CreateFrameConstantBuffers()
{
    UpdateCameraConstantBuffer();
    m_constantBufferData.prevViewProjection = m_constantBufferData.viewProjection;
    m_jitterFreePrevViewProjection = m_jitterFreeViewProjection;

    // Create the per-frame constant buffers.
    for (UINT n = 0; n < kFrameCount; n++)
    {
        CreateConstantBuffer(m_frameResources[n].cameraCB, &m_constantBufferData, sizeof(m_constantBufferData));
        const LightingConstants initialLightingConstants = MakeLightingConstants();
        CreateConstantBuffer(m_frameResources[n].lightCB, &initialLightingConstants, sizeof(initialLightingConstants));
#ifdef RTPBRSURVEY_NRD_RECONSTRUCTION_DIAGNOSTICS
        MyDx12Util::CreateUploadBuffer(m_graphicsDevice.Device(), 768, m_frameResources[n].nrdReconstructionConstants);
        const D3D12_RANGE noRead = {0, 0};
        ThrowIfFailed(m_frameResources[n].nrdReconstructionConstants->Map(
            0, &noRead, &m_frameResources[n].nrdReconstructionMapped));
#endif
    }
}

void RtPbrSurveyEngine::ExecuteInitialGpuSetup()
{
    // Close the command list and execute it to begin the initial GPU setup.
    ThrowIfFailed(m_commandList->Close());
    ID3D12CommandList* ppCommandLists[] = {m_commandList.Get()};
    m_graphicsDevice.ExecuteCommandLists(_countof(ppCommandLists), ppCommandLists);

    // Wait for the command list to execute; we are reusing the same command
    // list in our main loop but for now, we just want to wait for setup to
    // complete before continuing.
    WaitForGpu();
}

void RtPbrSurveyEngine::CreateConstantBuffer(ConstantBufferResource& constantBuffer,
                                              const void* initialData,
                                              UINT sizeInBytes)
{
    assert(sizeInBytes % D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT == 0);

    ThrowIfFailed(m_graphicsDevice.Device()->CreateCommittedResource(&CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD),
                                                                     D3D12_HEAP_FLAG_NONE,
                                                                     &CD3DX12_RESOURCE_DESC::Buffer(sizeInBytes),
                                                                     D3D12_RESOURCE_STATE_GENERIC_READ,
                                                                     nullptr,
                                                                     IID_PPV_ARGS(&constantBuffer.buffer)));

    D3D12_CONSTANT_BUFFER_VIEW_DESC cbvDesc = {};
    cbvDesc.BufferLocation = constantBuffer.buffer->GetGPUVirtualAddress();
    cbvDesc.SizeInBytes = sizeInBytes;

    constantBuffer.cbv = m_descriptorHeapAllocator.AllocWithHandle();
    m_graphicsDevice.Device()->CreateConstantBufferView(&cbvDesc, constantBuffer.cbv.cpu);

    CD3DX12_RANGE readRange(0, 0);
    ThrowIfFailed(constantBuffer.buffer->Map(0, &readRange, reinterpret_cast<void**>(&constantBuffer.mappedData)));
    memcpy(constantBuffer.mappedData, initialData, sizeInBytes);
}

DescriptorAllocation RtPbrSurveyEngine::AllocateTextureSRV(ID3D12Resource* texture)
{
    DescriptorAllocation handle = m_descriptorHeapAllocator.Allocate();

    D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Format = texture->GetDesc().Format;
    srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvDesc.Texture2D.MipLevels = texture->GetDesc().MipLevels;
    m_graphicsDevice.Device()->CreateShaderResourceView(texture, &srvDesc, handle.Cpu());

    return handle;
}

// Generate a simple black and white checkerboard texture.
std::vector<UINT8> RtPbrSurveyEngine::GenerateCheckerboardTextureData()
{
    const UINT rowPitch = kTextureWidth * kTexturePixelSize;
    const UINT cellPitch = rowPitch >> 3;       // The width of a cell in the checkboard texture.
    const UINT cellHeight = kTextureWidth >> 3; // The height of a cell in the checkerboard texture.
    const UINT textureSize = rowPitch * kTextureHeight;

    std::vector<UINT8> data(textureSize);
    UINT8* pData = &data[0];

    std::mt19937 gen(std::random_device{}());
    std::uniform_int_distribution<int> dist(0, 0xFF);
    UINT8 R = static_cast<UINT8>(dist(gen));
    UINT8 G = static_cast<UINT8>(dist(gen));
    UINT8 B = static_cast<UINT8>(dist(gen));

    // DBG_PRINT("R=%d G=%d B=%d\n", R, G, B);

    for (UINT n = 0; n < textureSize; n += kTexturePixelSize)
    {
        UINT x = n % rowPitch;
        UINT y = n / rowPitch;
        UINT i = x / cellPitch;
        UINT j = y / cellHeight;

        if (i % 2 == j % 2)
        {
            pData[n + 0] = 0x00; // R
            pData[n + 1] = 0x00; // G
            pData[n + 2] = 0x00; // B
            pData[n + 3] = 0xff; // A
        }
        else
        {
            pData[n + 0] = R;    // R
            pData[n + 1] = G;    // G
            pData[n + 2] = B;    // B
            pData[n + 3] = 0xff; // A
        }
    }

    return data;
}

std::vector<UINT8> RtPbrSurveyEngine::GenerateSolidTextureData(UINT8 r, UINT8 g, UINT8 b, UINT8 a)
{
    const UINT textureSize = kTextureWidth * kTextureHeight * kTexturePixelSize;
    std::vector<UINT8> data(textureSize);

    for (UINT n = 0; n < textureSize; n += kTexturePixelSize)
    {
        data[n + 0] = r;
        data[n + 1] = g;
        data[n + 2] = b;
        data[n + 3] = a;
    }

    return data;
}

std::vector<UINT8> RtPbrSurveyEngine::GenerateSemanticFallbackTextureData(Engine::TextureSemantic semantic)
{
    switch (semantic)
    {
    case Engine::TextureSemantic::BaseColor:
        return GenerateSolidTextureData(255, 255, 255, 255);
    case Engine::TextureSemantic::MetallicRoughness:
        return GenerateSolidTextureData(255, 255, 0, 255);
    case Engine::TextureSemantic::Normal:
        return GenerateSolidTextureData(128, 128, 255, 255);
    case Engine::TextureSemantic::Occlusion:
        return GenerateSolidTextureData(255, 255, 255, 255);
    case Engine::TextureSemantic::Emissive:
        return GenerateSolidTextureData(0, 0, 0, 255);
    default:
        return GenerateCheckerboardTextureData();
    }
}

void RtPbrSurveyEngine::CreateDsvHeap()
{
    if (m_dsvHeap)
        return;

    D3D12_DESCRIPTOR_HEAP_DESC dsvHeapDesc = {};
    dsvHeapDesc.NumDescriptors = 1;
    dsvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    dsvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;

    ThrowIfFailed(m_graphicsDevice.Device()->CreateDescriptorHeap(&dsvHeapDesc, IID_PPV_ARGS(&m_dsvHeap)));
}

void RtPbrSurveyEngine::CreateGBuffer()
{
    m_gbuffer.CreateResources(m_graphicsDevice.Device(), m_renderWidth, m_renderHeight);
    m_gbuffer.CreateRTVs(m_graphicsDevice.Device(), m_rtvHeap.Get(), kGBufferRTVBaseIndex, m_rtvDescriptorSize);
    m_gbuffer.CreateSRVs(m_graphicsDevice.Device(), m_descriptorHeapAllocator);

    if (m_depthStencilSrv.Index == UINT_MAX)
    {
        m_depthStencilSrv = m_descriptorHeapAllocator.AllocWithHandle();
    }
    assert(m_depthStencilSrv.Index == m_gbuffer.srvHandles[Engine::GBuffer::Albedo].Index + Engine::GBuffer::kCount);

    // Tone mapping binds the complete GBuffer/depth table for material highlights.
    // PT can use it before the lazy depth resource exists, including after resize.
    // Keep that unused slot valid until CreateDepthStencilDescriptors replaces it.
    D3D12_SHADER_RESOURCE_VIEW_DESC nullDepthSrv = {};
    nullDepthSrv.Format = DXGI_FORMAT_R32_FLOAT;
    nullDepthSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    nullDepthSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    nullDepthSrv.Texture2D.MipLevels = 1;
    m_graphicsDevice.Device()->CreateShaderResourceView(nullptr, &nullDepthSrv, m_depthStencilSrv.cpu);

    if (m_lightPassColorSrv.Index == UINT_MAX)
    {
        m_lightPassColorSrv = m_descriptorHeapAllocator.AllocWithHandle();
    }
    assert(m_lightPassColorSrv.Index == m_depthStencilSrv.Index + 1);

    if (m_temporalUpscalerSceneColorSrv.Index == UINT_MAX)
    {
        m_temporalUpscalerSceneColorSrv = m_descriptorHeapAllocator.AllocWithHandle();
    }
    assert(m_temporalUpscalerSceneColorSrv.Index == m_lightPassColorSrv.Index + 1);

    if (m_reflectionEvaluatedRadianceSrv.Index == UINT_MAX)
    {
        m_reflectionEvaluatedRadianceSrv = m_descriptorHeapAllocator.AllocWithHandle();
    }
    assert(m_reflectionEvaluatedRadianceSrv.Index == m_temporalUpscalerSceneColorSrv.Index + 1);

    if (m_reflectionSpecularEstimateSrv.Index == UINT_MAX)
    {
        m_reflectionSpecularEstimateSrv = m_descriptorHeapAllocator.AllocWithHandle();
    }
    assert(m_reflectionSpecularEstimateSrv.Index == m_reflectionEvaluatedRadianceSrv.Index + 1);

    if (m_reflectionRoughnessSrv.Index == UINT_MAX)
    {
        m_reflectionRoughnessSrv = m_descriptorHeapAllocator.AllocWithHandle();
    }
    assert(m_reflectionRoughnessSrv.Index == m_reflectionSpecularEstimateSrv.Index + 1);

    if (m_reflectionSpecularAlbedoSrv.Index == UINT_MAX)
    {
        m_reflectionSpecularAlbedoSrv = m_descriptorHeapAllocator.AllocWithHandle();
    }
    assert(m_reflectionSpecularAlbedoSrv.Index == m_reflectionRoughnessSrv.Index + 1);

    if (m_reflectionSpecularHitDistanceSrv.Index == UINT_MAX)
    {
        m_reflectionSpecularHitDistanceSrv = m_descriptorHeapAllocator.AllocWithHandle();
    }
    assert(m_reflectionSpecularHitDistanceSrv.Index == m_reflectionSpecularAlbedoSrv.Index + 1);

    if (m_reflectionDenoisedRadianceSrv.Index == UINT_MAX)
    {
        m_reflectionDenoisedRadianceSrv = m_descriptorHeapAllocator.AllocWithHandle();
    }
    assert(m_reflectionDenoisedRadianceSrv.Index == m_reflectionSpecularHitDistanceSrv.Index + 1);

    for (UINT i = 0; i < _countof(m_reflectionResolvedRadianceSrv); ++i)
    {
        if (m_reflectionResolvedRadianceSrv[i].Index == UINT_MAX)
        {
            m_reflectionResolvedRadianceSrv[i] = m_descriptorHeapAllocator.AllocWithHandle();
        }
        const UINT expectedIndex = i == 0 ?
            m_reflectionDenoisedRadianceSrv.Index + 1 :
            m_reflectionResolvedRadianceSrv[i - 1].Index + 1;
        assert(m_reflectionResolvedRadianceSrv[i].Index == expectedIndex);
    }
    for (UINT i = 0; i < 2; ++i)
    {
        if (m_reflectionHistoryDepthSrv[i].Index == UINT_MAX)
        {
            m_reflectionHistoryDepthSrv[i] = m_descriptorHeapAllocator.AllocWithHandle();
        }
        const UINT expectedDepthIndex = i == 0 ?
            m_reflectionResolvedRadianceSrv[1].Index + 1 :
            m_reflectionHistoryDepthSrv[i - 1].Index + 1;
        assert(m_reflectionHistoryDepthSrv[i].Index == expectedDepthIndex);
    }
    for (UINT i = 0; i < 2; ++i)
    {
        if (m_reflectionHistoryNormalSrv[i].Index == UINT_MAX)
        {
            m_reflectionHistoryNormalSrv[i] = m_descriptorHeapAllocator.AllocWithHandle();
        }
        const UINT expectedNormalIndex = i == 0 ?
            m_reflectionHistoryDepthSrv[1].Index + 1 :
            m_reflectionHistoryNormalSrv[i - 1].Index + 1;
        assert(m_reflectionHistoryNormalSrv[i].Index == expectedNormalIndex);
    }
    for (UINT i = 0; i < 2; ++i)
    {
        if (m_reflectionResolvedSpecularEstimateSrv[i].Index == UINT_MAX)
        {
            m_reflectionResolvedSpecularEstimateSrv[i] = m_descriptorHeapAllocator.AllocWithHandle();
        }
        const UINT expectedIndex = i == 0 ?
            m_reflectionHistoryNormalSrv[1].Index + 1 :
            m_reflectionResolvedSpecularEstimateSrv[i - 1].Index + 1;
        assert(m_reflectionResolvedSpecularEstimateSrv[i].Index == expectedIndex);
    }
    for (UINT i = 0; i < 2; ++i)
    {
        if (m_reflectionSpecularMomentsSrv[i].Index == UINT_MAX)
        {
            m_reflectionSpecularMomentsSrv[i] = m_descriptorHeapAllocator.AllocWithHandle();
        }
        const UINT expectedIndex = i == 0 ?
            m_reflectionResolvedSpecularEstimateSrv[1].Index + 1 :
            m_reflectionSpecularMomentsSrv[i - 1].Index + 1;
        assert(m_reflectionSpecularMomentsSrv[i].Index == expectedIndex);
    }
    for (UINT i = 0; i < 2; ++i)
    {
        if (m_reflectionSpecularConfidenceSrv[i].Index == UINT_MAX)
        {
            m_reflectionSpecularConfidenceSrv[i] = m_descriptorHeapAllocator.AllocWithHandle();
        }
        const UINT expectedIndex = i == 0 ?
            m_reflectionSpecularMomentsSrv[1].Index + 1 :
            m_reflectionSpecularConfidenceSrv[i - 1].Index + 1;
        assert(m_reflectionSpecularConfidenceSrv[i].Index == expectedIndex);
    }
    if (m_pathTracingAccumulationSrv.Index == UINT_MAX)
    {
        m_pathTracingAccumulationSrv = m_descriptorHeapAllocator.AllocWithHandle();
        m_pathTracingAccumulationUav = m_descriptorHeapAllocator.AllocWithHandle();
        m_pathTracingSceneColorSrv = m_descriptorHeapAllocator.AllocWithHandle();
        m_pathTracingSceneColorUav = m_descriptorHeapAllocator.AllocWithHandle();
        // The full PT shader binds a static table that includes optional guides.
        // Keep its unused slots valid until the render graph allocates their textures.
        for (UINT i = 0; i < PathTracingGuideTextureCount; ++i)
        {
            m_pathTracingGuideTextureSrvs[i] = m_descriptorHeapAllocator.AllocWithHandle();
            m_pathTracingGuideTextureUavs[i] = m_descriptorHeapAllocator.AllocWithHandle();
            WriteNullPathTracingGuideUav(m_graphicsDevice.Device(), m_pathTracingGuideTextureUavs[i].cpu);
        }
    }
    for (UINT i = 0; i < PathTracingGuideTextureCount - PathTracingGuidePhysicalDiffuse; ++i)
    {
        const UINT baseIndex = m_pathTracingGuideTextureUavs[PathTracingGuidePhysicalDiffuse].Index;
        const UINT index = m_pathTracingGuideTextureUavs[PathTracingGuidePhysicalDiffuse + i].Index;
        if (baseIndex == UINT_MAX || index == UINT_MAX || index < baseIndex || index - baseIndex != 2 * i)
        {
            throw std::logic_error("Path tracing guide UAV descriptors must retain their SRV/UAV pair layout.");
        }
    }
    for (DescriptorHeapHandle& srv : m_debugTexturePreviewSrvs)
    {
        if (srv.Index == UINT_MAX)
        {
            srv = m_descriptorHeapAllocator.AllocWithHandle();
        }
    }
}

void RtPbrSurveyEngine::RegisterRenderTexture(const Engine::RenderTextureSpec& spec)
{
    TransientResource r;

    r.state = TransientResourceState::Initialized;
    r.name = spec.name;
    r.persistent = spec.persistent;
    r.desc = MakeRenderTextureDesc(spec);
    r.clearValue = spec.clearValue;
    r.hasClearValue = spec.hasClearValue;
    r.initialState = spec.initialState;
    r.createRtv = spec.createRtv;
    r.createSrv = spec.createSrv;
    r.srvFormat = spec.srvFormat;
    r.createUav = spec.createUav;
    r.uavFormat = spec.uavFormat;

    m_resourceRegistry.RegisterTransientResource(std::move(r));
}

UINT RtPbrSurveyEngine::ResolveRenderTextureWidth(const Engine::RenderTextureSpec& spec) const
{
    switch (spec.sizeClass)
    {
        case Engine::RenderTextureSizeClass::RenderSize:
            return m_renderWidth;
        case Engine::RenderTextureSizeClass::OutputSize:
            return ResolvedSceneViewport().width;
        case Engine::RenderTextureSizeClass::Fixed:
        default:
            return spec.width;
    }
}

UINT RtPbrSurveyEngine::ResolveRenderTextureHeight(const Engine::RenderTextureSpec& spec) const
{
    switch (spec.sizeClass)
    {
        case Engine::RenderTextureSizeClass::RenderSize:
            return m_renderHeight;
        case Engine::RenderTextureSizeClass::OutputSize:
            return ResolvedSceneViewport().height;
        case Engine::RenderTextureSizeClass::Fixed:
        default:
            return spec.height;
    }
}

D3D12_RESOURCE_DESC RtPbrSurveyEngine::MakeRenderTextureDesc(const Engine::RenderTextureSpec& spec) const
{
    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = ResolveRenderTextureWidth(spec);
    desc.Height = ResolveRenderTextureHeight(spec);
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = spec.format;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    desc.Flags = spec.flags;
    return desc;
}

void RtPbrSurveyEngine::CreateCommittedRenderTexture(const Engine::RenderTextureSpec& spec,
                                                     ComPtr<ID3D12Resource>& resource,
                                                     const wchar_t* debugName)
{
    resource.Reset();

    const D3D12_RESOURCE_DESC desc = MakeRenderTextureDesc(spec);
    ThrowIfFailed(m_graphicsDevice.Device()->CreateCommittedResource(
        &CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT),
        D3D12_HEAP_FLAG_NONE,
        &desc,
        spec.initialState,
        spec.hasClearValue ? &spec.clearValue : nullptr,
        IID_PPV_ARGS(&resource)));

    resource->SetName(debugName);
}

Engine::RenderTextureSpec RtPbrSurveyEngine::MakeColorRenderTextureSpec(
    const char* name, Engine::RenderTextureSizeClass sizeClass) const
{
    Engine::RenderTextureSpec spec = {};
    spec.name = name;
    spec.sizeClass = sizeClass;
    spec.format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    spec.flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    spec.initialState = D3D12_RESOURCE_STATE_RENDER_TARGET;
    spec.clearValue.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    spec.clearValue.Color[0] = 0.0f;
    spec.clearValue.Color[1] = 0.0f;
    spec.clearValue.Color[2] = 0.0f;
    spec.clearValue.Color[3] = 1.0f;
    spec.hasClearValue = true;
    spec.createRtv = true;
    spec.createSrv = true;
    spec.srvFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
    spec.persistent = true;
    return spec;
}

Engine::RenderTextureSpec RtPbrSurveyEngine::MakeRenderSizeTextureSpec(const char* name,
                                                                       DXGI_FORMAT format,
                                                                       D3D12_RESOURCE_FLAGS flags,
                                                                       D3D12_RESOURCE_STATES initialState) const
{
    Engine::RenderTextureSpec spec = {};
    spec.name = name;
    spec.sizeClass = Engine::RenderTextureSizeClass::RenderSize;
    spec.format = format;
    spec.flags = flags;
    spec.initialState = initialState;
    return spec;
}

void RtPbrSurveyEngine::RegisterDepthStencil()
{
    Engine::RenderTextureSpec spec = {};
    spec.name = kDepthStencilResourceName;
    spec.sizeClass = Engine::RenderTextureSizeClass::RenderSize;
    spec.format = DXGI_FORMAT_R32_TYPELESS;
    spec.flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    spec.initialState = D3D12_RESOURCE_STATE_DEPTH_WRITE;
    spec.clearValue.Format = DXGI_FORMAT_D32_FLOAT;
    spec.clearValue.DepthStencil.Depth = 1.0f;
    spec.clearValue.DepthStencil.Stencil = 0;
    spec.hasClearValue = true;
    spec.persistent = true;
    RegisterRenderTexture(spec);
}

void RtPbrSurveyEngine::RegisterLightPassRenderTarget()
{
    RegisterRenderTexture(
        MakeColorRenderTextureSpec(kLightPassRenderTargetResourceName, Engine::RenderTextureSizeClass::RenderSize));
}

void RtPbrSurveyEngine::RegisterReflectionEvaluatedRadiance()
{
    RegisterRenderTexture(
        MakeColorRenderTextureSpec(kReflectionEvaluatedRadianceResourceName, Engine::RenderTextureSizeClass::RenderSize));
}

void RtPbrSurveyEngine::RegisterReflectionSpecularEstimate()
{
    RegisterRenderTexture(
        MakeColorRenderTextureSpec(kReflectionSpecularEstimateResourceName, Engine::RenderTextureSizeClass::RenderSize));
}

void RtPbrSurveyEngine::RegisterReflectionRoughness()
{
    Engine::RenderTextureSpec spec = {};
    spec.name = kReflectionRoughnessResourceName;
    spec.sizeClass = Engine::RenderTextureSizeClass::RenderSize;
    spec.format = DXGI_FORMAT_R8_UNORM;
    spec.flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    spec.initialState = D3D12_RESOURCE_STATE_RENDER_TARGET;
    spec.clearValue.Format = DXGI_FORMAT_R8_UNORM;
    spec.clearValue.Color[0] = 1.0f;
    spec.hasClearValue = true;
    spec.createRtv = true;
    spec.createSrv = true;
    spec.srvFormat = DXGI_FORMAT_R8_UNORM;
    spec.persistent = true;
    RegisterRenderTexture(spec);
}

void RtPbrSurveyEngine::RegisterReflectionSpecularAlbedo()
{
    RegisterRenderTexture(
        MakeColorRenderTextureSpec(kReflectionSpecularAlbedoResourceName, Engine::RenderTextureSizeClass::RenderSize));
}

void RtPbrSurveyEngine::RegisterReflectionSpecularHitDistance()
{
    Engine::RenderTextureSpec spec = {};
    spec.name = kReflectionSpecularHitDistanceResourceName;
    spec.sizeClass = Engine::RenderTextureSizeClass::RenderSize;
    spec.format = DXGI_FORMAT_R16_FLOAT;
    spec.flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    spec.initialState = D3D12_RESOURCE_STATE_RENDER_TARGET;
    spec.clearValue.Format = DXGI_FORMAT_R16_FLOAT;
    spec.clearValue.Color[0] = 0.0f;
    spec.hasClearValue = true;
    spec.createRtv = true;
    spec.createSrv = true;
    spec.srvFormat = DXGI_FORMAT_R16_FLOAT;
    spec.persistent = true;
    RegisterRenderTexture(spec);
}

void RtPbrSurveyEngine::RegisterReflectionResolvedRadiance()
{
    for (const char* resourceName : kReflectionResolvedRadianceResourceNames)
    {
        Engine::RenderTextureSpec spec =
            MakeColorRenderTextureSpec(resourceName, Engine::RenderTextureSizeClass::RenderSize);
        spec.flags |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        RegisterRenderTexture(spec);
    }
}

void RtPbrSurveyEngine::RegisterReflectionDenoisedRadiance()
{
    RegisterRenderTexture(
        MakeColorRenderTextureSpec(kReflectionDenoisedRadianceResourceName, Engine::RenderTextureSizeClass::RenderSize));
}

void RtPbrSurveyEngine::RegisterReflectionAuxiliaryHistory()
{
    for (const char* resourceName : kReflectionHistoryDepthResourceNames)
    {
        Engine::RenderTextureSpec spec =
            MakeColorRenderTextureSpec(resourceName, Engine::RenderTextureSizeClass::RenderSize);
        spec.format = DXGI_FORMAT_R32_FLOAT;
        spec.clearValue.Format = DXGI_FORMAT_R32_FLOAT;
        spec.clearValue.Color[0] = 1.0f;
        spec.srvFormat = DXGI_FORMAT_R32_FLOAT;
        RegisterRenderTexture(spec);
    }
    for (const char* resourceName : kReflectionHistoryNormalResourceNames)
    {
        RegisterRenderTexture(MakeColorRenderTextureSpec(resourceName, Engine::RenderTextureSizeClass::RenderSize));
    }
}

void RtPbrSurveyEngine::RegisterReflectionEstimatorHistory()
{
    for (const char* resourceName : kReflectionResolvedSpecularEstimateResourceNames)
    {
        RegisterRenderTexture(MakeColorRenderTextureSpec(resourceName, Engine::RenderTextureSizeClass::RenderSize));
    }
    for (const char* resourceName : kReflectionSpecularMomentsResourceNames)
    {
        Engine::RenderTextureSpec spec =
            MakeColorRenderTextureSpec(resourceName, Engine::RenderTextureSizeClass::RenderSize);
        spec.format = DXGI_FORMAT_R32G32_FLOAT;
        spec.clearValue.Format = DXGI_FORMAT_R32G32_FLOAT;
        spec.srvFormat = DXGI_FORMAT_R32G32_FLOAT;
        RegisterRenderTexture(spec);
    }
    for (const char* resourceName : kReflectionSpecularConfidenceResourceNames)
    {
        Engine::RenderTextureSpec spec =
            MakeColorRenderTextureSpec(resourceName, Engine::RenderTextureSizeClass::RenderSize);
        spec.format = DXGI_FORMAT_R16_FLOAT;
        spec.clearValue.Format = DXGI_FORMAT_R16_FLOAT;
        spec.srvFormat = DXGI_FORMAT_R16_FLOAT;
        RegisterRenderTexture(spec);
    }
}

void RtPbrSurveyEngine::RegisterTemporalUpscalerSceneColor()
{
    Engine::RenderTextureSpec spec =
        MakeColorRenderTextureSpec(kTemporalUpscalerSceneColorResourceName,
                                   Engine::RenderTextureSizeClass::OutputSize);
    spec.flags |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    RegisterRenderTexture(spec);
}

void RtPbrSurveyEngine::RegisterPathTracingResources()
{
    Engine::RenderTextureSpec accumulation = {};
    accumulation.name = kPathTracingAccumulationResourceName;
    accumulation.sizeClass = Engine::RenderTextureSizeClass::RenderSize;
    accumulation.format = DXGI_FORMAT_R32G32B32A32_FLOAT;
    accumulation.flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    accumulation.initialState = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    accumulation.createSrv = true;
    accumulation.srvFormat = accumulation.format;
    accumulation.createUav = true;
    accumulation.uavFormat = accumulation.format;
    accumulation.persistent = true;
    RegisterRenderTexture(accumulation);

    Engine::RenderTextureSpec sceneColor = {};
    sceneColor.name = kPathTracingSceneColorResourceName;
    sceneColor.sizeClass = Engine::RenderTextureSizeClass::RenderSize;
    sceneColor.format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    sceneColor.flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    sceneColor.initialState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    sceneColor.createSrv = true;
    sceneColor.srvFormat = sceneColor.format;
    sceneColor.createUav = true;
    sceneColor.uavFormat = sceneColor.format;
    sceneColor.persistent = true;
    RegisterRenderTexture(sceneColor);

    static constexpr DXGI_FORMAT kGuideFormats[PathTracingGuideDenoiserPrimaryPosition + 1] = {
        DXGI_FORMAT_R16G16B16A16_FLOAT,
        DXGI_FORMAT_R32_FLOAT,
        DXGI_FORMAT_R16G16_FLOAT,
        DXGI_FORMAT_R16G16B16A16_FLOAT,
        DXGI_FORMAT_R16G16B16A16_FLOAT,
        DXGI_FORMAT_R16G16B16A16_FLOAT,
        DXGI_FORMAT_R32G32B32A32_FLOAT,
        DXGI_FORMAT_R16G16B16A16_FLOAT,
        DXGI_FORMAT_R32G32B32A32_FLOAT,
        DXGI_FORMAT_R32G32B32A32_FLOAT,
        DXGI_FORMAT_R32G32B32A32_FLOAT,
        DXGI_FORMAT_R32G32B32A32_FLOAT,
        DXGI_FORMAT_R32G32B32A32_FLOAT,
        DXGI_FORMAT_R32G32B32A32_FLOAT,
        DXGI_FORMAT_R32G32B32A32_FLOAT,
        DXGI_FORMAT_R32G32B32A32_FLOAT,
        DXGI_FORMAT_R32G32B32A32_FLOAT,
        DXGI_FORMAT_R32G32B32A32_FLOAT,
        DXGI_FORMAT_R32G32B32A32_FLOAT,
        DXGI_FORMAT_R32G32B32A32_FLOAT,
    };
    for (UINT i = 0; i < PathTracingGuideTextureCount; ++i)
    {
        Engine::RenderTextureSpec guide = {};
        guide.name = kPathTracingGuideTextureResourceNames[i];
        guide.sizeClass = Engine::RenderTextureSizeClass::RenderSize;
        guide.format =
            i < PathTracingGuideDenoiserPrimaryPosition + 1 ? kGuideFormats[i] : DXGI_FORMAT_R32G32B32A32_FLOAT;
#ifdef RTPBRSURVEY_NRD_RECONSTRUCTION_DIAGNOSTICS
        if (i == PathTracingGuideNrdTiles)
        {
            guide.sizeClass = Engine::RenderTextureSizeClass::Fixed;
            guide.width = (m_renderWidth + 15) / 16;
            guide.height = (m_renderHeight + 15) / 16;
            guide.format = DXGI_FORMAT_R32_FLOAT;
        }
#endif
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
        if (i >= PathTracingGuideRrColor)
        {
            guide.format = (i <= PathTracingGuideRrNormal || i >= PathTracingGuideRrOutput)
                               ? DXGI_FORMAT_R32G32B32A32_FLOAT
                           : i == PathTracingGuideRrMotion ? DXGI_FORMAT_R32G32_FLOAT
                                                           : DXGI_FORMAT_R32_FLOAT;
            if (i >= PathTracingGuideRrOutput)
            {
                guide.sizeClass = Engine::RenderTextureSizeClass::OutputSize;
            }
        }
#endif
        guide.flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        guide.initialState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        guide.createSrv = true;
        guide.srvFormat = guide.format;
        guide.createUav = true;
        guide.uavFormat = guide.format;
        guide.persistent = true;
        RegisterRenderTexture(guide);
    }
}

void RtPbrSurveyEngine::RegisterDebugTexturePreview()
{
    for (UINT i = 0; i < kMaxDebugTextureOutputCount; ++i)
    {
        Engine::RenderTextureSpec spec = {};
        spec.name = kDebugTexturePreviewResourceNames[i];
        if (i < kMaxDebugTexturePreviewCount)
        {
            spec.sizeClass = Engine::RenderTextureSizeClass::RenderSize;
        }
        else
        {
            spec.sizeClass = Engine::RenderTextureSizeClass::Fixed;
            spec.width = kDebugTextureThumbnailWidth;
            spec.height = kDebugTextureThumbnailHeight;
        }
        spec.format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        spec.initialState = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        spec.flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        spec.createRtv = true;
        spec.createSrv = true;
        spec.srvFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
        spec.persistent = true;
        RegisterRenderTexture(spec);
    }
}

void RtPbrSurveyEngine::CreateDepthStencilDescriptors()
{
    D3D12_DEPTH_STENCIL_VIEW_DESC dsvDesc = {};
    dsvDesc.Format = DXGI_FORMAT_D32_FLOAT;
    dsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
    dsvDesc.Texture2D.MipSlice = 0;
    m_graphicsDevice.Device()->CreateDepthStencilView(
        m_depthStencil.Get(), &dsvDesc, m_dsvHeap->GetCPUDescriptorHandleForHeapStart());

    assert(m_depthStencilSrv.Index == m_gbuffer.srvHandles[Engine::GBuffer::Albedo].Index + Engine::GBuffer::kCount);

    D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Format = DXGI_FORMAT_R32_FLOAT;
    srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvDesc.Texture2D.MipLevels = 1;
    m_graphicsDevice.Device()->CreateShaderResourceView(m_depthStencil.Get(), &srvDesc, m_depthStencilSrv.cpu);
}

void RtPbrSurveyEngine::CreateShadowMask()
{
    const Engine::RenderTextureSpec spec = MakeRenderSizeTextureSpec(kShadowMaskResourceName,
                                                                     DXGI_FORMAT_R8_UNORM,
                                                                     D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                                                                     D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    CreateCommittedRenderTexture(spec, m_shadowMask, L"ShadowMask");

    CreateShadowMaskDescriptors();
}

void RtPbrSurveyEngine::CreateShadowMaskDescriptors()
{
    if (!m_shadowMaskRange.IsValid())
    {
        m_shadowMaskRange = m_stageAllocator.AllocContiguous(kShadowMaskDescriptorCount);
    }

    D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Format = DXGI_FORMAT_R8_UNORM;
    srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvDesc.Texture2D.MipLevels = 1;
    m_graphicsDevice.Device()->CreateShaderResourceView(m_shadowMask.Get(), &srvDesc,
                                                        m_stageAllocator.CpuHandle(m_shadowMaskRange.Start));

    D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc = {};
    uavDesc.Format = DXGI_FORMAT_R8_UNORM;
    uavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
    m_graphicsDevice.Device()->CreateUnorderedAccessView(m_shadowMask.Get(), nullptr, &uavDesc,
                                                         m_stageAllocator.CpuHandle(m_shadowMaskRange.Start + 1));
}

void RtPbrSurveyEngine::CreateDiffuseEnvironmentVisibility()
{
    const Engine::RenderTextureSpec spec = MakeRenderSizeTextureSpec(kDiffuseEnvironmentVisibilityResourceName,
        DXGI_FORMAT_R16_FLOAT, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    CreateCommittedRenderTexture(spec, m_diffuseEnvironmentVisibility, L"DiffuseEnvironmentVisibility");
    if (!m_diffuseEnvironmentVisibilityRange.IsValid())
    {
        m_diffuseEnvironmentVisibilityRange = m_stageAllocator.AllocContiguous(2);
    }
    D3D12_SHADER_RESOURCE_VIEW_DESC srv = {};
    srv.Format = DXGI_FORMAT_R16_FLOAT;
    srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Texture2D.MipLevels = 1;
    m_graphicsDevice.Device()->CreateShaderResourceView(m_diffuseEnvironmentVisibility.Get(), &srv,
        m_stageAllocator.CpuHandle(m_diffuseEnvironmentVisibilityRange.Start));
    D3D12_UNORDERED_ACCESS_VIEW_DESC uav = {};
    uav.Format = DXGI_FORMAT_R16_FLOAT;
    uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
    m_graphicsDevice.Device()->CreateUnorderedAccessView(m_diffuseEnvironmentVisibility.Get(), nullptr, &uav,
        m_stageAllocator.CpuHandle(m_diffuseEnvironmentVisibilityRange.Start + 1));
    m_graphicsDevice.Device()->CopyDescriptorsSimple(1,
        m_stageAllocator.CpuHandle(m_shadowMaskRange.Start + 2),
        m_stageAllocator.CpuHandle(m_diffuseEnvironmentVisibilityRange.Start),
        D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
}

void RtPbrSurveyEngine::CreateReflectionRayHit()
{
    const Engine::RenderTextureSpec spec = MakeRenderSizeTextureSpec(kReflectionRayHitResourceName,
                                                                     DXGI_FORMAT_R16G16B16A16_FLOAT,
                                                                     D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                                                                     D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    CreateCommittedRenderTexture(spec, m_reflectionRayHit, L"ReflectionRayHit");

    CreateReflectionRayHitDescriptors();
}

void RtPbrSurveyEngine::CreateReflectionRayHitDescriptors()
{
    if (m_reflectionRayHitSrv.Index == UINT_MAX)
    {
        m_reflectionRayHitSrv = m_descriptorHeapAllocator.AllocWithHandle();
    }
    if (m_reflectionRayHitUav.Index == UINT_MAX)
    {
        m_reflectionRayHitUav = m_descriptorHeapAllocator.AllocWithHandle();
    }

    D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvDesc.Texture2D.MipLevels = 1;
    m_graphicsDevice.Device()->CreateShaderResourceView(
        m_reflectionRayHit.Get(), &srvDesc, m_reflectionRayHitSrv.cpu);

    D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc = {};
    uavDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    uavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
    m_graphicsDevice.Device()->CreateUnorderedAccessView(
        m_reflectionRayHit.Get(), nullptr, &uavDesc, m_reflectionRayHitUav.cpu);
}

void RtPbrSurveyEngine::CreateReflectionRayColor()
{
    const Engine::RenderTextureSpec spec = MakeRenderSizeTextureSpec(kReflectionRayColorResourceName,
                                                                     DXGI_FORMAT_R16G16B16A16_FLOAT,
                                                                     D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                                                                     D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    CreateCommittedRenderTexture(spec, m_reflectionRayColor, L"ReflectionRayColor");

    CreateReflectionRayColorDescriptors();
}

void RtPbrSurveyEngine::CreateReflectionRayColorDescriptors()
{
    if (m_reflectionRayColorSrv.Index == UINT_MAX)
    {
        m_reflectionRayColorSrv = m_descriptorHeapAllocator.AllocWithHandle();
    }
    if (m_reflectionRayColorUav.Index == UINT_MAX)
    {
        m_reflectionRayColorUav = m_descriptorHeapAllocator.AllocWithHandle();
    }

    D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvDesc.Texture2D.MipLevels = 1;
    m_graphicsDevice.Device()->CreateShaderResourceView(
        m_reflectionRayColor.Get(), &srvDesc, m_reflectionRayColorSrv.cpu);

    D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc = {};
    uavDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    uavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
    m_graphicsDevice.Device()->CreateUnorderedAccessView(
        m_reflectionRayColor.Get(), nullptr, &uavDesc, m_reflectionRayColorUav.cpu);
}

void RtPbrSurveyEngine::CreateReflectionRayMaterial()
{
    const Engine::RenderTextureSpec spec = MakeRenderSizeTextureSpec(kReflectionRayMaterialResourceName,
                                                                     DXGI_FORMAT_R16G16B16A16_FLOAT,
                                                                     D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                                                                     D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    CreateCommittedRenderTexture(spec, m_reflectionRayMaterial, L"ReflectionRayMaterial");

    CreateReflectionRayMaterialDescriptors();
}

void RtPbrSurveyEngine::CreateReflectionRayMaterialDescriptors()
{
    if (m_reflectionRayMaterialSrv.Index == UINT_MAX)
    {
        m_reflectionRayMaterialSrv = m_descriptorHeapAllocator.AllocWithHandle();
    }
    if (m_reflectionRayMaterialUav.Index == UINT_MAX)
    {
        m_reflectionRayMaterialUav = m_descriptorHeapAllocator.AllocWithHandle();
    }

    D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvDesc.Texture2D.MipLevels = 1;
    m_graphicsDevice.Device()->CreateShaderResourceView(
        m_reflectionRayMaterial.Get(), &srvDesc, m_reflectionRayMaterialSrv.cpu);

    D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc = {};
    uavDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    uavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
    m_graphicsDevice.Device()->CreateUnorderedAccessView(
        m_reflectionRayMaterial.Get(), nullptr, &uavDesc, m_reflectionRayMaterialUav.cpu);
}

void RtPbrSurveyEngine::CreateReflectionRayEmission()
{
    const Engine::RenderTextureSpec spec = MakeRenderSizeTextureSpec(kReflectionRayEmissionResourceName,
                                                                     DXGI_FORMAT_R16G16B16A16_FLOAT,
                                                                     D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                                                                     D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    CreateCommittedRenderTexture(spec, m_reflectionRayEmission, L"ReflectionRayEmission");
    const auto rgbSpec = MakeRenderSizeTextureSpec(kRoughEnvironmentRgbResourceName, spec.format,
        D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    CreateCommittedRenderTexture(rgbSpec, m_roughEnvironmentRgb, L"RoughEnvironmentRgb");

    CreateReflectionRayEmissionDescriptors();
}

void RtPbrSurveyEngine::CreateReflectionRayEmissionDescriptors()
{
    if (m_reflectionRayEmissionSrv.Index == UINT_MAX)
    {
        m_reflectionRayEmissionSrv = m_descriptorHeapAllocator.AllocWithHandle();
    }
    if (m_reflectionRayEmissionUav.Index == UINT_MAX)
    {
        m_reflectionRayEmissionUav = m_descriptorHeapAllocator.AllocWithHandle();
    }

    D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvDesc.Texture2D.MipLevels = 1;
    m_graphicsDevice.Device()->CreateShaderResourceView(
        m_reflectionRayEmission.Get(), &srvDesc, m_reflectionRayEmissionSrv.cpu);

    D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc = {};
    uavDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    uavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
    m_graphicsDevice.Device()->CreateUnorderedAccessView(
        m_reflectionRayEmission.Get(), nullptr, &uavDesc, m_reflectionRayEmissionUav.cpu);
    if (m_roughEnvironmentRgbSrv.Index == UINT_MAX)
    {
        m_roughEnvironmentRgbSrv = m_descriptorHeapAllocator.AllocWithHandle();
        m_roughEnvironmentRgbUav = m_descriptorHeapAllocator.AllocWithHandle();
    }
    m_graphicsDevice.Device()->CreateShaderResourceView(m_roughEnvironmentRgb.Get(), &srvDesc, m_roughEnvironmentRgbSrv.cpu);
    m_graphicsDevice.Device()->CreateUnorderedAccessView(m_roughEnvironmentRgb.Get(), nullptr, &uavDesc, m_roughEnvironmentRgbUav.cpu);
}

D3D12_CPU_DESCRIPTOR_HANDLE RtPbrSurveyEngine::GetBackBufferRtv() const
{
    CD3DX12_CPU_DESCRIPTOR_HANDLE h(
        m_rtvHeap->GetCPUDescriptorHandleForHeapStart(), m_currentFrameIndex, m_rtvDescriptorSize);
    return h;
}

D3D12_CPU_DESCRIPTOR_HANDLE RtPbrSurveyEngine::GetRtv(UINT rtvIndex) const
{
    CD3DX12_CPU_DESCRIPTOR_HANDLE h(m_rtvHeap->GetCPUDescriptorHandleForHeapStart());
    h.Offset(rtvIndex, m_rtvDescriptorSize);
    return h;
}

D3D12_CPU_DESCRIPTOR_HANDLE RtPbrSurveyEngine::GetDepthDsv() const
{
    return m_dsvHeap->GetCPUDescriptorHandleForHeapStart();
}

D3D12_CPU_DESCRIPTOR_HANDLE RtPbrSurveyEngine::GetGBufferRTV(UINT index) const
{
    return m_gbuffer.GetRTV(m_rtvHeap.Get(), m_rtvDescriptorSize, index);
}

D3D12_CPU_DESCRIPTOR_HANDLE RtPbrSurveyEngine::GetLightPassRTV() const
{
    return GetRtv(kLightPassRTVIndex);
}

D3D12_CPU_DESCRIPTOR_HANDLE RtPbrSurveyEngine::GetReflectionEvaluatedRadianceRTV() const
{
    return GetRtv(kReflectionEvaluatedRadianceRTVIndex);
}

D3D12_CPU_DESCRIPTOR_HANDLE RtPbrSurveyEngine::GetReflectionSpecularEstimateRTV() const
{
    return GetRtv(kReflectionSpecularEstimateRTVIndex);
}

D3D12_CPU_DESCRIPTOR_HANDLE RtPbrSurveyEngine::GetReflectionRoughnessRTV() const
{
    return GetRtv(kReflectionRoughnessRTVIndex);
}

D3D12_CPU_DESCRIPTOR_HANDLE RtPbrSurveyEngine::GetReflectionSpecularAlbedoRTV() const
{
    return GetRtv(kReflectionSpecularAlbedoRTVIndex);
}

D3D12_CPU_DESCRIPTOR_HANDLE RtPbrSurveyEngine::GetReflectionSpecularHitDistanceRTV() const
{
    return GetRtv(kReflectionSpecularHitDistanceRTVIndex);
}

D3D12_CPU_DESCRIPTOR_HANDLE RtPbrSurveyEngine::GetReflectionResolvedRadianceCurrentRTV() const
{
    const UINT writeIndex = m_reflectionHistoryState.readIndex ^ 1u;
    return GetRtv(kReflectionResolvedRadianceRTVBaseIndex + writeIndex);
}

D3D12_CPU_DESCRIPTOR_HANDLE RtPbrSurveyEngine::GetReflectionHistoryDepthCurrentRTV() const
{
    return GetRtv(kReflectionHistoryDepthRTVBaseIndex + (m_reflectionHistoryState.readIndex ^ 1u));
}

D3D12_CPU_DESCRIPTOR_HANDLE RtPbrSurveyEngine::GetReflectionHistoryNormalCurrentRTV() const
{
    return GetRtv(kReflectionHistoryNormalRTVBaseIndex + (m_reflectionHistoryState.readIndex ^ 1u));
}

D3D12_CPU_DESCRIPTOR_HANDLE RtPbrSurveyEngine::GetReflectionResolvedSpecularEstimateCurrentRTV() const
{
    return GetRtv(kReflectionResolvedSpecularEstimateRTVBaseIndex + (m_reflectionHistoryState.readIndex ^ 1u));
}

D3D12_CPU_DESCRIPTOR_HANDLE RtPbrSurveyEngine::GetReflectionSpecularMomentsCurrentRTV() const
{
    return GetRtv(kReflectionSpecularMomentsRTVBaseIndex + (m_reflectionHistoryState.readIndex ^ 1u));
}

D3D12_CPU_DESCRIPTOR_HANDLE RtPbrSurveyEngine::GetReflectionSpecularConfidenceCurrentRTV() const
{
    return GetRtv(kReflectionSpecularConfidenceRTVBaseIndex + (m_reflectionHistoryState.readIndex ^ 1u));
}

D3D12_CPU_DESCRIPTOR_HANDLE RtPbrSurveyEngine::GetReflectionDenoisedRadianceRTV() const
{
    return GetRtv(kReflectionDenoisedRadianceRTVIndex);
}

D3D12_CPU_DESCRIPTOR_HANDLE RtPbrSurveyEngine::GetTemporalUpscalerSceneColorRTV() const
{
    return GetRtv(kTemporalUpscalerSceneColorRTVIndex);
}

D3D12_CPU_DESCRIPTOR_HANDLE RtPbrSurveyEngine::GetDebugTexturePreviewRTV(UINT previewIndex) const
{
    return GetRtv(kDebugTexturePreviewRTVBaseIndex + previewIndex);
}

void RtPbrSurveyEngine::RegisterPassBindingResolvers()
{
    m_renderGraphRuntime.Bindings().Clear();

    m_renderGraphRuntime.Bindings().RegisterRtv(m_renderGraphRuntime.RegisterRtv(RtvName::BackBuffer),
                                                [this]() { return GetBackBufferRtv(); });
    m_renderGraphRuntime.Bindings().RegisterRtv(m_renderGraphRuntime.RegisterRtv(RtvName::GBufferAlbedo),
                                                [this]() { return GetGBufferRTV(Engine::GBuffer::Albedo); });
    m_renderGraphRuntime.Bindings().RegisterRtv(m_renderGraphRuntime.RegisterRtv(RtvName::GBufferNormal),
                                                [this]() { return GetGBufferRTV(Engine::GBuffer::Normal); });
    m_renderGraphRuntime.Bindings().RegisterRtv(m_renderGraphRuntime.RegisterRtv(RtvName::GBufferMaterial),
                                                [this]() { return GetGBufferRTV(Engine::GBuffer::Material); });
    m_renderGraphRuntime.Bindings().RegisterRtv(m_renderGraphRuntime.RegisterRtv(RtvName::GBufferMotionVector),
                                                [this]() { return GetGBufferRTV(Engine::GBuffer::MotionVector); });
    m_renderGraphRuntime.Bindings().RegisterRtv(m_renderGraphRuntime.RegisterRtv(RtvName::GBufferPBRParams),
                                                [this]() { return GetGBufferRTV(Engine::GBuffer::PBRParams); });
    m_renderGraphRuntime.Bindings().RegisterRtv(m_renderGraphRuntime.RegisterRtv(RtvName::GBufferEmissive),
                                                [this]() { return GetGBufferRTV(Engine::GBuffer::Emissive); });
    m_renderGraphRuntime.Bindings().RegisterRtv(m_renderGraphRuntime.RegisterRtv(RtvName::GBufferObjectId),
                                                [this]() { return GetGBufferRTV(Engine::GBuffer::ObjectId); });
    m_renderGraphRuntime.Bindings().RegisterRtv(m_renderGraphRuntime.RegisterRtv(RtvName::LightPass),
                                                [this]() { return GetLightPassRTV(); });
    m_renderGraphRuntime.Bindings().RegisterRtv(m_renderGraphRuntime.RegisterRtv(RtvName::ReflectionEvaluatedRadiance),
                                                [this]() { return GetReflectionEvaluatedRadianceRTV(); });
    m_renderGraphRuntime.Bindings().RegisterRtv(m_renderGraphRuntime.RegisterRtv(RtvName::ReflectionSpecularEstimate),
                                                [this]() { return GetReflectionSpecularEstimateRTV(); });
    m_renderGraphRuntime.Bindings().RegisterRtv(m_renderGraphRuntime.RegisterRtv(RtvName::ReflectionRoughness),
                                                [this]() { return GetReflectionRoughnessRTV(); });
    m_renderGraphRuntime.Bindings().RegisterRtv(m_renderGraphRuntime.RegisterRtv(RtvName::ReflectionSpecularAlbedo),
                                                [this]() { return GetReflectionSpecularAlbedoRTV(); });
    m_renderGraphRuntime.Bindings().RegisterRtv(
        m_renderGraphRuntime.RegisterRtv(RtvName::ReflectionSpecularHitDistance),
        [this]() { return GetReflectionSpecularHitDistanceRTV(); });
    m_renderGraphRuntime.Bindings().RegisterRtv(
        m_renderGraphRuntime.RegisterRtv(RtvName::ReflectionResolvedRadianceCurrent),
        [this]() { return GetReflectionResolvedRadianceCurrentRTV(); });
    m_renderGraphRuntime.Bindings().RegisterRtv(
        m_renderGraphRuntime.RegisterRtv(RtvName::ReflectionHistoryDepthCurrent),
        [this]() { return GetReflectionHistoryDepthCurrentRTV(); });
    m_renderGraphRuntime.Bindings().RegisterRtv(
        m_renderGraphRuntime.RegisterRtv(RtvName::ReflectionHistoryNormalCurrent),
        [this]() { return GetReflectionHistoryNormalCurrentRTV(); });
    m_renderGraphRuntime.Bindings().RegisterRtv(
        m_renderGraphRuntime.RegisterRtv(RtvName::ReflectionResolvedSpecularEstimateCurrent),
        [this]() { return GetReflectionResolvedSpecularEstimateCurrentRTV(); });
    m_renderGraphRuntime.Bindings().RegisterRtv(
        m_renderGraphRuntime.RegisterRtv(RtvName::ReflectionSpecularMomentsCurrent),
        [this]() { return GetReflectionSpecularMomentsCurrentRTV(); });
    m_renderGraphRuntime.Bindings().RegisterRtv(
        m_renderGraphRuntime.RegisterRtv(RtvName::ReflectionSpecularConfidenceCurrent),
        [this]() { return GetReflectionSpecularConfidenceCurrentRTV(); });
    m_renderGraphRuntime.Bindings().RegisterRtv(
        m_renderGraphRuntime.RegisterRtv(RtvName::ReflectionDenoisedRadiance),
        [this]() { return GetReflectionDenoisedRadianceRTV(); });
    m_renderGraphRuntime.Bindings().RegisterRtv(
        m_renderGraphRuntime.RegisterRtv(RtvName::TemporalUpscalerSceneColor),
        [this]() { return GetTemporalUpscalerSceneColorRTV(); });
    for (UINT i = 0; i < kMaxDebugTextureOutputCount; ++i)
    {
        m_renderGraphRuntime.Bindings().RegisterRtv(
            m_renderGraphRuntime.RegisterRtv(kDebugTexturePreviewRtvNames[i]),
            [this, i]() { return GetDebugTexturePreviewRTV(i); });
    }

    m_renderGraphRuntime.Bindings().RegisterDsv(m_renderGraphRuntime.RegisterDsv(DsvName::Depth),
                                                [this]() { return GetDepthDsv(); });

    m_renderGraphRuntime.Bindings().RegisterDescriptor(m_renderGraphRuntime.RegisterDescriptor(Desc::TextureTable),
                                                       [this]() { return m_textureTableStart.gpu; });
    m_renderGraphRuntime.Bindings().RegisterDescriptor(
        m_renderGraphRuntime.RegisterDescriptor(Desc::InstanceBufferSrv),
        [this]() { return m_frameResources[m_currentFrameIndex].instanceBufferSrv.Gpu(); });
    m_renderGraphRuntime.Bindings().RegisterDescriptor(m_renderGraphRuntime.RegisterDescriptor(Desc::MaterialBufferSrv),
                                                       [this]() { return m_materialBuffer.Srv().gpu; });
    m_renderGraphRuntime.Bindings().RegisterDescriptor(
        m_renderGraphRuntime.RegisterDescriptor(Desc::MaterialBufferRawSrv),
        [this]() { return m_materialBuffer.RawSrv().gpu; });
    m_renderGraphRuntime.Bindings().RegisterDescriptor(m_renderGraphRuntime.RegisterDescriptor(Desc::EnvironmentMapSrv),
                                                       [this]() { return m_environmentMap.Srv().gpu; });
    m_renderGraphRuntime.Bindings().RegisterDescriptor(
        m_renderGraphRuntime.RegisterDescriptor(Desc::CameraCbv),
        [this]() { return m_frameResources[m_currentFrameIndex].cameraCB.cbv.gpu; });
    m_renderGraphRuntime.Bindings().RegisterDescriptor(
        m_renderGraphRuntime.RegisterDescriptor(Desc::LightCbv),
        [this]() { return m_frameResources[m_currentFrameIndex].lightCB.cbv.gpu; });
    m_renderGraphRuntime.Bindings().RegisterDescriptor(m_renderGraphRuntime.RegisterDescriptor(Desc::GBufferAlbedoSrv),
                                                       [this]()
                                                       { return m_gbuffer.srvHandles[Engine::GBuffer::Albedo].gpu; });
    m_renderGraphRuntime.Bindings().RegisterDescriptor(
        m_renderGraphRuntime.RegisterDescriptor(Desc::ToneMapSceneColorSrv),
        [this]() { return ResolveToneMapSceneColorSrv(); });
    for (UINT i = 0; i < kMaxDebugTextureOutputCount; ++i)
    {
        m_renderGraphRuntime.Bindings().RegisterDescriptor(
            m_renderGraphRuntime.RegisterDescriptor(kDebugTexturePreviewDescriptorNames[i]),
            [this, i]() { return ResolveDebugTexturePreviewSourceSrv(i); });
    }
    m_renderGraphRuntime.Bindings().RegisterDescriptor(
        m_renderGraphRuntime.RegisterDescriptor(Desc::ReflectionEvaluatedRadianceSrv),
        [this]() { return m_reflectionEvaluatedRadianceSrv.gpu; });
    m_renderGraphRuntime.Bindings().RegisterDescriptor(
        m_renderGraphRuntime.RegisterDescriptor(Desc::ReflectionSpecularEstimateSrv),
        [this]() { return m_reflectionSpecularEstimateSrv.gpu; });
    m_renderGraphRuntime.Bindings().RegisterDescriptor(
        m_renderGraphRuntime.RegisterDescriptor(Desc::ReflectionRoughnessSrv),
        [this]() { return m_reflectionRoughnessSrv.gpu; });
    m_renderGraphRuntime.Bindings().RegisterDescriptor(
        m_renderGraphRuntime.RegisterDescriptor(Desc::ReflectionSpecularAlbedoSrv),
        [this]() { return m_reflectionSpecularAlbedoSrv.gpu; });
    m_renderGraphRuntime.Bindings().RegisterDescriptor(
        m_renderGraphRuntime.RegisterDescriptor(Desc::ReflectionSpecularHitDistanceSrv),
        [this]() { return m_reflectionSpecularHitDistanceSrv.gpu; });
    m_renderGraphRuntime.Bindings().RegisterDescriptor(
        m_renderGraphRuntime.RegisterDescriptor(Desc::ReflectionResolvedRadianceHistorySrv),
        [this]() { return m_reflectionResolvedRadianceSrv[m_reflectionHistoryState.readIndex].gpu; });
    m_renderGraphRuntime.Bindings().RegisterDescriptor(
        m_renderGraphRuntime.RegisterDescriptor(Desc::ReflectionResolvedRadianceCurrentSrv),
        [this]() { return m_reflectionResolvedRadianceSrv[m_reflectionHistoryState.readIndex ^ 1u].gpu; });
    m_renderGraphRuntime.Bindings().RegisterDescriptor(
        m_renderGraphRuntime.RegisterDescriptor(Desc::ReflectionDenoisedRadianceSrv),
        [this]() { return m_reflectionDenoisedRadianceSrv.gpu; });
    m_renderGraphRuntime.Bindings().RegisterDescriptor(
        m_renderGraphRuntime.RegisterDescriptor(Desc::ReflectionHistoryDepthSrv),
        [this]() { return m_reflectionHistoryDepthSrv[m_reflectionHistoryState.readIndex].gpu; });
    m_renderGraphRuntime.Bindings().RegisterDescriptor(
        m_renderGraphRuntime.RegisterDescriptor(Desc::ReflectionHistoryNormalSrv),
        [this]() { return m_reflectionHistoryNormalSrv[m_reflectionHistoryState.readIndex].gpu; });
    m_renderGraphRuntime.Bindings().RegisterDescriptor(
        m_renderGraphRuntime.RegisterDescriptor(Desc::ReflectionResolvedSpecularEstimateHistorySrv),
        [this]() { return m_reflectionResolvedSpecularEstimateSrv[m_reflectionHistoryState.readIndex].gpu; });
    m_renderGraphRuntime.Bindings().RegisterDescriptor(
        m_renderGraphRuntime.RegisterDescriptor(Desc::ReflectionResolvedSpecularEstimateCurrentSrv),
        [this]() { return m_reflectionResolvedSpecularEstimateSrv[m_reflectionHistoryState.readIndex ^ 1u].gpu; });
    m_renderGraphRuntime.Bindings().RegisterDescriptor(
        m_renderGraphRuntime.RegisterDescriptor(Desc::ReflectionSpecularMomentsHistorySrv),
        [this]() { return m_reflectionSpecularMomentsSrv[m_reflectionHistoryState.readIndex].gpu; });
    m_renderGraphRuntime.Bindings().RegisterDescriptor(
        m_renderGraphRuntime.RegisterDescriptor(Desc::ReflectionSpecularMomentsCurrentSrv),
        [this]() { return m_reflectionSpecularMomentsSrv[m_reflectionHistoryState.readIndex ^ 1u].gpu; });
    m_renderGraphRuntime.Bindings().RegisterDescriptor(
        m_renderGraphRuntime.RegisterDescriptor(Desc::ReflectionSpecularConfidenceHistorySrv),
        [this]() { return m_reflectionSpecularConfidenceSrv[m_reflectionHistoryState.readIndex].gpu; });
    m_renderGraphRuntime.Bindings().RegisterDescriptor(
        m_renderGraphRuntime.RegisterDescriptor(Desc::ReflectionSpecularConfidenceCurrentSrv),
        [this]() { return m_reflectionSpecularConfidenceSrv[m_reflectionHistoryState.readIndex ^ 1u].gpu; });
    m_renderGraphRuntime.Bindings().RegisterDescriptor(m_renderGraphRuntime.RegisterDescriptor(Desc::ShadowMaskSrv),
                                                       [this]()
                                                       { return m_stageAllocator.GpuHandle(m_shadowMaskRange.Start); });
    m_renderGraphRuntime.Bindings().RegisterDescriptor(
        m_renderGraphRuntime.RegisterDescriptor(Desc::DiffuseEnvironmentVisibilitySrv),
        [this]() { return m_stageAllocator.GpuHandle(m_diffuseEnvironmentVisibilityRange.Start); });
    m_renderGraphRuntime.Bindings().RegisterDescriptor(m_renderGraphRuntime.RegisterDescriptor(Desc::ShadowMaskUav),
                                                       [this]()
                                                       {
                                                           return m_stageAllocator.GpuHandle(m_shadowMaskRange.Start + 1);
                                                       });
    m_renderGraphRuntime.Bindings().RegisterDescriptor(
        m_renderGraphRuntime.RegisterDescriptor(Desc::ReflectionRayHitSrv),
        [this]()
        {
            return m_reflectionRayHitSrv.gpu;
        });
    m_renderGraphRuntime.Bindings().RegisterDescriptor(
        m_renderGraphRuntime.RegisterDescriptor(Desc::ReflectionRayColorSrv),
        [this]()
        {
            return m_reflectionRayColorSrv.gpu;
        });
    m_renderGraphRuntime.Bindings().RegisterDescriptor(
        m_renderGraphRuntime.RegisterDescriptor(Desc::ReflectionRayMaterialSrv),
        [this]()
        {
            return m_reflectionRayMaterialSrv.gpu;
        });
    m_renderGraphRuntime.Bindings().RegisterDescriptor(
        m_renderGraphRuntime.RegisterDescriptor(Desc::ReflectionRayEmissionSrv),
        [this]()
        {
            return m_reflectionRayEmissionSrv.gpu;
        });
    m_renderGraphRuntime.Bindings().RegisterDescriptor(
        m_renderGraphRuntime.RegisterDescriptor(Desc::ReflectionRayHitUav),
        [this]()
        {
            return m_reflectionRayHitUav.gpu;
        });
    m_renderGraphRuntime.Bindings().RegisterDescriptor(m_renderGraphRuntime.RegisterDescriptor(Desc::TlasDebugUav),
                                                       [this]()
                                                       {
                                                           return m_stageAllocator.GpuHandle(m_shadowMaskRange.Start + 1);
                                                       });
}

void RtPbrSurveyEngine::RegisterPassConstantsHandlers()
{
    m_renderGraphRuntime.Constants().Clear();
    m_renderGraphRuntime.Constants().Register(
        m_renderGraphRuntime.RegisterConstants("DiffuseEnvironmentVisibilityStrength"),
        [this](UINT rootParameterIndex)
        {
            const auto& settings = m_diffuseEnvironmentVisibilitySettings;
            const float constants[] = {
                IsDiffuseEnvironmentVisibilityActive() ? settings.strength : 0.0f,
                settings.spatialFilterEnabled ? 1.0f : 0.0f,
                settings.filterPlaneDistance, settings.filterWorldRadius};
            m_commandList->SetGraphicsRoot32BitConstants(rootParameterIndex, 4, constants, 0);
        });
    m_renderGraphRuntime.Constants().Register(
        m_renderGraphRuntime.RegisterConstants(ConstName::ToneMap),
        [this](UINT rootParameterIndex)
        {
            const bool nearestSampling = m_debugViewSettings.renderViewMode == RenderViewMode::DlssInputColor;
            auto constants = m_toneMapPass.MakeShaderConstants(m_hdrOutputPolicy.settings, nearestSampling);
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
            if (constants.highlightEnabled && m_renderingPath == RenderingPath::PathTracing &&
                ResolvePathTracingReconstructionPresentation().output == Engine::PathTracingReconstructionBackend::Rr)
            {
                const auto* key = m_ptRrLive->PublishedKey();
                const UINT slot = m_ptRrLive->PublishedSlot();
                XMFLOAT4X4 currentViewProjection;
                XMStoreFloat4x4(&currentViewProjection,
                    XMMatrixTranspose(XMLoadFloat4x4(&m_constantBufferData.viewProjection)));
                bool aligned = key && key->resetToken ==
                    m_pathTracingReconstructionHistory.Epoch(Engine::PathTracingReconstructionBackend::Rr) &&
                    memcmp(key->viewProjection.data(), &currentViewProjection, sizeof(currentViewProjection)) == 0 &&
                    m_rrInstancePoseFrameIds[slot] == key->frameId &&
                    m_rrInstancePoses[slot].size() == m_scene.instances.size();
                for (size_t i = 0; aligned && i < m_scene.instances.size(); ++i)
                {
                    const auto& retained = m_rrInstancePoses[slot][i];
                    const auto& current = m_scene.instances[i];
                    aligned = memcmp(&retained.world, &current.world, sizeof(current.world)) == 0 &&
                        retained.materialId == current.materialId && retained.meshId == current.meshId;
                }
                constants.highlightEnabled = aligned ? 1u : 0u;
            }
#endif
            m_commandList->SetGraphicsRoot32BitConstants(rootParameterIndex, sizeof(constants) / sizeof(UINT), &constants, 0);
        });
    m_renderGraphRuntime.Constants().Register(m_renderGraphRuntime.RegisterConstants(ConstName::GBufferDebugTarget),
                                              [this](UINT rootParameterIndex)
                                              {
                                                  struct GBufferDebugConstants
                                                  {
                                                      UINT debugTarget;
                                                      Engine::DepthVisualizationShaderConstants depthVisualization;
                                                  };
                                                  static_assert(sizeof(GBufferDebugConstants) == 9 * sizeof(UINT));
                                                  const GBufferDebugConstants constants = {
                                                      m_debugViewSettings.GetGBufferDebugTarget(),
                                                      m_depthVisualizationSettings.MakeShaderConstants(
                                                          m_scene.camera.nearZ,
                                                          m_scene.camera.farZ,
                                                          m_scene.camera.projection ==
                                                              Engine::CameraProjection::Orthographic)};
                                                  m_commandList->SetGraphicsRoot32BitConstants(
                                                      rootParameterIndex, 9, &constants, 0);
                                              });
    m_renderGraphRuntime.Constants().Register(
        m_renderGraphRuntime.RegisterConstants(ConstName::ReflectionRayHitDebugTarget),
        [this](UINT rootParameterIndex)
        {
            struct ReflectionRayHitDebugConstants
            {
                UINT debugTarget;
                float contributionMaxDistance;
                float contributionIntensity;
            };
            const ReflectionRayHitDebugConstants constants = {m_debugViewSettings.GetReflectionRayHitDebugTarget(),
                                                              m_hybridReflectionSettings.contributionMaxDistance,
                                                              m_hybridReflectionSettings.contributionIntensity};
            m_commandList->SetGraphicsRoot32BitConstants(rootParameterIndex, 3, &constants, 0);
        });
    m_renderGraphRuntime.Constants().Register(
        m_renderGraphRuntime.RegisterConstants(ConstName::TemporalReflection),
        [this](UINT rootParameterIndex)
        {
            struct TemporalReflectionConstants
            {
                UINT historyValid;
                float historyWeight;
                UINT frameIndex;
                float noiseStrength;
                UINT rejectedPixelNeighborhoodEnabled;
                UINT surfaceVarianceFilterEnabled;
                UINT varianceGuidedTemporalEnabled;
                UINT confidenceForceStableEvidence;
                UINT spatiotemporalSpatialPolicyEnabled;
            };
            const TemporalReflectionConstants constants = {
                m_reflectionHistoryState.valid ? 1u : 0u,
                std::clamp(m_hybridReflectionSettings.temporalHistoryWeight, 0.0f, 0.98f),
                m_reflectionTemporalFrameIndex,
                std::clamp(m_hybridReflectionSettings.temporalNoiseStrength, 0.0f, 1.0f),
                m_hybridReflectionSettings.rejectedPixelNeighborhoodEnabled ? 1u : 0u,
                m_hybridReflectionSettings.surfaceVarianceFilterEnabled ? 1u : 0u,
                m_hybridReflectionSettings.varianceGuidedTemporalEnabled ? 1u : 0u,
                m_hybridReflectionSettings.confidenceForceStableEvidence ? 1u : 0u,
                m_hybridReflectionSettings.spatiotemporalSpatialPolicyEnabled ? 1u : 0u};
            m_commandList->SetGraphicsRoot32BitConstants(rootParameterIndex, 9, &constants, 0);
        });
    m_renderGraphRuntime.Constants().Register(
        m_renderGraphRuntime.RegisterConstants(ConstName::ReflectionSampling),
        [this](UINT rootParameterIndex)
        {
            const UINT constants[3] = {
                m_hybridReflectionSettings.stochasticSamplingEnabled ? 1u : 0u,
                m_reflectionSamplingFrameIndex,
                m_hybridReflectionSettings.estimatorConstantIncidentRadianceEnabled ? 1u : 0u};
            m_commandList->SetGraphicsRoot32BitConstants(rootParameterIndex, 3, constants, 0);
        });
    for (UINT i = 0; i < kMaxDebugTextureOutputCount; ++i)
    {
        m_renderGraphRuntime.Constants().Register(
            m_renderGraphRuntime.RegisterConstants(kDebugTexturePreviewConstantsNames[i]),
            [this, i](UINT rootParameterIndex)
            {
                const Engine::DebugTexturePreviewSettings::ShaderConstants constants =
                    m_debugTexturePreviewSettings[i].MakeShaderConstants(
                        m_scene.camera.nearZ,
                        m_scene.camera.farZ,
                        m_scene.camera.projection == Engine::CameraProjection::Orthographic);
                m_commandList->SetGraphicsRoot32BitConstants(rootParameterIndex, 22, &constants, 0);
            });
    }
}

void RtPbrSurveyEngine::RegisterResourceResolvers()
{
    m_renderGraphRuntime.Resources().Clear();
    m_renderGraphRuntime.Resources().RegisterResource(kBackBufferResourceName,
                                                      [this]() { return m_renderTargets[m_currentFrameIndex].Get(); });
    m_renderGraphRuntime.Resources().RegisterResource(kMaterialBufferResourceName,
                                                      [this]() { return m_materialBuffer.Resource(); });
    m_renderGraphRuntime.Resources().RegisterResource(kSceneTlasResourceName,
                                                      [this]() { return m_accelerationStructures.tlas.Get(); });
    m_renderGraphRuntime.Resources().RegisterResource(kSceneVertexBufferResourceName,
                                                      [this]() { return m_vertexBuffer.Get(); });
    m_renderGraphRuntime.Resources().RegisterResource(
        kSceneIndexBufferResourceName, [this]() { return m_indexBuffer ? m_indexBuffer.Get() : m_vertexBuffer.Get(); });
    m_renderGraphRuntime.Resources().RegisterResource(
        kSceneInstanceBufferResourceName,
        [this]() { return m_frameResources[m_currentFrameIndex].instanceBuffer.Get(); });
    m_renderGraphRuntime.Resources().RegisterResource(kSceneMeshRangeBufferResourceName,
                                                      [this]() { return m_meshRangeBuffer.Get(); });
    m_renderGraphRuntime.Resources().RegisterResource(kPathTracingVertexBufferResourceName,
                                                      [this]() { return m_pathTracingVertexBuffer.Get(); });
    m_renderGraphRuntime.Resources().RegisterResource(kPathTracingIndexBufferResourceName,
                                                      [this]() { return m_pathTracingIndexBuffer.Get(); });
    m_renderGraphRuntime.Resources().RegisterResource(
        kSceneCameraConstantsResourceName,
        [this]() { return m_frameResources[m_currentFrameIndex].cameraCB.buffer.Get(); });
#ifdef RTPBRSURVEY_NRD_RECONSTRUCTION_DIAGNOSTICS
    m_renderGraphRuntime.Resources().RegisterResource(
        kNrdReconstructionConstantsResourceName,
        [this]() { return m_frameResources[m_currentFrameIndex].nrdReconstructionConstants.Get(); });
#endif
    m_renderGraphRuntime.Resources().RegisterResource(kDepthStencilResourceName,
                                                      [this]() { return m_depthStencil.Get(); });
    m_renderGraphRuntime.Resources().RegisterResource(kLightPassRenderTargetResourceName,
                                                      [this]() { return m_lightPassRenderTarget.Get(); });
    m_renderGraphRuntime.Resources().RegisterResource(kReflectionEvaluatedRadianceResourceName,
                                                      [this]() { return m_reflectionEvaluatedRadiance.Get(); });
    m_renderGraphRuntime.Resources().RegisterResource(kReflectionSpecularEstimateResourceName,
                                                      [this]() { return m_reflectionSpecularEstimate.Get(); });
    m_renderGraphRuntime.Resources().RegisterResource(kReflectionRoughnessResourceName,
                                                      [this]() { return m_reflectionRoughness.Get(); });
    m_renderGraphRuntime.Resources().RegisterResource(kReflectionSpecularAlbedoResourceName,
                                                      [this]() { return m_reflectionSpecularAlbedo.Get(); });
    m_renderGraphRuntime.Resources().RegisterResource(kReflectionSpecularHitDistanceResourceName,
                                                      [this]() { return m_reflectionSpecularHitDistance.Get(); });
    m_renderGraphRuntime.Resources().RegisterResource(kReflectionDenoisedRadianceResourceName,
                                                      [this]() { return m_reflectionDenoisedRadiance.Get(); });
    for (UINT i = 0; i < _countof(kReflectionResolvedRadianceResourceNames); ++i)
    {
        m_renderGraphRuntime.Resources().RegisterResource(
            kReflectionResolvedRadianceResourceNames[i],
            [this, i]() { return m_reflectionResolvedRadiance[i].Get(); });
    }
    for (UINT i = 0; i < 2; ++i)
    {
        m_renderGraphRuntime.Resources().RegisterResource(
            kReflectionHistoryDepthResourceNames[i], [this, i]() { return m_reflectionHistoryDepth[i].Get(); });
        m_renderGraphRuntime.Resources().RegisterResource(
            kReflectionHistoryNormalResourceNames[i], [this, i]() { return m_reflectionHistoryNormal[i].Get(); });
        m_renderGraphRuntime.Resources().RegisterResource(
            kReflectionResolvedSpecularEstimateResourceNames[i],
            [this, i]() { return m_reflectionResolvedSpecularEstimate[i].Get(); });
        m_renderGraphRuntime.Resources().RegisterResource(
            kReflectionSpecularMomentsResourceNames[i], [this, i]() { return m_reflectionSpecularMoments[i].Get(); });
        m_renderGraphRuntime.Resources().RegisterResource(
            kReflectionSpecularConfidenceResourceNames[i],
            [this, i]() { return m_reflectionSpecularConfidence[i].Get(); });
    }
    m_renderGraphRuntime.Resources().RegisterResource(kTemporalUpscalerSceneColorResourceName,
                                                      [this]() { return m_temporalUpscalerSceneColor.Get(); });
    m_renderGraphRuntime.Resources().RegisterResource(kEnvironmentMapResourceName,
                                                      [this]() { return m_environmentMap.Resource(); });
    m_renderGraphRuntime.Resources().RegisterResource(kPathTracingAccumulationResourceName,
                                                      [this]() { return m_pathTracingAccumulation.Get(); });
    m_renderGraphRuntime.Resources().RegisterResource(kPathTracingSceneColorResourceName,
                                                      [this]() { return m_pathTracingSceneColor.Get(); });
    for (UINT i = 0; i < PathTracingGuideTextureCount; ++i)
    {
        m_renderGraphRuntime.Resources().RegisterResource(
            kPathTracingGuideTextureResourceNames[i], [this, i]() { return m_pathTracingGuideTextures[i].Get(); });
    }
    for (UINT i = 0; i < kMaxDebugTextureOutputCount; ++i)
    {
        m_renderGraphRuntime.Resources().RegisterResource(kDebugTexturePreviewResourceNames[i],
                                                          [this, i]() { return m_debugTexturePreviews[i].Get(); });
    }
    m_renderGraphRuntime.Resources().RegisterResource(kShadowMaskResourceName, [this]() { return m_shadowMask.Get(); });
    m_renderGraphRuntime.Resources().RegisterResource(kDiffuseEnvironmentVisibilityResourceName,
        [this]() { return m_diffuseEnvironmentVisibility.Get(); });
    m_renderGraphRuntime.Resources().RegisterResource(kReflectionRayHitResourceName,
                                                       [this]() { return m_reflectionRayHit.Get(); });
    m_renderGraphRuntime.Resources().RegisterResource(kReflectionRayColorResourceName,
                                                       [this]() { return m_reflectionRayColor.Get(); });
    m_renderGraphRuntime.Resources().RegisterResource(kReflectionRayMaterialResourceName,
                                                       [this]() { return m_reflectionRayMaterial.Get(); });
    m_renderGraphRuntime.Resources().RegisterResource(kReflectionRayEmissionResourceName,
                                                       [this]() { return m_reflectionRayEmission.Get(); });
    m_renderGraphRuntime.Bindings().RegisterDescriptor(m_renderGraphRuntime.RegisterDescriptor(Desc::RoughEnvironmentRgbSrv),
                                                       [this]() { return m_roughEnvironmentRgbSrv.gpu; });
    m_renderGraphRuntime.Resources().RegisterResource(kRoughEnvironmentRgbResourceName,
                                                       [this]() { return m_roughEnvironmentRgb.Get(); });
    for (UINT i = 0; i < Engine::GBuffer::kCount; ++i)
    {
        m_renderGraphRuntime.Resources().RegisterResource(kGBufferResourceNames[i],
                                                          [this, i]() { return m_gbuffer.resources[i].Get(); });
    }
    m_renderGraphRuntime.Resources().SetFallbackResolver([this](const std::string& name)
                                                         { return FindTransientD3DResource(name); });
}

void RtPbrSurveyEngine::CreateDepthStencil(UINT width, UINT height)
{
    // Release if DS exist
    m_depthStencil.Reset();

    // Create Depth Resource
    D3D12_DESCRIPTOR_HEAP_DESC dsvHeapDesc = {};
    dsvHeapDesc.NumDescriptors = 1;
    dsvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    dsvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;

    ThrowIfFailed(m_graphicsDevice.Device()->CreateDescriptorHeap(&dsvHeapDesc, IID_PPV_ARGS(&m_dsvHeap)));

    D3D12_RESOURCE_DESC depthDesc = {};
    depthDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    depthDesc.Width = width;
    depthDesc.Height = height;
    depthDesc.DepthOrArraySize = 1;
    depthDesc.MipLevels = 1;
    depthDesc.Format = DXGI_FORMAT_R32_TYPELESS;
    depthDesc.SampleDesc.Count = 1;
    depthDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    depthDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

    D3D12_CLEAR_VALUE clearValue = {};
    clearValue.Format = DXGI_FORMAT_D32_FLOAT;
    clearValue.DepthStencil.Depth = 1.0f;
    clearValue.DepthStencil.Stencil = 0;

    ThrowIfFailed(m_graphicsDevice.Device()->CreateCommittedResource(&CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT),
                                                                     D3D12_HEAP_FLAG_NONE,
                                                                     &depthDesc,
                                                                     D3D12_RESOURCE_STATE_DEPTH_WRITE,
                                                                     &clearValue,
                                                                     IID_PPV_ARGS(&m_depthStencil)));

    // Create DSV
    CreateDepthStencilDescriptors();
}

// Update frame-based values.
void RtPbrSurveyEngine::UpdateFrame(bool advanceFrame)
{
    PIXBeginEvent(0, L"UpdateFrame");

    if (advanceFrame && m_updateHandler)
    {
        m_updateHandler();
    }

    if (m_sceneResourcesAvailable)
    {
        m_frameResources[m_currentFrameIndex].instanceBuffer->Map(
            0, nullptr, reinterpret_cast<void**>(&m_frameResources[m_currentFrameIndex].pSrvDataBegin));
        memset(m_frameResources[m_currentFrameIndex].pSrvDataBegin, 0, sizeof(InstanceData) * kMaxInstanceCount);
        const UINT sceneInstanceCount = (std::min)(static_cast<UINT>(m_scene.instances.size()), kMaxInstanceCount);
        if (sceneInstanceCount > 0)
        {
            memcpy(m_frameResources[m_currentFrameIndex].pSrvDataBegin,
                   m_scene.instances.data(),
                   sizeof(InstanceData) * sceneInstanceCount);
        }
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
        if (CanRunPtRrNative() && m_pathTracingSettings.rrContinuous && m_ptRrLive)
        {
            const auto* previous = m_ptRrLive->PublishedKey();
            const unsigned int slot = m_ptRrLive->PublishedSlot();
            const bool hasPrevious = previous && previous->resetToken ==
                m_pathTracingReconstructionHistory.Epoch(Engine::PathTracingReconstructionBackend::Rr) &&
                m_rrInstancePoseFrameIds[slot] == previous->frameId &&
                m_rrInstancePoses[slot].size() == m_scene.instances.size();
            auto* uploaded = reinterpret_cast<InstanceData*>(m_frameResources[m_currentFrameIndex].pSrvDataBegin);
            for (UINT i = 0; i < sceneInstanceCount; ++i)
            {
                uploaded[i].prevWorld = hasPrevious ? m_rrInstancePoses[slot][i].world : uploaded[i].world;
            }
        }
#endif
        m_frameResources[m_currentFrameIndex].instanceBuffer->Unmap(0, nullptr);
        if (m_renderingPath == RenderingPath::PathTracing)
        {
            UpdateEmissiveTriangleBuffer();
        }
    }

    if (advanceFrame)
    {
        m_constantBufferData.prevViewProjection = m_constantBufferData.viewProjection;
        m_jitterFreePrevViewProjection = m_jitterFreeViewProjection;
        m_previousJitterOffsetPixels = m_jitterOffsetPixels;
        UpdateCameraConstantBuffer();
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
        if (CanRunPtRrNative() && m_ptRrLive)
        {
            // A production can span several display frames. Motion and SDK
            // clip transforms must refer to the last verified RR production,
            // never to an intervening display-only camera update.
            const auto* previous = m_ptRrLive->PublishedKey();
            if (previous && previous->resetToken ==
                                m_pathTracingReconstructionHistory.Epoch(Engine::PathTracingReconstructionBackend::Rr))
            {
                memcpy(&m_jitterFreePrevViewProjection, previous->viewProjection.data(), sizeof(XMFLOAT4X4));
                XMStoreFloat4x4(&m_constantBufferData.prevViewProjection,
                                XMMatrixTranspose(XMLoadFloat4x4(&m_jitterFreePrevViewProjection)));
            }
            else
            {
                m_jitterFreePrevViewProjection = m_jitterFreeViewProjection;
                XMStoreFloat4x4(&m_constantBufferData.prevViewProjection,
                                XMMatrixTranspose(XMLoadFloat4x4(&m_jitterFreePrevViewProjection)));
            }
        }
#endif
        if (IsTemporalJitterEnabled())
        {
            ++m_temporalFrameIndex;
        }
    }
    memcpy(
        m_frameResources[m_currentFrameIndex].cameraCB.mappedData, &m_constantBufferData, sizeof(m_constantBufferData));

    PIXEndEvent();
}

void RtPbrSurveyEngine::UpdatePerFrameRenderSettings()
{
    m_toneMapPass.settings.Normalize();
    const LightingConstants lightingConstants = MakeLightingConstants();
    memcpy(m_frameResources[m_currentFrameIndex].lightCB.mappedData, &lightingConstants, sizeof(lightingConstants));
}

UINT RtPbrSurveyEngine::GetVisibleCubeCount() const
{
    if (!m_sceneResourcesAvailable)
    {
        return 0;
    }

    return static_cast<UINT>(m_displayInstanceCount);
}

// Render the scene.
void RtPbrSurveyEngine::RenderFrame(const UiRenderHandler& uiRenderHandler,
                                      FramePasses passes,
                                      uint64_t expectedRrInputId)
{
    PIXBeginEvent(0, L"RenderFrame");

    ProcessCompletedScreenshot();
    auto& trace = RtPbrSurvey::g_rrFenceTrace;

    // Select the per-frame chunk within the main heap's reserved range and
    // stage descriptors from the CPU heap into that chunk.
    // SetFrameIndex must match the current frame so that GpuHandle() (called
    // during command recording) points to the same chunk that Stage() writes.
    m_stageAllocator.SetFrameIndex(m_currentFrameIndex);
    m_stageAllocator.Stage();

    UpdatePerFrameRenderSettings();
    m_activeUiRenderHandler = &uiRenderHandler;

    {
        RtPbrSurvey::ScopedRendererCpuPhase timing(m_cpuFrameTimer, RtPbrSurvey::RendererCpuPhase::RecordSubmit);
        // Record and submit. SDK/driver CPU work inside recording belongs to this interval.
        FrameResource& frame = m_frameResources[m_currentFrameIndex];
        ID3D12CommandAllocator* allocator = frame.commandAllocator.Get();
        ComPtr<ID3D12GraphicsCommandList>* commandList = std::addressof(frame.commandList);
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
        const bool usingRrAllocator = passes != FramePasses::Presentation && CanUseRrProductionAllocator();
        if (passes == FramePasses::Production && !usingRrAllocator)
        {
            throw std::logic_error("Split RR production requires a retired production allocator");
        }
        if (usingRrAllocator)
        {
            allocator = m_rrProductionAllocator.Get();
            commandList = std::addressof(m_rrProductionCommandList);
        }
#endif
        // Pair each list with the allocator's retirement fence. Recording helpers use m_commandList.
        struct RestoreCommandList
        {
            ComPtr<ID3D12GraphicsCommandList>& active;
            ComPtr<ID3D12GraphicsCommandList>& stored;
            ~RestoreCommandList() { active.Swap(stored); }
        } restoreCommandList{m_commandList, *commandList};
        m_commandList.Swap(*commandList);

        trace.Record("record_begin");
        if (passes == FramePasses::Production)
        {
            trace.BeginVerifiedProductionRecording();
        }
        PopulateCommandList(*allocator, passes);
        if (!m_frameResources[m_currentFrameIndex].gpuWorkMeterCheckPoints.empty())
            trace.Submission(m_frameResources[m_currentFrameIndex].gpuWorkMeterCheckPoints.front().frameId);
        trace.Record("record_end");
        m_activeUiRenderHandler = nullptr;
        ID3D12CommandList* ppCommandLists[] = {m_commandList.Get()};
        trace.Record("execute_begin");
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
        if (m_ptRrLive)
            m_ptRrLive->LogEvaluateSubmission("rr.packet.execute.begin");
#endif
        trace.MarkVerifiedProductionCpu(RtPbrSurvey::RrFenceTrace::ProductionCpuPoint::ExecuteBegin);
        m_graphicsDevice.ExecuteCommandLists(_countof(ppCommandLists), ppCommandLists);
        trace.MarkVerifiedProductionCpu(RtPbrSurvey::RrFenceTrace::ProductionCpuPoint::ExecuteEnd);
        trace.Record("execute_end");
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
        if (m_ptRrLive)
            m_ptRrLive->LogEvaluateSubmission("rr.packet.execute.end");
#endif
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
        const bool submittedRrWork = m_ptRrLive && m_ptRrLive->HasUnsubmittedWork();
        if (m_rrCompletionFence && (usingRrAllocator || submittedRrWork))
        {
            const uint64_t fenceValue = ++m_rrCompletionFenceValue;
            ThrowIfFailed(m_graphicsDevice.CommandQueue()->Signal(m_rrCompletionFence.Get(), fenceValue));
            // A host-side gate may skip RR after the graph is built. The
            // allocator still owns the submitted commands and needs a fence.
            if (usingRrAllocator)
            {
                m_rrProductionAllocatorFence = fenceValue;
                trace.Record("rr_allocator_signal", fenceValue);
            }
            if (submittedRrWork)
            {
                trace.Record("rr_completion_signal", fenceValue);
                m_ptRrLive->MarkSubmitted(fenceValue);
            }
            if (passes == FramePasses::Production)
            {
                m_rrVerifiedFrameEpoch = m_pathTracingReconstructionHistory.Epoch(
                    Engine::PathTracingReconstructionBackend::Rr);
                m_rrVerifiedFrameInputId = submittedRrWork ? m_ptRrLive->InputFrameId() : 0;
                m_rrVerifiedFrameFence = fenceValue;
                trace.VerifiedProductionSubmitted();
                if (!ResetEvent(m_rrProductionEvent.get()))
                {
                    ThrowIfFailed(HRESULT_FROM_WIN32(GetLastError()));
                }
                ThrowIfFailed(m_rrCompletionFence->SetEventOnCompletion(fenceValue, m_rrProductionEvent.get()));
            }
        }
#endif
        if (passes != FramePasses::Presentation)
        {
            CommitReflectionHistoryFrame();
            CommitReflectionSamplingFrame();
            CommitPathTracingFrame();
        }
    }

    if (passes == FramePasses::Production)
    {
        PIXEndEvent();
        return;
    }

    if (m_reflectionHdrDiagnosticPending)
    {
        WaitForGpu();
        m_reflectionHdrDiagnosticFrame =
            Engine::ReadReflectionHdrDiagnosticCapture(m_reflectionHdrDiagnosticCapture);
        m_reflectionHdrDiagnosticCapture.Reset();
        m_reflectionHdrDiagnosticPending = false;
    }

    if (m_debugViewSettings.hdrDumpPending)
    {
        WaitForGpu();
        PrintDebugDump();
        m_debugViewSettings.requestHdrDump = false;
        m_debugViewSettings.hdrDumpPending = false;
    }

    if (m_pixelPickPending)
    {
        WaitForGpu();
        ReadbackPixelPick();
        m_pixelPickPending = false;
    }

    if (m_specularDebugRayQueryPending)
    {
        WaitForGpu();
        ReadbackSpecularDebugRayQuery();
        m_specularDebugRayQueryPending = false;
    }

    // Capture the RR image actually selected by this recorded graph, not a later publication.
    uint64_t presentedRr = 0;
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
    if (m_ptRrLive &&
        ResolvePathTracingReconstructionPresentation().output == Engine::PathTracingReconstructionBackend::Rr)
        presentedRr = m_ptRrLive->FrameId();
#endif
    const uint64_t verifiedPresentQpc =
        passes == FramePasses::Presentation && trace.Running() ? trace.Now() : 0;
    trace.Record("present_begin", presentedRr, m_vSyncEnabled ? 1 : 0, m_currentFrameIndex);
    HRESULT presentResult;
    {
        RtPbrSurvey::ScopedRendererCpuPhase timing(m_cpuFrameTimer, RtPbrSurvey::RendererCpuPhase::Present);
        presentResult = m_graphicsDevice.Present(m_vSyncEnabled ? 1u : 0u, 0);
    }

    m_lastPresentUsedRr = presentResult == S_OK && presentedRr != 0;
    if (m_lastPresentUsedRr && presentedRr != m_lastPresentedRrImage)
    {
        m_lastPresentedRrImage = presentedRr;
        ++m_rrImagesPresented;
    }

    const uint64_t verifiedPresentEndQpc = verifiedPresentQpc ? trace.Now() : 0;
    trace.Record(
        "present_end", presentedRr, m_graphicsDevice.LastPresentInterval(), m_graphicsDevice.LastPresentFlags());
    if (passes != FramePasses::Presentation || presentResult == S_OK)
    {
        trace.Presented(presentedRr);
    }
    if (passes == FramePasses::Presentation && presentResult == S_OK)
    {
        trace.VerifiedPresentation(expectedRrInputId != 0 && presentedRr == expectedRrInputId,
                                   verifiedPresentQpc, verifiedPresentEndQpc);
    }
    trace.Record("resource_mode", m_nonblockingFrameAcquisition ? 1 : 0);
    UINT64 submittedFenceValue = MoveToNextFrame();
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
    if (m_ptRrLive && !m_rrCompletionFence)
        m_ptRrLive->MarkSubmitted(submittedFenceValue);
    if ((passes != FramePasses::Presentation || presentResult == S_OK) &&
        CanRunPtRrNative() && m_ptRrLive &&
        ResolvePathTracingReconstructionPresentation().output == Engine::PathTracingReconstructionBackend::Rr)
        m_ptRrLive->MarkPresented();
#endif
    for (PendingScreenshotCapture& capture : m_screenshotCaptures)
    {
        if (capture.active && capture.fenceValue == 0)
            capture.fenceValue = submittedFenceValue;
    }

    // submittedFenceValue marks completion of the command list submitted for this frame.
    MarkPendingTransientResources(submittedFenceValue);

    CollectGarbageTransientResources();
    CollectDeferredGpuReleases();

    if (!m_frameAcquisitionPending)
    {
        ReadCompletedFrameData();
    }

    PIXEndEvent();
}

void RtPbrSurveyEngine::ReadCompletedFrameData(bool verifiedProduction)
{
    FrameResource& statisticsFrame = m_frameResources[m_currentFrameIndex];
    if (statisticsFrame.gbufferStatisticsPending)
    {
        void* mapped = nullptr;
        const D3D12_RANGE readRange = {0, sizeof(m_gbufferStatistics)};
        ThrowIfFailed(statisticsFrame.gbufferStatisticsReadback->Map(0, &readRange, &mapped));
        memcpy(&m_gbufferStatistics, mapped, sizeof(m_gbufferStatistics));
        const D3D12_RANGE noWrite = {0, 0};
        statisticsFrame.gbufferStatisticsReadback->Unmap(0, &noWrite);
        statisticsFrame.gbufferStatisticsPending = false;
        m_gbufferStatisticsAvailable = true;
    }
    if (m_gpuWorkMeter.ReadbackData(m_graphicsDevice.CommandQueue(), m_currentFrameIndex))
    {
        const auto& checkPoints = statisticsFrame.gpuWorkMeterCheckPoints;
        auto& trace = RtPbrSurvey::g_rrFenceTrace;
        trace.Gpu(checkPoints);
        if (verifiedProduction)
        {
            trace.VerifiedProductionGpu(checkPoints);
        }
        m_completedGpuWorkMeterCheckPoints = checkPoints;
        m_completedReconstructionPlan = m_frameResources[m_currentFrameIndex].reconstructionPlan;
    }

}

void RtPbrSurveyEngine::SetParticleSystem(const RtPbrSurvey::ParticleSystemSettings& settings)
{
    if (settings == m_particleSettings && !m_particleSettingsDirty)
    {
        return;
    }
    m_particleSettings = settings;
    m_particleSettingsDirty = true;
}

void RtPbrSurveyEngine::SetParticleGpuProducer(ParticleGpuProducer producer)
{
    m_particleGpuProducer = std::move(producer);
    m_particleSettingsDirty = true;
}

#ifdef RTPBRSURVEY_WATER_SURFACE
void RtPbrSurveyEngine::SetFluidGpuProducers(FluidStepProducer step, FluidDebugProducer debug)
{
    m_fluidStepProducer = std::move(step);
    m_fluidDebugProducer = std::move(debug);
    m_fluidSnapshotValid = false;
    m_fluidDebugValid.fill(false);
    m_waterDensityDebugValid = false;
    m_waterMeshDirty = true;
}

void RtPbrSurveyEngine::SetWaterMeshSettings(const Engine::WaterMeshSettings& settings)
{
    if (m_waterMesh.Settings() == settings)
        return;
    if (m_waterMesh.HasResources() || m_waterDensityPass.HasBuffers())
        WaitForGpu();
    m_waterMesh.SetSettings(settings);
    m_waterDensityPass.ReleaseBuffers();
    m_waterMeshDirty = true;
    m_waterDensityDebugValid = false;
}

void RtPbrSurveyEngine::SetFluidDebugGlyphs(
    const std::array<FluidDebugGlyph, FluidDebugGlyphCount>& glyphs, bool depthTest)
{
    bool waited = false;
    for (UINT field = 0; field < glyphs.size(); ++field)
    {
        const auto& settings = glyphs[field];
        auto& pass = m_fluidDebugPasses[field];
        if (!settings.enabled || !pass.HasBuffers() || pass.Capacity() == settings.capacity)
            continue;

        if (!waited)
        {
            WaitForGpu();
            waited = true;
        }
        pass.CreateBuffers(m_graphicsDevice.Device(), settings.capacity);
        m_fluidDebugValid[field] = false;
    }
    m_fluidDebugGlyphs = glyphs;
    m_fluidDebugDepthTest = depthTest;
}

std::optional<UINT> RtPbrSurveyEngine::ReadFluidDebugInstanceCount(UINT field)
{
    if (field >= m_fluidDebugPasses.size() || !m_fluidDebugValid[field])
        return std::nullopt;
    const auto& pass = m_fluidDebugPasses[field];
    if (!pass.HasBuffers())
        return std::nullopt;

    auto* device = m_graphicsDevice.Device();
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> commands;
    ComPtr<ID3D12Resource> readback;
    ThrowIfFailed(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)));
    ThrowIfFailed(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                           allocator.Get(), nullptr, IID_PPV_ARGS(&commands)));
    const CD3DX12_HEAP_PROPERTIES heap(D3D12_HEAP_TYPE_READBACK);
    const auto desc = CD3DX12_RESOURCE_DESC::Buffer(sizeof(D3D12_DRAW_ARGUMENTS));
    ThrowIfFailed(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
        D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&readback)));
    auto* args = pass.ArgsBuffer();
    auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(
        args, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT, D3D12_RESOURCE_STATE_COPY_SOURCE);
    commands->ResourceBarrier(1, &barrier);
    commands->CopyResource(readback.Get(), args);
    barrier = CD3DX12_RESOURCE_BARRIER::Transition(
        args, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
    commands->ResourceBarrier(1, &barrier);
    ThrowIfFailed(commands->Close());
    ID3D12CommandList* lists[] = {commands.Get()};
    m_graphicsDevice.ExecuteCommandLists(1, lists);
    WaitForGpu();
    const D3D12_RANGE range{0, sizeof(D3D12_DRAW_ARGUMENTS)};
    void* mapped = nullptr;
    ThrowIfFailed(readback->Map(0, &range, &mapped));
    const UINT count = static_cast<const D3D12_DRAW_ARGUMENTS*>(mapped)->InstanceCount;
    const D3D12_RANGE noWrites{0, 0};
    readback->Unmap(0, &noWrites);
    return count;
}
#endif

void RtPbrSurveyEngine::ApplyPendingParticleSettings()
{
    if (!m_particleSettingsDirty)
    {
        return;
    }
    m_particleSettingsDirty = false;
#ifdef RTPBRSURVEY_WATER_SURFACE
    m_fluidSnapshotValid = false;
#endif
    if (m_particlePass.HasBuffers())
    {
        WaitForGpu();
    }
    m_particlePass.ReleaseBuffers();
    if (!m_particleSettings.enabled || m_particleSettings.capacity == 0)
    {
        return;
    }
    m_particlePass.CreateBuffers(m_graphicsDevice.Device(), m_particleSettings.capacity);
    if (m_particleGpuProducer)
    {
        return;
    }

    // Record the initial upload on the engine command list and wait for
    // it, mirroring ReloadSceneResources. BeginFrame resets the list again
    // before the frame graph is recorded.
    ThrowIfFailed(m_commandList->Reset(m_frameResources[m_currentFrameIndex].commandAllocator.Get(), nullptr));
    ID3D12GraphicsCommandList* commandList = m_commandList.Get();
    m_particlePass.UploadParticles(commandList, m_particleSettings.particles);
    ThrowIfFailed(m_commandList->Close());
    ID3D12CommandList* commandLists[] = {commandList};
    m_graphicsDevice.CommandQueue()->ExecuteCommandLists(1, commandLists);
    WaitForGpu();
}

void RtPbrSurveyEngine::SetSceneViewport(UINT x, UINT y, UINT width, UINT height)
{
    const Engine::SceneViewport previous = ResolvedSceneViewport();
    m_sceneViewport = {x, y, width, height};
    const Engine::SceneViewport next = ResolvedSceneViewport();
    // Moving an unchanged rectangle needs no allocation or history reset.
    if (previous.width != next.width || previous.height != next.height)
    {
        RequestResize(m_pendingResize ? m_pendingResizeWidth : m_width,
                      m_pendingResize ? m_pendingResizeHeight : m_height);
    }
}

void RtPbrSurveyEngine::RequestResize(UINT width, UINT height)
{
    RtPbrSurvey::g_rrCrashLog.Record("resize.request", width, height);
    m_pendingResize = true;
    m_pendingResizeWidth = width;
    m_pendingResizeHeight = height;
}

bool RtPbrSurveyEngine::HasPendingVerifiedRrFrame() const
{
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
    return m_rrVerifiedFrameFence != 0;
#else
    return false;
#endif
}

bool RtPbrSurveyEngine::WaitForVerifiedRrProduction()
{
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
    if (!IsVerifiedRrProductionReady())
    {
        const HANDLE readyEvent = m_rrProductionEvent.get();
        const DWORD result = MsgWaitForMultipleObjectsEx(1, &readyEvent, 50, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (result == WAIT_FAILED)
        {
            ThrowIfFailed(HRESULT_FROM_WIN32(GetLastError()));
        }
        // Return to the message loop before either recording or reusing the frame resources.
        return false;
    }
#endif
    return true;
}

void RtPbrSurveyEngine::RunFrame(const UiRenderHandler& uiRenderHandler, bool advanceFrame)
{
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
    if (m_rrVerifiedFrameFence != 0)
    {
        if (!IsVerifiedRrProductionReady())
        {
            return;
        }
        m_rrVerifiedFrameFence = 0;
        RtPbrSurvey::g_rrFenceTrace.VerifiedProductionReady();
        ReadCompletedFrameData(true);
        const uint64_t currentEpoch =
            m_pathTracingReconstructionHistory.Epoch(Engine::PathTracingReconstructionBackend::Rr);
        if (!m_pendingResize && CanSplitRrFrame() && currentEpoch == m_rrVerifiedFrameEpoch)
        {
            m_cpuFrameTimer.Begin();
            m_workMeter.Start();
            m_ptRrLive->Poll(CompletedRrFenceValue(), currentEpoch, false, m_rrEagerProduction);
            RenderFrame(uiRenderHandler, FramePasses::Presentation, m_rrVerifiedFrameInputId);
            m_workMeter.End();
            m_cpuFrameTime = m_workMeter.GetCpuFrameTimeMs();
            m_cpuFrameTimer.End();
            return;
        }
        // A scene/settings change intervened. Retire submitted resources with
        // the ordinary frame fence; the standard path handles the new epoch.
        MarkPendingTransientResources(SignalFenceForQueuedGpuWork());
    }
#endif
    // Direct diagnostic callers retain a safe blocking fallback. The normal
    // application loop tests readiness before entering this function.
    AcquireFrameResources(true);
    ApplyPendingParticleSettings();
    RtPbrSurvey::g_rrFenceTrace.BeginFrame(m_graphicsDevice.CommandQueue());
    if (RtPbrSurvey::g_rrFenceTrace.Capturing())
    {
        RtPbrSurvey::g_rrFenceTrace.gpuMarker = [this](const char* name)
        { m_gpuWorkMeter.SetCheckPoint(m_commandList.Get(), name); };
    }
    m_cpuFrameTimer.Begin();
    if (m_pendingResize)
    {
        ApplyResize(m_pendingResizeWidth, m_pendingResizeHeight);
        m_pendingResize = false;
    }

    UpdateHdr10DisplayMode();
    m_pathTracingFrameAdvance = advanceFrame;

    m_workMeter.Start();
    // Publish completed history before camera/instance history is prepared.
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
    const uint64_t rrEpochBeforeUpdate =
        m_pathTracingReconstructionHistory.Epoch(Engine::PathTracingReconstructionBackend::Rr);
    if (m_ptRrLive)
        m_ptRrLive->Poll(CompletedRrFenceValue(),
                         m_pathTracingReconstructionHistory.Epoch(Engine::PathTracingReconstructionBackend::Rr),
                         (m_pathTracingSettings.rrContinuous || m_pathTracingRuntimeState.stepPending) &&
                             ShouldAdvancePathTracingFrame(), m_rrEagerProduction);
#endif

    UpdateFrame(advanceFrame);
    auto& trace = RtPbrSurvey::g_rrFenceTrace;
    trace.Record("pose_ready");
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
    if (m_rrVerifiedPresent)
    {
        trace.VerifiedPoseReady();
    }
    // Scene updates can invalidate history after the early publication poll.
    // Drain/reconcile that epoch before recording a new immutable packet.
    const uint64_t rrEpochAfterUpdate =
        m_pathTracingReconstructionHistory.Epoch(Engine::PathTracingReconstructionBackend::Rr);
    if (m_ptRrLive && rrEpochAfterUpdate != rrEpochBeforeUpdate)
        m_ptRrLive->Poll(CompletedRrFenceValue(), rrEpochAfterUpdate,
            (m_pathTracingSettings.rrContinuous || m_pathTracingRuntimeState.stepPending) &&
                ShouldAdvancePathTracingFrame(), m_rrEagerProduction);
#endif
    FramePasses passes = FramePasses::Combined;
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
    if (CanSplitRrFrame() && CanUseRrProductionAllocator() && MakePathTracingReconstructionPlan().runRrConversion)
    {
        passes = FramePasses::Production;
    }
#endif
    RenderFrame(uiRenderHandler, passes);
    m_workMeter.End();
    m_cpuFrameTime = m_workMeter.GetCpuFrameTimeMs();
    m_cpuFrameTimer.End();
}

void RtPbrSurveyEngine::ApplyResize(UINT width, UINT height)
{
    auto& crashLog = RtPbrSurvey::g_rrCrashLog;
    crashLog.Record("resize.begin", width, height);
    DBG_PRINT("RtPbrSurveyEngine::ApplyResize() %d %d\n", width, height);
    m_width = width;
    m_height = height;
    UpdateRenderDimensions();
    InvalidateReflectionHistory();
    InvalidatePathTracingHistory(PathTracingResetReason::RenderSize);
    m_temporalUpscalerHistoryReset = true;
    m_temporalFrameIndex = 0;

    if (width == 0 || height == 0)
    {
        crashLog.Record("resize.skip.zero_extent");
        return;
    }

    if (!m_graphicsDevice.HasSwapChain())
    {
        crashLog.Record("resize.skip.no_swapchain");
        return;
    }

    FlushGpu();
    // RR owns SDK allocations keyed by the old extent. Release them after GPU
    // completion, before replacing tagged textures or requesting a new extent.
    if (!Engine::ReleaseStreamlineRayReconstructionResources())
        throw std::runtime_error("Could not release RR resolution resources after GPU drain");

    crashLog.Record("resize.resources.begin", m_renderWidth, m_renderHeight);
    // Clear RTV
#ifdef RTPBRSURVEY_NRD_SDK_DIAGNOSTICS
    if (m_nrdGpu != nullptr)
        m_nrdGpu->ReleaseResolutionResources();
#endif
    for (UINT n = 0; n < kFrameCount; n++)
    {
        m_renderTargets[n].Reset();
    }

    // GraphicsDevice owns swap chain resizing; the engine rebuilds render resources that depend on its buffers.
    if (m_graphicsDevice.Width() != m_width || m_graphicsDevice.Height() != m_height)
    {
        m_graphicsDevice.ResizeSwapChain(kFrameCount, m_width, m_height, m_backBufferFormat, 0);
        m_hdrOutputPolicy.ReapplyColorSpace(m_graphicsDevice.SwapChain());
    }

    // Preserve the previous frame index before taking the resized swap chain index.
    m_previousFrameIndex = m_currentFrameIndex;
    m_currentFrameIndex = m_graphicsDevice.CurrentBackBufferIndex();

    // Re-create render target views (RTVs) for the swap chain back buffers.
    {
        CD3DX12_CPU_DESCRIPTOR_HANDLE rtvHandle(m_rtvHeap->GetCPUDescriptorHandleForHeapStart());

        // Create a RTV for each frame.
        for (UINT n = 0; n < kFrameCount; n++)
        {
            m_graphicsDevice.GetBackBuffer(n, IID_PPV_ARGS(&m_renderTargets[n]));
            m_graphicsDevice.Device()->CreateRenderTargetView(m_renderTargets[n].Get(), nullptr, rtvHandle);
            rtvHandle.Offset(1, m_rtvDescriptorSize);
        }
    }

    m_depthStencil.Reset();
    m_lightPassRenderTarget.Reset();
    m_reflectionEvaluatedRadiance.Reset();
    m_reflectionSpecularEstimate.Reset();
    m_reflectionRoughness.Reset();
    m_reflectionSpecularAlbedo.Reset();
    m_reflectionSpecularHitDistance.Reset();
    m_reflectionDenoisedRadiance.Reset();
    for (ComPtr<ID3D12Resource>& resource : m_reflectionResolvedRadiance)
    {
        resource.Reset();
    }
    for (ComPtr<ID3D12Resource>& resource : m_reflectionHistoryDepth)
    {
        resource.Reset();
    }
    for (ComPtr<ID3D12Resource>& resource : m_reflectionHistoryNormal)
    {
        resource.Reset();
    }
    for (ComPtr<ID3D12Resource>& resource : m_reflectionResolvedSpecularEstimate)
    {
        resource.Reset();
    }
    for (ComPtr<ID3D12Resource>& resource : m_reflectionSpecularMoments)
    {
        resource.Reset();
    }
    for (ComPtr<ID3D12Resource>& resource : m_reflectionSpecularConfidence)
    {
        resource.Reset();
    }
    m_temporalUpscalerSceneColor.Reset();
    m_pathTracingAccumulation.Reset();
    m_pathTracingSceneColor.Reset();
    for (UINT i = 0; i < PathTracingGuideTextureCount; ++i)
    {
        m_pathTracingGuideTextures[i].Reset();
        WriteNullPathTracingGuideUav(m_graphicsDevice.Device(), m_pathTracingGuideTextureUavs[i].cpu);
    }
    for (ComPtr<ID3D12Resource>& resource : m_debugTexturePreviews)
    {
        resource.Reset();
    }
    m_shadowMask.Reset();
    m_diffuseEnvironmentVisibility.Reset();
    m_reflectionRayHit.Reset();
    m_reflectionRayColor.Reset();
    m_reflectionRayMaterial.Reset();
    m_reflectionRayEmission.Reset();
    m_roughEnvironmentRgb.Reset();
    m_resourceRegistry.UnregisterTransientResource(kDepthStencilResourceName);
    m_resourceRegistry.UnregisterTransientResource(kLightPassRenderTargetResourceName);
    m_resourceRegistry.UnregisterTransientResource(kReflectionEvaluatedRadianceResourceName);
    m_resourceRegistry.UnregisterTransientResource(kReflectionSpecularEstimateResourceName);
    m_resourceRegistry.UnregisterTransientResource(kReflectionRoughnessResourceName);
    m_resourceRegistry.UnregisterTransientResource(kReflectionSpecularAlbedoResourceName);
    m_resourceRegistry.UnregisterTransientResource(kReflectionSpecularHitDistanceResourceName);
    m_resourceRegistry.UnregisterTransientResource(kReflectionDenoisedRadianceResourceName);
    for (const char* resourceName : kReflectionResolvedRadianceResourceNames)
    {
        m_resourceRegistry.UnregisterTransientResource(resourceName);
    }
    for (const char* resourceName : kReflectionHistoryDepthResourceNames)
    {
        m_resourceRegistry.UnregisterTransientResource(resourceName);
    }
    for (const char* resourceName : kReflectionHistoryNormalResourceNames)
    {
        m_resourceRegistry.UnregisterTransientResource(resourceName);
    }
    for (const char* resourceName : kReflectionResolvedSpecularEstimateResourceNames)
    {
        m_resourceRegistry.UnregisterTransientResource(resourceName);
    }
    for (const char* resourceName : kReflectionSpecularMomentsResourceNames)
    {
        m_resourceRegistry.UnregisterTransientResource(resourceName);
    }
    for (const char* resourceName : kReflectionSpecularConfidenceResourceNames)
    {
        m_resourceRegistry.UnregisterTransientResource(resourceName);
    }
    m_resourceRegistry.UnregisterTransientResource(kTemporalUpscalerSceneColorResourceName);
    m_resourceRegistry.UnregisterTransientResource(kPathTracingAccumulationResourceName);
    m_resourceRegistry.UnregisterTransientResource(kPathTracingSceneColorResourceName);
    for (const char* resourceName : kPathTracingGuideTextureResourceNames)
    {
        m_resourceRegistry.UnregisterTransientResource(resourceName);
    }
    for (const char* resourceName : kDebugTexturePreviewResourceNames)
    {
        m_resourceRegistry.UnregisterTransientResource(resourceName);
    }
    RegisterDepthStencil();
    RegisterLightPassRenderTarget();
    RegisterReflectionEvaluatedRadiance();
    RegisterReflectionSpecularEstimate();
    RegisterReflectionRoughness();
    RegisterReflectionSpecularAlbedo();
    RegisterReflectionSpecularHitDistance();
    RegisterReflectionResolvedRadiance();
    RegisterReflectionAuxiliaryHistory();
    RegisterReflectionEstimatorHistory();
    RegisterReflectionDenoisedRadiance();
    RegisterTemporalUpscalerSceneColor();
    RegisterPathTracingResources();
    RegisterDebugTexturePreview();
    CreateGBuffer();
    CreateShadowMask();
    CreateDiffuseEnvironmentVisibility();
    CreateReflectionRayHit();
    CreateReflectionRayColor();
    CreateReflectionRayMaterial();
    CreateReflectionRayEmission();

    // Camera
    UpdateCameraConstantBuffer();
    m_constantBufferData.prevViewProjection = m_constantBufferData.viewProjection;
    m_jitterFreePrevViewProjection = m_jitterFreeViewProjection;

    // Screen
    m_viewport = CD3DX12_VIEWPORT(
        0.0f, 0.0f, static_cast<FLOAT>(m_width), static_cast<FLOAT>(m_height), D3D12_MIN_DEPTH, D3D12_MAX_DEPTH);
    m_scissorRect = CD3DX12_RECT(0, 0, static_cast<LONG>(m_width), static_cast<LONG>(m_height));
    m_renderViewport = CD3DX12_VIEWPORT(
        0.0f, 0.0f, static_cast<FLOAT>(m_renderWidth), static_cast<FLOAT>(m_renderHeight), D3D12_MIN_DEPTH, D3D12_MAX_DEPTH);
    m_renderScissorRect = CD3DX12_RECT(0, 0, static_cast<LONG>(m_renderWidth), static_cast<LONG>(m_renderHeight));
    crashLog.Record("resize.end", width, height);
}

void RtPbrSurveyEngine::Shutdown()
{
    RtPbrSurvey::g_rrCrashLog.Record("renderer.shutdown.begin");
    DestroyFrameResources();
    if (RtPbrSurvey::g_rrFenceTrace.Running())
    {
        // DestroyFrameResources drained the queue; include the final pending queries.
        for (UINT i = 0; i < kFrameCount; ++i)
            if (m_gpuWorkMeter.ReadbackData(m_graphicsDevice.CommandQueue(), i))
                RtPbrSurvey::g_rrFenceTrace.Gpu(m_frameResources[i].gpuWorkMeterCheckPoints);
    }
    ProcessCompletedScreenshot();
    m_mp4Encoder.Shutdown();
    ProcessCompletedScreenshot();
    for (PendingScreenshotCapture& capture : m_screenshotCaptures)
    {
        if (capture.active)
        {
            m_mp4Encoder.CancelReservation(capture.request.requestId);
            RtPbrSurvey::ScreenshotResult result = {capture.request.path,
                                                    false,
                                                    "Renderer shut down before screenshot submission.",
                                                    0,
                                                    0,
                                                    capture.request.requestId};
            if (capture.detached)
                m_screenshotRequestQueue.CompleteDetached(std::move(result));
            else
                m_screenshotRequestQueue.CompletePending(std::move(result));
        }
        capture = {};
    }
    m_screenshotRequestQueue.FailQueued("Renderer shut down before screenshot capture.");
    Engine::ShutdownStreamlineAdapter();
    RtPbrSurvey::g_rrCrashLog.Record("renderer.shutdown.end");
}

void RtPbrSurveyEngine::DestroyFrameResources()
{
    // Ensure that the GPU is no longer referencing resources that are about to be
    // cleaned up by the destructor.
    RtPbrSurvey::g_rrCrashLog.Record("shutdown.drain.begin");
    WaitForGpu(true);
    RtPbrSurvey::g_rrCrashLog.Record("shutdown.drain.end");

    m_graphicsDevice.CloseFenceEvent();
#ifdef RTPBRSURVEY_NRD_SDK_DIAGNOSTICS
    m_nrdGpu.reset();
#endif
}

void RtPbrSurveyEngine::RegisterFullscreenPipeline(const D3D12_GRAPHICS_PIPELINE_STATE_DESC& baseDesc,
                                                    const FullscreenPipelineDefinition& definition)
{
    const D3D12_GRAPHICS_PIPELINE_STATE_DESC desc = Engine::CreateFullscreenPipelineDesc(baseDesc, definition);
    const PipelineKey key = PipelineId(definition.name);
    ThrowIfFailed(m_renderGraphRuntime.Pipelines().Create(m_graphicsDevice.Device(), key, desc));
}

void RtPbrSurveyEngine::RegisterFullscreenPipelines(const D3D12_GRAPHICS_PIPELINE_STATE_DESC& baseDesc,
                                                     std::initializer_list<FullscreenPipelineDefinition> definitions)
{
    for (const FullscreenPipelineDefinition& definition : definitions)
    {
        RegisterFullscreenPipeline(baseDesc, definition);
    }
}

void RtPbrSurveyEngine::RegisterForwardPipeline(D3D12_GRAPHICS_PIPELINE_STATE_DESC& baseDesc,
                                                 const ForwardPipelineDefinition& definition)
{
    baseDesc = Engine::CreateForwardPipelineDesc(baseDesc, m_rootSignature.Get(), definition);
    const PipelineKey key = PipelineId(definition.name);
    ThrowIfFailed(m_renderGraphRuntime.Pipelines().Create(m_graphicsDevice.Device(), key, baseDesc));
}

void RtPbrSurveyEngine::RegisterGBufferPipeline(const D3D12_GRAPHICS_PIPELINE_STATE_DESC& baseDesc,
                                                 const GBufferPipelineDefinition& definition)
{
    D3D12_GRAPHICS_PIPELINE_STATE_DESC desc =
        Engine::CreateGBufferPipelineDesc(baseDesc, definition, m_gbuffer.formats, Engine::GBuffer::kCount);
    if (!m_depthPrepassEnabled)
    {
        desc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    }
    const PipelineKey key = PipelineId(definition.name);
    ThrowIfFailed(m_renderGraphRuntime.Pipelines().Create(m_graphicsDevice.Device(), key, desc));
}

void RtPbrSurveyEngine::RegisterDepthPrePassPipeline(const D3D12_GRAPHICS_PIPELINE_STATE_DESC& baseDesc,
                                                      const DepthPrePassPipelineDefinition& definition)
{
    const D3D12_GRAPHICS_PIPELINE_STATE_DESC desc = Engine::CreateDepthPrePassPipelineDesc(baseDesc, definition);
    const PipelineKey key = PipelineId(definition.name);
    ThrowIfFailed(m_renderGraphRuntime.Pipelines().Create(m_graphicsDevice.Device(), key, desc));
}

void RtPbrSurveyEngine::PopulateCommandList(ID3D12CommandAllocator& allocator, FramePasses passes)
{
    PIXBeginEvent(1, L"PopulateCommandList");

    BeginFrame(allocator);
    ResetResourceStates();
    if (passes != FramePasses::Presentation)
    {
        RebuildAccelerationStructures();
    }
    auto& trace = RtPbrSurvey::g_rrFenceTrace;
    using CpuPoint = RtPbrSurvey::RrFenceTrace::ProductionCpuPoint;
    trace.MarkVerifiedProductionCpu(CpuPoint::GraphBegin);
    BuildRenderPasses(passes);
    ValidateRenderPassGraph();
    AnalyzeResourceLifetimes();
    // DebugPrintLifetimes();
    trace.MarkVerifiedProductionCpu(CpuPoint::PassesBegin);
    ExecutePasses(passes);
    trace.MarkVerifiedProductionCpu(CpuPoint::PassesEnd);
    EndFrame();

    PIXEndEvent();
}

void RtPbrSurveyEngine::AnalyzeResourceLifetimes()
{
    m_resourceRegistry.AnalyzeLifetimes(m_renderGraphRuntime.Graph().Passes());
}

void RtPbrSurveyEngine::DebugPrintLifetimes()
{
    DBG_PRINT("Resource Lifetimes:\n");
    for (auto& [name, lt] : m_resourceRegistry.lifetimes)
    {
        DBG_PRINT("Resource %s: [%d - %d]\n", name.c_str(), lt.firstPass, lt.lastPass);
    }
}

ID3D12PipelineState* RtPbrSurveyEngine::GetPipelineState(PipelineKey pipeline) const
{
    return m_renderGraphRuntime.Pipelines().Find(pipeline);
}

void RtPbrSurveyEngine::ExecutePasses(FramePasses passes)
{
    using Trace = RtPbrSurvey::RrFenceTrace;
    struct
    {
        Trace::GraphCpuTiming* timing;
        uint64_t passStart = 0;
        std::string passName;
    } cpu{passes == FramePasses::Combined ? nullptr :
              RtPbrSurvey::g_rrFenceTrace.VerifiedGraphCpuTiming(passes == FramePasses::Presentation)};
    const auto& graph = m_renderGraphRuntime.Graph();
    const bool captureDiagnostics = m_renderGraphBarrierDiagnosticsRequested;
    m_renderGraphBarrierDiagnosticsRequested = false;
    Engine::RenderGraphDocument document;
    std::vector<int> visiblePassIndices;
    float documentMs = 0.0f;
    if (captureDiagnostics)
    {
        const uint64_t documentStart = cpu.timing ? Trace::Now() : 0;
        const auto workMeterStart = std::chrono::steady_clock::now();
        document = CaptureRenderGraphDocument();
        documentMs =
            std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - workMeterStart).count();
        if (cpu.timing)
        {
            cpu.timing->documentTicks = Trace::Now() - documentStart;
        }
        visiblePassIndices.reserve(graph.Size());
        int visibleIndex = 0;
        for (const auto& pass : graph.Passes())
        {
            visiblePassIndices.push_back(IsRenderGraphThumbnailPass(pass.name) ? -1 : visibleIndex++);
        }
    }
    if (cpu.timing)
    {
        cpu.timing->passes.reserve(graph.Size());
    }
    if (passes == FramePasses::Production)
    {
        m_productionRenderGraphDocumentCpuMs = documentMs;
    }
    else
    {
        m_renderGraphDocumentCpuMs = documentMs;
        if (passes == FramePasses::Presentation)
        {
            m_renderGraphDocumentCpuMs += m_productionRenderGraphDocumentCpuMs;
        }
        m_productionRenderGraphDocumentCpuMs = 0.0f;
    }
    std::unordered_map<std::string, size_t> passNameOccurrences;
    Engine::ResourceTransitionContext resourceTransitions =
        MakeResourceTransitionContext(captureDiagnostics ? &visiblePassIndices : nullptr);
    Engine::ExecuteRenderPassGraph(graph,
                                   {m_commandList.Get(),
                                    &m_renderGraphRuntime.Bindings(),
                                    &m_renderGraphRuntime.Pipelines(),
                                    &m_renderGraphRuntime.Constants(),
                                    &resourceTransitions,
                                    [this, &cpu](int passIndex)
                                    {
                                        if (cpu.timing)
                                        {
                                            cpu.passStart = Trace::Now();
                                        }
                                        CreateResourcesForPass(passIndex);
                                    },
                                    [this](const RenderPass& pass) { ExecutePassOperation(pass); },
                                    [this, &cpu](int passIndex)
                                    {
                                        ReleaseResourcesAfterPass(passIndex);
                                        if (cpu.timing)
                                        {
                                            const uint64_t duration = Trace::Now() - cpu.passStart;
                                            cpu.timing->passes.push_back({std::move(cpu.passName), duration});
                                        }
                                    },
                                    [this, &cpu, &passNameOccurrences](int passIndex, const RenderPass& pass)
                                    {
                                        std::string passName = WideToUtf8(pass.name);
                                        const uint64_t passNodeId = IsRenderGraphThumbnailPass(pass.name) ? 0 :
                                            Engine::MakeRenderGraphPassDocumentId(passName,
                                                passNameOccurrences[passName]++).value;
                                        m_gpuWorkMeter.SetCheckPoint(m_commandList.Get(), passName, passIndex, passNodeId);
                                        if (cpu.timing)
                                        {
                                            cpu.passName = std::move(passName);
                                        }
                                    }});
    if (captureDiagnostics)
    {
        m_completedRenderGraphBarrierEvents.swap(m_renderGraphBarrierEvents);
        m_completedRenderGraphBarrierDocument = std::move(document);
    }
    else if (m_hasCompletedRenderGraphBarrierEvents)
    {
        m_completedRenderGraphBarrierEvents.clear();
        m_completedRenderGraphBarrierDocument = {};
    }
    m_hasCompletedRenderGraphBarrierEvents = captureDiagnostics;
}

void RtPbrSurveyEngine::ExecutePassOperation(const RenderPass& pass)
{
    const PassOperationHandler* handler = m_renderGraphRuntime.Operations().Find(pass.operation);
    assert(handler != nullptr && "Unsupported pass operation.");
    if (handler != nullptr)
    {
        const PassOperationHandler handlerFunc = *handler;
        (this->*handlerFunc)(pass);
    }
}

void RtPbrSurveyEngine::CreateResourcesForPass(int passIndex)
{
    const std::vector<std::string> resourceNames =
        m_resourceRegistry.GetResourcesStartingAtPass(passIndex, kBackBufferResourceName);

    for (const std::string& name : resourceNames)
    {
        TransientResource* transientResource = m_resourceRegistry.PrepareTransientResourceForCreate(name);
        if (transientResource == nullptr)
            continue;
        auto& tr = *transientResource;

        CreateCommittedTransientResource(tr);
        m_resourceRegistry.MarkTransientResourceCreated(name);
        BindCreatedTransientResource(name, tr.resource.Get());

        DBG_PRINT("Resource %s created.\n", name.c_str());
    }
}

void RtPbrSurveyEngine::CreateCommittedTransientResource(TransientResource& resource)
{
    ThrowIfFailed(m_graphicsDevice.Device()->CreateCommittedResource(&CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT),
                                                                     D3D12_HEAP_FLAG_NONE,
                                                                     &resource.desc,
                                                                     resource.initialState,
                                                                     resource.hasClearValue ? &resource.clearValue : nullptr,
                                                                     IID_PPV_ARGS(&resource.resource)));
}

void RtPbrSurveyEngine::BindCreatedTransientResource(const std::string& name, ID3D12Resource* resource)
{
    if (name == kDepthStencilResourceName)
    {
        m_depthStencil = resource;
        CreateDepthStencilDescriptors();
        return;
    }

    if (BindCreatedColorRenderTexture(name, resource))
    {
        return;
    }

    assert(false && "Unsupported resource in BindCreatedTransientResource()");
}

bool RtPbrSurveyEngine::BindCreatedColorRenderTexture(const std::string& name, ID3D12Resource* resource)
{
    if (name == kPathTracingAccumulationResourceName || name == kPathTracingSceneColorResourceName)
    {
        const auto transientResource = m_resourceRegistry.transientResources.find(name);
        assert(transientResource != m_resourceRegistry.transientResources.end());
        if (transientResource == m_resourceRegistry.transientResources.end())
        {
            return false;
        }

        if (name == kPathTracingAccumulationResourceName)
        {
            m_pathTracingAccumulation = resource;
            CreatePathTracingTextureDescriptors(transientResource->second,
                                                resource,
                                                m_pathTracingAccumulationSrv,
                                                m_pathTracingAccumulationUav,
                                                m_pathTracingAccumulationClearUav);
        }
        else
        {
            m_pathTracingSceneColor = resource;
            CreatePathTracingTextureDescriptors(transientResource->second,
                                                resource,
                                                m_pathTracingSceneColorSrv,
                                                m_pathTracingSceneColorUav,
                                                m_pathTracingSceneColorClearUav);
        }
        return true;
    }

    for (UINT i = 0; i < PathTracingGuideTextureCount; ++i)
    {
        if (name != kPathTracingGuideTextureResourceNames[i])
        {
            continue;
        }

        const auto transientResource = m_resourceRegistry.transientResources.find(name);
        assert(transientResource != m_resourceRegistry.transientResources.end());
        if (transientResource == m_resourceRegistry.transientResources.end())
        {
            return false;
        }

        m_pathTracingGuideTextures[i] = resource;
        CreatePathTracingTextureDescriptors(transientResource->second,
                                            resource,
                                            m_pathTracingGuideTextureSrvs[i],
                                            m_pathTracingGuideTextureUavs[i],
                                            m_pathTracingGuideTextureClearUavs[i]);
        return true;
    }

    for (UINT i = 0; i < _countof(kReflectionResolvedRadianceResourceNames); ++i)
    {
        if (name != kReflectionResolvedRadianceResourceNames[i])
        {
            continue;
        }

        m_reflectionResolvedRadiance[i] = resource;
        const auto transientResource = m_resourceRegistry.transientResources.find(name);
        assert(transientResource != m_resourceRegistry.transientResources.end());
        if (transientResource == m_resourceRegistry.transientResources.end())
        {
            return false;
        }

        CreateColorRenderTextureDescriptors(transientResource->second,
                                            m_reflectionResolvedRadiance[i].Get(),
                                            kReflectionResolvedRadianceRTVBaseIndex + i,
                                            m_reflectionResolvedRadianceSrv[i]);
        return true;
    }

    for (UINT i = 0; i < 2; ++i)
    {
        if (name == kReflectionHistoryDepthResourceNames[i])
        {
            m_reflectionHistoryDepth[i] = resource;
            const auto transientResource = m_resourceRegistry.transientResources.find(name);
            assert(transientResource != m_resourceRegistry.transientResources.end());
            if (transientResource == m_resourceRegistry.transientResources.end())
            {
                return false;
            }
            CreateColorRenderTextureDescriptors(transientResource->second,
                                                resource,
                                                kReflectionHistoryDepthRTVBaseIndex + i,
                                                m_reflectionHistoryDepthSrv[i]);
            return true;
        }
        if (name == kReflectionHistoryNormalResourceNames[i])
        {
            m_reflectionHistoryNormal[i] = resource;
            const auto transientResource = m_resourceRegistry.transientResources.find(name);
            assert(transientResource != m_resourceRegistry.transientResources.end());
            if (transientResource == m_resourceRegistry.transientResources.end())
            {
                return false;
            }
            CreateColorRenderTextureDescriptors(transientResource->second,
                                                resource,
                                                kReflectionHistoryNormalRTVBaseIndex + i,
                                                m_reflectionHistoryNormalSrv[i]);
            return true;
        }
        if (name == kReflectionResolvedSpecularEstimateResourceNames[i])
        {
            m_reflectionResolvedSpecularEstimate[i] = resource;
            const auto transientResource = m_resourceRegistry.transientResources.find(name);
            assert(transientResource != m_resourceRegistry.transientResources.end());
            if (transientResource == m_resourceRegistry.transientResources.end())
            {
                return false;
            }
            CreateColorRenderTextureDescriptors(transientResource->second,
                                                resource,
                                                kReflectionResolvedSpecularEstimateRTVBaseIndex + i,
                                                m_reflectionResolvedSpecularEstimateSrv[i]);
            return true;
        }
        if (name == kReflectionSpecularMomentsResourceNames[i])
        {
            m_reflectionSpecularMoments[i] = resource;
            const auto transientResource = m_resourceRegistry.transientResources.find(name);
            assert(transientResource != m_resourceRegistry.transientResources.end());
            if (transientResource == m_resourceRegistry.transientResources.end())
            {
                return false;
            }
            CreateColorRenderTextureDescriptors(transientResource->second,
                                                resource,
                                                kReflectionSpecularMomentsRTVBaseIndex + i,
                                                m_reflectionSpecularMomentsSrv[i]);
            return true;
        }
        if (name == kReflectionSpecularConfidenceResourceNames[i])
        {
            m_reflectionSpecularConfidence[i] = resource;
            const auto transientResource = m_resourceRegistry.transientResources.find(name);
            assert(transientResource != m_resourceRegistry.transientResources.end());
            if (transientResource == m_resourceRegistry.transientResources.end())
            {
                return false;
            }
            CreateColorRenderTextureDescriptors(transientResource->second,
                                                resource,
                                                kReflectionSpecularConfidenceRTVBaseIndex + i,
                                                m_reflectionSpecularConfidenceSrv[i]);
            return true;
        }
    }

    const ColorRenderTextureBinding bindings[] = {
        {kLightPassRenderTargetResourceName,
         &RtPbrSurveyEngine::m_lightPassRenderTarget,
         kLightPassRTVIndex,
         &RtPbrSurveyEngine::m_lightPassColorSrv},
        {kReflectionEvaluatedRadianceResourceName,
         &RtPbrSurveyEngine::m_reflectionEvaluatedRadiance,
         kReflectionEvaluatedRadianceRTVIndex,
         &RtPbrSurveyEngine::m_reflectionEvaluatedRadianceSrv},
        {kReflectionSpecularEstimateResourceName,
         &RtPbrSurveyEngine::m_reflectionSpecularEstimate,
         kReflectionSpecularEstimateRTVIndex,
         &RtPbrSurveyEngine::m_reflectionSpecularEstimateSrv},
        {kReflectionRoughnessResourceName,
         &RtPbrSurveyEngine::m_reflectionRoughness,
         kReflectionRoughnessRTVIndex,
         &RtPbrSurveyEngine::m_reflectionRoughnessSrv},
        {kReflectionSpecularAlbedoResourceName,
         &RtPbrSurveyEngine::m_reflectionSpecularAlbedo,
         kReflectionSpecularAlbedoRTVIndex,
         &RtPbrSurveyEngine::m_reflectionSpecularAlbedoSrv},
        {kReflectionSpecularHitDistanceResourceName,
         &RtPbrSurveyEngine::m_reflectionSpecularHitDistance,
         kReflectionSpecularHitDistanceRTVIndex,
         &RtPbrSurveyEngine::m_reflectionSpecularHitDistanceSrv},
        {kReflectionDenoisedRadianceResourceName,
         &RtPbrSurveyEngine::m_reflectionDenoisedRadiance,
         kReflectionDenoisedRadianceRTVIndex,
         &RtPbrSurveyEngine::m_reflectionDenoisedRadianceSrv},
        {kTemporalUpscalerSceneColorResourceName,
         &RtPbrSurveyEngine::m_temporalUpscalerSceneColor,
         kTemporalUpscalerSceneColorRTVIndex,
         &RtPbrSurveyEngine::m_temporalUpscalerSceneColorSrv},
    };

    for (UINT i = 0; i < kMaxDebugTextureOutputCount; ++i)
    {
        if (name != kDebugTexturePreviewResourceNames[i])
        {
            continue;
        }

        m_debugTexturePreviews[i] = resource;
        const auto transientResource = m_resourceRegistry.transientResources.find(name);
        assert(transientResource != m_resourceRegistry.transientResources.end());
        if (transientResource == m_resourceRegistry.transientResources.end())
        {
            return false;
        }

        CreateColorRenderTextureDescriptors(transientResource->second,
                                            resource,
                                            kDebugTexturePreviewRTVBaseIndex + i,
                                            m_debugTexturePreviewSrvs[i]);
        return true;
    }

    for (const ColorRenderTextureBinding& binding : bindings)
    {
        if (name != binding.resourceName)
        {
            continue;
        }

        (this->*binding.resource) = resource;
        const auto transientResource = m_resourceRegistry.transientResources.find(name);
        assert(transientResource != m_resourceRegistry.transientResources.end());
        if (transientResource == m_resourceRegistry.transientResources.end())
        {
            return false;
        }

        CreateColorRenderTextureDescriptors(
            transientResource->second, (this->*binding.resource).Get(), binding.rtvIndex, this->*binding.srv);
        return true;
    }

    return false;
}

void RtPbrSurveyEngine::CreateColorRenderTextureDescriptors(const TransientResource& transientResource,
                                                            ID3D12Resource* resource,
                                                            UINT rtvIndex,
                                                            DescriptorHeapHandle srv)
{
    if (transientResource.createRtv)
    {
        m_graphicsDevice.Device()->CreateRenderTargetView(resource, nullptr, GetRtv(rtvIndex));
    }

    if (!transientResource.createSrv)
    {
        return;
    }

    const DXGI_FORMAT srvFormat =
        transientResource.srvFormat != DXGI_FORMAT_UNKNOWN ? transientResource.srvFormat : transientResource.desc.Format;

    D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Format = srvFormat;
    srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvDesc.Texture2D.MipLevels = 1;
    m_graphicsDevice.Device()->CreateShaderResourceView(resource, &srvDesc, srv.cpu);
}

void RtPbrSurveyEngine::CreatePathTracingTextureDescriptors(const TransientResource& transientResource,
                                                            ID3D12Resource* resource,
                                                            DescriptorHeapHandle srv,
                                                            DescriptorHeapHandle uav,
                                                            D3D12_CPU_DESCRIPTOR_HANDLE clearUav)
{
    assert(transientResource.createSrv);
    assert(transientResource.createUav);
    assert(srv.IsValid());
    assert(uav.IsValid());

    D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Format = transientResource.srvFormat != DXGI_FORMAT_UNKNOWN ?
        transientResource.srvFormat : transientResource.desc.Format;
    srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvDesc.Texture2D.MipLevels = 1;
    m_graphicsDevice.Device()->CreateShaderResourceView(resource, &srvDesc, srv.cpu);

    D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc = {};
    uavDesc.Format = transientResource.uavFormat != DXGI_FORMAT_UNKNOWN ?
        transientResource.uavFormat : transientResource.desc.Format;
    uavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
    m_graphicsDevice.Device()->CreateUnorderedAccessView(resource, nullptr, &uavDesc, uav.cpu);
    m_graphicsDevice.Device()->CreateUnorderedAccessView(resource, nullptr, &uavDesc, clearUav);
}

void RtPbrSurveyEngine::ReleaseResourcesAfterPass(int passIndex)
{
    m_resourceRegistry.MarkEndOfLifeResources(passIndex, kBackBufferResourceName);
}

void RtPbrSurveyEngine::MarkPendingTransientResources(UINT64 fenceValue)
{
    m_resourceRegistry.MarkPendingTransientResources(fenceValue);
}

void RtPbrSurveyEngine::CollectGarbageTransientResources()
{
    const UINT64 completed = m_graphicsDevice.CompletedFenceValue();
    const std::vector<std::string> releasedResources = m_resourceRegistry.CollectGarbageTransientResources(completed);

    for (const std::string& name : releasedResources)
    {
        auto transientResource = m_resourceRegistry.transientResources.find(name);
        if (transientResource != m_resourceRegistry.transientResources.end())
        {
            transientResource->second.resource.Reset();
            DBG_PRINT("Resource %s released.\n", name.c_str());
        }

        if (name == kDepthStencilResourceName)
        {
            m_depthStencil.Reset();
        }

        if (name == kLightPassRenderTargetResourceName)
        {
            m_lightPassRenderTarget.Reset();
        }

        if (name == kReflectionEvaluatedRadianceResourceName)
        {
            m_reflectionEvaluatedRadiance.Reset();
        }

        if (name == kReflectionSpecularEstimateResourceName)
        {
            m_reflectionSpecularEstimate.Reset();
        }

        if (name == kReflectionDenoisedRadianceResourceName)
        {
            m_reflectionDenoisedRadiance.Reset();
        }

        for (UINT i = 0; i < _countof(kReflectionResolvedRadianceResourceNames); ++i)
        {
            if (name == kReflectionResolvedRadianceResourceNames[i])
            {
                m_reflectionResolvedRadiance[i].Reset();
            }
        }
        for (UINT i = 0; i < 2; ++i)
        {
            if (name == kReflectionHistoryDepthResourceNames[i])
            {
                m_reflectionHistoryDepth[i].Reset();
            }
            if (name == kReflectionHistoryNormalResourceNames[i])
            {
                m_reflectionHistoryNormal[i].Reset();
            }
            if (name == kReflectionResolvedSpecularEstimateResourceNames[i])
            {
                m_reflectionResolvedSpecularEstimate[i].Reset();
            }
            if (name == kReflectionSpecularMomentsResourceNames[i])
            {
                m_reflectionSpecularMoments[i].Reset();
            }
            if (name == kReflectionSpecularConfidenceResourceNames[i])
            {
                m_reflectionSpecularConfidence[i].Reset();
            }
        }

        if (name == kTemporalUpscalerSceneColorResourceName)
        {
            m_temporalUpscalerSceneColor.Reset();
        }
        if (name == kPathTracingAccumulationResourceName)
        {
            m_pathTracingAccumulation.Reset();
        }
        if (name == kPathTracingSceneColorResourceName)
        {
            m_pathTracingSceneColor.Reset();
        }
        for (UINT i = 0; i < PathTracingGuideTextureCount; ++i)
        {
            if (name == kPathTracingGuideTextureResourceNames[i])
            {
                m_pathTracingGuideTextures[i].Reset();
            }
        }
        for (UINT i = 0; i < kMaxDebugTextureOutputCount; ++i)
        {
            if (name == kDebugTexturePreviewResourceNames[i])
            {
                m_debugTexturePreviews[i].Reset();
            }
        }
    }
}

void RtPbrSurveyEngine::ResetResourceStates()
{
    m_resourceRegistry.states.clear();
    for (const auto& usage : m_resourceDefaultStates)
    {
        m_resourceRegistry.SetState(usage.name, usage.state);
    }
}

Engine::ResourceTransitionContext RtPbrSurveyEngine::MakeResourceTransitionContext(
    const std::vector<int>* visiblePassIndices)
{
    return {m_commandList.Get(),
            [this](const std::string& name) { return m_renderGraphRuntime.Resources().Resolve(name); },
            [this](const std::string& name) { return GetResourceState(name); },
            [this](const std::string& name, D3D12_RESOURCE_STATES state) { SetResourceState(name, state); },
            [](const ResourceUsage& usage)
            { DBG_PRINT("Resource %s is null. Skip transition.\n", usage.name.c_str()); },
            [this, visiblePassIndices](int passIndex,
                   const ResourceUsage& usage,
                   D3D12_RESOURCE_STATES beforeState,
                   D3D12_RESOURCE_STATES afterState)
            {
                if (visiblePassIndices && passIndex >= 0 && (*visiblePassIndices)[passIndex] >= 0)
                {
                    m_renderGraphBarrierEvents.push_back(
                        {(*visiblePassIndices)[passIndex], usage.name, beforeState, afterState});
                }
            }};
}

void RtPbrSurveyEngine::TransitionPassResources(const RenderPass& pass)
{
    Engine::TransitionPassResources(MakeResourceTransitionContext(), pass);
}

void RtPbrSurveyEngine::TransitionResource(const ResourceUsage& usage)
{
    Engine::TransitionResource(MakeResourceTransitionContext(), usage);
}

ID3D12Resource* RtPbrSurveyEngine::FindTransientD3DResource(const std::string& name) const
{
    auto transientResource = m_resourceRegistry.transientResources.find(name);
    if (transientResource == m_resourceRegistry.transientResources.end())
    {
        return nullptr;
    }

    return transientResource->second.resource.Get();
}

D3D12_RESOURCE_STATES RtPbrSurveyEngine::GetResourceState(const std::string& name) const
{
    return m_resourceRegistry.GetState(name);
}

void RtPbrSurveyEngine::SetResourceState(const std::string& name, D3D12_RESOURCE_STATES state)
{
    m_resourceRegistry.SetState(name, state);
}

void RtPbrSurveyEngine::BeginFrame(ID3D12CommandAllocator& allocator)
{
    m_renderGraphBarrierEvents.clear();

    // Command list allocators can only be reset when the associated
    // command lists have finished execution on the GPU; apps should use
    // fences to determine GPU execution progress.
    ThrowIfFailed(allocator.Reset());

    // The command list can be reused with a different, retired allocator.
    ThrowIfFailed(m_commandList->Reset(&allocator, GetPipelineState(PipelineId(Pipe::Forward))));

    // Set necessary state.
    m_commandList->SetGraphicsRootSignature(m_rootSignature.Get());

    // The single shader-visible heap includes both regular descriptors and
    // the reserved staged region, so only one heap needs to be bound.
    ID3D12DescriptorHeap* ppHeaps[] = {m_heap.Get()};
    m_commandList->SetDescriptorHeaps(_countof(ppHeaps), ppHeaps);

    m_commandList->RSSetViewports(1, &m_renderViewport);
    m_commandList->RSSetScissorRects(1, &m_renderScissorRect);

    m_gpuWorkMeter.StartGpu(
        m_commandList.Get(), m_currentFrameIndex, m_frameResources[m_currentFrameIndex].gpuWorkMeterCheckPoints);
}

void RtPbrSurveyEngine::ExecuteClearPass(const RenderPass& pass)
{
    Engine::ResolvedRenderTargets targets = ResolveRenderTargets(pass.renderTargets);
    static constexpr float black[4] = {0, 0, 0, 1};
    if (m_sceneViewport.width > 0 && m_sceneViewport.height > 0)
    {
        targets.clearColor = black;
    }
    Engine::RecordClearPass(m_commandList.Get(), targets);
}

void RtPbrSurveyEngine::ExecutePathTracingHistoryClearPass(const RenderPass& pass)
{
    m_ptGuidesCurrent = false;
    m_ptNrdOnlyGuidesCurrent = false;
    m_ptRrDistanceGuidesCurrent = false;
    static constexpr float clearColor[4] = {};
    Engine::RecordPathTracingUavClear(
        m_commandList.Get(),
        {m_pathTracingAccumulation.Get(),
         m_pathTracingAccumulationClearUav,
         m_pathTracingAccumulationUav.gpu,
         clearColor},
        L"Path Tracing History Clear");
    Engine::RecordPathTracingUavClear(
        m_commandList.Get(),
        {m_pathTracingSceneColor.Get(),
         m_pathTracingSceneColorClearUav,
         m_pathTracingSceneColorUav.gpu,
         clearColor},
        L"Path Tracing Scene Color Clear");
    static constexpr const wchar_t* kGuideClearEventNames[PathTracingGuideTextureCount] = {
        L"Path Tracing Normal Roughness Clear",
        L"Path Tracing View Z Clear",
        L"Path Tracing Motion Vectors Clear",
        L"Path Tracing Albedo Clear",
        L"Path Tracing Diffuse Radiance HitT Clear",
        L"Path Tracing Specular Radiance HitT Clear",
        L"Path Tracing Current Frame Radiance Clear",
        L"Path Tracing Material F0 Metallic Clear",
        L"Path Tracing Stable Radiance Clear",
        L"Path Tracing Background Radiance Clear",
        L"Path Tracing Secondary Ray Data Clear",
        L"Path Tracing Physical Diffuse Clear",
        L"Path Tracing Physical Specular Clear",
        L"Path Tracing Primary Continuation Clear",
        L"Path Tracing Secondary Surface Distance Clear",
        L"Path Tracing Denoiser Diffuse Direction Clear",
        L"Path Tracing Denoiser Specular Direction Clear",
        L"Path Tracing Denoiser Diffuse Distance Clear",
        L"Path Tracing Denoiser Specular Distance Clear",
        L"Path Tracing Denoiser Primary Position Clear",
#ifdef RTPBRSURVEY_NRD_CONVERSION_DIAGNOSTICS
        L"Path Tracing NRD Diffuse Candidate Clear",
        L"Path Tracing NRD Specular Candidate Clear",
        L"Path Tracing NRD Conversion Diagnostics Clear",
        L"Path Tracing NRD Normal Roughness Clear",
        L"Path Tracing NRD View Z Clear",
        L"Path Tracing NRD Validity Clear",
#ifdef RTPBRSURVEY_NRD_RECONSTRUCTION_DIAGNOSTICS
        L"Path Tracing NRD Tiles Clear",
        L"Path Tracing NRD Reconstructed Specular Clear",
        L"Path Tracing NRD Reconstructed Diffuse Clear",
        L"Path Tracing NRD Input Diffuse Clear",
        L"Path Tracing NRD Input Specular Clear",
        L"Path Tracing NRD Input ViewZ Clear",
        L"Path Tracing NRD Input Admission Clear",
#ifdef RTPBRSURVEY_NRD_SDK_DIAGNOSTICS
        L"Path Tracing NRD Output Diffuse Clear",
        L"Path Tracing NRD Output Specular Clear",
        L"Path Tracing NRD Diffuse Factor Clear",
        L"Path Tracing NRD Specular Factor Clear",
        L"Path Tracing NRD Scene Color Clear",
        L"Path Tracing NRD Composition Diagnostics Clear",
#endif
#endif
#endif
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
        L"Path Tracing RR Color Clear",
        L"Path Tracing RR Diffuse Albedo Clear",
        L"Path Tracing RR Specular Albedo Clear",
        L"Path Tracing RR Normal Clear",
        L"Path Tracing RR Roughness Clear",
        L"Path Tracing RR Linear Depth Clear",
        L"Path Tracing RR Motion Clear",
        L"Path Tracing RR Hit Distance Clear",
        L"Path Tracing RR Status Clear",
        L"Path Tracing RR Output Clear",
        L"Path Tracing RR Alternate Output Clear",
#endif
    };
    for (UINT i = 0; i < PathTracingGuideTextureCount; ++i)
    {
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
        const float rejected[] = {6, 0, 0, 0};
        const float* guideClear = i == PathTracingGuideRrStatus ? rejected : clearColor;
#else
        const float* guideClear = clearColor;
#endif
        const std::string_view name = kPathTracingGuideTextureResourceNames[i];
        if (std::none_of(pass.writes.begin(), pass.writes.end(),
                [name](const Engine::ResourceUsage& usage) { return usage.name == name; }))
            continue;
        Engine::RecordPathTracingUavClear(
            m_commandList.Get(),
            {m_pathTracingGuideTextures[i].Get(),
             m_pathTracingGuideTextureClearUavs[i],
             m_pathTracingGuideTextureUavs[i].gpu,
             guideClear},
            kGuideClearEventNames[i]);
    }
    m_pathTracingRuntimeState.accumulatedSampleCount = 0;
    m_pathTracingRuntimeState.historyValid = false;
    m_pathTracingHistoryClearRequired = false;
}

UINT RtPbrSurveyEngine::GetPathTracingGuideIndex(Engine::PathTracingInputSignal signal)
{
    // Ordering matches PathTracingInputSignal, not the native guide enum.
    static constexpr UINT guides[] = {PathTracingGuideCurrentFrameRadiance,
                                     PathTracingGuideNormalRoughness,
                                     PathTracingGuideViewZ,
                                     PathTracingGuideMotionVectors,
                                     PathTracingGuideAlbedo,
                                     PathTracingGuideMaterialF0Metallic,
                                     PathTracingGuidePhysicalDiffuse,
                                     PathTracingGuidePhysicalSpecular,
                                     PathTracingGuideStableRadiance,
                                     PathTracingGuideBackgroundRadiance,
                                     PathTracingGuideDenoiserPrimaryPosition,
                                     PathTracingGuideDenoiserDiffuseDirection,
                                     PathTracingGuideDenoiserSpecularDirection,
                                     PathTracingGuideDenoiserDiffuseDistance,
                                     PathTracingGuideDenoiserSpecularDistance,
                                     PathTracingGuidePrimaryContinuation,
                                     PathTracingGuideSecondaryRayData,
                                     PathTracingGuideSecondarySurfaceDistance};
    static_assert(std::size(guides) == Engine::kPathTracingInputSignalCount);
    assert(static_cast<size_t>(signal) < std::size(guides));
    return guides[static_cast<size_t>(signal)];
}

bool RtPbrSurveyEngine::IsPtGuide(std::string_view name)
{
    for (UINT index = 0; index <= PathTracingGuideDenoiserPrimaryPosition; ++index)
    {
        if (name == kPathTracingGuideTextureResourceNames[index])
            return true;
    }
    return false;
}

bool RtPbrSurveyEngine::ShouldWritePtGuides(const Engine::PathTracingReconstructionPlan& plan) const
{
    if (plan.backend != Engine::PathTracingReconstructionBackend::Native || plan.diagnosticWork ||
        m_pathTracingSettings.denoiserDistanceDiagnostics ||
        m_pathTracingSettings.debugOutput != PathTracingDebugOutput::Radiance)
        return true;

    for (UINT index = 0; index < kMaxDebugTextureOutputCount; ++index)
    {
        if ((m_debugTexturePreviewActiveSlotMask & (1u << index)) != 0 &&
            IsPtGuide(m_debugTexturePreviewSources[index]))
            return true;
    }

    const auto* request = m_screenshotRequestQueue.PeekNextCapture();
    return request && request->path.extension() == L".ptbuf" && IsPtGuide(request->debugResourceName);
}

bool RtPbrSurveyEngine::IsPtNrdOnlyGuide(std::string_view name)
{
    for (UINT index : {PathTracingGuideStableRadiance,
                       PathTracingGuideBackgroundRadiance,
                       PathTracingGuidePhysicalDiffuse,
                       PathTracingGuidePhysicalSpecular,
                       PathTracingGuideDenoiserDiffuseDirection,
                       PathTracingGuideDenoiserSpecularDirection,
                       PathTracingGuideDenoiserDiffuseDistance})
    {
        if (name == kPathTracingGuideTextureResourceNames[index])
            return true;
    }
    return false;
}

bool RtPbrSurveyEngine::ShouldWritePtNrdOnlyGuides(const Engine::PathTracingReconstructionPlan& plan) const
{
    if (plan.backend != Engine::PathTracingReconstructionBackend::Rr || plan.runNrd ||
        m_pathTracingSettings.reconstructionDiagnostics)
        return true;

    for (UINT i = 0; i < kMaxDebugTextureOutputCount; ++i)
    {
        if ((m_debugTexturePreviewActiveSlotMask & (1u << i)) != 0 &&
            IsPtNrdOnlyGuide(m_debugTexturePreviewSources[i]))
            return true;
    }
    const auto* request = m_screenshotRequestQueue.PeekNextCapture();
    return request && request->path.extension() == L".ptbuf" && IsPtNrdOnlyGuide(request->debugResourceName);
}

Engine::PathTracingInputResources RtPbrSurveyEngine::GetPathTracingReconstructionResources() const
{
    Engine::PathTracingInputResources resources = {};
    for (size_t i = 0; i < resources.size(); ++i)
    {
        using Signal = Engine::PathTracingInputSignal;
        const auto signal = static_cast<Signal>(i);
        const UINT index = GetPathTracingGuideIndex(signal);
        if (!m_ptNrdOnlyGuidesCurrent && IsPtNrdOnlyGuide(kPathTracingGuideTextureResourceNames[index]))
            continue;
        if (signal >= Signal::PrimaryPosition && signal <= Signal::SpecularDistance &&
            !m_pathTracingSettings.denoiserDistanceDiagnostics &&
            !(m_ptRrDistanceGuidesCurrent && (signal == Signal::PrimaryPosition || signal == Signal::SpecularDistance)))
            continue;
        resources[i] = m_pathTracingGuideTextures[index].Get();
    }
    return resources;
}

void RtPbrSurveyEngine::ExecutePathTracingPass(const RenderPass& pass)
{
    m_ptGuidesCurrent = false;
    m_ptNrdOnlyGuidesCurrent = false;
    m_ptRrDistanceGuidesCurrent = false;
    if (m_pathTracingPipeline == nullptr || m_frameResources[m_currentFrameIndex].emissiveTriangleBuffer == nullptr ||
        !m_importedVolumeStatus.empty())
    {
        Engine::RecordPathTracingUavClear(
            m_commandList.Get(),
            {m_pathTracingSceneColor.Get(),
             m_pathTracingSceneColorClearUav,
             m_pathTracingSceneColorUav.gpu,
             m_backBufferClearColor.data()},
            L"Path Tracing Unsupported Fallback");
        return;
    }

    Engine::PathTracingPassDesc passDesc = {};
    passDesc.rootSignature = m_pathTracingRootSignature.Get();
    passDesc.waterTlas = m_accelerationStructures.tlas->GetGPUVirtualAddress();
    passDesc.waterDensity = m_vertexBuffer->GetGPUVirtualAddress();
    passDesc.waterVertices = passDesc.waterDensity;
#ifdef RTPBRSURVEY_WATER_SURFACE
    if (m_waterPathTracingEnabled && m_fluidStepProducer && m_fluidSnapshotValid)
    {
        if (m_waterMeshDirty || !m_waterMesh.Ready())
        {
            m_waterMesh.Record(m_commandList.Get(), m_particlePass.ParticleBuffer(),
                [this](const char* name) { m_gpuWorkMeter.SetCheckPoint(m_commandList.Get(), name); });
            m_waterMeshDirty = false;
            InvalidatePathTracingHistory(PathTracingResetReason::Scene);
        }
        passDesc.waterEnabled = true;
        passDesc.waterTlas = m_waterMesh.Tlas();
        passDesc.waterDensity = m_waterMesh.Density();
        passDesc.waterVertices = m_waterMesh.Vertices();
    }
#endif
    const bool writeGuides = std::any_of(pass.writes.begin(), pass.writes.end(),
        [](const Engine::ResourceUsage& usage)
        {
            return usage.name == kPathTracingGuideTextureResourceNames[PathTracingGuideNormalRoughness];
        });
    const bool thinShadows =
        m_sceneHasThinTransmission || m_pathTracingSettings.debugOutput == PathTracingDebugOutput::ThinShadowStatus;
    if (writeGuides)
        passDesc.pipelineState = thinShadows ? m_pathTracingThinShadowPipeline.Get() : m_pathTracingPipeline.Get();
    else
        passDesc.pipelineState = thinShadows ? m_pathTracingNativeThinShadowPipeline.Get() : m_pathTracingNativePipeline.Get();
    passDesc.sceneColorUav = m_pathTracingSceneColorUav.gpu;
    passDesc.accumulationUav = m_pathTracingAccumulationUav.gpu;
    passDesc.normalRoughnessUav = m_pathTracingGuideTextureUavs[PathTracingGuideNormalRoughness].gpu;
    passDesc.viewZUav = m_pathTracingGuideTextureUavs[PathTracingGuideViewZ].gpu;
    passDesc.motionVectorsUav = m_pathTracingGuideTextureUavs[PathTracingGuideMotionVectors].gpu;
    passDesc.albedoUav = m_pathTracingGuideTextureUavs[PathTracingGuideAlbedo].gpu;
    passDesc.diffuseRadianceHitTUav =
        m_pathTracingGuideTextureUavs[PathTracingGuideDiffuseRadianceHitT].gpu;
    passDesc.specularRadianceHitTUav =
        m_pathTracingGuideTextureUavs[PathTracingGuideSpecularRadianceHitT].gpu;
    passDesc.currentFrameRadianceUav = m_pathTracingGuideTextureUavs[PathTracingGuideCurrentFrameRadiance].gpu;
    passDesc.materialF0MetallicUav = m_pathTracingGuideTextureUavs[PathTracingGuideMaterialF0Metallic].gpu;
    passDesc.stableRadianceUav = m_pathTracingGuideTextureUavs[PathTracingGuideStableRadiance].gpu;
    passDesc.backgroundRadianceUav = m_pathTracingGuideTextureUavs[PathTracingGuideBackgroundRadiance].gpu;
    passDesc.secondaryRayDataUav = m_pathTracingGuideTextureUavs[PathTracingGuideSecondaryRayData].gpu;
    passDesc.physicalSignalUavTable = m_pathTracingGuideTextureUavs[PathTracingGuidePhysicalDiffuse].gpu;
    passDesc.environmentMapSrv = m_environmentMap.Srv().gpu;
    passDesc.emissiveTriangleSrv = m_frameResources[m_currentFrameIndex].emissiveTriangleBuffer->GetGPUVirtualAddress();
    passDesc.emissiveTriangleCount = static_cast<UINT>(m_emissiveTriangles.size());
    passDesc.scene = MakeRayQuerySceneBindings();
    if (m_pathTracingVertexBuffer)
    {
        passDesc.scene.vertexBufferSrv = m_pathTracingVertexBuffer->GetGPUVirtualAddress();
        passDesc.scene.vertexCount = m_pathTracingVertexCount;
    }
    if (m_pathTracingIndexBuffer)
    {
        passDesc.scene.indexBufferSrv = m_pathTracingIndexBuffer->GetGPUVirtualAddress();
    }
    passDesc.rayTMin = m_shadowSettings.rayTMin;
    passDesc.rayTMax = m_shadowSettings.rayTMax;
    passDesc.normalBias = m_shadowSettings.normalBias;
    passDesc.lightCbv = m_frameResources[m_currentFrameIndex].lightCB.cbv.gpu;
    passDesc.environmentIntensity = m_lightingParams.iblIntensity;
    passDesc.backgroundColor = m_backBufferClearColor;
    passDesc.debugOutput = static_cast<UINT>(m_pathTracingSettings.debugOutput);
    if (passDesc.debugOutput >= 4)
    {
        passDesc.debugOutput += 4;
    }
#ifdef RTPBRSURVEY_NRD_SDK_DIAGNOSTICS
    if (m_pathTracingReferenceComponent != 0)
        passDesc.debugOutput = 3 + m_pathTracingReferenceComponent;
#endif
    passDesc.maxBounces = m_pathTracingSettings.maxBounces;
    passDesc.primaryGlassMaxBounces =
        m_pathTracingSettings.primaryGlassBounceOverride && (m_sceneHasThinTransmission || m_sceneHasVolumeTransmission)
            ? m_pathTracingSettings.primaryGlassMaxBounces : 0u;
    passDesc.environmentEnabled = m_pathTracingSettings.environmentEnabled ? 1u : 0u;
    passDesc.environmentSamplingMode = m_pathTracingSettings.environmentSamplingMode;
    passDesc.emissiveSamplingMode = m_pathTracingSettings.emissiveSamplingMode;
    passDesc.skyboxEnabled = m_lightingParams.skyboxEnabled ? 1u : 0u;
    passDesc.emissiveEnabled = m_pathTracingSettings.emissiveEnabled && m_lightingParams.emissiveEnabled ? 1u : 0u;
    passDesc.directLightingEnabled =
        m_pathTracingSettings.directLightingEnabled && m_lightingParams.directLightEnabled ? 1u : 0u;
    passDesc.shadowEnabled = m_shadowSettings.enabled ? 1u : 0u;
    passDesc.throughputThreshold = m_pathTracingSettings.throughputThreshold;
    passDesc.russianRouletteMode = m_pathTracingSettings.russianRouletteEnabled
        ? (m_pathTracingSettings.russianRouletteLuminanceEarly ? 3u :
           m_pathTracingSettings.russianRouletteRtxgi ? 2u : 1u)
        : 0u;
    passDesc.samplesPerFrame = m_pathTracingSettings.samplesPerFrame;
    passDesc.pixelCenterPrimary = m_pathTracingSettings.pixelCenterPrimary || IsPtRrFrameJitterEnabled();
    passDesc.thinTransmissionActive = m_sceneHasThinTransmission;
    passDesc.rrTransmissionPrimaryGuide =
        (m_sceneHasThinTransmission || m_sceneHasVolumeTransmission) && CanRunPtRrNative();
    const UINT glassGuideMode = m_pathTracingSettings.rrGlassGuideMode;
    const bool splitNativeReference = m_sceneHasThinTransmission && (glassGuideMode & 32u) != 0 &&
        m_pathTracingSettings.reconstructionBackend == Engine::PathTracingReconstructionBackend::Native;
    passDesc.rrGlassGuideMode = (passDesc.rrTransmissionPrimaryGuide || splitNativeReference) ? glassGuideMode : 0;
    passDesc.rrPlanarReflectionPsr = passDesc.rrTransmissionPrimaryGuide && m_pathTracingSettings.rrPlanarReflectionPsr;
    passDesc.alphaMaskActive = m_sceneHasAlphaMask;
    passDesc.classifiedBinaryShadows = m_pathTracingClassifiedShadows;
    passDesc.volumeTransmissionActive = m_sceneHasVolumeTransmission;
    passDesc.doubleSidedActive = m_sceneHasDoubleSided;
    passDesc.writeGuides = writeGuides;
    passDesc.writeNrdOnlyGuides = std::any_of(pass.writes.begin(), pass.writes.end(),
        [](const Engine::ResourceUsage& usage) { return IsPtNrdOnlyGuide(usage.name); });
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
    passDesc.rrDistanceGuides = CanRunPtRrNative();
#endif
    passDesc.denoiserDistanceDiagnostics = m_pathTracingSettings.denoiserDistanceDiagnostics;
    if (passDesc.waterEnabled)
    {
        // The test scene uses a constant environment for secondary rays.
        // The raster debug scene keeps its IBL disabled.
        passDesc.environmentEnabled = 1;
        passDesc.environmentSamplingMode = 1;
        passDesc.environmentIntensity = 0.5f;
    }
    passDesc.sampleStartIndex = m_pathTracingRuntimeState.frameSampleIndex;
    passDesc.randomSeed = m_pathTracingSettings.randomSeed;
    passDesc.previousSampleCount =
        m_pathTracingSettings.accumulate ? static_cast<float>(m_pathTracingRuntimeState.accumulatedSampleCount) : 0.0f;
    passDesc.accumulate = m_pathTracingSettings.accumulate;
    passDesc.width = m_renderWidth;
    passDesc.height = m_renderHeight;
#ifdef RTPBRSURVEY_PT_VERTEX_BENCHMARK
    if (!m_ptVertexBenchmarkOrder.empty())
    {
        const char mode = m_ptVertexBenchmarkOrder[m_ptVertexBenchmarkBlock];
        if (passDesc.accumulate || writeGuides ||
            passDesc.debugOutput != static_cast<UINT>(PathTracingDebugOutput::Radiance) ||
            passDesc.samplesPerFrame != 1 || passDesc.maxBounces != 8 || passDesc.randomSeed != 1 ||
            passDesc.width != 1920 || passDesc.height != 1080 || m_vSyncEnabled)
        {
            throw std::logic_error("Unexpected render settings in the PT vertex comparison.");
        }
        if (mode != 'A')
        {
            const auto& variant = m_ptVertexBenchmarkVariants[static_cast<size_t>(mode - 'B')];
            passDesc.pipelineState = thinShadows ? variant.thinShadows.Get() : variant.native.Get();
            passDesc.scene.vertexBufferSrv = variant.vertices->GetGPUVirtualAddress();
        }
        passDesc.sampleStartIndex = m_ptVertexBenchmarkFrame++;
        if (passDesc.sampleStartIndex == kPtVertexWarmupFrames ||
            passDesc.sampleStartIndex + 1 == kPtVertexBlockFrames)
        {
            const auto packet = m_frameResources[m_currentFrameIndex].gpuWorkMeterCheckPoints.front().frameId;
            const auto time = std::chrono::system_clock::now().time_since_epoch();
            std::fprintf(stderr,
                "[PT Vertex Bench] block=%zu mode=%c sample=%u packet=%llu epochMs=%lld thin=%u volume=%u\n",
                m_ptVertexBenchmarkBlock, mode, passDesc.sampleStartIndex, static_cast<unsigned long long>(packet),
                static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(time).count()),
                thinShadows ? 1u : 0u, passDesc.volumeTransmissionActive ? 1u : 0u);
        }
    }
#endif
    Engine::RecordPathTracingPass(m_commandList.Get(), passDesc);
    m_ptGuidesCurrent = writeGuides;
    m_ptNrdOnlyGuidesCurrent = passDesc.writeNrdOnlyGuides;
    m_ptRrDistanceGuidesCurrent = passDesc.rrDistanceGuides;
#if defined(RTPBRSURVEY_NRD_CONVERSION_DIAGNOSTICS) || defined(RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS)
    Engine::PathTracingReconstructionFrame produced;
    produced.frameId = ++m_pathTracingProductionFrameId;
    produced.renderWidth = passDesc.width;
    produced.renderHeight = passDesc.height;
    produced.outputWidth = ResolvedSceneViewport().width;
    produced.outputHeight = ResolvedSceneViewport().height;
    produced.sampleStartIndex = passDesc.sampleStartIndex;
    produced.samplesPerFrame = passDesc.samplesPerFrame;
    produced.pixelCenterPrimary = passDesc.pixelCenterPrimary;
    produced.coherentPrimaryBatch = CanRunPtRrNative() && passDesc.pixelCenterPrimary && passDesc.samplesPerFrame > 1;
    produced.frameJitterPrimary = IsPtRrFrameJitterEnabled();
    produced.samplingSignature = (static_cast<uint64_t>(passDesc.randomSeed) << 32) | 1u |
                                (passDesc.pixelCenterPrimary ? 2u : 0u) |
                                (passDesc.denoiserDistanceDiagnostics ? 4u : 0u) |
                                (produced.frameJitterPrimary ? 8u : 0u) |
                                (static_cast<uint64_t>(passDesc.primaryGlassMaxBounces) << 16) |
                                (produced.coherentPrimaryBatch ? uint64_t(passDesc.samplesPerFrame) << 8 : 0u);
    produced.jitterPixels = {m_jitterOffsetPixels.x, m_jitterOffsetPixels.y};
    XMFLOAT4X4 view, projection, previousViewProjection;
    XMStoreFloat4x4(&view, Engine::CreateCameraViewMatrix(m_scene.camera));
    XMStoreFloat4x4(&projection, Engine::CreateCameraProjectionMatrix(m_scene.camera, m_aspectRatio));
    XMStoreFloat4x4(&previousViewProjection, XMMatrixTranspose(XMLoadFloat4x4(&m_constantBufferData.prevViewProjection)));
    memcpy(produced.worldToView.data(), &view, sizeof(view));
    memcpy(produced.viewToClip.data(), &projection, sizeof(projection));
    memcpy(produced.previousViewProjection.data(), &previousViewProjection, sizeof(previousViewProjection));
    RtPbrSurvey::g_rrFenceTrace.Record(
        "input_snapshot",
        produced.frameId,
        m_pathTracingReconstructionHistory.Epoch(Engine::PathTracingReconstructionBackend::Rr),
        produced.sampleStartIndex,
        produced.samplesPerFrame);
    if (auto* inputs = RtPbrSurvey::g_rrFenceTrace.VerifiedProductionPathTracingInputs())
    {
        const auto& position = m_scene.camera.pos;
        *inputs = {produced.frameId,
                   produced.samplingSignature,
                   produced.sampleStartIndex,
                   produced.samplesPerFrame,
                   passDesc.randomSeed,
                   {position.x, position.y, position.z},
                   produced.jitterPixels,
                   produced.worldToView,
                   produced.viewToClip,
                   produced.previousViewProjection};
    }
    m_pathTracingProduction.Capture(produced,
        writeGuides ? GetPathTracingReconstructionResources() : Engine::PathTracingInputResources{});
#endif
    m_pathTracingGeometryToken = m_nrdGeometrySnapshot.Token();
    m_pathTracingPendingSampleCount = passDesc.samplesPerFrame;
    m_pathTracingPendingAccumulate = passDesc.accumulate;
    m_pathTracingSampleCommitPending = true;
}

bool RtPbrSurveyEngine::IsPtRrNativeRequested() const
{
    return m_renderingPath == RenderingPath::PathTracing &&
           Engine::EffectivePathTracingBackend(m_pathTracingSettings.reconstructionBackend,
                                               m_pathTracingSettings.nrdPreview) ==
               Engine::PathTracingReconstructionBackend::Rr &&
           m_rayReconstructionSettings.enabled && m_rayReconstructionSettings.experimentalNativeEvaluationEnabled;
}

bool RtPbrSurveyEngine::SupportsPathTracingReconstructionSurfaces() const
{
    return !m_sceneHasVolumeTransmission && m_importedVolumeStatus.empty();
}

bool RtPbrSurveyEngine::SupportsPtRrSurfaces() const
{
    // PT radiance and RR guides use the same committed hit after alpha testing.
    if (!m_importedVolumeStatus.empty() ||
        (m_sceneHasThinTransmission && !m_pathTracingSettings.rrThinExperiment))
        return false;
    if (!m_sceneHasVolumeTransmission)
        return true;
    if (!m_pathTracingSettings.rrSmoothVolumeExperiment && !m_pathTracingSettings.rrRoughVolumeExperiment)
        return false;
    return std::all_of(m_materialData.begin(), m_materialData.end(), [this](const Engine::Material& material)
    {
        if ((material.flags & Engine::kMaterialFlagVolumeTransmission) == 0)
            return true;
        const float roughness = material.roughnessFactor;
        const bool eligibleRoughness = roughness == 0.0f
            ? m_pathTracingSettings.rrSmoothVolumeExperiment
            : m_pathTracingSettings.rrRoughVolumeExperiment && roughness > 0.0f && roughness <= 0.35f;
        return eligibleRoughness &&
            material.volumeAbsorption.attenuationDistance == std::numeric_limits<float>::infinity();
    });
}

#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
uint64_t RtPbrSurveyEngine::CompletedRrFenceValue() const
{
    return m_rrCompletionFence ? m_rrCompletionFence->GetCompletedValue() : m_graphicsDevice.CompletedFenceValue();
}

bool RtPbrSurveyEngine::CanUseRrProductionAllocator() const
{
    if (!m_rrProductionAllocator || !m_sceneResourcesAvailable ||
        !ShouldAdvancePathTracingFrame() ||
        !m_ptRrLive || !m_ptRrLive->CanCapture() ||
        !CanRunPtRrNative() || !m_rayReconstructionSupport.IsAvailable())
    {
        return false;
    }
    const uint64_t completed = CompletedRrFenceValue();
    if (completed == UINT64_MAX)
    {
        throw std::runtime_error("Device removed before RR command allocator retirement");
    }
    return completed >= m_rrProductionAllocatorFence;
}

bool RtPbrSurveyEngine::IsVerifiedRrProductionReady() const
{
    if (m_rrVerifiedFrameFence == 0)
    {
        return true;
    }
    const uint64_t completed = CompletedRrFenceValue();
    if (completed == UINT64_MAX)
    {
        throw std::runtime_error("Device removed before verified RR presentation");
    }
    return completed >= m_rrVerifiedFrameFence;
}

bool RtPbrSurveyEngine::CanSplitRrFrame() const
{
    return m_rrProductionEvent && m_sceneResourcesAvailable && m_ptRrLive &&
           CanRunPtRrNative() && m_rayReconstructionSupport.IsAvailable() &&
           m_pathTracingSettings.rrContinuous && !m_toneMapPass.settings.highlight.enabled &&
           !m_pixelPickPending && !m_specularDebugRayQueryPending;
}
#endif

bool RtPbrSurveyEngine::CanRunPtRrNative() const
{
    return IsPtRrNativeRequested() && SupportsPtRrSurfaces();
}

void RtPbrSurveyEngine::ExecutePtRrValidationPass(const RenderPass& pass)
{
    UNREFERENCED_PARAMETER(pass);
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
    if (!SupportsPtRrSurfaces() || m_rrConversionHostGate != 0 ||
        m_pathTracingSettings.debugOutput != PathTracingDebugOutput::Radiance)
        return;
    const auto& frame = m_pathTracingProduction.Inputs().frame;
    Engine::PathTracingRrHistoryKey key;
    key.frameId = frame.frameId;
    key.samplingSignature = frame.samplingSignature;
    key.resetToken = m_pathTracingReconstructionHistory.Epoch(Engine::PathTracingReconstructionBackend::Rr);
    key.sampleStartIndex = frame.sampleStartIndex;
    key.samplesPerFrame = frame.samplesPerFrame;
    key.jitterPixels = frame.jitterPixels;
    key.renderWidth = frame.renderWidth;
    key.renderHeight = frame.renderHeight;
    key.outputWidth = frame.outputWidth;
    key.outputHeight = frame.outputHeight;
    XMFLOAT4X4 view, projection, combined;
    memcpy(&view, frame.worldToView.data(), sizeof(view));
    memcpy(&projection, frame.viewToClip.data(), sizeof(projection));
    XMStoreFloat4x4(&combined, XMMatrixMultiply(XMLoadFloat4x4(&view), XMLoadFloat4x4(&projection)));
    memcpy(key.viewProjection.data(), &combined, sizeof(combined));
    key.previousViewProjection = frame.previousViewProjection;
    auto constants = MakeRayReconstructionFrameConstants();
    constants.preExposure = constants.exposureScale = 1;
    constants.motionVectorScale = {1, 1};
    constants.temporal.jitterOffset = frame.jitterPixels;
    constants.temporal.cameraMotionIncluded = true;
    constants.motionVectorValueOffset = {0, 0};
    std::array<ID3D12Resource*, 8> inputs;
    for (size_t i = 0; i < inputs.size(); ++i)
        inputs[i] = m_pathTracingGuideTextures[PathTracingGuideRrColor + i].Get();
    const UINT slot = m_rrChainedSchedule ? m_rrReservedOutputSlot : m_ptRrLive->NextOutputSlot();
    m_rrInstancePoses[slot] = m_scene.instances;
    const auto* previousPoseKey = m_ptRrLive->PublishedKey();
    const auto previousPoseSlot = m_ptRrLive->PublishedSlot();
    const bool previousPoseValid = previousPoseKey && previousPoseKey->resetToken == key.resetToken &&
        m_rrInstancePoseFrameIds[previousPoseSlot] == previousPoseKey->frameId &&
        m_rrInstancePoses[previousPoseSlot].size() == m_scene.instances.size();
    for (size_t i = 0; i < m_rrInstancePoses[slot].size(); ++i)
    {
        m_rrInstancePoses[slot][i].prevWorld = previousPoseValid ?
            m_rrInstancePoses[previousPoseSlot][i].world : m_rrInstancePoses[slot][i].world;
    }
    m_rrInstancePoseFrameIds[slot] = key.frameId;
    m_ptRrLive->RecordInput(m_commandList.Get(),
                            m_pathTracingGuideTextureSrvs[PathTracingGuideRrStatus].gpu,
                            key,
                            m_ptRrRenderQuality,
                            constants,
                            inputs,
                            m_pathTracingGuideTextures[PathTracingGuideRrOutput + slot].Get(),
                            slot,
                            m_rrChainedSchedule,
                            m_rrRecoveryFault);
#endif
}

void RtPbrSurveyEngine::ExecutePtRrEvaluatePass(const RenderPass& pass)
{
    UNREFERENCED_PARAMETER(pass);
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
    if (!m_ptRrLive->CanEvaluate() ||
        (m_rrChainedSchedule && (m_rrConversionHostGate != 0 || !m_rrSafeInputs)))
        return;
    // Discard stale graphics bindings before SDK/validation writes resources.
    m_commandList->SetGraphicsRootSignature(nullptr);
    const UINT outputIndex = PathTracingGuideRrOutput + m_ptRrLive->WritingSlot();
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float clear[] = {nan, nan, nan, 1};
    Engine::RecordPathTracingUavClear(m_commandList.Get(),
                                      {m_pathTracingGuideTextures[outputIndex].Get(),
                                       m_pathTracingGuideTextureClearUavs[outputIndex],
                                       m_pathTracingGuideTextureUavs[outputIndex].gpu,
                                       clear},
                                      L"PT RR Output Poison");
    const auto barrier = CD3DX12_RESOURCE_BARRIER::UAV(m_pathTracingGuideTextures[outputIndex].Get());
    m_commandList->ResourceBarrier(1, &barrier);
    m_ptRrLive->RecordEvaluate(m_commandList.Get(), m_heap.Get(), m_pathTracingGuideTextureSrvs[outputIndex].gpu);
    m_commandList->SetComputeRootSignature(nullptr);
    m_commandList->SetGraphicsRootSignature(m_rootSignature.Get());
    m_commandList->SetPipelineState(GetPipelineState(PipelineId(Pipe::Forward)));
    if (m_ptRrLive->Failure().empty())
        m_pathTracingReconstructionHistory.AcknowledgeReset(Engine::PathTracingReconstructionBackend::Rr);
#endif
}

void RtPbrSurveyEngine::ExecuteRrConversionPass(const RenderPass& pass)
{
    UNREFERENCED_PARAMETER(pass);
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
    const bool valid = SupportsPtRrSurfaces() &&
        m_pathTracingProduction.Validate(m_pathTracingProductionFrameId, GetPathTracingReconstructionResources())
            .Passed() &&
        Engine::InspectPathTracingRrMetadata(m_pathTracingProduction.Inputs(), IsPtRrNativeRequested()).Passed();
    m_rrConversionHostGate = valid ? 0 : 6;
    m_rrConversionFrameId = m_pathTracingProduction.Inputs().frame.frameId;
    m_rrConversionSampleStartIndex = m_pathTracingProduction.Inputs().frame.sampleStartIndex;
    m_rrConversionInputs = m_pathTracingProduction.Inputs();
    struct Constants
    {
        XMFLOAT4X4 inverseViewProjection;
        UINT width;
        UINT height;
        UINT hostGate;
        UINT actualContinuation;
        XMFLOAT4X4 previousViewProjection;
        XMFLOAT2 jitterNdc;
        UINT stationaryCamera;
        UINT safeInputProfile;
        UINT recoveryFault;
    } constants;
    static_assert(sizeof(Constants) == 41 * sizeof(UINT));
    XMStoreFloat4x4(&constants.inverseViewProjection,
                    XMMatrixTranspose(XMLoadFloat4x4(&m_constantBufferData.invViewProjection)));
    constants.width = m_renderWidth;
    constants.height = m_renderHeight;
    constants.hostGate = m_rrConversionHostGate;
    constants.actualContinuation = IsPtRrNativeRequested() ? 1u : 0u;
    constants.safeInputProfile = m_rrSafeInputs ? 1u : 0u;
    constants.recoveryFault = m_rrChainedSchedule ? static_cast<UINT>(m_rrRecoveryFault) : 0;
    XMStoreFloat4x4(&constants.previousViewProjection,
                    XMMatrixTranspose(XMLoadFloat4x4(&m_constantBufferData.prevViewProjection)));
    const auto& jitter = m_rrConversionInputs.frame.jitterPixels;
    constants.jitterNdc = {2 * jitter[0] / m_renderWidth, -2 * jitter[1] / m_renderHeight};
    // Exact unjittered equality gives zero sky motion without inverse-projection roundoff.
    constants.stationaryCamera =
        memcmp(&m_jitterFreeViewProjection, &constants.previousViewProjection, sizeof(XMFLOAT4X4)) == 0 ? 1u : 0u;
    m_commandList->SetComputeRootSignature(m_rrConversionRootSignature.Get());
    m_commandList->SetPipelineState(m_rrConversionPipeline.Get());
    m_commandList->SetComputeRootDescriptorTable(0, m_pathTracingGuideTextureSrvs[0].gpu);
    m_commandList->SetComputeRootDescriptorTable(1, m_pathTracingGuideTextureUavs[PathTracingGuideRrColor].gpu);
    m_commandList->SetComputeRoot32BitConstants(2, 41, &constants, 0);
    m_commandList->Dispatch((m_renderWidth + 7) / 8, (m_renderHeight + 7) / 8, 1);
    m_rrConversionRecorded = true;
#endif
}

void RtPbrSurveyEngine::ExecuteNrdConversionPass(const RenderPass& pass)
{
    UNREFERENCED_PARAMETER(pass);
#ifdef RTPBRSURVEY_NRD_CONVERSION_DIAGNOSTICS
    const Engine::NrdRelaxGpuSceneRange range = m_nrdGeometrySnapshot.ExportGpuSceneRange(m_pathTracingGeometryToken);
    UINT gate = 0;
#ifdef RTPBRSURVEY_NRD_SDK_DIAGNOSTICS
    constexpr bool requireComposition = true;
#else
    constexpr bool requireComposition = false;
#endif
#ifdef RTPBRSURVEY_NRD_SDK_DIAGNOSTICS
    if (m_pathTracingReferenceComponent != 0)
        gate = 8;
#endif
    if (!Engine::QueryNrdRelaxSamplingReadiness(m_pathTracingSettings.samplesPerFrame,
                                                m_pathTracingSettings.pixelCenterPrimary)
             .ready)
    {
        gate = 8;
    }
    else if (!m_pathTracingSampleCommitPending || !range.valid)
    {
        gate = 9;
    }
    else if (!m_pathTracingSettings.denoiserDistanceDiagnostics)
    {
        gate = 10;
    }
    else if (!m_pathTracingProduction.Validate(m_pathTracingProductionFrameId, GetPathTracingReconstructionResources())
                  .Passed())
    {
        gate = 12;
    }
    else if (!Engine::InspectNrdReconstructionInputs(m_pathTracingProduction.Inputs(), requireComposition)
                  .MetadataReady())
    {
        gate = 13;
    }
    struct Constants
    {
        UINT width;
        UINT height;
        UINT gate;
        float rayTMax;
        std::array<float, 3> boundsMinimum;
        UINT rangeValid;
        std::array<float, 3> boundsMaximum;
        float normalBias;
    } constants = {m_renderWidth,
                   m_renderHeight,
                   gate,
                   m_shadowSettings.rayTMax,
                   range.minimum,
                   range.valid ? 1u : 0u,
                   range.maximum,
                   m_shadowSettings.normalBias};
    static_assert(sizeof(Constants) == 12 * sizeof(UINT));
    m_commandList->SetComputeRootSignature(m_nrdConversionRootSignature.Get());
    m_commandList->SetPipelineState(m_nrdConversionPipeline.Get());
    m_commandList->SetComputeRootDescriptorTable(0, m_pathTracingGuideTextureSrvs[0].gpu);
    m_commandList->SetComputeRootDescriptorTable(
        1, m_pathTracingGuideTextureUavs[PathTracingGuideNrdDiffuseCandidate].gpu);
    m_commandList->SetComputeRootDescriptorTable(2, m_frameResources[m_currentFrameIndex].cameraCB.cbv.gpu);
    m_commandList->SetComputeRoot32BitConstants(3, 12, &constants, 0);
    m_commandList->Dispatch((m_renderWidth + 7) / 8, (m_renderHeight + 7) / 8, 1);
#endif
}

void RtPbrSurveyEngine::ExecuteNrdReconstructionPass(const RenderPass& pass)
{
    UNREFERENCED_PARAMETER(pass);
#ifdef RTPBRSURVEY_NRD_RECONSTRUCTION_DIAGNOSTICS
    const float clear[] = {0, 0, 0, 0};
    for (UINT index : {PathTracingGuideNrdReconstructedSpecular, PathTracingGuideNrdReconstructedDiffuse})
    {
        Engine::RecordPathTracingUavClear(m_commandList.Get(),
                                          {m_pathTracingGuideTextures[index].Get(),
                                           m_pathTracingGuideTextureClearUavs[index],
                                           m_pathTracingGuideTextureUavs[index].gpu,
                                           clear},
                                          L"NRD Reconstruction Clear");
        const auto barrier = CD3DX12_RESOURCE_BARRIER::UAV(m_pathTracingGuideTextures[index].Get());
        m_commandList->ResourceBarrier(1, &barrier);
    }
    FrameResource& frame = m_frameResources[m_currentFrameIndex];
    const auto constants = Engine::MakeNrdReconstructionConstants(m_renderWidth, m_renderHeight);
    memcpy(frame.nrdReconstructionMapped, constants.data(), constants.size());
    m_commandList->SetComputeRootSignature(m_nrdReconstructionRootSignature.Get());
    m_commandList->SetPipelineState(m_nrdReconstructionPipeline.Get());
    m_commandList->SetComputeRootDescriptorTable(0, m_pathTracingGuideTextureSrvs[0].gpu);
    m_commandList->SetComputeRootDescriptorTable(
        1, m_pathTracingGuideTextureUavs[PathTracingGuideNrdReconstructedSpecular].gpu);
    m_commandList->SetComputeRootConstantBufferView(2, frame.nrdReconstructionConstants->GetGPUVirtualAddress());
    m_commandList->Dispatch((m_renderWidth + 7) / 8, (m_renderHeight + 7) / 8, 1);
#endif
}

void RtPbrSurveyEngine::ExecuteNrdAdmissionPass(const RenderPass& pass)
{
    UNREFERENCED_PARAMETER(pass);
#ifdef RTPBRSURVEY_NRD_RECONSTRUCTION_DIAGNOSTICS
    const UINT dimensions[] = {m_renderWidth, m_renderHeight};
    m_commandList->SetComputeRootSignature(m_nrdAdmissionRootSignature.Get());
    m_commandList->SetPipelineState(m_nrdAdmissionPipeline.Get());
    m_commandList->SetComputeRootDescriptorTable(0, m_pathTracingGuideTextureSrvs[0].gpu);
    m_commandList->SetComputeRootDescriptorTable(1, m_pathTracingGuideTextureUavs[PathTracingGuideNrdInputDiffuse].gpu);
    m_commandList->SetComputeRoot32BitConstants(2, 2, dimensions, 0);
    m_commandList->Dispatch((m_renderWidth + 7) / 8, (m_renderHeight + 7) / 8, 1);
#endif
}

void RtPbrSurveyEngine::ExecuteNrdRelaxPass(const RenderPass& pass)
{
    UNREFERENCED_PARAMETER(pass);
#ifdef RTPBRSURVEY_NRD_SDK_DIAGNOSTICS
    const float clear[] = {0, 0, 0, 0};
    for (UINT index : {PathTracingGuideNrdOutputDiffuse, PathTracingGuideNrdOutputSpecular})
    {
        Engine::RecordPathTracingUavClear(m_commandList.Get(),
                                          {m_pathTracingGuideTextures[index].Get(),
                                           m_pathTracingGuideTextureClearUavs[index],
                                           m_pathTracingGuideTextureUavs[index].gpu,
                                           clear},
                                          L"NRD RELAX Output Clear");
        const auto barrier = CD3DX12_RESOURCE_BARRIER::UAV(m_pathTracingGuideTextures[index].Get());
        m_commandList->ResourceBarrier(1, &barrier);
    }
    Engine::NrdSdkFrame frame;
    const auto& production = m_pathTracingProduction.Inputs().frame;
    frame.worldToView = production.worldToView;
    frame.viewToClip = production.viewToClip;
    frame.width = production.renderWidth;
    frame.height = production.renderHeight;
    std::array<float, 16> nativePrevious;
    memcpy(nativePrevious.data(),
           &m_constantBufferData.prevViewProjection,
           sizeof(m_constantBufferData.prevViewProjection));
    if (!m_pathTracingReconstructionHistory.ResetRequired(Engine::PathTracingReconstructionBackend::Nrd) &&
        !Engine::NrdPreviousViewProjectionMatches(
            m_nrdPreviousFrame.worldToView, m_nrdPreviousFrame.viewToClip, nativePrevious))
    {
        m_pathTracingReconstructionHistory.RequestReset(Engine::PathTracingReconstructionBackend::Nrd);
        m_nrdFrameIndex = 0;
    }
    frame.reset = m_pathTracingReconstructionHistory.ResetRequired(Engine::PathTracingReconstructionBackend::Nrd);
    frame.frameIndex = m_nrdFrameIndex;
    const auto& previous = frame.reset ? frame : m_nrdPreviousFrame;
    frame.previousWidth = previous.width;
    frame.previousHeight = previous.height;
    frame.previousWorldToView = previous.worldToView;
    frame.previousViewToClip = previous.viewToClip;
    const Engine::NrdD3D12Inputs inputs = {m_pathTracingGuideTextures[PathTracingGuideMotionVectors].Get(),
                                           m_pathTracingGuideTextures[PathTracingGuideNrdNormalRoughness].Get(),
                                           m_pathTracingGuideTextures[PathTracingGuideNrdInputViewZ].Get(),
                                           m_pathTracingGuideTextures[PathTracingGuideNrdInputDiffuse].Get(),
                                           m_pathTracingGuideTextures[PathTracingGuideNrdInputSpecular].Get(),
                                           m_pathTracingGuideTextures[PathTracingGuideNrdOutputDiffuse].Get(),
                                           m_pathTracingGuideTextures[PathTracingGuideNrdOutputSpecular].Get()};
    m_nrdLastEvaluationAttempted = true;
    m_nrdLastEvaluationRecorded = false;
    try
    {
        m_nrdLastDispatchCount = m_nrdGpu->Record(
            m_commandList.Get(), m_currentFrameIndex, frame, inputs, m_nrdFrameIndex >= m_nrdInjectFailureAfterFrames);
    }
    catch (const Engine::NrdPreparationError& error)
    {
        m_nrdFailureReason = std::string("preparation: ") + error.what();
        ++m_nrdFailureCount;
        m_nrdPreparedDispatches = error.preparedDispatches;
        m_nrdPlannedDispatches = error.plannedDispatches;
        m_nrdComposedOutputValid = false;
        m_pathTracingReconstructionHistory.RequestReset(Engine::PathTracingReconstructionBackend::Nrd);
        m_nrdLastDispatchCount = 0;
        m_nrdPreviousFrame = frame;
        OutputDebugStringA(("[NRD fallback] " + m_nrdFailureReason + "\n").c_str());
        return;
    }
    ID3D12DescriptorHeap* heaps[] = {m_heap.Get()};
    m_commandList->SetDescriptorHeaps(1, heaps);
    m_nrdPreviousFrame = frame;
    m_nrdLastEvaluationRecorded = true;
    m_pathTracingReconstructionHistory.AcknowledgeReset(Engine::PathTracingReconstructionBackend::Nrd);
    ++m_nrdFrameIndex;
#endif
}

void RtPbrSurveyEngine::ExecuteNrdCompositionPass(const RenderPass& pass)
{
    UNREFERENCED_PARAMETER(pass);
#ifdef RTPBRSURVEY_NRD_SDK_DIAGNOSTICS
    const UINT dimensions[] = {m_renderWidth, m_renderHeight, m_nrdFailureReason.empty() ? 0u : 1u};
    m_commandList->SetComputeRootSignature(m_nrdCompositionRootSignature.Get());
    m_commandList->SetPipelineState(m_nrdCompositionPipeline.Get());
    m_commandList->SetComputeRootDescriptorTable(0, m_pathTracingAccumulationSrv.gpu);
    m_commandList->SetComputeRootDescriptorTable(1, m_pathTracingGuideTextureUavs[PathTracingGuideNrdSceneColor].gpu);
    m_commandList->SetComputeRoot32BitConstants(2, 3, dimensions, 0);
    m_commandList->Dispatch((m_renderWidth + 7) / 8, (m_renderHeight + 7) / 8, 1);
    m_nrdComposedOutputValid =
        m_nrdFailureReason.empty() && m_pathTracingSampleCommitPending && m_nrdLastDispatchCount > 0;
#endif
}

Engine::SvgfDenoiserInputs RtPbrSurveyEngine::MakeSvgfDenoiserInputs() const
{
    Engine::SvgfDenoiserInputs inputs;
    inputs.currentRadiance = m_pathTracingGuideTextures[PathTracingGuideCurrentFrameRadiance].Get();
    inputs.normalRoughness = m_pathTracingGuideTextures[PathTracingGuideNormalRoughness].Get();
    inputs.viewZ = m_pathTracingGuideTextures[PathTracingGuideViewZ].Get();
    inputs.motionVectors = m_pathTracingGuideTextures[PathTracingGuideMotionVectors].Get();
    inputs.sceneColor = m_pathTracingSceneColor.Get();
    return inputs;
}

Engine::SvgfDenoiserSettings RtPbrSurveyEngine::MakeSvgfDenoiserSettings() const
{
    Engine::SvgfDenoiserSettings settings;
    settings.historyCap = static_cast<UINT>(m_pathTracingSettings.svgfHistoryCap);
    settings.iterations = static_cast<UINT>(m_pathTracingSettings.svgfIterations);
    settings.sigmaLuminance = m_pathTracingSettings.svgfSigmaLuminance;
    return settings;
}

void RtPbrSurveyEngine::RestoreDescriptorHeapAfterSvgf()
{
    // The SVGF pass binds its own descriptor heap and compute root
    // signature; restore the engine heap for subsequent passes.
    ID3D12DescriptorHeap* heaps[] = {m_heap.Get()};
    m_commandList->SetDescriptorHeaps(1, heaps);
    m_commandList->SetGraphicsRootSignature(m_rootSignature.Get());
}

void RtPbrSurveyEngine::ExecuteSvgfTemporalPass(const RenderPass& pass)
{
    UNREFERENCED_PARAMETER(pass);
    const bool reset = m_pathTracingReconstructionHistory.ResetRequired(
        Engine::PathTracingReconstructionBackend::Svgf);
    const bool recorded = m_svgfDenoiser.RecordTemporal(m_commandList.Get(),
                                                        MakeSvgfDenoiserInputs(),
                                                        m_renderWidth,
                                                        m_renderHeight,
                                                        reset,
                                                        MakeSvgfDenoiserSettings());
    RestoreDescriptorHeapAfterSvgf();
    if (recorded)
    {
        m_pathTracingReconstructionHistory.AcknowledgeReset(Engine::PathTracingReconstructionBackend::Svgf);
    }
    else
    {
        m_svgfOutputValid = false;
    }
}

void RtPbrSurveyEngine::ExecuteSvgfAtrousPass(const RenderPass& pass)
{
    UNREFERENCED_PARAMETER(pass);
    const bool recorded =
        m_svgfDenoiser.RecordAtrous(m_commandList.Get(), MakeSvgfDenoiserInputs(), MakeSvgfDenoiserSettings());
    RestoreDescriptorHeapAfterSvgf();
    m_svgfOutputValid = recorded;
    if (recorded)
    {
        ++m_svgfHistoryFrameCount;
    }
}

void RtPbrSurveyEngine::ExecuteDepthPrePass(const RenderPass& pass)
{
    Engine::RecordDepthPrePass(m_commandList.Get(), MakeSceneGeometryDrawDesc());
}

void RtPbrSurveyEngine::ExecuteGBufferPass(const RenderPass& pass)
{
    assert(pass.renderTargets.rtvs.size() == Engine::GBuffer::kCount);

    Engine::GBufferPassDesc passDesc = {};
    passDesc.renderTargets = ResolveRenderTargets(pass.renderTargets);
    passDesc.clearValues = m_gbuffer.clearValues;
    passDesc.geometryDraw = MakeSceneGeometryDrawDesc();

    FrameResource& frame = m_frameResources[m_currentFrameIndex];
    if (m_benchmarkPipelineStats)
    {
        if (!frame.gbufferStatisticsHeap)
        {
            D3D12_QUERY_HEAP_DESC desc = {};
            desc.Type = D3D12_QUERY_HEAP_TYPE_PIPELINE_STATISTICS;
            desc.Count = 1;
            ThrowIfFailed(m_graphicsDevice.Device()->CreateQueryHeap(&desc, IID_PPV_ARGS(&frame.gbufferStatisticsHeap)));
            const CD3DX12_HEAP_PROPERTIES heap(D3D12_HEAP_TYPE_READBACK);
            const auto buffer = CD3DX12_RESOURCE_DESC::Buffer(sizeof(D3D12_QUERY_DATA_PIPELINE_STATISTICS));
            ThrowIfFailed(m_graphicsDevice.Device()->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE,
                &buffer, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&frame.gbufferStatisticsReadback)));
        }
        m_commandList->BeginQuery(frame.gbufferStatisticsHeap.Get(), D3D12_QUERY_TYPE_PIPELINE_STATISTICS, 0);
    }
    Engine::RecordGBufferPass(m_commandList.Get(), passDesc);
    if (m_benchmarkPipelineStats)
    {
        m_commandList->EndQuery(frame.gbufferStatisticsHeap.Get(), D3D12_QUERY_TYPE_PIPELINE_STATISTICS, 0);
        m_commandList->ResolveQueryData(frame.gbufferStatisticsHeap.Get(), D3D12_QUERY_TYPE_PIPELINE_STATISTICS,
            0, 1, frame.gbufferStatisticsReadback.Get(), 0);
        frame.gbufferStatisticsPending = true;
    }

}

void RtPbrSurveyEngine::ExecuteHybridReflectionPass(const RenderPass& pass)
{
    UNREFERENCED_PARAMETER(pass);

    Engine::HybridReflectionPassDesc passDesc = {};
    passDesc.rootSignature = m_hybridReflectionRootSignature.Get();
    passDesc.pipelineState = m_hybridReflectionPipeline.Get();
    passDesc.reflectionRayHitUav = m_reflectionRayHitUav.gpu;
    passDesc.reflectionRayColorUav = m_reflectionRayColorUav.gpu;
    passDesc.reflectionRayMaterialUav = m_reflectionRayMaterialUav.gpu;
    passDesc.reflectionRayEmissionUav = m_reflectionRayEmissionUav.gpu;
    passDesc.depthSrv = m_depthStencilSrv.gpu;
    passDesc.normalSrv = m_gbuffer.srvHandles[Engine::GBuffer::Normal].gpu;
    passDesc.pbrParamsSrv = m_gbuffer.srvHandles[Engine::GBuffer::PBRParams].gpu;
    passDesc.scene = MakeRayQuerySceneBindings();
    passDesc.normalBias = m_shadowSettings.normalBias;
    passDesc.rayTMin = m_shadowSettings.rayTMin;
    passDesc.rayTMax = m_shadowSettings.rayTMax;
    passDesc.hitNormalSource = static_cast<UINT>(m_hybridReflectionSettings.hitNormalSource);
    passDesc.roughEnvironmentOcclusionEnabled = IsRoughEnvironmentOcclusionActive() ? 1u : 0u;
    passDesc.roughEnvironmentRadianceWeighted = m_hybridReflectionSettings.roughEnvironmentRadianceWeighted ? 1u : 0u;
    passDesc.environmentSrv = m_environmentMap.Srv().gpu;
    passDesc.albedoSrv = m_gbuffer.srvHandles[Engine::GBuffer::Albedo].gpu;
    passDesc.roughEnvironmentRgbUav = m_roughEnvironmentRgbUav.gpu;
    passDesc.roughEnvironmentIntegrateRgb = m_hybridReflectionSettings.roughEnvironmentIntegrateRgb ? 1u : 0u;
    passDesc.forceMirrorEnvironmentOcclusion = IsForcedMirrorEnvironmentOcclusionActive() ? 1u : 0u;
    passDesc.stochasticSamplingEnabled = m_hybridReflectionSettings.stochasticSamplingEnabled ? 1u : 0u;
    passDesc.samplingFrameIndex = m_reflectionSamplingFrameIndex;
    if (m_hybridReflectionSettings.materialGateEnabled)
    {
        passDesc.maxRoughness = m_hybridReflectionSettings.maxRoughness;
        passDesc.minMetallic = m_hybridReflectionSettings.minMetallic;
    }
    else
    {
        passDesc.maxRoughness = 1.0f;
        passDesc.minMetallic = 0.0f;
    }
    passDesc.width = m_renderWidth;
    passDesc.height = m_renderHeight;

    Engine::RecordHybridReflectionPass(m_commandList.Get(), passDesc);
    m_reflectionSamplingCommitPending = true;
}

void RtPbrSurveyEngine::ExecuteRayQueryShadowPass(const RenderPass& pass)
{
    UNREFERENCED_PARAMETER(pass);

    Engine::RayQueryShadowPassDesc passDesc = {};
    passDesc.rootSignature = m_rayQueryShadowRootSignature.Get();
    passDesc.pipelineState = m_rayQueryShadowPipeline.Get();
    passDesc.shadowMaskUav = m_stageAllocator.GpuHandle(m_shadowMaskRange.Start + 1);
    passDesc.tlasSrv = m_accelerationStructures.tlasSrv.Gpu();
    passDesc.depthSrv = m_depthStencilSrv.gpu;
    passDesc.normalSrv = m_gbuffer.srvHandles[Engine::GBuffer::Normal].gpu;
    passDesc.cameraCbv = m_frameResources[m_currentFrameIndex].cameraCB.cbv.gpu;
    passDesc.lightDirection =
        RtPbrSurvey::ShadowLightDirection(m_lightingParams.lights, m_lightingParams.primaryShadowLightId);
    passDesc.normalBias = m_shadowSettings.normalBias;
    passDesc.rayTMin = m_shadowSettings.rayTMin;
    passDesc.rayTMax = m_shadowSettings.rayTMax;
    passDesc.enabled = m_shadowSettings.enabled && m_lightingParams.directLightEnabled &&
        RtPbrSurvey::FindShadowLight(m_lightingParams.lights, m_lightingParams.primaryShadowLightId) ?
        1 : 0;
    passDesc.softShadowEnabled = m_shadowSettings.softShadowEnabled ? 1 : 0;
    passDesc.sampleCount = static_cast<uint32_t>(m_shadowSettings.sampleCount);
    passDesc.lightAngularRadius = m_shadowSettings.lightAngularRadius;
    passDesc.jitterStrength = m_shadowSettings.jitterStrength;
    passDesc.width = m_renderWidth;
    passDesc.height = m_renderHeight;

    Engine::RecordRayQueryShadowPass(m_commandList.Get(), passDesc);
}

void RtPbrSurveyEngine::ExecuteDiffuseEnvironmentVisibilityPass(const RenderPass& pass)
{
    UNREFERENCED_PARAMETER(pass);
    Engine::DiffuseEnvironmentVisibilityPassDesc desc = {};
    desc.maskUav = m_stageAllocator.GpuHandle(m_diffuseEnvironmentVisibilityRange.Start + 1);
    desc.tlasSrv = m_accelerationStructures.tlasSrv.Gpu();
    desc.depthSrv = m_depthStencilSrv.gpu;
    desc.normalSrv = m_gbuffer.srvHandles[Engine::GBuffer::Normal].gpu;
    desc.cameraCbv = m_frameResources[m_currentFrameIndex].cameraCB.cbv.gpu;
    desc.width = m_renderWidth;
    desc.height = m_renderHeight;
    desc.constants.sampleCount = m_diffuseEnvironmentVisibilitySettings.sampleCount;
    desc.constants.normalBias = m_diffuseEnvironmentVisibilitySettings.normalBias;
    desc.constants.rayTMin = m_diffuseEnvironmentVisibilitySettings.rayTMin;
    desc.constants.traceDistance = m_diffuseEnvironmentVisibilitySettings.traceDistance;
    desc.constants.supported = std::strncmp(GetDiffuseEnvironmentVisibilityStatus(), "Ready", 5) == 0 ? 1 : 0;
    desc.constants.sampleRotationEnabled = m_diffuseEnvironmentVisibilitySettings.sampleRotationEnabled ? 1 : 0;
    m_diffuseEnvironmentVisibilityPass.Record(m_commandList.Get(), desc);
    m_gpuWorkMeter.SetCheckPoint(m_commandList.Get(), "Diffuse Environment Visibility");
}

void RtPbrSurveyEngine::ExecuteSpecularDebugRayQueryPass(const RenderPass& pass)
{
    UNREFERENCED_PARAMETER(pass);

    if (!m_pixelPickResult.valid || !m_accelerationStructures.tlasSrv.IsValid() ||
        m_specularDebugRayQueryResult == nullptr || m_specularDebugRayQueryReadback == nullptr)
    {
        m_specularDebugRayQueryRequested = false;
        return;
    }

    const XMVECTOR origin = XMLoadFloat3(&m_pixelPickResult.worldPos);
    const XMVECTOR normal = XMVector3Normalize(XMLoadFloat3(&m_pixelPickResult.normal));
    const XMVECTOR biasedOrigin = XMVectorAdd(origin, XMVectorScale(normal, m_shadowSettings.normalBias));
    const XMVECTOR direction = XMVector3Normalize(XMLoadFloat3(&m_pixelPickResult.reflectionDir));

    Engine::SpecularDebugRayQueryPassDesc passDesc = {};
    passDesc.rootSignature = m_specularDebugRayQueryRootSignature.Get();
    passDesc.pipelineState = m_specularDebugRayQueryPipeline.Get();
    passDesc.resultUav = m_specularDebugRayQueryResult->GetGPUVirtualAddress();
    passDesc.tlasSrv = m_accelerationStructures.tlasSrv.Gpu();
    XMStoreFloat3(&passDesc.constants.rayOrigin, biasedOrigin);
    XMStoreFloat3(&passDesc.constants.rayDirection, direction);
    passDesc.constants.rayTMin = m_shadowSettings.rayTMin;
    passDesc.constants.rayTMax = m_shadowSettings.rayTMax;

    D3D12_RESOURCE_BARRIER toUav = CD3DX12_RESOURCE_BARRIER::Transition(m_specularDebugRayQueryResult.Get(),
                                                                        D3D12_RESOURCE_STATE_COMMON,
                                                                        D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    m_commandList->ResourceBarrier(1, &toUav);
    Engine::RecordSpecularDebugRayQueryPass(m_commandList.Get(), passDesc);
    D3D12_RESOURCE_BARRIER uavBarrier = CD3DX12_RESOURCE_BARRIER::UAV(m_specularDebugRayQueryResult.Get());
    m_commandList->ResourceBarrier(1, &uavBarrier);
    D3D12_RESOURCE_BARRIER toCopySource =
        CD3DX12_RESOURCE_BARRIER::Transition(m_specularDebugRayQueryResult.Get(),
                                             D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                                             D3D12_RESOURCE_STATE_COPY_SOURCE);
    m_commandList->ResourceBarrier(1, &toCopySource);
    m_commandList->CopyResource(m_specularDebugRayQueryReadback.Get(), m_specularDebugRayQueryResult.Get());
    D3D12_RESOURCE_BARRIER toCommon = CD3DX12_RESOURCE_BARRIER::Transition(m_specularDebugRayQueryResult.Get(),
                                                                          D3D12_RESOURCE_STATE_COPY_SOURCE,
                                                                          D3D12_RESOURCE_STATE_COMMON);
    m_commandList->ResourceBarrier(1, &toCommon);

    m_specularDebugRayQueryPending = true;
    m_specularDebugRayQueryRequested = false;
}

void RtPbrSurveyEngine::ExecuteRayQueryTlasDebugPass(const RenderPass& pass)
{
    UNREFERENCED_PARAMETER(pass);

    Engine::RayQueryTlasDebugPassDesc passDesc = {};
    passDesc.rootSignature = m_rayQueryTlasDebugRootSignature.Get();
    passDesc.pipelineState = m_rayQueryTlasDebugPipeline.Get();
    passDesc.tlasDebugUav = m_stageAllocator.GpuHandle(m_shadowMaskRange.Start + 1);
    passDesc.tlasSrv = m_accelerationStructures.tlasSrv.Gpu();
    passDesc.depthSrv = m_depthStencilSrv.gpu;
    passDesc.normalSrv = m_gbuffer.srvHandles[Engine::GBuffer::Normal].gpu;
    passDesc.cameraCbv = m_frameResources[m_currentFrameIndex].cameraCB.cbv.gpu;
    passDesc.lightDirection =
        RtPbrSurvey::ShadowLightDirection(m_lightingParams.lights, m_lightingParams.primaryShadowLightId);
    passDesc.width = m_renderWidth;
    passDesc.height = m_renderHeight;

    Engine::RecordRayQueryTlasDebugPass(m_commandList.Get(), passDesc);
}

void RtPbrSurveyEngine::ExecuteForwardPass(const RenderPass& pass)
{
    Engine::ForwardPassDesc passDesc = {};
    passDesc.renderTargets = ResolveRenderTargets(pass.renderTargets);
    passDesc.geometryDraw = MakeSceneGeometryDrawDesc();

    Engine::RecordForwardPass(m_commandList.Get(), passDesc);
}

void RtPbrSurveyEngine::ExecuteLightingPass(const RenderPass& pass)
{
    Engine::RecordLightingPass(m_commandList.Get());
}

void RtPbrSurveyEngine::ExecuteReflectionEvaluatePass(const RenderPass& pass)
{
    Engine::RecordReflectionEvaluatePass(m_commandList.Get());
}

void RtPbrSurveyEngine::ExecuteRayReconstructionRoughnessPass(const RenderPass& pass)
{
    UNREFERENCED_PARAMETER(pass);

    Engine::RecordRayReconstructionRoughnessPass(m_commandList.Get());
    m_gpuWorkMeter.SetCheckPoint(m_commandList.Get(), "Ray Reconstruction Roughness Pass");
}

void RtPbrSurveyEngine::ExecuteRayReconstructionSpecularAlbedoPass(const RenderPass& pass)
{
    UNREFERENCED_PARAMETER(pass);

    Engine::RecordRayReconstructionSpecularAlbedoPass(m_commandList.Get());
    m_gpuWorkMeter.SetCheckPoint(m_commandList.Get(), "Ray Reconstruction Specular Albedo Pass");
}

void RtPbrSurveyEngine::ExecuteRayReconstructionSpecularHitDistancePass(const RenderPass& pass)
{
    UNREFERENCED_PARAMETER(pass);

    Engine::RecordRayReconstructionSpecularHitDistancePass(m_commandList.Get());
    m_gpuWorkMeter.SetCheckPoint(m_commandList.Get(), "Ray Reconstruction Specular Hit Distance Pass");
}

void RtPbrSurveyEngine::ExecuteTemporalReflectionPass(const RenderPass& pass)
{
    Engine::RecordTemporalReflectionPass(m_commandList.Get());
    m_reflectionHistoryCommitPending = true;
}

void RtPbrSurveyEngine::ExecuteDlssRayReconstructionPass(const RenderPass& pass)
{
    UNREFERENCED_PARAMETER(pass);

    const UINT writeIndex = m_reflectionHistoryState.readIndex ^ 1u;
    Engine::RayReconstructionEvaluateInputs inputs = {};
    inputs.commandList = m_commandList.Get();
    inputs.scalingInputColor = m_reflectionEvaluatedRadiance.Get();
    inputs.reflectionEvaluatedRadiance = m_reflectionEvaluatedRadiance.Get();
    inputs.reflectionResolvedRadiance = m_reflectionResolvedRadiance[writeIndex].Get();
    inputs.depth = m_depthStencil.Get();
    inputs.motionVectors = m_gbuffer.resources[Engine::GBuffer::MotionVector].Get();
    inputs.normal = m_gbuffer.resources[Engine::GBuffer::Normal].Get();
    inputs.roughness = m_reflectionRoughness.Get();
    inputs.albedo = m_gbuffer.resources[Engine::GBuffer::Albedo].Get();
    inputs.specularAlbedo = m_reflectionSpecularAlbedo.Get();
    inputs.specularHitDistance = m_reflectionSpecularHitDistance.Get();
    inputs.qualityMode = m_temporalUpscalerSettings.qualityMode;
    inputs.preset = m_temporalUpscalerSettings.preset;
    inputs.renderWidth = m_renderWidth;
    inputs.renderHeight = m_renderHeight;
    inputs.historyReset = !m_reflectionHistoryState.valid;
    inputs.historyValid = m_reflectionHistoryState.valid;
    inputs.enableNativeEvaluation = m_rayReconstructionSettings.experimentalNativeEvaluationEnabled;
    inputs.frameConstants = MakeRayReconstructionFrameConstants();

    const Engine::RayReconstructionEvaluateResult result =
        Engine::EvaluateStreamlineRayReconstruction(inputs);

    // Streamline may change descriptor heaps, root signatures, and pipeline state.
    ID3D12DescriptorHeap* heaps[] = {m_heap.Get()};
    m_commandList->SetDescriptorHeaps(_countof(heaps), heaps);
    m_commandList->SetGraphicsRootSignature(m_rootSignature.Get());
    m_commandList->SetPipelineState(GetPipelineState(PipelineId(Pipe::Forward)));

    if (!result.outputAvailable)
    {
        const CD3DX12_RESOURCE_BARRIER toCopySource = CD3DX12_RESOURCE_BARRIER::Transition(
            m_reflectionEvaluatedRadiance.Get(),
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_COPY_SOURCE);
        m_commandList->ResourceBarrier(1, &toCopySource);
        m_commandList->CopyResource(m_reflectionResolvedRadiance[writeIndex].Get(), m_reflectionEvaluatedRadiance.Get());
        const CD3DX12_RESOURCE_BARRIER restoreShaderResource = CD3DX12_RESOURCE_BARRIER::Transition(
            m_reflectionEvaluatedRadiance.Get(),
            D3D12_RESOURCE_STATE_COPY_SOURCE,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        m_commandList->ResourceBarrier(1, &restoreShaderResource);
    }
    m_gpuWorkMeter.SetCheckPoint(m_commandList.Get(), "DLSS Ray Reconstruction Pass");
}

void RtPbrSurveyEngine::ExecuteEdgeAwareSpatialReflectionPass(const RenderPass& pass)
{
    UNREFERENCED_PARAMETER(pass);
    Engine::RecordEdgeAwareSpatialReflectionPass(m_commandList.Get());
    m_gpuWorkMeter.SetCheckPoint(m_commandList.Get(), "Edge-Aware Spatial Reflection Pass");
}

void RtPbrSurveyEngine::ExecuteLightingDebugGradientPass(const RenderPass& pass)
{
    Engine::RecordLightingDebugGradientPass(m_commandList.Get());
}

void RtPbrSurveyEngine::ExecuteTemporalUpscalerPass(const RenderPass& pass)
{
    UNREFERENCED_PARAMETER(pass);

    assert(m_lightPassRenderTarget != nullptr);
    assert(m_temporalUpscalerSceneColor != nullptr);

    Engine::StreamlineEvaluateInputs inputs = {};
    inputs.commandList = m_commandList.Get();
    inputs.inputSceneColor = m_lightPassRenderTarget.Get();
    inputs.depth = m_depthStencil.Get();
    inputs.motionVectors = m_gbuffer.resources[Engine::GBuffer::MotionVector].Get();
    inputs.outputSceneColor = m_temporalUpscalerSceneColor.Get();
    inputs.settings = m_temporalUpscalerSettings;
    inputs.renderWidth = m_renderWidth;
    inputs.renderHeight = m_renderHeight;
    inputs.outputWidth = ResolvedSceneViewport().width;
    inputs.outputHeight = ResolvedSceneViewport().height;
    inputs.historyReset = m_temporalUpscalerHistoryReset;
    inputs.frameConstants = MakeStreamlineFrameConstants();

    const Engine::StreamlineEvaluateResult result = Engine::EvaluateStreamline(inputs);
    m_temporalUpscalerLastEvaluateResult = result;

    // DLSS Programming Guide Section 7.0:
    // "Host is responsible for restoring state on the command list used."
    // Streamline may have modified descriptor heaps, root signature, or pipeline state.
    ID3D12DescriptorHeap* heaps[] = {m_heap.Get()};
    m_commandList->SetDescriptorHeaps(_countof(heaps), heaps);
    m_commandList->SetGraphicsRootSignature(m_rootSignature.Get());
    m_commandList->SetPipelineState(GetPipelineState(PipelineId(Pipe::Forward)));

    // Streamline manages resource states internally. After evaluation the output
    // should be in the tagged state (COPY_DEST). Sync our tracked state so the
    // render graph issues correct barriers for subsequent passes.
    m_resourceRegistry.SetState(kTemporalUpscalerSceneColorResourceName, D3D12_RESOURCE_STATE_COPY_DEST);

    m_temporalUpscalerOutputAvailable = result.outputAvailable;
    if (result.outputAvailable)
    {
        m_temporalUpscalerHistoryReset = false;
        return;
    }

}

void RtPbrSurveyEngine::ExecuteDebugTexturePreviewPass(const RenderPass& pass)
{
    if (!pass.reads.empty())
    {
        const std::string_view source = pass.reads.front().name;
        if ((!m_ptGuidesCurrent && IsPtGuide(source)) ||
            (!m_ptNrdOnlyGuidesCurrent && IsPtNrdOnlyGuide(source)))
        {
            static constexpr float unavailable[4] = {};
            for (RtvKey rtv : pass.renderTargets.rtvs)
            {
                m_commandList->ClearRenderTargetView(
                    m_renderGraphRuntime.Bindings().ResolveRtv(rtv), unavailable, 0, nullptr);
            }
            return;
        }
    }
    ID3D12Resource* output = !pass.writes.empty()
        ? m_renderGraphRuntime.Resources().Resolve(pass.writes.front().name)
        : nullptr;
    if (output == nullptr)
    {
        return;
    }
    const D3D12_RESOURCE_DESC outputDesc = output->GetDesc();
    const CD3DX12_VIEWPORT viewport(0.0f,
                                   0.0f,
                                   static_cast<float>(outputDesc.Width),
                                   static_cast<float>(outputDesc.Height));
    const CD3DX12_RECT scissorRect(0,
                                  0,
                                  static_cast<LONG>(outputDesc.Width),
                                  static_cast<LONG>(outputDesc.Height));
    m_commandList->RSSetViewports(1, &viewport);
    m_commandList->RSSetScissorRects(1, &scissorRect);
    Engine::RecordDebugTexturePreviewPass(m_commandList.Get());
}

void RtPbrSurveyEngine::ExecuteToneMapPass(const RenderPass& pass)
{
    const Engine::SceneViewport output = ResolvedSceneViewport();
    const CD3DX12_VIEWPORT viewport(static_cast<float>(output.x), static_cast<float>(output.y),
                                   static_cast<float>(output.width), static_cast<float>(output.height));
    const CD3DX12_RECT scissor(static_cast<LONG>(output.x), static_cast<LONG>(output.y),
                              static_cast<LONG>(output.x + output.width), static_cast<LONG>(output.y + output.height));
    m_commandList->RSSetViewports(1, &viewport);
    m_commandList->RSSetScissorRects(1, &scissor);
    Engine::RecordToneMapPass(m_commandList.Get());
}

void RtPbrSurveyEngine::ExecuteDebugDumpPass(const RenderPass& pass)
{
    if (!m_lightingPassDebugGradientEnabled)
    {
        return;
    }

    RecordDebugDumpPass();
}

void RtPbrSurveyEngine::ExecuteReflectionHdrDiagnosticPass(const RenderPass& pass)
{
    UNREFERENCED_PARAMETER(pass);
    RecordReflectionHdrDiagnosticPass();
}

void RtPbrSurveyEngine::ExecutePixelPickPass(const RenderPass& pass)
{
    if (!m_pixelPickRequested)
    {
        return;
    }

    RecordPixelPickPass();
}

void RtPbrSurveyEngine::ExecuteGBufferDebugPass(const RenderPass& pass)
{
    Engine::RecordGBufferDebugPass(m_commandList.Get());
}

void RtPbrSurveyEngine::ExecuteReflectionRayHitDebugPass(const RenderPass& pass)
{
    UNREFERENCED_PARAMETER(pass);

    Engine::RecordReflectionRayHitDebugPass(m_commandList.Get());
}

void RtPbrSurveyEngine::ExecuteShadowMaskDebugPass(const RenderPass& pass)
{
    UNREFERENCED_PARAMETER(pass);

    Engine::RecordShadowMaskDebugPass(m_commandList.Get());
}

void RtPbrSurveyEngine::ExecuteDebugLinePass(const RenderPass& pass)
{
    UpdateDebugLines();
    static size_t lastDepthTestedVertexCount = static_cast<size_t>(-1);
    static size_t lastOverlayVertexCount = static_cast<size_t>(-1);
    if (m_debugLineVertices.depthTested.size() != lastDepthTestedVertexCount ||
        m_debugLineVertices.overlay.size() != lastOverlayVertexCount)
    {
        char message[192] = {};
        std::snprintf(
            message,
            sizeof(message),
            "[RtPbrSurvey DebugLine] Execute pass: engine=%p registry=%p depthVertices=%zu overlayVertices=%zu\n",
            static_cast<void*>(this),
            static_cast<void*>(&m_debugLineRegistry),
            m_debugLineVertices.depthTested.size(),
            m_debugLineVertices.overlay.size());
        OutputDebugStringA(message);
        lastDepthTestedVertexCount = m_debugLineVertices.depthTested.size();
        lastOverlayVertexCount = m_debugLineVertices.overlay.size();
    }
    if (m_debugLineVertices.depthTested.empty() && m_debugLineVertices.overlay.empty())
    {
        return;
    }

    m_debugLinePass.UpdateLines(m_debugLineVertices.depthTested, m_debugLineVertices.overlay, m_currentFrameIndex);
    const bool presentation =
        std::wstring_view(pass.name) == L"DebugLinePresentationPass";
    m_debugLinePass.RecordDraw(m_commandList.Get(),
                               m_frameResources[m_currentFrameIndex].cameraCB.buffer->GetGPUVirtualAddress(),
                               presentation, presentation && IsHdr10OutputActive() ? m_toneMapPass.settings.paperWhiteNits / 10000.0f : 0.0f);
    m_commandList->SetGraphicsRootSignature(m_rootSignature.Get());
}

void RtPbrSurveyEngine::ExecuteParticlePass(const RenderPass& pass)
{
    UNREFERENCED_PARAMETER(pass);

    if (!m_particlePass.HasBuffers())
    {
        return;
    }
    // Reuse the frame's uploaded camera constants (already transposed for
    // HLSL, including temporal jitter) and derive the billboard axes from
    // the view matrix columns.
    DirectX::XMFLOAT4X4 view;
    DirectX::XMStoreFloat4x4(&view, Engine::CreateCameraViewMatrix(m_scene.camera));
    Engine::ParticleDrawDesc drawDesc;
    drawDesc.viewProjection = m_constantBufferData.viewProjection;
    drawDesc.cameraRight = {view.m[0][0], view.m[1][0], view.m[2][0]};
    drawDesc.cameraUp = {view.m[0][1], view.m[1][1], view.m[2][1]};
    drawDesc.cameraPosition = m_constantBufferData.cameraPosition;
    drawDesc.blendMode = m_particleSettings.blendMode;
    drawDesc.arrows = m_particleArrows;
    drawDesc.cells = m_particleCells;
    drawDesc.depthTest = !m_particleArrows || m_particleArrowDepthTest;
    drawDesc.arrowWidth = m_particleArrowWidth;
    drawDesc.arrowLengthScale = m_particleArrowLengthScale;
    drawDesc.arrowMaxLength = m_particleArrowMaxLength;
    const auto viewport = ResolvedSceneViewport();
    drawDesc.viewportSize = {static_cast<float>(viewport.width), static_cast<float>(viewport.height)};
    if (m_particleGpuProducer
#ifdef RTPBRSURVEY_WATER_SURFACE
        && !m_fluidStepProducer
#endif
        )
    {
        m_particlePass.PrepareForExternalWrite(m_commandList.Get());
        m_particleGpuProducer(*m_commandList.Get(), *m_particlePass.ParticleBuffer(), *m_particlePass.ArgsBuffer(),
                              m_particlePass.Capacity());
    }
#ifdef RTPBRSURVEY_WATER_SURFACE
    if (m_waterSurfaceEnabled && m_fluidSnapshotValid && m_renderingPath == RenderingPath::Deferred)
    {
        if (!m_waterSurface.Matches(m_depthStencil.Get(), m_lightPassRenderTarget.Get()))
        {
            WaitForGpu();
            m_waterSurface.Resize(m_depthStencil.Get(), m_lightPassRenderTarget.Get());
        }
        m_particlePass.PrepareForIndirectDraw(m_commandList.Get());
        m_waterSurface.Record(m_commandList.Get(), drawDesc, m_constantBufferData.invViewProjection,
            m_particlePass, [this](const char* name) { m_gpuWorkMeter.SetCheckPoint(m_commandList.Get(), name); });
    }
    else
#endif
    {
        m_particlePass.RecordDraw(m_commandList.Get(), drawDesc);
    }
    ID3D12DescriptorHeap* heaps[] = {m_heap.Get()};
    m_commandList->SetDescriptorHeaps(_countof(heaps), heaps);
    m_commandList->SetGraphicsRootSignature(m_rootSignature.Get());
}

#ifdef RTPBRSURVEY_WATER_SURFACE
void RtPbrSurveyEngine::ExecuteFluidSimulationPass(const RenderPass& pass)
{
    UNREFERENCED_PARAMETER(pass);
    if (!m_fluidStepProducer)
        return;
    if (m_fluidStepProducer(*m_commandList.Get()))
    {
        m_fluidSnapshotValid = false;
        m_fluidDebugValid.fill(false);
        m_waterDensityDebugValid = false;
        m_waterMeshDirty = true;
    }
    const bool needSnapshot = m_waterSurfaceEnabled || m_waterPathTracingEnabled ||
        (m_waterDensityDebug.enabled && m_waterDensityDebug.showNodes && SupportsFluidDebugPresentation());
    if (needSnapshot && !m_fluidSnapshotValid && m_particleGpuProducer && m_particlePass.HasBuffers())
    {
        m_particlePass.PrepareForExternalWrite(m_commandList.Get());
        m_particleGpuProducer(*m_commandList.Get(), *m_particlePass.ParticleBuffer(), *m_particlePass.ArgsBuffer(),
                              m_particlePass.Capacity());
        m_particlePass.PrepareForIndirectDraw(m_commandList.Get());
        m_fluidSnapshotValid = true;
    }
}

void RtPbrSurveyEngine::ExecuteFluidDebugPresentationPass(const RenderPass& pass)
{
    UNREFERENCED_PARAMETER(pass);
    const auto viewport = ResolvedSceneViewport();
    DirectX::XMFLOAT4X4 view;
    DirectX::XMStoreFloat4x4(&view, Engine::CreateCameraViewMatrix(m_scene.camera));
    auto cameraDraw = [&](Engine::ParticleDrawDesc draw)
    {
        draw.viewProjection = m_constantBufferData.viewProjection;
        draw.cameraRight = {view.m[0][0], view.m[1][0], view.m[2][0]};
        draw.cameraUp = {view.m[0][1], view.m[1][1], view.m[2][1]};
        draw.cameraPosition = m_constantBufferData.cameraPosition;
        draw.viewportSize = {static_cast<float>(viewport.width), static_cast<float>(viewport.height)};
        draw.presentation = true;
        draw.depthTest = m_fluidDebugDepthTest;
        draw.hdrWhiteScale = IsHdr10OutputActive() ? m_toneMapPass.settings.paperWhiteNits / 10000.0f : 0.0f;
        return draw;
    };
    const auto defaultDraw = cameraDraw({});
    auto checkpoint = [this](const char* name) { m_gpuWorkMeter.SetCheckPoint(m_commandList.Get(), name); };
    static constexpr const char* exportNames[] = {"Fluid particle export", "Fluid grid velocity export",
        "Fluid pressure export", "Fluid divergence export", "Fluid liquid cell export", "Fluid particle velocity export"};
    static constexpr const char* drawNames[] = {"Fluid particle draw", "Fluid grid velocity draw",
        "Fluid pressure draw", "Fluid divergence draw", "Fluid liquid cell draw", "Fluid particle velocity draw"};
    // Draw filled cells first, then scalar and particle glyphs, then vectors for readability.
    static constexpr UINT order[] = {4, 2, 3, 0, 1, 5};
    for (UINT field : order)
    {
        const auto& settings = m_fluidDebugGlyphs[field];
        if (!settings.enabled || settings.capacity == 0 || !m_fluidDebugProducer)
            continue;
        auto& glyph = m_fluidDebugPasses[field];
        if (!glyph.HasBuffers())
        {
            const auto vs = LoadShaderBytecode(L"shaders_Particle_VSMain.cso");
            const auto ps = LoadShaderBytecode(L"shaders_Particle_PSMain.cso");
            glyph.Create(m_graphicsDevice.Device(), {vs.data, vs.size}, {ps.data, ps.size}, m_backBufferFormat);
            glyph.CreateBuffers(m_graphicsDevice.Device(), settings.capacity);
        }
        if (!m_fluidDebugValid[field] || m_fluidDebugVersions[field] != settings.dataVersion)
        {
            glyph.PrepareForExternalWrite(m_commandList.Get());
            m_fluidDebugProducer(field, *m_commandList.Get(), *glyph.ParticleBuffer(), *glyph.ArgsBuffer(), glyph.Capacity());
            m_fluidDebugValid[field] = true;
            m_fluidDebugVersions[field] = settings.dataVersion;
            checkpoint(exportNames[field]);
        }
        glyph.RecordDraw(m_commandList.Get(), cameraDraw(settings.draw));
        checkpoint(drawNames[field]);
    }
    if (m_waterDensityDebug.enabled && m_waterDensityDebug.showNodes && m_fluidSnapshotValid)
    {
        if (!m_waterDensityPass.HasBuffers())
            m_waterDensityPass.CreateBuffers(m_graphicsDevice.Device(), m_waterMesh.DensityNodeCount());
        if (m_waterMeshDirty || !m_waterMesh.DensityReady())
        {
            m_waterMesh.RecordDensity(m_commandList.Get(), m_particlePass.ParticleBuffer(), checkpoint);
            m_waterMeshDirty = false;
            m_waterDensityDebugValid = false;
        }
        if (!m_waterDensityDebugValid || m_waterDensityCache != m_waterDensityDebug)
        {
            m_waterDensityPass.PrepareForExternalWrite(m_commandList.Get());
            m_waterMesh.RecordDebugNodes(m_commandList.Get(), m_waterDensityPass.ParticleBuffer(),
                m_waterDensityPass.ArgsBuffer(), m_waterDensityPass.Capacity(), m_waterDensityDebug);
            m_waterDensityDebugValid = true;
            m_waterDensityCache = m_waterDensityDebug;
            checkpoint("Water density debug export");
        }
        m_waterDensityPass.RecordDraw(m_commandList.Get(), defaultDraw);
        checkpoint("Water density debug markers");
    }
    if (m_proceduralGridSettings.enabled)
    {
        m_proceduralGridPass.RecordDraw(m_commandList.Get(), defaultDraw.viewProjection,
            viewport.width, viewport.height, m_proceduralGridSettings, true, m_fluidDebugDepthTest, defaultDraw.hdrWhiteScale);
        checkpoint("Fluid PIC grid draw");
    }
    if (m_waterDensityGrid.enabled)
    {
        m_proceduralGridPass.RecordDraw(m_commandList.Get(), defaultDraw.viewProjection,
            viewport.width, viewport.height, m_waterDensityGrid, true, m_fluidDebugDepthTest, defaultDraw.hdrWhiteScale);
        checkpoint("Water density debug grid");
    }
    ID3D12DescriptorHeap* heaps[] = {m_heap.Get()};
    m_commandList->SetDescriptorHeaps(_countof(heaps), heaps);
    m_commandList->SetGraphicsRootSignature(m_rootSignature.Get());
}
#endif

void RtPbrSurveyEngine::ExecuteProceduralGridPass(const RenderPass& pass)
{
    UNREFERENCED_PARAMETER(pass);

    const Engine::SceneViewport viewport = ResolvedSceneViewport();
    m_proceduralGridPass.RecordDraw(
        m_commandList.Get(), m_constantBufferData.viewProjection, viewport.width, viewport.height,
        m_proceduralGridSettings);
    m_commandList->SetGraphicsRootSignature(m_rootSignature.Get());
}

void RtPbrSurveyEngine::ExecuteImGuiPass(const RenderPass& pass)
{
    RecordImGuiPass();
}

void RtPbrSurveyEngine::ExecuteScreenshotPass(const RenderPass& pass)
{
    UNREFERENCED_PARAMETER(pass);

    const RtPbrSurvey::ScreenshotRequest* next = m_screenshotRequestQueue.PeekNextCapture();
    if (!next)
        return;
    const bool mp4 = next->outputFormat == RtPbrSurvey::ScreenshotOutputFormat::Mp4;
    if (!mp4 && std::any_of(m_screenshotCaptures.begin(),
                            m_screenshotCaptures.end(),
                            [](const PendingScreenshotCapture& capture) { return capture.active; }))
    {
        return;
    }

    const auto slot = std::find_if(m_screenshotCaptures.begin(),
                                   m_screenshotCaptures.end(),
                                   [](const PendingScreenshotCapture& capture) { return !capture.active; });
    if (slot == m_screenshotCaptures.end())
        return;
    PendingScreenshotCapture& capture = *slot;
    if (!mp4)
        capture.readback.Reset();
    if (!m_screenshotRequestQueue.BeginNextCapture(capture.request))
    {
        return;
    }

    try
    {
        // Allocate asynchronous request ownership before recording any GPU commands.
        if (mp4)
            capture.detached = m_screenshotRequestQueue.DetachPending();
        ID3D12Resource* source = nullptr;
        bool hdr10 = false;
        float paperWhiteNits = 300.0f;
        bool normalizeAccumulation = false;
        std::string diagnosticSource;
        D3D12_RESOURCE_STATES diagnosticRestoreState = D3D12_RESOURCE_STATE_COMMON;
        if (capture.request.path.extension() == L".ptbuf")
        {
            if (capture.request.source != RtPbrSurvey::ScreenshotCaptureSource::FinalOutput ||
                capture.request.outputFormat != RtPbrSurvey::ScreenshotOutputFormat::Png ||
                capture.request.region.has_value())
            {
                throw std::invalid_argument("Native buffer capture requires the default request contract and a full-frame capture.");
            }
            if (m_renderingPath == RenderingPath::PathTracing &&
                capture.request.debugResourceName == kPathTracingAccumulationResourceName)
            {
                source = m_pathTracingAccumulation.Get();
                diagnosticSource = kPathTracingAccumulationResourceName;
            }
            else if (m_renderingPath == RenderingPath::PathTracing &&
                capture.request.debugResourceName == kPathTracingSceneColorResourceName)
            {
                source = m_pathTracingSceneColor.Get();
                diagnosticSource = kPathTracingSceneColorResourceName;
            }
            for (UINT index = 0; index < PathTracingGuideTextureCount; ++index)
            {
                if (m_renderingPath == RenderingPath::PathTracing &&
                    capture.request.debugResourceName == kPathTracingGuideTextureResourceNames[index])
                {
                    if ((!m_ptGuidesCurrent && IsPtGuide(capture.request.debugResourceName)) ||
                        (!m_ptNrdOnlyGuidesCurrent && IsPtNrdOnlyGuide(capture.request.debugResourceName)))
                        throw std::runtime_error("Requested PT guide was not written. Resume path tracing to capture it.");
                    source = m_pathTracingGuideTextures[index].Get();
                    diagnosticSource = kPathTracingGuideTextureResourceNames[index];
                    break;
                }
            }
            if (m_renderingPath == RenderingPath::Deferred)
            {
                if (capture.request.debugResourceName == kReflectionRayEmissionResourceName &&
                    m_debugViewSettings.renderViewMode == RenderViewMode::LightPass && IsRoughEnvironmentOcclusionActive())
                {
                    source = m_reflectionRayEmission.Get();
                    diagnosticSource = kReflectionRayEmissionResourceName;
                }
                for (const Engine::GBuffer::Target target : {Engine::GBuffer::Albedo, Engine::GBuffer::Normal,
                                                            Engine::GBuffer::PBRParams, Engine::GBuffer::Emissive})
                {
                    if (capture.request.debugResourceName == kGBufferResourceNames[target])
                    {
                        source = m_gbuffer.resources[target].Get();
                        diagnosticSource = kGBufferResourceNames[target];
                        break;
                    }
                }
            }
            if (source == nullptr)
            {
                throw std::invalid_argument("Native buffer capture requires an active PT accumulation/scene color/guide, supported Deferred GBuffer resource, or active rough IBL diagnostic in Lit view.");
            }
            diagnosticRestoreState = GetResourceState(diagnosticSource);
            TransitionResource({diagnosticSource, D3D12_RESOURCE_STATE_COPY_SOURCE});
        }
        else if (capture.request.path.extension() == L".pfm")
        {
            if (capture.request.outputFormat != RtPbrSurvey::ScreenshotOutputFormat::Png ||
                capture.request.source != RtPbrSurvey::ScreenshotCaptureSource::FinalOutput)
            {
                throw std::invalid_argument("PFM capture uses the legacy final-output request contract.");
            }
            source = m_pathTracingAccumulation.Get();
        }
        else
        {
            switch (capture.request.source)
            {
            case RtPbrSurvey::ScreenshotCaptureSource::FinalOutput:
                if (capture.request.outputFormat != RtPbrSurvey::ScreenshotOutputFormat::Png &&
                    capture.request.outputFormat != RtPbrSurvey::ScreenshotOutputFormat::Gif &&
                    capture.request.outputFormat != RtPbrSurvey::ScreenshotOutputFormat::Mp4)
                {
                    throw std::invalid_argument("Final-output screenshot capture supports PNG, GIF, or MP4 only.");
                }
                source = m_renderTargets[m_currentFrameIndex].Get();
                hdr10 = m_hdrOutputPolicy.settings.hdr10Enabled;
                paperWhiteNits = m_toneMapPass.settings.paperWhiteNits;
                break;

            case RtPbrSurvey::ScreenshotCaptureSource::PreToneMapSceneColor:
            {
                if (capture.request.outputFormat != RtPbrSurvey::ScreenshotOutputFormat::Exr)
                {
                    throw std::invalid_argument("Pre-tone-map screenshot capture supports EXR only.");
                }
                const PreToneMapCaptureSource captureSource = m_resolveNrdScreenshotSourceAtExecution
                    ? ResolvePreToneMapCaptureSource()
                    : m_screenshotPreToneMapSource;
                source = captureSource.resource;
                normalizeAccumulation = captureSource.normalizeAccumulation;
                if (source == nullptr)
                {
                    throw std::runtime_error("Pre-tone-map scene color is unavailable for the active rendering path.");
                }
                break;
            }
            }
        }

        if (capture.request.outputFormat == RtPbrSurvey::ScreenshotOutputFormat::Mp4 &&
            (m_width != m_mp4OutputWidth || m_height != m_mp4OutputHeight))
        {
            throw std::runtime_error("MP4 capture output size changed during recording.");
        }
        const std::uint64_t previousAllocations = capture.readback.allocationCount;
        Engine::RecordScreenshotCapture(m_commandList.Get(),
                                        m_graphicsDevice.Device(),
                                        source,
                                        hdr10,
                                        paperWhiteNits,
                                        normalizeAccumulation,
                                        capture.request.region,
                                        capture.readback);
        if (mp4)
        {
            m_mp4ReadbackAllocations += capture.readback.allocationCount - previousAllocations;
            if (capture.readback.allocationCount == previousAllocations)
                ++m_mp4ReadbackReuses;
        }
        if (!diagnosticSource.empty())
        {
            TransitionResource({diagnosticSource, diagnosticRestoreState});
            const auto matrixJson = [](const XMFLOAT4X4& matrix)
            {
                nlohmann::json rows = nlohmann::json::array();
                for (int row = 0; row < 4; ++row)
                {
                    rows.push_back({matrix.m[row][0], matrix.m[row][1], matrix.m[row][2], matrix.m[row][3]});
                }
                return rows;
            };
            const CameraState& camera = GetCamera();
            nlohmann::json metadata = {
                {"schemaVersion", 1},
                {"resource", diagnosticSource},
                {"renderingPath", static_cast<int>(m_renderingPath)},
                {"sampleStartIndex", m_pathTracingRuntimeState.frameSampleIndex},
                {"randomSeed", m_pathTracingSettings.randomSeed},
                {"samplesPerFrame", m_pathTracingSettings.samplesPerFrame},
                {"primarySampling", IsPtRrFrameJitterEnabled() ? "frame-jitter" :
                                        m_pathTracingSettings.pixelCenterPrimary ? "pixel-center" : "random-per-pixel"},
                {"denoiserDistanceDiagnostics", m_pathTracingSettings.denoiserDistanceDiagnostics},
                {"rrDistanceGuidesProduced", m_ptRrDistanceGuidesCurrent},
                {"pathTracingGuidesProduced", m_ptGuidesCurrent},
                {"nrdOnlyGuidesProduced", m_ptNrdOnlyGuidesCurrent},
                {"thinTransmissionActive", m_sceneHasThinTransmission},
                {"alphaMaskActive", m_sceneHasAlphaMask},
                {"volumeTransmissionActive", m_sceneHasVolumeTransmission},
                {"pathTracingDebugOutput", static_cast<UINT>(m_pathTracingSettings.debugOutput)},
                {"doubleSidedActive", m_sceneHasDoubleSided},
                {"nrdPreviewRequested", m_pathTracingSettings.nrdPreview},
                {"reconstructionBackend",
                 Engine::PathTracingReconstructionBackendName(MakePathTracingReconstructionPlan().backend)},
                {"reconstructionDiagnostics", MakePathTracingReconstructionPlan().diagnosticWork},
                {"productionFrameId", m_pathTracingProduction.Inputs().frame.frameId},
                {"productionSamplingSignature", m_pathTracingProduction.Inputs().frame.samplingSignature},
                {"nrdPresentation", Engine::NrdRelaxPresentationStatusText(ResolvePathTracingNrdPresentation())},
                {"rayTMin", m_shadowSettings.rayTMin},
                {"rayTMax", m_shadowSettings.rayTMax},
                {"normalBias", m_shadowSettings.normalBias},
                {"width", capture.readback.width},
                {"height", capture.readback.height},
                {"format", static_cast<int>(capture.readback.format)},
                {"rowOrder", "top-down"},
                {"matrixConvention", "transpose of DirectX row-vector matrices"},
                {"viewProjection", matrixJson(m_constantBufferData.viewProjection)},
                {"previousViewProjection", matrixJson(m_constantBufferData.prevViewProjection)},
                {"inverseViewProjection", matrixJson(m_constantBufferData.invViewProjection)},
                {"cameraPosition", {camera.pos.x, camera.pos.y, camera.pos.z}},
                {"cameraTarget", {camera.gazePoint.x, camera.gazePoint.y, camera.gazePoint.z}},
                {"lensShift", {camera.lensShiftX, camera.lensShiftY}},
                {"singleInstanceWorld",
                 m_scene.instances.size() == 1 ? matrixJson(m_scene.instances.front().world) : nlohmann::json(nullptr)},
                {"singleInstancePreviousWorld",
                 m_scene.instances.size() == 1 ? matrixJson(m_scene.instances.front().prevWorld)
                                               : nlohmann::json(nullptr)},
            };
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
            metadata["rrConversion"] = {
                {"recorded", m_rrConversionRecorded},
                {"hostGate", m_rrConversionHostGate},
                {"schedule", m_rrChainedSchedule ? "chained" : m_rrSafeInputs ? "safe-serial" : m_rrEagerProduction ? "eager" : "strict"},
                {"safeInputProfile", m_rrSafeInputs ? 1 : 0},
                {"frameId", m_rrConversionFrameId},
                {"distanceSource", IsPtRrNativeRequested() ? "actual-continuation" : "independent-probe"},
                {"sampleStartIndex", m_rrConversionSampleStartIndex},
                {"nativeEvaluationQualified", false}};
            if (m_ptRrLive)
            {
                const auto& key = m_ptRrLive->InputKey();
                const auto& constants = m_ptRrLive->InputConstants();
                metadata["rrRetainedInput"] = {{"frameId", key.frameId},
                                               {"sampleStartIndex", key.sampleStartIndex},
                                               {"samplesPerFrame", key.samplesPerFrame},
                                               {"jitterPixels", key.jitterPixels},
                                               {"sdkJitterPixels", constants.temporal.jitterOffset},
                                               {"viewProjection", key.viewProjection},
                                               {"previousViewProjection", key.previousViewProjection},
                                               {"clipToPrevClip", constants.temporal.clipToPrevClip},
                                               {"prevClipToClip", constants.temporal.prevClipToClip},
                                               {"worldToView", constants.worldToCameraView},
                                               {"viewToWorld", constants.cameraViewToWorld},
                                               {"viewToClip", constants.temporal.cameraViewToClip},
                                               {"publishedFrameId", m_ptRrLive->FrameId()},
                                               {"publishedSlot", m_ptRrLive->PublishedSlot()}};
                const auto poseSlot = m_ptRrLive->WritingSlot();
                if (m_rrInstancePoseFrameIds[poseSlot] == key.frameId && m_rrInstancePoses[poseSlot].size() == 1)
                {
                    metadata["rrRetainedInput"]["instanceWorld"] = matrixJson(m_rrInstancePoses[poseSlot][0].world);
                    metadata["rrRetainedInput"]["instancePreviousWorld"] = matrixJson(m_rrInstancePoses[poseSlot][0].prevWorld);
                }
            }
#endif
#ifdef RTPBRSURVEY_NRD_SDK_DIAGNOSTICS
            metadata["nrdFailure"] = m_nrdFailureReason;
            if (m_pathTracingReferenceComponent != 0)
                metadata["pathTracingReferenceComponent"] = m_pathTracingReferenceComponentName;
            metadata["nrdPreparedDispatches"] = m_nrdPreparedDispatches;
            metadata["nrdPlannedDispatches"] = m_nrdPlannedDispatches;
            metadata["nrdFailureCount"] = m_nrdFailureCount;
            metadata["nrdPrepass"] = {{"profile", m_nrdPrepassProfile}, {"applied", false}};
            if (m_nrdGpu && m_nrdFailureReason.empty())
            {
                const auto& prepass = m_nrdGpu->Description().prepass;
                metadata["nrdAntilagDisabled"] = m_nrdGpu->Description().antilagDisabled;
                metadata["nrdPrepass"] = {{"profile", m_nrdPrepassProfile},
                                          {"applied", true},
                                          {"diffuseRadius", prepass.diffuseRadius},
                                          {"specularRadius", prepass.specularRadius}};
            }
            metadata["nrdLastEvaluation"] = {{"attempted", m_nrdLastEvaluationAttempted},
                                             {"recorded", m_nrdLastEvaluationRecorded},
                                             {"continuousCameraHistory", m_nrdContinuousCameraHistory},
                                             {"frameIndex", m_nrdPreviousFrame.frameIndex},
                                             {"reset", m_nrdPreviousFrame.reset},
                                             {"dispatchCount", m_nrdLastDispatchCount},
                                             {"worldToView", m_nrdPreviousFrame.worldToView},
                                             {"viewToClip", m_nrdPreviousFrame.viewToClip},
                                             {"previousWorldToView", m_nrdPreviousFrame.previousWorldToView},
                                             {"previousViewToClip", m_nrdPreviousFrame.previousViewToClip},
                                             {"motionVectorScale", Engine::kNrdScreenMotionVectorScale}};
#endif
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
            if (diagnosticSource == kPathTracingGuideTextureResourceNames[PathTracingGuideRrStatus])
            {
                capture.rrInputs = m_rrConversionInputs;
                capture.rrConversionRecorded = m_rrConversionRecorded;
            }
#endif
            capture.readback.diagnosticMetadata = metadata.dump();
        }
        capture.active = true;
        capture.sequence = ++m_screenshotCaptureSequence;
        capture.fenceValue = 0;
    }
    catch (const std::exception& exception)
    {
        if (mp4)
            m_mp4Encoder.CancelReservation(capture.request.requestId);
        RtPbrSurvey::ScreenshotResult result = {
            capture.request.path, false, exception.what(), 0, 0, capture.request.requestId};
        if (capture.detached)
            m_screenshotRequestQueue.CompleteDetached(std::move(result));
        else
            m_screenshotRequestQueue.CompletePending(std::move(result));
        capture = {};
    }
}

void RtPbrSurveyEngine::RecordDebugDumpPass()
{
    Engine::RecordDebugDumpCapture(m_commandList.Get(),
                                   m_graphicsDevice.Device(),
                                   m_lightPassRenderTarget.Get(),
                                   m_renderTargets[m_currentFrameIndex].Get(),
                                   m_debugDumpCapture);

    m_debugViewSettings.hdrDumpPending = true;
}

void RtPbrSurveyEngine::RecordReflectionHdrDiagnosticPass()
{
    const UINT writeIndex = m_reflectionHistoryState.readIndex ^ 1u;
    Engine::RecordReflectionHdrDiagnosticCapture(m_commandList.Get(),
                                                 m_graphicsDevice.Device(),
                                                 m_reflectionEvaluatedRadiance.Get(),
                                                 m_reflectionSpecularEstimate.Get(),
                                                 m_reflectionResolvedRadiance[writeIndex].Get(),
                                                 m_hybridReflectionSettings.surfaceVarianceFilterEnabled ?
                                                     m_reflectionDenoisedRadiance.Get() :
                                                     m_reflectionResolvedRadiance[writeIndex].Get(),
                                                 m_reflectionResolvedSpecularEstimate[writeIndex].Get(),
                                                 m_reflectionSpecularMoments[writeIndex].Get(),
                                                 m_reflectionSpecularConfidence[writeIndex].Get(),
                                                 m_gbuffer.resources[Engine::GBuffer::PBRParams].Get(),
                                                 m_reflectionRayHit.Get(),
                                                 m_gbuffer.resources[Engine::GBuffer::MotionVector].Get(),
                                                 m_reflectionHdrDiagnosticRoi,
                                                 m_reflectionSamplingFrameIndex,
                                                 m_reflectionTemporalFrameIndex,
                                                 m_reflectionHdrDiagnosticCapture);
    m_reflectionHdrDiagnosticRequested = false;
    m_reflectionHdrDiagnosticPending = true;
}

void RtPbrSurveyEngine::RecordPixelPickPass()
{
    PIXBeginEvent(m_commandList.Get(), 0, L"PixelPick");

    const Engine::SceneViewport output = ResolvedSceneViewport();
    const int clampedOutputX = (std::max)(0, (std::min)(m_pixelPickScreenX - static_cast<int>(output.x), static_cast<int>(output.width) - 1));
    const int clampedOutputY = (std::max)(0, (std::min)(m_pixelPickScreenY - static_cast<int>(output.y), static_cast<int>(output.height) - 1));
    const float renderXScale = static_cast<float>(m_renderWidth) / static_cast<float>(output.width);
    const float renderYScale = static_cast<float>(m_renderHeight) / static_cast<float>(output.height);
    const int clampedRenderX = (std::max)(
        0, (std::min)(static_cast<int>(static_cast<float>(clampedOutputX) * renderXScale),
                      static_cast<int>(m_renderWidth) - 1));
    const int clampedRenderY = (std::max)(
        0, (std::min)(static_cast<int>(static_cast<float>(clampedOutputY) * renderYScale),
                      static_cast<int>(m_renderHeight) - 1));
    const UINT x = static_cast<UINT>(clampedRenderX);
    const UINT y = static_cast<UINT>(clampedRenderY);
    m_pixelPickScreenX = clampedRenderX;
    m_pixelPickScreenY = clampedRenderY;

    CreatePixelPickReadback(m_depthStencil.Get(), m_pixelPickDepthReadback);
    CopyPixelPickSource(m_depthStencil.Get(), m_pixelPickDepthReadback, x, y);

    for (UINT i = 0; i < Engine::GBuffer::kCount; ++i)
    {
        CreatePixelPickReadback(m_gbuffer.resources[i].Get(), m_pixelPickGBufferReadbacks[i]);
        CopyPixelPickSource(m_gbuffer.resources[i].Get(), m_pixelPickGBufferReadbacks[i], x, y);
    }

    if (m_shadowMask)
    {
        CreatePixelPickReadback(m_shadowMask.Get(), m_pixelPickShadowMaskReadback);
        CopyPixelPickSource(m_shadowMask.Get(), m_pixelPickShadowMaskReadback, x, y);
    }

    m_pixelPickPending = true;
    m_pixelPickRequested = false;

    PIXEndEvent(m_commandList.Get());
}

void RtPbrSurveyEngine::ResetPixelPickReadbacks()
{
    m_pixelPickDepthReadback = {};
    m_pixelPickGBufferReadbacks = {};
    m_pixelPickShadowMaskReadback = {};
}

void RtPbrSurveyEngine::CreatePixelPickReadback(ID3D12Resource* source, PixelPickReadback& readback) const
{
    assert(source != nullptr);

    auto device = m_graphicsDevice.Device();
    D3D12_RESOURCE_DESC desc = source->GetDesc();
    UINT numRows = 0;
    UINT64 rowSizeInBytes = 0;
    UINT64 totalBytes = 0;
    readback = {};
    device->GetCopyableFootprints(&desc, 0, 1, 0, &readback.layout, &numRows, &rowSizeInBytes, &totalBytes);
    ThrowIfFailed(device->CreateCommittedResource(&CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_READBACK),
                                                  D3D12_HEAP_FLAG_NONE,
                                                  &CD3DX12_RESOURCE_DESC::Buffer(totalBytes),
                                                  D3D12_RESOURCE_STATE_COPY_DEST,
                                                  nullptr,
                                                  IID_PPV_ARGS(&readback.resource)));
}

void RtPbrSurveyEngine::CopyPixelPickSource(ID3D12Resource* source,
                                             const PixelPickReadback& readback,
                                             UINT x,
                                             UINT y)
{
    assert(source != nullptr);
    assert(readback.resource != nullptr);

    const D3D12_BOX srcBox = {x, y, 0, x + 1, y + 1, 1};
    CD3DX12_TEXTURE_COPY_LOCATION dst(readback.resource.Get(), readback.layout);
    CD3DX12_TEXTURE_COPY_LOCATION src(source, 0);
    m_commandList->CopyTextureRegion(&dst, 0, 0, 0, &src, &srcBox);
}

void RtPbrSurveyEngine::ReadbackPixelPick()
{
    if (!m_pixelPickDepthReadback.resource ||
        !m_pixelPickGBufferReadbacks[Engine::GBuffer::Normal].resource)
    {
        return;
    }

    auto readPixel = [](PixelPickReadback& readback, auto&& read)
    {
        if (!readback.resource)
        {
            return;
        }

        const D3D12_RANGE readRange = {0, static_cast<SIZE_T>(readback.layout.Footprint.RowPitch)};
        void* data = nullptr;
        ThrowIfFailed(readback.resource->Map(0, &readRange, &data));
        read(static_cast<const UINT8*>(data));
        readback.resource->Unmap(0, nullptr);
        readback = {};
    };

    // Read depth (float32)
    readPixel(m_pixelPickDepthReadback,
              [this](const UINT8* row)
              {
                  m_pixelPickResult.depthNdc = *reinterpret_cast<const float*>(row);
              });

    // Read albedo (R8G8B8A8_UNORM, already linear from GBuffer)
    readPixel(m_pixelPickGBufferReadbacks[Engine::GBuffer::Albedo],
              [this](const UINT8* row)
              {
                  m_pixelPickResult.albedo = {static_cast<float>(row[0]) / 255.0f,
                                              static_cast<float>(row[1]) / 255.0f,
                                              static_cast<float>(row[2]) / 255.0f,
                                              static_cast<float>(row[3]) / 255.0f};
              });

    // Read normal (R16G16B16A16_FLOAT -> 4 half values)
    readPixel(m_pixelPickGBufferReadbacks[Engine::GBuffer::Normal],
              [this](const UINT8* row)
              {
                  const auto* half4 = reinterpret_cast<const UINT16*>(row);
                  m_pixelPickResult.normal = {DirectX::PackedVector::XMConvertHalfToFloat(half4[0]),
                                              DirectX::PackedVector::XMConvertHalfToFloat(half4[1]),
                                              DirectX::PackedVector::XMConvertHalfToFloat(half4[2])};
              });

    // Read material id (R32_UINT)
    readPixel(m_pixelPickGBufferReadbacks[Engine::GBuffer::Material],
              [this](const UINT8* row)
              {
                  m_pixelPickResult.materialId = *reinterpret_cast<const UINT*>(row);
              });

    // Read object id (R32_UINT, instance index + 1; zero is background).
    readPixel(m_pixelPickGBufferReadbacks[Engine::GBuffer::ObjectId],
              [this](const UINT8* row)
              {
                  m_pixelPickResult.objectId = *reinterpret_cast<const UINT*>(row);
              });

    // Read PBR params (R8G8B8A8_UNORM: metallic, roughness, ambient occlusion)
    readPixel(m_pixelPickGBufferReadbacks[Engine::GBuffer::PBRParams],
              [this](const UINT8* row)
              {
                  m_pixelPickResult.metallic = static_cast<float>(row[0]) / 255.0f;
                  m_pixelPickResult.roughness = static_cast<float>(row[1]) / 255.0f;
                  m_pixelPickResult.ambientOcclusion = static_cast<float>(row[2]) / 255.0f;
              });

    // Read emissive (R16G16B16A16_FLOAT)
    readPixel(m_pixelPickGBufferReadbacks[Engine::GBuffer::Emissive],
              [this](const UINT8* row)
              {
                  const auto* half4 = reinterpret_cast<const UINT16*>(row);
                  m_pixelPickResult.emissive = {DirectX::PackedVector::XMConvertHalfToFloat(half4[0]),
                                                DirectX::PackedVector::XMConvertHalfToFloat(half4[1]),
                                                DirectX::PackedVector::XMConvertHalfToFloat(half4[2])};
              });

    // Read shadow mask (R8_UNORM)
    m_pixelPickResult.shadowMask = 1.0f;
    readPixel(m_pixelPickShadowMaskReadback,
              [this](const UINT8* row)
              {
                  m_pixelPickResult.shadowMask = static_cast<float>(row[0]) / 255.0f;
              });

    m_pixelPickResult.screenX = m_pixelPickScreenX;
    m_pixelPickResult.screenY = m_pixelPickScreenY;

    // Reconstruct world position from depth using inverse view-projection
    const float pixelCenterX = static_cast<float>(m_pixelPickResult.screenX) + 0.5f;
    const float pixelCenterY = static_cast<float>(m_pixelPickResult.screenY) + 0.5f;
    const float ndcX = (2.0f * pixelCenterX) / static_cast<float>(m_renderWidth) - 1.0f;
    const float ndcY = 1.0f - (2.0f * pixelCenterY) / static_cast<float>(m_renderHeight);

    const XMMATRIX invVP = XMMatrixTranspose(XMLoadFloat4x4(&m_constantBufferData.invViewProjection));
    const XMVECTOR clipPos = XMVectorSet(ndcX, ndcY, m_pixelPickResult.depthNdc, 1.0f);
    XMVECTOR worldPos = XMVector4Transform(clipPos, invVP);
    worldPos = XMVectorDivide(worldPos, XMVectorSplatW(worldPos));
    XMStoreFloat3(&m_pixelPickResult.worldPos, worldPos);

    // View direction: hit point -> camera, matching the lighting shader convention.
    const XMVECTOR camPos = XMLoadFloat3(&m_constantBufferData.cameraPosition);
    const XMVECTOR viewDir = XMVector3Normalize(XMVectorSubtract(camPos, worldPos));
    XMStoreFloat3(&m_pixelPickResult.viewDir, viewDir);

    // Normal (world space from GBuffer)
    const XMVECTOR normal = XMVector3Normalize(XMLoadFloat3(&m_pixelPickResult.normal));

    const XMVECTOR reflection = XMVector3Reflect(XMVectorNegate(viewDir), normal);
    XMStoreFloat3(&m_pixelPickResult.reflectionDir, reflection);

    m_pixelPickResult.reflectionHit = false;
    m_pixelPickResult.reflectionHitResult = 0.0f;
    m_pixelPickResult.reflectionHitWorldPos = {0.0f, 0.0f, 0.0f};
    m_pixelPickResult.valid = true;
    m_specularDebugRayQueryRequested = m_pixelPickResult.depthNdc < 1.0f &&
                                       m_rayTracingSupport.IsSupported() &&
                                       m_accelerationStructures.tlasSrv.IsValid();

    UpdateDebugLines();

    ResetPixelPickReadbacks();
}

void RtPbrSurveyEngine::ReadbackSpecularDebugRayQuery()
{
    if (!m_specularDebugRayQueryReadback)
    {
        return;
    }

    struct RayQueryResultData
    {
        UINT hit = 0;
        float distance = 0.0f;
        XMFLOAT3 hitPosition = {0.0f, 0.0f, 0.0f};
    };

    const D3D12_RANGE readRange = {0, sizeof(RayQueryResultData)};
    void* mappedData = nullptr;
    ThrowIfFailed(m_specularDebugRayQueryReadback->Map(0, &readRange, &mappedData));
    const auto* result = reinterpret_cast<const RayQueryResultData*>(mappedData);
    m_pixelPickResult.reflectionHit = result->hit != 0;
    m_pixelPickResult.reflectionHitResult = result->distance;
    m_pixelPickResult.reflectionHitWorldPos = result->hitPosition;
    m_specularDebugRayQueryReadback->Unmap(0, nullptr);

    UpdateDebugLines();
}

void RtPbrSurveyEngine::UpdateDebugLines()
{
    m_debugLineVertices = m_debugLineRegistry.AssembleVertices();

    if (!m_pixelPickResult.valid)
    {
        return;
    }

    if (!m_specularDebugLineSettings.enabled)
    {
        return;
    }

    const XMFLOAT3& origin = m_pixelPickResult.worldPos;
    const float lineLength = m_specularDebugLineSettings.lineLength;

    // View ray: yellow
    if (m_specularDebugLineSettings.showViewRay)
    {
        const XMFLOAT3& dir = m_pixelPickResult.viewDir;
        XMFLOAT3 end = {origin.x + dir.x * lineLength,
                        origin.y + dir.y * lineLength,
                        origin.z + dir.z * lineLength};
        m_debugLineVertices.overlay.push_back({origin, {1.0f, 1.0f, 0.0f, 1.0f}});
        m_debugLineVertices.overlay.push_back({end,   {1.0f, 1.0f, 0.0f, 1.0f}});
    }

    // Picked normal: blue
    if (m_specularDebugLineSettings.showNormal)
    {
        const XMFLOAT3& dir = m_pixelPickResult.normal;
        XMFLOAT3 end = {origin.x + dir.x * lineLength,
                        origin.y + dir.y * lineLength,
                        origin.z + dir.z * lineLength};
        m_debugLineVertices.overlay.push_back({origin, {0.0f, 0.0f, 1.0f, 1.0f}});
        m_debugLineVertices.overlay.push_back({end,   {0.0f, 0.0f, 1.0f, 1.0f}});
    }

    // Reflection ray: magenta on hit, gray on miss.
    if (m_specularDebugLineSettings.showReflection)
    {
        const XMFLOAT3& dir = m_pixelPickResult.reflectionDir;
        XMFLOAT3 end = {origin.x + dir.x * lineLength, origin.y + dir.y * lineLength, origin.z + dir.z * lineLength};
        XMFLOAT4 color = {0.45f, 0.45f, 0.45f, 1.0f};
        if (m_pixelPickResult.reflectionHit)
        {
            end = m_pixelPickResult.reflectionHitWorldPos;
            color = {1.0f, 0.0f, 1.0f, 1.0f};
        }
        m_debugLineVertices.overlay.push_back({origin, color});
        m_debugLineVertices.overlay.push_back({end,   color});
    }
}

void RtPbrSurveyEngine::PrintDebugDump()
{
    if (!m_lightingPassDebugGradientEnabled)
    {
        return;
    }

    if (!m_debugDumpCapture.IsReady())
    {
        return;
    }

    Engine::DebugDumpMappedCapture mappedCapture = {};
    Engine::MapDebugDumpCapture(m_debugDumpCapture, mappedCapture);

    const Engine::DebugDumpReportDesc reportDesc = {
        mappedCapture,
        m_hdrOutputPolicy.settings,
        m_toneMapPass.settings,
    };
    Engine::PrintDebugDumpReport(reportDesc);

    Engine::UnmapDebugDumpCapture(m_debugDumpCapture);
}

auto RtPbrSurveyEngine::MakeSceneGeometryDrawDesc() const -> Engine::SceneGeometryDrawDesc
{
    m_sceneGeometryDraws.clear();
    const UINT visibleInstanceCount =
        (std::min)(GetVisibleCubeCount(), static_cast<UINT>(m_scene.instances.size()));
    m_sceneGeometryDraws.reserve(visibleInstanceCount);
    for (UINT instanceIndex = 0; instanceIndex < visibleInstanceCount; ++instanceIndex)
    {
        if (!Engine::HasRenderableTransform(m_scene.instances[instanceIndex]))
        {
            continue;
        }
        const Engine::SceneMeshId meshId = m_scene.instances[instanceIndex].meshId;
        if (meshId >= m_sceneMeshRanges.size())
        {
            continue;
        }
        const Engine::SceneMesh::Range& range = m_sceneMeshRanges[meshId];
        if (m_geometryInstancing && !m_sceneGeometryDraws.empty())
        {
            auto& previous = m_sceneGeometryDraws.back();
            if (previous.instanceIndex + previous.instanceCount == instanceIndex &&
                previous.vertexCount == range.vertexCount && previous.indexCount == range.indexCount &&
                previous.firstVertex == range.firstVertex && previous.firstIndex == range.firstIndex)
            {
                ++previous.instanceCount;
                continue;
            }
        }
        m_sceneGeometryDraws.push_back(
            {range.indexCount > 0,
             range.vertexCount,
             range.indexCount,
             range.firstVertex,
             range.firstIndex,
             instanceIndex});
    }
    if (m_reverseGeometryDrawOrder)
    {
        std::reverse(m_sceneGeometryDraws.begin(), m_sceneGeometryDraws.end());
    }
    return {m_vertexBufferView, m_indexBufferView, m_sceneGeometryDraws};
}

auto RtPbrSurveyEngine::MakeRayQuerySceneBindings() const -> Engine::RayQuerySceneBindings
{
    Engine::RayQuerySceneBindings bindings = {};
    bindings.tlasSrv = m_accelerationStructures.tlasSrv.Gpu();
    bindings.cameraCbv = m_frameResources[m_currentFrameIndex].cameraCB.cbv.gpu;
    bindings.materialBufferSrv = m_materialBuffer.Srv().gpu;
    bindings.textureTableSrv = m_textureTableStart.gpu;
    bindings.vertexBufferSrv = m_vertexBuffer ? m_vertexBuffer->GetGPUVirtualAddress() : 0;
    bindings.indexBufferSrv = m_indexBuffer ? m_indexBuffer->GetGPUVirtualAddress() : bindings.vertexBufferSrv;
    bindings.instanceBufferSrv = m_frameResources[m_currentFrameIndex].instanceBuffer ?
        m_frameResources[m_currentFrameIndex].instanceBuffer->GetGPUVirtualAddress() :
        0;
    bindings.meshRangeBufferSrv = m_meshRangeBuffer ? m_meshRangeBuffer->GetGPUVirtualAddress() : 0;
    bindings.usesIndexedDraw = m_usesIndexedDraw ? 1u : 0u;
    bindings.vertexCount = m_vertexCountPerInstance;
    bindings.indexCount = m_indexCountPerInstance;
    return bindings;
}

auto RtPbrSurveyEngine::ResolveRenderTargets(const PassRenderTargetBinding& renderTargets) const
    -> Engine::ResolvedRenderTargets
{
    Engine::ResolvedRenderTargets resolvedRenderTargets = {};
    resolvedRenderTargets.rtvs.reserve(renderTargets.rtvs.size());

    for (RtvKey rtv : renderTargets.rtvs)
    {
        resolvedRenderTargets.rtvs.push_back(m_renderGraphRuntime.Bindings().ResolveRtv(rtv));
    }

    if (renderTargets.dsv)
    {
        resolvedRenderTargets.dsv = m_renderGraphRuntime.Bindings().ResolveDsv(renderTargets.dsv.value());
    }

    resolvedRenderTargets.clearColor = renderTargets.clearColor ? renderTargets.clearColor->data() : nullptr;
    return resolvedRenderTargets;
}

bool RtPbrSurveyEngine::IsRenderGraphThumbnailPass(const wchar_t* passName)
{
    return std::any_of(kDebugTexturePreviewPassNames + kMaxDebugTexturePreviewCount,
                       kDebugTexturePreviewPassNames + kMaxDebugTextureOutputCount,
                       [passName](const wchar_t* thumbnailPassName)
                       { return passName && std::wcscmp(passName, thumbnailPassName) == 0; });
}

Engine::RenderGraphDocument RtPbrSurveyEngine::CaptureRenderGraphDocument() const
{
    Engine::RenderGraphResourceMetadataMap metadata;
    metadata.reserve(m_resourceRegistry.transientResources.size());
    for (const auto& [name, resource] : m_resourceRegistry.transientResources)
    {
        metadata[name] = {resource.persistent ? Engine::RenderGraphResourceLifetimeKind::Persistent
                                             : Engine::RenderGraphResourceLifetimeKind::Transient,
                          resource.desc.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER
                              ? Engine::RenderGraphResourceKind::Buffer
                              : Engine::RenderGraphResourceKind::Texture};
    }
    metadata[kBackBufferResourceName] = {Engine::RenderGraphResourceLifetimeKind::Persistent,
                                         Engine::RenderGraphResourceKind::Texture};
    metadata[kEnvironmentMapResourceName] = {Engine::RenderGraphResourceLifetimeKind::Persistent,
                                             Engine::RenderGraphResourceKind::Texture};
    metadata[kMaterialBufferResourceName] = {Engine::RenderGraphResourceLifetimeKind::Persistent,
                                             Engine::RenderGraphResourceKind::Buffer};
    metadata[kSceneTlasResourceName] = {Engine::RenderGraphResourceLifetimeKind::Persistent,
                                        Engine::RenderGraphResourceKind::Buffer};
    metadata[kSceneVertexBufferResourceName] = {Engine::RenderGraphResourceLifetimeKind::Persistent,
                                                Engine::RenderGraphResourceKind::Buffer};
    metadata[kSceneIndexBufferResourceName] = {Engine::RenderGraphResourceLifetimeKind::Persistent,
                                               Engine::RenderGraphResourceKind::Buffer};
    metadata[kSceneInstanceBufferResourceName] = {Engine::RenderGraphResourceLifetimeKind::Persistent,
                                                  Engine::RenderGraphResourceKind::Buffer};
    metadata[kSceneMeshRangeBufferResourceName] = {Engine::RenderGraphResourceLifetimeKind::Persistent,
                                                   Engine::RenderGraphResourceKind::Buffer};
    metadata[kPathTracingVertexBufferResourceName] = {Engine::RenderGraphResourceLifetimeKind::Persistent,
                                                     Engine::RenderGraphResourceKind::Buffer};
    metadata[kPathTracingIndexBufferResourceName] = {Engine::RenderGraphResourceLifetimeKind::Persistent,
                                                    Engine::RenderGraphResourceKind::Buffer};
    metadata[kSceneCameraConstantsResourceName] = {Engine::RenderGraphResourceLifetimeKind::Persistent,
                                                   Engine::RenderGraphResourceKind::Buffer};
#ifdef RTPBRSURVEY_NRD_RECONSTRUCTION_DIAGNOSTICS
    metadata[kNrdReconstructionConstantsResourceName] = {Engine::RenderGraphResourceLifetimeKind::Persistent,
                                                         Engine::RenderGraphResourceKind::Buffer};
#endif

    const auto registerPingPongGroup = [&metadata, this](const char* const (&resourceNames)[2],
                                                         const char* logicalGroupName)
    {
        for (int physicalIndex = 0; physicalIndex < 2; ++physicalIndex)
        {
            Engine::RenderGraphResourceMetadata& resourceMetadata = metadata[resourceNames[physicalIndex]];
            resourceMetadata.logicalGroupName = logicalGroupName;
            resourceMetadata.physicalIndex = physicalIndex;
            resourceMetadata.pingPongRole =
                physicalIndex == static_cast<int>(m_reflectionHistoryState.readIndex)
                    ? Engine::RenderGraphPingPongRole::HistoryRead
                    : Engine::RenderGraphPingPongRole::CurrentWrite;
        }
    };
    registerPingPongGroup(kReflectionResolvedRadianceResourceNames, "ReflectionResolvedRadiance");
    registerPingPongGroup(kReflectionHistoryDepthResourceNames, "ReflectionHistoryDepth");
    registerPingPongGroup(kReflectionHistoryNormalResourceNames, "ReflectionHistoryNormal");
    registerPingPongGroup(kReflectionResolvedSpecularEstimateResourceNames, "ReflectionResolvedSpecularEstimate");
    registerPingPongGroup(kReflectionSpecularMomentsResourceNames, "ReflectionSpecularMoments");
    registerPingPongGroup(kReflectionSpecularConfidenceResourceNames, "ReflectionSpecularConfidence");
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
    for (unsigned int i = 0; i < 2; ++i)
    {
        auto& resource = metadata[kPathTracingGuideTextureResourceNames[PathTracingGuideRrOutput + i]];
        resource.logicalGroupName = "PathTracing.RrOutput";
        resource.physicalIndex = static_cast<int>(i);
        resource.pingPongRole = m_ptRrLive && m_ptRrLive->OutputReady() && i == m_ptRrLive->PublishedSlot()
            ? Engine::RenderGraphPingPongRole::HistoryRead : Engine::RenderGraphPingPongRole::CurrentWrite;
    }
#endif

    const auto isThumbnailResource = [](const std::string& resourceName)
    {
        return std::any_of(kDebugTexturePreviewResourceNames + kMaxDebugTexturePreviewCount,
                           kDebugTexturePreviewResourceNames + kMaxDebugTextureOutputCount,
                           [&resourceName](const char* thumbnailResourceName)
                           { return resourceName == thumbnailResourceName; });
    };

    std::vector<RenderPass> displayPasses;
    displayPasses.reserve(m_renderGraphRuntime.Graph().Passes().size());
    for (const RenderPass& pass : m_renderGraphRuntime.Graph().Passes())
    {
        if (IsRenderGraphThumbnailPass(pass.name))
        {
            continue;
        }
        displayPasses.push_back(pass);
        std::erase_if(displayPasses.back().reads,
                      [&isThumbnailResource](const ResourceUsage& usage)
                      { return isThumbnailResource(usage.name); });
        std::erase_if(displayPasses.back().writes,
                      [&isThumbnailResource](const ResourceUsage& usage)
                      { return isThumbnailResource(usage.name); });
    }
    return Engine::BuildRenderGraphDocument(displayPasses, metadata);
}

const Engine::RenderGraphDocument* RtPbrSurveyEngine::LatestRenderGraphBarrierDocument() const
{
    return m_hasCompletedRenderGraphBarrierEvents ? &m_completedRenderGraphBarrierDocument : nullptr;
}

const std::vector<Engine::RenderGraphBarrierEvent>& RtPbrSurveyEngine::GetRenderGraphBarrierEvents() const
{
    return m_completedRenderGraphBarrierEvents;
}

std::vector<Engine::RenderGraphBarrierDiagnostic> RtPbrSurveyEngine::GetRenderGraphBarrierDiagnostics() const
{
    if (!m_hasCompletedRenderGraphBarrierEvents)
    {
        return {};
    }
    return Engine::CompareRenderGraphBarrierEvents(
        m_completedRenderGraphBarrierDocument, m_completedRenderGraphBarrierEvents);
}

bool RtPbrSurveyEngine::HasRenderGraphBarrierEvents() const
{
    return m_hasCompletedRenderGraphBarrierEvents;
}

void RtPbrSurveyEngine::RecordImGuiPass()
{
    if (m_activeUiRenderHandler != nullptr && *m_activeUiRenderHandler)
    {
        m_commandList->RSSetViewports(1, &m_viewport);
        m_commandList->RSSetScissorRects(1, &m_scissorRect);

        (*m_activeUiRenderHandler)(m_commandList.Get());
    }
}

void RtPbrSurveyEngine::ProcessCompletedScreenshot()
{
    while (std::optional<RtPbrSurvey::ScreenshotResult> result = m_mp4Encoder.ConsumeResult())
    {
        m_screenshotRequestQueue.CompleteDetached(std::move(*result));
    }
    for (;;)
    {
        // Retire in submission order, even if later slots have already completed.
        PendingScreenshotCapture* oldest = nullptr;
        for (PendingScreenshotCapture& candidate : m_screenshotCaptures)
        {
            if (candidate.active && (!oldest || candidate.sequence < oldest->sequence))
                oldest = &candidate;
        }
        if (!oldest || oldest->fenceValue == 0 || m_graphicsDevice.CompletedFenceValue() < oldest->fenceValue)
            return;

        PendingScreenshotCapture& capture = *oldest;

        RtPbrSurvey::ScreenshotResult result;
        result.path = capture.request.path;
        result.width = capture.readback.width;
        result.height = capture.readback.height;
        try
        {
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
            // This runs only after the existing screenshot fence has completed.
            // Use the capture-time stamp, never the engine's newer live frame.
            if (!capture.readback.diagnosticMetadata.empty())
            {
                auto metadata = nlohmann::json::parse(capture.readback.diagnosticMetadata);
                if (metadata.value("resource", "") == kPathTracingGuideTextureResourceNames[PathTracingGuideRrStatus])
                {
                    Engine::PathTracingRrPixelSummary pixels;
                    pixels.completed = capture.rrConversionRecorded;
                    pixels.frameId = capture.rrInputs.frame.frameId;
                    pixels.samplingSignature = capture.rrInputs.frame.samplingSignature;
                    pixels.sampleStartIndex = capture.rrInputs.frame.sampleStartIndex;
                    pixels.width = capture.readback.width;
                    pixels.height = capture.readback.height;
                    if (capture.readback.format != DXGI_FORMAT_R32_FLOAT)
                        throw std::runtime_error("RR status capture requires R32_FLOAT.");
                    const D3D12_RANGE range = {0, SIZE_T(capture.readback.resource->GetDesc().Width)};
                    void* mapped = nullptr;
                    ThrowIfFailed(capture.readback.resource->Map(0, &range, &mapped));
                    uint64_t unknown = 0;
                    for (UINT y = 0; y < pixels.height; ++y)
                    {
                        const auto* row = reinterpret_cast<const float*>(
                            static_cast<const uint8_t*>(mapped) + capture.readback.layout.Offset +
                            SIZE_T(y) * capture.readback.layout.Footprint.RowPitch);
                        for (UINT x = 0; x < pixels.width; ++x)
                        {
                            const float value = row[x];
                            if (std::isfinite(value) && value >= 0 && value < Engine::kPathTracingRrStatusCount &&
                                value == std::floor(value))
                                ++pixels.counts[static_cast<size_t>(value)];
                            else
                                ++unknown;
                        }
                    }
                    const D3D12_RANGE noWrite = {0, 0};
                    capture.readback.resource->Unmap(0, &noWrite);
                    const auto validation = Engine::InspectPathTracingRrFrame(capture.rrInputs, pixels);
                    metadata["rrNumericFrame"] = {{"statusCounts", pixels.counts},
                                                  {"unknownPixels", unknown},
                                                  {"passed", validation.Passed() && unknown == 0},
                                                  {"issue", static_cast<int>(validation.issue)},
                                                  {"completed", pixels.completed},
                                                  {"frameId", pixels.frameId},
                                                  {"sampleStartIndex", pixels.sampleStartIndex},
                                                  {"nativeEvaluationQualified", false}};
                    capture.readback.diagnosticMetadata = metadata.dump();
                }
            }
#endif
            if (capture.request.outputFormat == RtPbrSurvey::ScreenshotOutputFormat::Exr)
            {
                result.succeeded = Engine::SaveExrScreenshotReadback(capture.readback, result.path, result.error);
            }
            else if (capture.request.outputFormat == RtPbrSurvey::ScreenshotOutputFormat::Gif ||
                     capture.request.outputFormat == RtPbrSurvey::ScreenshotOutputFormat::Mp4)
            {
                const D3D12_RANGE readRange = {static_cast<SIZE_T>(capture.readback.layout.Offset),
                                               static_cast<SIZE_T>(capture.readback.resource->GetDesc().Width)};
                std::uint8_t* mappedData = nullptr;
                ThrowIfFailed(capture.readback.resource->Map(0, &readRange, reinterpret_cast<void**>(&mappedData)));
                std::vector<std::uint8_t> rgba8;
                try
                {
                    rgba8 = Engine::ConvertScreenshotToRgba8(mappedData + capture.readback.layout.Offset,
                                                             capture.readback.width,
                                                             capture.readback.height,
                                                             capture.readback.layout.Footprint.RowPitch,
                                                             capture.readback.format,
                                                             capture.readback.hdr10,
                                                             capture.readback.paperWhiteNits);
                }
                catch (...)
                {
                    capture.readback.resource->Unmap(0, nullptr);
                    throw;
                }
                capture.readback.resource->Unmap(0, nullptr);
                if (capture.request.outputFormat == RtPbrSurvey::ScreenshotOutputFormat::Mp4)
                {
                    Engine::Mp4Frame frame = {capture.request, result.width, result.height, std::move(rgba8)};
                    if (m_mp4Encoder.Enqueue(std::move(frame), result.error))
                    {
                        // Reuse only the GPU slot; the worker retains request ownership and reserved capacity.
                        capture.active = false;
                        capture.request = {};
                        capture.fenceValue = 0;
                        capture.detached = false;
                        continue;
                    }
                }
                else
                {
                    result.succeeded = m_animatedGifEncoder.AppendFrame(result.path,
                                                                        result.width,
                                                                        result.height,
                                                                        rgba8.data(),
                                                                        capture.request.frameDelayCentiseconds,
                                                                        capture.request.gifRepeatCount,
                                                                        capture.request.gifDisposal,
                                                                        result.error);
                }
            }
            else
            {
                result.succeeded = Engine::SaveScreenshotReadback(capture.readback, result.path, result.error);
            }
        }
        catch (const std::exception& exception)
        {
            result.succeeded = false;
            result.error = exception.what();
        }
        if (capture.detached)
        {
            result.requestId = capture.request.requestId;
            m_mp4Encoder.CancelReservation(capture.request.requestId);
            m_screenshotRequestQueue.CompleteDetached(std::move(result));
        }
        else
        {
            m_screenshotRequestQueue.CompletePending(std::move(result));
            capture.readback.Reset();
        }
        capture.active = false;
        capture.request = {};
        capture.fenceValue = 0;
        capture.detached = false;
    }
}

void RtPbrSurveyEngine::EndFrame()
{
    m_gpuWorkMeter.EndGpu(m_commandList.Get());

    for (const auto& usage : m_resourceDefaultStates)
    {
        TransitionResource(usage);
    }

    ThrowIfFailed(m_commandList->Close());
}

// Wait for pending GPU work to complete.
void RtPbrSurveyEngine::WaitForGpu(bool logShutdownDrain)
{
    auto& crashLog = RtPbrSurvey::g_rrCrashLog;
    const bool recordDrain = logShutdownDrain && crashLog.IsOpen();
    if (recordDrain)
        crashLog.Record("shutdown.drain.acquire.begin");
    AcquireFrameResources(true);
    const UINT64 fenceValue = m_frameResources[m_currentFrameIndex].fenceValue;
    if (recordDrain)
    {
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
        if (m_rrCompletionFence)
        {
            crashLog.Record("shutdown.drain.rr_fence", m_rrVerifiedFrameFence, m_rrCompletionFenceValue,
                            CompletedRrFenceValue());
        }
#endif
        crashLog.Record("shutdown.drain.signal.begin", fenceValue, m_graphicsDevice.CompletedFenceValue());
    }
    PIXBeginEvent(3, L"WaitForGpu");

    // Schedule a Signal command in the queue.
    m_graphicsDevice.SignalFence(fenceValue);
    if (recordDrain)
        crashLog.Record("shutdown.drain.wait.begin", fenceValue, m_graphicsDevice.CompletedFenceValue());

    // Wait until the fence has been processed.
    {
        RtPbrSurvey::ScopedRendererCpuPhase timing(m_cpuFrameTimer, RtPbrSurvey::RendererCpuPhase::GpuWait);
        m_graphicsDevice.WaitForFenceValue(fenceValue, recordDrain);
    }
    if (recordDrain)
        crashLog.Record("shutdown.drain.wait.end", fenceValue, m_graphicsDevice.CompletedFenceValue());

    // Increment the fence value for the current frame.
    m_frameResources[m_currentFrameIndex].fenceValue++;

    PIXEndEvent();
}

void RtPbrSurveyEngine::FlushGpu()
{
    auto& crashLog = RtPbrSurvey::g_rrCrashLog;
    crashLog.Record("gpu.flush.begin");
    AcquireFrameResources(true);
    UINT64 fenceValue = m_graphicsDevice.CompletedFenceValue() + 1;
    for (const FrameResource& frameResource : m_frameResources)
    {
        fenceValue = (std::max)(fenceValue, frameResource.fenceValue);
    }

    crashLog.Record("gpu.flush.signal.begin", fenceValue);
    m_graphicsDevice.SignalFence(fenceValue);
    crashLog.Record("gpu.flush.wait.begin", fenceValue);
    {
        RtPbrSurvey::ScopedRendererCpuPhase timing(m_cpuFrameTimer, RtPbrSurvey::RendererCpuPhase::GpuWait);
        m_graphicsDevice.WaitForFenceValue(fenceValue);
    }
    crashLog.Record("gpu.flush.wait.end", fenceValue);

    for (FrameResource& frameResource : m_frameResources)
    {
        frameResource.fenceValue = fenceValue + 1;
    }
    crashLog.Record("gpu.flush.end", fenceValue);
}

bool RtPbrSurveyEngine::AcquireFrameResources(bool wait)
{
    if (!m_frameAcquisitionPending)
    {
        return true;
    }
    const UINT64 required = m_frameResources[m_currentFrameIndex].fenceValue;
    const UINT64 completed = m_graphicsDevice.CompletedFenceValue();
    if (completed == UINT64_MAX)
    {
        throw std::runtime_error("Device removed during frame acquisition");
    }
    if (completed < required)
    {
        if (!wait)
        {
            ++m_frameAcquisitionPolls;
            RtPbrSurvey::g_rrFenceTrace.Record("resource_pending", required, completed, m_currentFrameIndex);
            return false;
        }
        ++m_frameAcquisitionFallbackWaits;
        m_graphicsDevice.WaitForFenceValue(required);
    }
    m_frameResources[m_currentFrameIndex].fenceValue = m_nextFrameSignalValue;
    m_frameAcquisitionPending = false;
    RtPbrSurvey::g_rrFenceTrace.Record(
        "resource_acquired", required, m_graphicsDevice.CompletedFenceValue(), m_currentFrameIndex);
    ReadCompletedFrameData();
    return true;
}

// Prepare to render the next frame.
UINT64 RtPbrSurveyEngine::MoveToNextFrame()
{
    PIXBeginEvent(2, L"MoveToNextFrame");

    // Schedule a Signal command in the queue.
    const UINT64 currentFenceValue = m_frameResources[m_currentFrameIndex].fenceValue;
    RtPbrSurvey::g_rrFenceTrace.Record("signal_begin", currentFenceValue, m_currentFrameIndex);
    m_graphicsDevice.SignalFence(currentFenceValue);
    RtPbrSurvey::g_rrFenceTrace.Record("signal_end", currentFenceValue, m_graphicsDevice.CompletedFenceValue());

    // Update the frame index.
    m_previousFrameIndex = m_currentFrameIndex;
    m_currentFrameIndex = m_graphicsDevice.CurrentBackBufferIndex();

    // Keep the retire fence intact while acquisition is deferred. It must not
    // become the next signal value until the allocator/CB/staging are reusable.
    if (m_nonblockingFrameAcquisition &&
        m_graphicsDevice.CompletedFenceValue() < m_frameResources[m_currentFrameIndex].fenceValue)
    {
        m_nextFrameSignalValue = currentFenceValue + 1;
        m_frameAcquisitionPending = true;
        RtPbrSurvey::g_rrFenceTrace.Record("resource_deferred",
                                           m_frameResources[m_currentFrameIndex].fenceValue,
                                           m_currentFrameIndex,
                                           currentFenceValue);
        ++m_frameAcquisitionDeferrals;
        PIXEndEvent();
        return currentFenceValue;
    }

    // If the next frame is not ready to be rendered yet, wait until it is ready.
    if (m_graphicsDevice.CompletedFenceValue() < m_frameResources[m_currentFrameIndex].fenceValue)
    {
        PIXBeginEvent(4, L"WaitForSingleObjectEx");
        {
            RtPbrSurvey::ScopedRendererCpuPhase timing(m_cpuFrameTimer, RtPbrSurvey::RendererCpuPhase::GpuWait);
            RtPbrSurvey::g_rrFenceTrace.Record("resource_wait_begin",
                                               m_frameResources[m_currentFrameIndex].fenceValue,
                                               m_currentFrameIndex,
                                               m_graphicsDevice.CompletedFenceValue());
            m_graphicsDevice.WaitForFenceValue(m_frameResources[m_currentFrameIndex].fenceValue);
            RtPbrSurvey::g_rrFenceTrace.Record("resource_wait_end",
                                               m_frameResources[m_currentFrameIndex].fenceValue,
                                               m_currentFrameIndex,
                                               m_graphicsDevice.CompletedFenceValue());
        }
        PIXEndEvent();
    }

    // Set the fence value for the next frame.
    m_frameResources[m_currentFrameIndex].fenceValue = currentFenceValue + 1;

    PIXEndEvent();

    return currentFenceValue;
}
