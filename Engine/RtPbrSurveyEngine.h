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

#pragma once

#include "SceneViewport.h"
#include "Runtime/RendererCpuTiming.h"
#include "Shared/DirectLight.h"
#include <include/d3dx12/d3dx12.h>
#include <wrl/client.h>
#include "Rhi/Dx12/GraphicsDevice.h"
#include "MyDx12Utils.h"
#include "Renderer/ClearPass.h"
#include "Renderer/BrdfLut.h"
#include "Renderer/DebugDumpCapture.h"
#include "Renderer/DeferredGpuReleaseQueue.h"
#include "Renderer/EnvironmentMap.h"
#include "Renderer/DebugTexturePreviewPass.h"
#include "Renderer/DebugResourceViewRegistry.h"
#include "Renderer/DepthVisualization.h"
#include "Renderer/GBuffer.h"
#include "Renderer/HdrOutput.h"
#include "Renderer/HybridReflectionPass.h"
#include "Renderer/LightingPass.h"
#include "Renderer/ReflectionEvaluatePass.h"
#include "Renderer/TemporalReflectionPass.h"
#include "Renderer/EdgeAwareSpatialReflectionPass.h"
#include "Renderer/Material.h"
#include "Renderer/MaterialBuffer.h"
#include "Renderer/PathTracingPass.h"
#include "Renderer/PathTracingReconstructionResources.h"
#include "Renderer/PathTracingRrInputs.h"
#include "Renderer/PathTracingRrLive.h"
#include "Renderer/PathTracingReconstructionPolicy.h"
#include "Renderer/StagedDescriptorAllocator.h"
#include "Renderer/PipelineFactory.h"
#include "Renderer/AccelerationStructureResources.h"
#include "Renderer/AnimatedGifEncoder.h"
#include "Renderer/Mp4EncoderWorker.h"
#include "Renderer/RayQueryShadowPass.h"
#include "Renderer/SpecularDebugRayQueryPass.h"
#include "Renderer/RayQueryTlasDebugPass.h"
#include "Renderer/ReflectionRayHitDebugPass.h"
#include "Renderer/ReflectionHdrDiagnosticCapture.h"
#include "Renderer/RayTracingSupport.h"
#include "Renderer/RayReconstructionRoughnessPass.h"
#include "Renderer/RayReconstructionSpecularAlbedoPass.h"
#include "Renderer/RayReconstructionSpecularHitDistancePass.h"
#include "FrameGraph/RenderPassExecution.h"
#include "FrameGraph/RenderGraphDocument.h"
#include "FrameGraph/RenderPassGraph.h"
#include "FrameGraph/RenderPassResources.h"
#include "Renderer/RootSignatureLayout.h"
#include "Renderer/SceneGeometryPass.h"
#include "Renderer/ScreenshotCapture.h"
#include "Renderer/ScreenshotRequestQueue.h"
#include "Renderer/SimpleDescriptorHeapAllocator.h"
#include "Renderer/ShadowMaskDebugPass.h"
#include "Renderer/DiffuseEnvironmentVisibilityPass.h"
#include "Shared/DiffuseEnvironmentVisibility.h"
#include "Renderer/DebugLinePass.h"
#include "Renderer/ParticleRenderPass.h"
#ifdef RTPBRSURVEY_WATER_SURFACE
#include "Renderer/fluid/WaterSurfacePass.h"
#include "Renderer/fluid/WaterMeshPass.h"
#endif
#include "Renderer/ProceduralGridPass.h"
#include "Shared/ParticleData.h"
#include "Renderer/SvgfDenoiserPass.h"
#include "Runtime/DebugLine.h"
#include "Renderer/RayReconstructionSupport.h"
#include "Renderer/TemporalUpscalerSupport.h"
#include "Renderer/StreamlineAdapter.h"
#include "Renderer/NrdRelaxAdapter.h"
#include "Renderer/NrdReconstructionInputs.h"
#ifdef RTPBRSURVEY_NRD_SDK_DIAGNOSTICS
#include "Renderer/NrdRelaxD3D12.h"
#endif
#include "Renderer/ToneMap.h"
#include "Scene/Scene.h"
#include "Scene/EmissiveTriangleTable.h"
#include "Shared/Screenshot.h"
#include "TextureSemantic.h"
#include "WorkMeter.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <climits>
#include <deque>
#include <functional>
#include <initializer_list>
#include <optional>
#include <string>
#include <unordered_map>

using namespace DirectX;

// Note that while ComPtr is used to manage the lifetime of resources on the CPU,
// it has no understanding of the lifetime of resources on the GPU. Apps must account
// for the GPU lifetime of resources to avoid destroying objects that may still be
// referenced by the GPU.
// An example of this can be found in the class method: Shutdown().
using Microsoft::WRL::ComPtr;

using PipelineKey = Engine::PipelineKey;
using DescriptorKey = Engine::DescriptorKey;
using RtvKey = Engine::RtvKey;
using DsvKey = Engine::DsvKey;
using PassOperationKey = Engine::PassOperationKey;
using PassConstantsKey = Engine::PassConstantsKey;
using ShaderBytecode = Engine::ShaderBytecode;
using GraphicsPipelineShaderSet = Engine::GraphicsPipelineShaderSet;
using InputLayoutDefinition = Engine::InputLayoutDefinition;
using ForwardPipelineDefinition = Engine::ForwardPipelineDefinition;
using GBufferPipelineDefinition = Engine::GBufferPipelineDefinition;
using DepthPrePassPipelineDefinition = Engine::DepthPrePassPipelineDefinition;
using FullscreenPipelineDefinition = Engine::FullscreenPipelineDefinition;
namespace RootSignatureLayout = Engine::RootSignatureLayout;
namespace RtPbrSurvey { class ConvexVolumeBounds; }

class RtPbrSurveyEngine
{
public:
    static constexpr UINT kMaxDebugTexturePreviewCount = 8;
    static constexpr UINT kMaxDebugTextureThumbnailCount = 4;
    static constexpr UINT kMaxDebugTextureOutputCount =
        kMaxDebugTexturePreviewCount + kMaxDebugTextureThumbnailCount;
    static constexpr UINT kDebugTextureThumbnailWidth = 96;
    static constexpr UINT kDebugTextureThumbnailHeight = 54;

    enum class RenderViewMode
    {
        LightPass = 0,
        GBufferAlbedo,
        GBufferNormal,
        GBufferMaterial,
        GBufferMotionVector,
        GBufferPBRParams,
        GBufferEmissive,
        Depth,
        ReflectionDirection,
        ViewDirection,
        WorldPosition,
        NdotV,
        IblEnvironment,
        IblDiffuseIrradiance,
        IblSpecularPrefilter,
        IblBrdfLut,
        ReflectionRayHit,
        ReflectionRayDistance,
        ReflectionRayNormal,
        ReflectionRayColor,
        ReflectionRayDistanceFade,
        ReflectionContributionStrength,
        ShadowMask,
        TlasDebug,
        ReflectionRayMaterial,
        ReflectionRayEmission,
        ReflectionEvaluatedRadiance,
        ReflectionSpecularEstimate,
        ReflectionResolvedSpecularEstimate,
        ReflectionSpecularVariance,
        ReflectionSpecularConfidence,
        ReflectionSpatialPolicyInputs,
        ReflectionResolvedRadiance,
        ReflectionTemporalValidity,
        ReflectionEvaluatedRadianceDirect,
        ReflectionEvaluatedRadianceIblDiffuse,
        ReflectionEvaluatedRadianceIblSpecular,
        ReflectionEvaluatedRadianceEmissive,
        RayReconstructionSpecularAlbedo,
        RayReconstructionRoughness,
        RayReconstructionSpecularHitDistance,
        DlssInputColor,
        DiffuseEnvironmentVisibility,
    };

    enum class RenderingPath
    {
        Forward = 0,
        Deferred,
        PathTracing,
    };

    struct LightingParams
    {
        std::vector<RtPbrSurvey::DirectLight> lights = {RtPbrSurvey::DirectLight{}};
        uint32_t primaryShadowLightId = 1;
        // HDR environment maps are bright, so the default IBL contribution is intentionally modest.
        float iblIntensity = 0.10f;
        bool skyboxEnabled = true;
        bool skyboxPreview = false;
        float skyboxPreviewExposure = 1.0f;
        bool directLightEnabled = true;
        bool diffuseIblEnabled = true;
        bool specularIblEnabled = true;
        bool emissiveEnabled = true;
        float emissiveMultiplier = 1.0f;
        // Per-scene emissive calibration by material name. Empty unless a
        // scene preset or config declares overrides; names that do not
        // resolve against the loaded scene are ignored.
        struct EmissiveOverride
        {
            std::string materialName;
            float emissiveFactor[3] = {1.0f, 1.0f, 1.0f};
            float emissiveScale = 1.0f;
            // When non-empty, the emissive texture is borrowed from the
            // named material instead of the material's own. A material
            // without an emissive texture emits nothing in this renderer,
            // so a textureless material can only gain emission this way.
            std::string emissiveTextureFromMaterial;
        };
        std::vector<EmissiveOverride> emissiveOverrides;
        float iblDebugMip = 0.0f;
        float iblDebugExposure = 0.25f;
    };

    struct MaterialParams
    {
        float roughnessFactor = 1.0f;
        float metallicFactor = 1.0f;
        float ambientOcclusionFactor = 1.0f;
        float emissiveScale = 1.0f;
        bool updateVolume = false;
        float transmissionIor = 1.5f;
        Engine::VolumeAbsorptionParameters volumeAbsorption;
    };

    using Scene = Engine::Scene;
    using CameraState = Engine::CameraState;

    static constexpr UINT kMaxInstanceCount = 1000;
    static constexpr UINT kSpecularPrefilterMipCount = 6;

    using InstanceData = Engine::InstanceData;

    struct ToneMapParams
    {
        int operatorIndex = 0; // 0: None, 1: Reinhard, 2: ACES, 3: ACES RRT/ODT
        float exposure = 1.0f;
        float paperWhiteNits = 300.0f;
        float maxDisplayNits = 1000.0f;
    };

    struct PixelPickResult
    {
        bool valid = false;
        int screenX = 0;
        int screenY = 0;
        float depthNdc = 0.0f;
        UINT objectId = 0;
        XMFLOAT4 albedo = {0.0f, 0.0f, 0.0f, 1.0f};
        XMFLOAT3 normal = {0.0f, 0.0f, 0.0f};
        UINT materialId = 0;
        float metallic = 0.0f;
        float roughness = 0.0f;
        float ambientOcclusion = 0.0f;
        XMFLOAT3 emissive = {0.0f, 0.0f, 0.0f};
        float shadowMask = 1.0f;
        XMFLOAT3 worldPos = {0.0f, 0.0f, 0.0f};
        XMFLOAT3 viewDir = {0.0f, 0.0f, 0.0f};
        XMFLOAT3 reflectionDir = {0.0f, 0.0f, 0.0f};
        bool reflectionHit = false;
        float reflectionHitResult = 0.0f;
        XMFLOAT3 reflectionHitWorldPos = {0.0f, 0.0f, 0.0f};
    };

    struct ShadowSettings
    {
        bool enabled = true;
        float normalBias = 0.01f;
        float rayTMin = 0.001f;
        float rayTMax = 10000.0f;
        bool softShadowEnabled = true;
        int sampleCount = 8;
        float lightAngularRadius = 0.1f;
        float jitterStrength = 2.0f;
    };

    struct HybridReflectionSettings
    {
        bool enabled = true;
        bool materialGateEnabled = false;
        float maxRoughness = 0.35f;
        float minMetallic = 0.0f;
        bool hitOverlayEnabled = false;
        int hitOverlayMode = 0;
        float hitOverlayIntensity = 0.2f;
        int hitNormalSource = 0;
        bool contributionEnabled = false;
        float contributionIntensity = 0.25f;
        float contributionMaxDistance = 20.0f;
        bool stochasticSamplingEnabled = false;
        bool estimatorConstantIncidentRadianceEnabled = false;
        float temporalHistoryWeight = 0.0f;
        float temporalNoiseStrength = 0.0f;
        bool rejectedPixelNeighborhoodEnabled = false;
        bool surfaceVarianceFilterEnabled = false;
        bool spatiotemporalSpatialPolicyEnabled = false;
        bool varianceGuidedTemporalEnabled = false;
        // Diagnostic-only evidence override. Changing it must preserve history for decay measurement.
        bool confidenceForceStableEvidence = false;
        bool mirrorEnvironmentOcclusionEnabled = false;
        bool roughEnvironmentOcclusionEnabled = false;
        bool roughEnvironmentOcclusionForceMask = false;
        bool roughEnvironmentRadianceWeighted = false;
        bool roughEnvironmentIntegrateRgb = false;
        bool roughEnvironmentSpatialFilter = false;
    };

    enum class PathTracingDebugOutput
    {
        Albedo = 0,
        WorldNormal,
        Emissive,
        Radiance,
        VolumeBoundaries,
        VolumeStatus,
        VolumeOutgoingDirection,
        VolumeExitPosition,
        VolumeTransmittance,
        ThinShadowStatus,
        ThinPrimaryReflection,
        ThinPrimaryTransmission,
        OtherPrimaryPaths,
    };

    struct PathTracingSettings
    {
        bool accumulate = true;
        UINT samplesPerFrame = 1;
        bool pixelCenterPrimary = false;
        bool resetSamplingSequenceOnCameraMotion = false;
        bool denoiserDistanceDiagnostics = false;
        bool nrdPreview = false;
        Engine::PathTracingReconstructionBackend reconstructionBackend =
            Engine::PathTracingReconstructionBackend::Legacy;
        bool reconstructionDiagnostics = false;
        // Built-in SVGF backend parameters (Phase 1: combined radiance).
        UINT svgfHistoryCap = 32;
        UINT svgfIterations = 5;
        float svgfSigmaLuminance = 4.0f;
        Engine::TemporalUpscalerQualityMode rrQualityMode = Engine::TemporalUpscalerQualityMode::Native;
        bool rrContinuous = false;
        bool rrThinExperiment = false;
        bool rrSmoothVolumeExperiment = false;
        bool rrRoughVolumeExperiment = false;
        bool rrTransmissionMotionExperiment = false;
        bool rrPlanarReflectionPsr = false;
        UINT rrGlassGuideMode = 0;
        UINT maxBounces = 8;
        bool primaryGlassBounceOverride = false;
        UINT primaryGlassMaxBounces = 16;
        UINT randomSeed = 1;
        bool directLightingEnabled = true;
        bool environmentEnabled = true;
        UINT environmentSamplingMode = 0;
        UINT emissiveSamplingMode = 0;
        bool emissiveEnabled = true;
        float throughputThreshold = 0.0f;
        bool russianRouletteEnabled = false;
        bool russianRouletteRtxgi = false;
        bool russianRouletteLuminanceEarly = false;
        PathTracingDebugOutput debugOutput = PathTracingDebugOutput::Radiance;
    };

    enum class PathTracingResetReason
    {
        Initial = 0,
        Manual,
        Camera,
        Scene,
        Material,
        Lighting,
        RenderSize,
        Settings,
        RenderingPath,
    };

    struct PathTracingRuntimeState
    {
        uint64_t accumulatedSampleCount = 0;
        UINT frameSampleIndex = 0;
        bool historyValid = false;
        bool accumulationPaused = false;
        bool stepPending = false;
        PathTracingResetReason lastResetReason = PathTracingResetReason::Initial;

        const char* ResetReasonText() const;
    };

    struct PathTracingDiagnostics
    {
        UINT emissiveTriangleCount = 0;
        std::string emissiveTableStatus;
        bool gpuTimingAvailable = false;
        float gpuTimeMs = 0.0f;
        Engine::PathTracingReconstructionTimings reconstructionTimings;
        Engine::PathTracingReconstructionPresentation reconstructionPresentation;
        std::string rrLivePhase = "not-built";
        std::string rrLiveFailure;
        uint64_t rrRetainedFrameId = 0;
        bool rrRetainedOutputVerified = false;
        uint64_t rrInputFrameId = 0;
        uint64_t rrCompletedCount = 0;
        uint64_t rrHistoryOutputCount = 0;
        uint64_t nrdHistoryFrameCount = 0;
        uint64_t svgfHistoryFrameCount = 0;
        uint64_t rrContinuousCount = 0;
        uint64_t rrResetCount = 0;
        uint64_t rrCancelledCount = 0;
        uint64_t rrInputRejectionCount = 0;
        bool rrLastReset = true;
        bool rrChainedPacket = false;
        bool rrHistoryDirty = true;
        uint64_t rrFinalFence = 0;
        uint64_t rrOutputRejected = 0;
        uint64_t rrSdkFailures = 0;
        uint64_t rrProductionSerial = 0;
        unsigned int rrWritingSlot = 0;
        unsigned int rrPublishedSlot = 0;
        double rrRetainedAgeMs = 0;
        uint64_t rrLatencyFrameId = 0;
        uint64_t rrInputPolls = 0;
        uint64_t rrOutputPolls = 0;
        double rrInputWaitMs = 0;
        double rrAdmittedWaitMs = 0;
        double rrEvaluateCpuMs = 0;
        double rrOutputWaitMs = 0;
        double rrPacketMs = 0;
        Engine::PathTracingReconstructionPlan completedReconstructionPlan;
        uint64_t primarySamplesPerFrame = 0;
        uint64_t maxPathSegmentsPerFrame = 0;
        uint64_t maxRayQueriesPerFrame = 0;
        double primarySamplesPerSecond = 0.0;
        bool nrdPreviewBuilt = false;
        bool thinTransmissionActive = false;
        Engine::NrdRelaxPresentationStatus nrdPresentationStatus = Engine::NrdRelaxPresentationStatus::Native;
        std::string nrdFailureReason;
        bool nrdEvaluationRecorded = false;
        UINT nrdRecordedDispatches = 0;
        UINT nrdPreparedDispatches = 0;
        UINT nrdPlannedDispatches = 0;
        UINT nrdFailureCount = 0;
    };

    struct SpecularDebugLineSettings
    {
        bool enabled = true;
        float lineLength = 1.0f;
        bool showViewRay = true;
        bool showNormal = true;
        bool showReflection = true;
    };

    struct UiFrameContext
    {
        int frameIndex;
        float cpuFrameTime;
        UINT renderWidth;
        UINT renderHeight;
        UINT outputWidth;
        UINT outputHeight;
        bool rayTracingSupported;
        const wchar_t* rayTracingTierName;
        int rayTracingTierRaw;
        bool pathTracingSupported;
        bool pathTracingExecutionAvailable;
        const char* pathTracingStatusText;
        PathTracingRuntimeState pathTracingRuntimeState;
        PathTracingDiagnostics pathTracingDiagnostics;
        bool temporalUpscalerAvailable;
        const char* temporalUpscalerBackendName;
        const char* temporalUpscalerStatusText;
        bool temporalUpscalerOutputAvailable;
        Engine::StreamlineEvaluateResult temporalUpscalerLastEvaluateResult;
        Engine::StreamlineDlssDiagnostics dlssDiagnostics;
        bool rayReconstructionAvailable;
        const char* rayReconstructionBackendName;
        const char* rayReconstructionStatusText;
        Engine::RayReconstructionDiagnostics rayReconstructionDiagnostics;
        UINT temporalJitterSampleIndex;
        XMFLOAT2 temporalJitterHalton;
        XMFLOAT2 temporalJitterOffsetPixels;
        const std::vector<MyDx12Util::GpuWorkMeter::CheckPoint>& gpuCheckPoints;
        float renderGraphDocumentCpuMs = 0.0f;
    };

    using UiRenderHandler = std::function<void(ID3D12GraphicsCommandList*)>;
    using UpdateHandler = std::function<void()>;

    static constexpr UINT kSwapChainBufferCount = 2;
    static constexpr DXGI_FORMAT kSwapChainFormat = DXGI_FORMAT_R10G10B10A2_UNORM;

    RtPbrSurveyEngine(GraphicsDevice& graphicsDevice);

    void RequestResize(UINT width, UINT height);
    // Restricts scene buffers and final tone mapping; (0,0,0,0) restores full-window output.
    void SetSceneViewport(UINT x, UINT y, UINT width, UINT height);
    void Initialize(UINT width, UINT height);
    void RunFrame(const UiRenderHandler& uiRenderHandler, bool advanceFrame = true);
    const RtPbrSurvey::RendererCpuTiming& CpuFrameTiming() const { return m_cpuFrameTimer.Completed(); }
    const DXGI_ADAPTER_DESC1& AdapterDescription() const { return m_graphicsDevice.AdapterDescription(); }
    bool IsHdr10OutputActive() const
    {
        return m_hdrOutputPolicy.settings.currentSwapChainColorSpace == kHdr10ColorSpace;
    }
    void SetRasterBenchmarkMode(bool enabled) { m_rasterBenchmarkMode = enabled; }
    void SetBenchmarkPipelineStats(bool enabled, bool reverse)
    {
        m_benchmarkPipelineStats = enabled;
        m_reverseGeometryDrawOrder = reverse;
    }
    bool GBufferStatisticsAvailable() const { return m_gbufferStatisticsAvailable; }
    const D3D12_QUERY_DATA_PIPELINE_STATISTICS& GBufferStatistics() const { return m_gbufferStatistics; }
    void SetDepthPrepass(bool enabled) { m_depthPrepassEnabled = enabled; }
    void SetGeometryInstancing(bool enabled) { m_geometryInstancing = enabled; }
    bool GeometryInstancingEnabled() const { return m_geometryInstancing; }
    void SetConstantGBufferBenchmark(bool enabled) { m_constantGBufferBenchmark = enabled; }
    void SetVSyncEnabled(bool enabled) { m_vSyncEnabled = enabled; }
    void SetPresentTearingEnabled(bool enabled) { m_graphicsDevice.SetPresentTearingEnabled(enabled); }
    bool VSyncEnabled() const { return m_vSyncEnabled; }
    bool TearingSupported() const { return m_graphicsDevice.TearingSupported(); }
    uint64_t RrImagesPresented() const { return m_rrImagesPresented; }
    bool LastPresentUsedRr() const { return m_lastPresentUsedRr; }
    UINT LastPresentInterval() const { return m_graphicsDevice.LastPresentInterval(); }
    UINT LastPresentFlags() const { return m_graphicsDevice.LastPresentFlags(); }
    void Shutdown();
    void SetScene(const Scene& scene);
    // Replaces the particle system rendered by the particle pass. The
    // upload is recorded on an internal command list and waited on, so
    // this is a scene-load-time call, not a per-frame one.
    void SetParticleSystem(const RtPbrSurvey::ParticleSystemSettings& settings);
    using ParticleGpuProducer = std::function<void(ID3D12GraphicsCommandList&, ID3D12Resource&, ID3D12Resource&, UINT)>;
    void SetParticleGpuProducer(ParticleGpuProducer producer);
    void SetParticleCells(bool enabled) { m_particleCells = enabled; }
    void SetParticleArrows(bool enabled, float width = 2.0f, bool depthTest = true,
                           float lengthScale = 1.0f, float maxLength = 0.0f)
    {
        m_particleArrows = enabled;
        m_particleArrowWidth = width;
        m_particleArrowDepthTest = depthTest;
        m_particleArrowLengthScale = lengthScale;
        m_particleArrowMaxLength = maxLength;
    }
#ifdef RTPBRSURVEY_WATER_SURFACE
    struct FluidDebugGlyph
    {
        bool enabled = false;
        UINT capacity = 0;
        std::uint64_t dataVersion = 0;
        Engine::ParticleDrawDesc draw;
    };
    static constexpr UINT FluidDebugGlyphCount = 6;
    using FluidStepProducer = std::function<bool(ID3D12GraphicsCommandList&)>;
    using FluidDebugProducer = std::function<void(UINT, ID3D12GraphicsCommandList&, ID3D12Resource&, ID3D12Resource&, UINT)>;
    void SetFluidGpuProducers(FluidStepProducer step, FluidDebugProducer debug);
    void SetFluidDebugGlyphs(const std::array<FluidDebugGlyph, FluidDebugGlyphCount>& glyphs, bool depthTest);
    // Blocking readback for CLI validation only. No readback in normal rendering.
    std::optional<UINT> ReadFluidDebugInstanceCount(UINT field);
    UINT FluidDebugGlyphCapacity(UINT field) const { return m_fluidDebugPasses.at(field).Capacity(); }
    bool SupportsFluidDebugPresentation() const;
    void SetWaterMeshSettings(const Engine::WaterMeshSettings& settings);
    void SetWaterDensityDebug(const Engine::WaterDensityDebugDesc& desc, const Engine::ProceduralGridDesc& grid)
    {
        m_waterDensityDebug = desc;
        m_waterDensityGrid = grid;
    }
    void SetWaterSurfaceEnabled(bool enabled) { m_waterSurfaceEnabled = enabled; }
    void SetWaterPathTracingEnabled(bool enabled, bool dirty)
    {
        m_waterMeshDirty |= dirty || enabled != m_waterPathTracingEnabled;
        m_waterPathTracingEnabled = enabled;
    }
#endif
    void SetProceduralGridSettings(const Engine::ProceduralGridDesc& settings) { m_proceduralGridSettings = settings; }
    void SetCamera(const CameraState& camera);
#ifdef RTPBRSURVEY_NRD_SDK_DIAGNOSTICS
    void SetNrdContinuousCameraHistory(bool enabled);
    void SetNrdFailureInjectionForDiagnostics(bool initialization, UINT afterFrames);
    void SetNrdPrepassProfileForDiagnostics(const std::string& profile);
    void SetNrdAntilagDisabledForDiagnostics(bool disabled);
    void SetPathTracingReferenceComponentForDiagnostics(const std::string& component);
#endif
    const CameraState& GetCamera() const;
    const Scene& GetDebugWireframeScene() const { return m_scene; }
    UINT GetDebugWireframeInstanceCount() const { return GetVisibleCubeCount(); }
    XMFLOAT4X4 GetDebugWireframeViewProjection() const;
    const std::vector<InstanceData>& GetDebugWireframeInstances() const;
    void ReloadSceneResources(const Scene& scene);
    void CloseSceneResources();
    UiFrameContext GetUiFrameContext() const;
    float CpuFrameTimeMs() const { return m_cpuFrameTime; }
    Engine::RenderGraphDocument CaptureRenderGraphDocument() const;
    void RequestRenderGraphBarrierDiagnostics() { m_renderGraphBarrierDiagnosticsRequested = true; }
    const Engine::RenderGraphDocument* LatestRenderGraphBarrierDocument() const;
    const Engine::DebugResourceViewRegistry& GetDebugResourceViewRegistry() const
    {
        return m_debugResourceViewRegistry;
    }
    const std::vector<Engine::RenderGraphBarrierEvent>& GetRenderGraphBarrierEvents() const;
    std::vector<Engine::RenderGraphBarrierDiagnostic> GetRenderGraphBarrierDiagnostics() const;
    bool HasRenderGraphBarrierEvents() const;
    void SetUpdateHandler(UpdateHandler handler);
    void SetNonblockingFrameAcquisition(bool enabled) { m_nonblockingFrameAcquisition = enabled; }
    bool AcquireFrameResources(bool wait = false);
    void ApplyPendingParticleSettings();
    uint64_t FrameAcquisitionDeferrals() const { return m_frameAcquisitionDeferrals; }
    uint64_t FrameAcquisitionPolls() const { return m_frameAcquisitionPolls; }
    uint64_t FrameAcquisitionFallbackWaits() const { return m_frameAcquisitionFallbackWaits; }
    void ReadCompletedFrameData(bool verifiedProduction = false);
    void SetRrEagerProduction(bool enabled) { m_rrEagerProduction = enabled; }
    void SetRrSafeInputs(bool enabled) { m_rrSafeInputs = enabled; }
    void SetRrChainedSchedule(bool enabled) { m_rrChainedSchedule = enabled; }
    void SetRrSeparateCompletionFence(bool enabled) { m_rrSeparateCompletionFence = enabled; }
    void SetPathTracingClassifiedShadows(bool enabled) { m_pathTracingClassifiedShadows = enabled; }
    void SetPathTracingClassifiedPathRays(bool enabled) { m_pathTracingClassifiedPathRays = enabled; }
#ifdef RTPBRSURVEY_PT_VERTEX_BENCHMARK
    void ConfigurePtVertexBenchmark(bool logEveryFrame);
    bool FinishPtVertexBenchmarkBlock();
#endif
    void SetRrVerifiedPresent(bool enabled) { m_rrVerifiedPresent = enabled; }
    bool HasPendingVerifiedRrFrame() const;
    bool WaitForVerifiedRrProduction();
    void SetRrRecoveryFault(Engine::RrRecoveryFault fault)
    {
        m_rrRecoveryFault = fault;
    }
    void SetLightingParams(const LightingParams& params);
    const LightingParams& GetLightingParams() const { return m_lightingParams; }
    void SetShadowSettings(const ShadowSettings& settings);
    const ShadowSettings& GetShadowSettings() const { return m_shadowSettings; }
    void SetTemporalUpscalerSettings(const Engine::TemporalUpscalerSettings& settings);
    const Engine::TemporalUpscalerSettings& GetTemporalUpscalerSettings() const { return m_temporalUpscalerSettings; }
    void SetRayReconstructionSettings(const Engine::RayReconstructionSettings& settings);
    const Engine::RayReconstructionSettings& GetRayReconstructionSettings() const { return m_rayReconstructionSettings; }
    void SetHybridReflectionSettings(const HybridReflectionSettings& settings);
    const HybridReflectionSettings& GetHybridReflectionSettings() const { return m_hybridReflectionSettings; }
    void SetPathTracingSettings(const PathTracingSettings& settings);
    const PathTracingSettings& GetPathTracingSettings() const { return m_pathTracingSettings; }
    const PathTracingRuntimeState& GetPathTracingRuntimeState() const { return m_pathTracingRuntimeState; }
    void ResetPathTracingAccumulation();
    void SetPathTracingAccumulationPaused(bool paused);
    void StepPathTracingFrame();
    void ResetHybridReflectionHistoryForDiagnostics();
    void SetMaterialParams(UINT materialIndex, const MaterialParams& params);
    void SetRenderingPath(RenderingPath renderingPath);
    RenderingPath GetRenderingPath() const { return m_renderingPath; }
    void SetLightingPassDebugGradient(bool enabled);
    bool GetLightingPassDebugGradient() const { return m_lightingPassDebugGradientEnabled; }
    void SetBackBufferClearColor(const std::array<float, 4>& color);
    const std::array<float, 4>& GetBackBufferClearColor() const { return m_backBufferClearColor; }
    void SetDisplayInstanceCount(int count);
    void SetToneMapParams(const ToneMapParams& params);
    Engine::MaterialHighlightSettings& MaterialHighlight() { return m_toneMapPass.settings.highlight; }
    ToneMapParams GetToneMapParams() const
    {
        return {m_toneMapPass.settings.operatorIndex,
                m_toneMapPass.settings.exposure,
                m_toneMapPass.settings.paperWhiteNits,
                m_toneMapPass.settings.maxDisplayNits};
    }
    void SetRenderViewMode(RenderViewMode mode);
    RenderViewMode GetRenderViewMode() const { return m_debugViewSettings.renderViewMode; }
    const char* GetDiffuseEnvironmentVisibilityStatus() const;
    bool IsDiffuseEnvironmentVisibilityActive() const;
    void SetDiffuseEnvironmentVisibilitySettings(const RtPbrSurvey::DiffuseEnvironmentVisibilitySettings& settings);
    const RtPbrSurvey::DiffuseEnvironmentVisibilitySettings& GetDiffuseEnvironmentVisibilitySettings() const
    {
        return m_diffuseEnvironmentVisibilitySettings;
    }
    void SetDepthVisualizationSettings(const Engine::DepthVisualizationSettings& settings);
    const Engine::DepthVisualizationSettings& GetDepthVisualizationSettings() const
    {
        return m_depthVisualizationSettings;
    }
    Engine::DepthVisualizationSettings GetDefaultDepthVisualizationSettings() const;
    void SetDebugTexturePreviewEnabled(bool enabled);
    bool IsDebugTexturePreviewEnabled() const;
    ID3D12Resource* GetDebugTexturePreviewResource(UINT previewIndex = 0) const;
    void SetDebugTexturePreviewSource(const std::string& source);
    const std::string& GetDebugTexturePreviewSource() const { return m_debugTexturePreviewSources[0]; }
    void SetDebugTexturePreviewSettings(const Engine::DebugTexturePreviewSettings& settings);
    const Engine::DebugTexturePreviewSettings& GetDebugTexturePreviewSettings() const
    {
        return m_debugTexturePreviewSettings[0];
    }
    void SetDebugTexturePreviewCount(UINT previewCount);
    void SetDebugTexturePreviewActiveSlots(UINT activeSlotMask);
    void SetDebugTexturePreviewUpdateSlots(UINT updateSlotMask);
    UINT GetDebugTexturePreviewCount() const;
    void ConfigureDebugTexturePreview(UINT previewIndex,
                                      const std::string& source,
                                      const Engine::DebugTexturePreviewSettings& settings);
    void ConfigureDebugBufferPreview(UINT previewIndex,
                                     const Engine::DebugResourceViewDescriptor& descriptor,
                                     const Engine::DebugTexturePreviewSettings& settings);
    void SetDebugTexturePreviewSemantic(Engine::DebugTexturePreviewSemantic semantic);
    void SetDebugTexturePreviewChannel(Engine::DebugTexturePreviewChannel channel);
    void SetDebugTexturePreviewExposure(float exposure);
    void SetDebugTexturePreviewScale(float scale);
    void SetDebugTexturePreviewOffset(float offset);
    void SetDebugTexturePreviewNearestSampling(bool nearestSampling);
    void SetRequestHdrDump(bool request);
    void RequestReflectionHdrDiagnosticCapture(const Engine::ReflectionHdrDiagnosticRoi& roi);
    std::optional<Engine::ReflectionHdrDiagnosticFrame> ConsumeReflectionHdrDiagnosticFrame();
    void RequestScreenshot(RtPbrSurvey::ScreenshotRequest request);
    std::optional<RtPbrSurvey::ScreenshotResult> ConsumeScreenshotResult();
    std::optional<RtPbrSurvey::ScreenshotResult> ConsumeScreenshotResult(std::uint64_t requestId);
    std::optional<RtPbrSurvey::ScreenshotResult> ConsumeScreenshotResultExcept(std::uint64_t requestId);
    std::optional<RtPbrSurvey::ScreenshotResult> ConsumeScreenshotResultExcept(const std::vector<std::uint64_t>& requestIds);
    bool IsScreenshotCaptureIdle() const;
    bool FinalizeAnimatedGif(std::string& error);
    void AbortAnimatedGif();
    bool BeginMp4Session(std::string& error, const std::optional<RtPbrSurvey::ScreenshotRegion>& region = std::nullopt);
    bool CanAcceptMp4Capture() const;
    Engine::ScreenshotReadbackPoolStatus GetMp4ReadbackStatus() const;
    Engine::Mp4WorkerStatus GetMp4WorkerStatus() const { return m_mp4Encoder.GetStatus(); }
    bool SetMp4DiagnosticAppendDelay(unsigned int milliseconds) { return m_mp4Encoder.SetDiagnosticAppendDelay(milliseconds); }
    bool PollFinalizeMp4(std::string& error, bool& completed,
                         std::optional<std::uint64_t> endTimestamp100ns = std::nullopt);
    void AbortMp4();
    void ReloadEnvironmentResources(const Engine::ProceduralEnvironmentSettings& settings);
    void RequestPixelPick(int screenX, int screenY);
    const PixelPickResult& GetPixelPickResult() const { return m_pixelPickResult; }
    void SetSpecularDebugLineSettings(const SpecularDebugLineSettings& settings);
    const SpecularDebugLineSettings& GetSpecularDebugLineSettings() const { return m_specularDebugLineSettings; }
    RtPbrSurvey::DebugLineHandle AddDebugLine(const RtPbrSurvey::DebugLineDesc& desc);
    bool UpdateDebugLine(RtPbrSurvey::DebugLineHandle handle, const RtPbrSurvey::DebugLineDesc& desc);
    void SetCompositeDebugLinesAfterToneMap(bool enabled) { m_compositeDebugLinesAfterToneMap = enabled; }
    void RemoveDebugLine(RtPbrSurvey::DebugLineHandle handle);
    void ClearDebugLines();

private:
    static constexpr UINT kFrameCount = kSwapChainBufferCount;
    static constexpr UINT kTextureWidth = 256;
    static constexpr UINT kTextureHeight = 256;
    static constexpr UINT kTexturePixelSize = 4; // The number of bytes used to represent a pixel in the texture.
    static constexpr UINT kEnvironmentMapCubeSize = 128;
    static constexpr UINT kDiffuseIrradianceCubeSize = 32;
    static constexpr UINT kSpecularPrefilterCubeSize = 128;
    static constexpr UINT kBrdfLutSize = 256;

    struct PassKeyNames
    {
        // Pipeline keys identify GPU pipeline state selection. These names are registered with PSO creation and
        // later referenced by passes that need that bound state.
        struct Pipeline
        {
            static constexpr const char* Forward = "Forward";
            static constexpr const char* DepthPrePass = "DepthPrePass";
            static constexpr const char* GBuffer = "GBuffer";
            static constexpr const char* Lighting = "Lighting";
            static constexpr const char* LightingDebugGradient = "LightingDebugGradient";
            static constexpr const char* ReflectionEvaluate = "ReflectionEvaluate";
            static constexpr const char* RayReconstructionRoughness = "RayReconstructionRoughness";
            static constexpr const char* RayReconstructionSpecularAlbedo = "RayReconstructionSpecularAlbedo";
            static constexpr const char* RayReconstructionSpecularHitDistance =
                "RayReconstructionSpecularHitDistance";
            static constexpr const char* TemporalReflection = "TemporalReflection";
            static constexpr const char* EdgeAwareSpatialReflection = "EdgeAwareSpatialReflection";
            static constexpr const char* ToneMap = "ToneMap";
            static constexpr const char* GBufferDebug = "GBufferDebug";
            static constexpr const char* HybridReflection = "HybridReflection";
            static constexpr const char* ReflectionRayHitDebug = "ReflectionRayHitDebug";
            static constexpr const char* RayQueryShadow = "RayQueryShadow";
            static constexpr const char* SpecularDebugRayQuery = "SpecularDebugRayQuery";
            static constexpr const char* RayQueryTlasDebug = "RayQueryTlasDebug";
            static constexpr const char* ShadowMaskDebug = "ShadowMaskDebug";
            static constexpr const char* DiffuseEnvironmentVisibilityDebug = "DiffuseEnvironmentVisibilityDebug";
            static constexpr const char* DebugLine = "DebugLine";
            static constexpr const char* DebugTexturePreview = "DebugTexturePreview";
            static constexpr const char* DebugBufferPreview = "DebugBufferPreview";
        };

        struct Descriptor
        {
            static constexpr const char* TextureTable = "TextureTable";
            static constexpr const char* InstanceBufferSrv = "InstanceBufferSrv";
            static constexpr const char* MaterialBufferSrv = "MaterialBufferSrv";
            static constexpr const char* MaterialBufferRawSrv = "MaterialBufferRawSrv";
            static constexpr const char* EnvironmentMapSrv = "EnvironmentMapSrv";
            static constexpr const char* CameraCbv = "CameraCbv";
            static constexpr const char* LightCbv = "LightCbv";
            static constexpr const char* GBufferAlbedoSrv = "GBufferAlbedoSrv";
            static constexpr const char* ToneMapSceneColorSrv = "ToneMapSceneColorSrv";
            static constexpr const char* ShadowMaskSrv = "ShadowMaskSrv";
            static constexpr const char* DiffuseEnvironmentVisibilitySrv = "DiffuseEnvironmentVisibilitySrv";
            static constexpr const char* ShadowMaskUav = "ShadowMaskUav";
            static constexpr const char* ReflectionRayHitSrv = "ReflectionRayHitSrv";
            static constexpr const char* ReflectionRayColorSrv = "ReflectionRayColorSrv";
            static constexpr const char* ReflectionRayMaterialSrv = "ReflectionRayMaterialSrv";
            static constexpr const char* ReflectionRayEmissionSrv = "ReflectionRayEmissionSrv";
            static constexpr const char* RoughEnvironmentRgbSrv = "RoughEnvironmentRgbSrv";
            static constexpr const char* ReflectionEvaluatedRadianceSrv = "ReflectionEvaluatedRadianceSrv";
            static constexpr const char* ReflectionSpecularEstimateSrv = "ReflectionSpecularEstimateSrv";
            static constexpr const char* ReflectionRoughnessSrv = "ReflectionRoughnessSrv";
            static constexpr const char* ReflectionSpecularAlbedoSrv = "ReflectionSpecularAlbedoSrv";
            static constexpr const char* ReflectionSpecularHitDistanceSrv = "ReflectionSpecularHitDistanceSrv";
            static constexpr const char* ReflectionResolvedRadianceHistorySrv =
                "ReflectionResolvedRadianceHistorySrv";
            static constexpr const char* ReflectionResolvedRadianceCurrentSrv =
                "ReflectionResolvedRadianceCurrentSrv";
            static constexpr const char* ReflectionDenoisedRadianceSrv = "ReflectionDenoisedRadianceSrv";
            static constexpr const char* ReflectionHistoryDepthSrv = "ReflectionHistoryDepthSrv";
            static constexpr const char* ReflectionHistoryNormalSrv = "ReflectionHistoryNormalSrv";
            static constexpr const char* ReflectionResolvedSpecularEstimateHistorySrv =
                "ReflectionResolvedSpecularEstimateHistorySrv";
            static constexpr const char* ReflectionResolvedSpecularEstimateCurrentSrv =
                "ReflectionResolvedSpecularEstimateCurrentSrv";
            static constexpr const char* ReflectionSpecularMomentsHistorySrv =
                "ReflectionSpecularMomentsHistorySrv";
            static constexpr const char* ReflectionSpecularMomentsCurrentSrv =
                "ReflectionSpecularMomentsCurrentSrv";
            static constexpr const char* ReflectionSpecularConfidenceHistorySrv =
                "ReflectionSpecularConfidenceHistorySrv";
            static constexpr const char* ReflectionSpecularConfidenceCurrentSrv =
                "ReflectionSpecularConfidenceCurrentSrv";
            static constexpr const char* ReflectionRayHitUav = "ReflectionRayHitUav";
            static constexpr const char* TlasDebugUav = "TlasDebugUav";
            static constexpr const char* AccelerationStructureSrv = "AccelerationStructureSrv";
            static constexpr const char* DebugTexturePreviewSourceSrv = "DebugTexturePreviewSourceSrv";
        };

        struct Rtv
        {
            static constexpr const char* BackBuffer = "BackBuffer";
            static constexpr const char* GBufferAlbedo = "GBufferAlbedo";
            static constexpr const char* GBufferNormal = "GBufferNormal";
            static constexpr const char* GBufferMaterial = "GBufferMaterial";
            static constexpr const char* GBufferMotionVector = "GBufferMotionVector";
            static constexpr const char* GBufferPBRParams = "GBufferPBRParams";
            static constexpr const char* GBufferEmissive = "GBufferEmissive";
            static constexpr const char* GBufferObjectId = "GBufferObjectId";
            static constexpr const char* LightPass = "LightPass";
            static constexpr const char* ReflectionEvaluatedRadiance = "ReflectionEvaluatedRadiance";
            static constexpr const char* ReflectionSpecularEstimate = "ReflectionSpecularEstimate";
            static constexpr const char* ReflectionRoughness = "ReflectionRoughness";
            static constexpr const char* ReflectionSpecularAlbedo = "ReflectionSpecularAlbedo";
            static constexpr const char* ReflectionSpecularHitDistance = "ReflectionSpecularHitDistance";
            static constexpr const char* ReflectionResolvedRadianceCurrent = "ReflectionResolvedRadianceCurrent";
            static constexpr const char* ReflectionHistoryDepthCurrent = "ReflectionHistoryDepthCurrent";
            static constexpr const char* ReflectionHistoryNormalCurrent = "ReflectionHistoryNormalCurrent";
            static constexpr const char* ReflectionResolvedSpecularEstimateCurrent =
                "ReflectionResolvedSpecularEstimateCurrent";
            static constexpr const char* ReflectionSpecularMomentsCurrent = "ReflectionSpecularMomentsCurrent";
            static constexpr const char* ReflectionSpecularConfidenceCurrent =
                "ReflectionSpecularConfidenceCurrent";
            static constexpr const char* ReflectionDenoisedRadiance = "ReflectionDenoisedRadiance";
            static constexpr const char* TemporalUpscalerSceneColor = "TemporalUpscalerSceneColor";
            static constexpr const char* DebugTexturePreview = "DebugTexturePreview";
        };

        struct Dsv
        {
            static constexpr const char* Depth = "Depth";
        };

        // Operation keys identify command recording behavior. Keep them conceptually separate from Pipeline:
        // a pass may share an operation with another pass while using a different pipeline, or use no pipeline at all.
        struct Operation
        {
            static constexpr const char* Clear = "Clear";
            static constexpr const char* PathTracingHistoryClear = "PathTracingHistoryClear";
            static constexpr const char* PathTracing = "PathTracing";
            static constexpr const char* NrdConversion = "NrdConversion";
            static constexpr const char* RrConversion = "RrConversion";
            static constexpr const char* PtRrValidation = "PtRrValidation";
            static constexpr const char* PtRrEvaluate = "PtRrEvaluate";
            static constexpr const char* NrdReconstruction = "NrdReconstruction";
            static constexpr const char* NrdAdmission = "NrdAdmission";
            static constexpr const char* NrdRelax = "NrdRelax";
            static constexpr const char* NrdComposition = "NrdComposition";
            static constexpr const char* SvgfTemporal = "SvgfTemporal";
            static constexpr const char* SvgfAtrous = "SvgfAtrous";
            static constexpr const char* DepthPrePass = "DepthPrePass";
            static constexpr const char* GBuffer = "GBuffer";
            static constexpr const char* Forward = "Forward";
            static constexpr const char* Lighting = "Lighting";
            static constexpr const char* LightingDebugGradient = "LightingDebugGradient";
            static constexpr const char* ReflectionEvaluate = "ReflectionEvaluate";
            static constexpr const char* RayReconstructionRoughness = "RayReconstructionRoughness";
            static constexpr const char* RayReconstructionSpecularAlbedo = "RayReconstructionSpecularAlbedo";
            static constexpr const char* RayReconstructionSpecularHitDistance =
                "RayReconstructionSpecularHitDistance";
            static constexpr const char* TemporalReflection = "TemporalReflection";
            static constexpr const char* DlssRayReconstruction = "DlssRayReconstruction";
            static constexpr const char* EdgeAwareSpatialReflection = "EdgeAwareSpatialReflection";
            static constexpr const char* ToneMap = "ToneMap";
            static constexpr const char* TemporalUpscaler = "TemporalUpscaler";
            static constexpr const char* DebugDump = "DebugDump";
            static constexpr const char* ReflectionHdrDiagnostic = "ReflectionHdrDiagnostic";
            static constexpr const char* PixelPick = "PixelPick";
            static constexpr const char* GBufferDebug = "GBufferDebug";
            static constexpr const char* ShadowMaskDebug = "ShadowMaskDebug";
            static constexpr const char* DebugLine = "DebugLine";
            static constexpr const char* Particle = "Particle";
            static constexpr const char* FluidSimulation = "FluidSimulation";
            static constexpr const char* FluidDebugPresentation = "FluidDebugPresentation";
            static constexpr const char* ProceduralGrid = "ProceduralGrid";
            static constexpr const char* HybridReflection = "HybridReflection";
            static constexpr const char* ReflectionRayHitDebug = "ReflectionRayHitDebug";
            static constexpr const char* RayQueryShadow = "RayQueryShadow";
            static constexpr const char* SpecularDebugRayQuery = "SpecularDebugRayQuery";
            static constexpr const char* RayQueryTlasDebug = "RayQueryTlasDebug";
            static constexpr const char* ImGui = "ImGui";
            static constexpr const char* Screenshot = "Screenshot";
            static constexpr const char* DebugTexturePreview = "DebugTexturePreview";
        };

        struct Constants
        {
            static constexpr const char* ToneMap = "ToneMap";
            static constexpr const char* GBufferDebugTarget = "GBufferDebugTarget";
            static constexpr const char* ReflectionRayHitDebugTarget = "ReflectionRayHitDebugTarget";
            static constexpr const char* TemporalReflection = "TemporalReflection";
            static constexpr const char* ReflectionSampling = "ReflectionSampling";
            static constexpr const char* DebugTexturePreview = "DebugTexturePreview";
        };
    };

    using Pipe = PassKeyNames::Pipeline;
    using Desc = PassKeyNames::Descriptor;
    using RtvName = PassKeyNames::Rtv;
    using DsvName = PassKeyNames::Dsv;
    using Op = PassKeyNames::Operation;
    using ConstName = PassKeyNames::Constants;

    static constexpr UINT kTextureDescriptorCapacity = 512;
    static constexpr DXGI_FORMAT kBackBufferFormat = kSwapChainFormat;

    static constexpr UINT kInstanceBufferCount = kFrameCount;
    static constexpr UINT kMaterialBufferCount = 2;
    // Procedural environment reloads keep the previous descriptor table alive until its fence retires.
    // Each table is env / diffuse irradiance / specular prefilter / BRDF LUT, plus m_brdfLut owns one SRV.
    static constexpr UINT kEnvironmentDescriptorTableSize = 4;
    static constexpr UINT kEnvironmentDescriptorTableCapacity = 8;
    static constexpr UINT kEnvironmentMapDescriptorCount =
        kEnvironmentDescriptorTableSize * kEnvironmentDescriptorTableCapacity + 1;
    static constexpr UINT kConstantBufferCount = kFrameCount;
    static constexpr UINT kLightConstantBufferCount = kFrameCount;

    // Fixed SRV slots after the counted arrays (GBuffer SRVs, etc.).
    // Must be allocated in enum order, immediately after the GBuffer SRVs.
    enum PersistentSrvSlot : UINT
    {
        DepthStencilSrvSlot,
        LightPassColorSrvSlot,
        TemporalUpscalerSceneColorSrvSlot,

        PersistentSrvSlotCount,
    };
    static constexpr UINT kShadowMaskDescriptorCount = 3; // Shadow SRV/UAV + diffuse visibility SRV table alias.
    static constexpr UINT kReflectionRayHitDescriptorCount =
        8; // Hit SRV/UAV + Color SRV/UAV + Material SRV/UAV + Emission SRV/UAV
    static constexpr UINT kReflectionEvaluatedRadianceDescriptorCount =
        6; // Evaluated radiance + specular estimate + roughness + specular albedo + hit distance + denoised SRVs
    static constexpr UINT kReflectionResolvedRadianceDescriptorCount = 2;  // One SRV per physical history slot
    static constexpr UINT kReflectionAuxiliaryHistoryDescriptorCount = 4;  // Depth + normal, two slots each
    static constexpr UINT kReflectionEstimatorHistoryDescriptorCount = 4;  // Resolved estimate + moments, two slots each
    enum PathTracingGuideTexture : UINT
    {
        PathTracingGuideNormalRoughness,
        PathTracingGuideViewZ,
        PathTracingGuideMotionVectors,
        PathTracingGuideAlbedo,
        PathTracingGuideDiffuseRadianceHitT,
        PathTracingGuideSpecularRadianceHitT,
        PathTracingGuideCurrentFrameRadiance,
        PathTracingGuideMaterialF0Metallic,
        PathTracingGuideStableRadiance,
        PathTracingGuideBackgroundRadiance,
        PathTracingGuideSecondaryRayData,
        PathTracingGuidePhysicalDiffuse,
        PathTracingGuidePhysicalSpecular,
        PathTracingGuidePrimaryContinuation,
        PathTracingGuideSecondarySurfaceDistance,
        PathTracingGuideDenoiserDiffuseDirection,
        PathTracingGuideDenoiserSpecularDirection,
        PathTracingGuideDenoiserDiffuseDistance,
        PathTracingGuideDenoiserSpecularDistance,
        PathTracingGuideDenoiserPrimaryPosition,
#ifdef RTPBRSURVEY_NRD_CONVERSION_DIAGNOSTICS
        PathTracingGuideNrdDiffuseCandidate,
        PathTracingGuideNrdSpecularCandidate,
        PathTracingGuideNrdConversionDiagnostics,
        PathTracingGuideNrdNormalRoughness,
        PathTracingGuideNrdViewZ,
        PathTracingGuideNrdValidity,
#ifdef RTPBRSURVEY_NRD_RECONSTRUCTION_DIAGNOSTICS
        PathTracingGuideNrdTiles,
        PathTracingGuideNrdReconstructedSpecular,
        PathTracingGuideNrdReconstructedDiffuse,
        PathTracingGuideNrdInputDiffuse,
        PathTracingGuideNrdInputSpecular,
        PathTracingGuideNrdInputViewZ,
        PathTracingGuideNrdInputAdmission,
#ifdef RTPBRSURVEY_NRD_SDK_DIAGNOSTICS
        PathTracingGuideNrdOutputDiffuse,
        PathTracingGuideNrdOutputSpecular,
        PathTracingGuideNrdDiffuseFactor,
        PathTracingGuideNrdSpecularFactor,
        PathTracingGuideNrdSceneColor,
        PathTracingGuideNrdCompositionDiagnostics,
#endif
#endif
#endif
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
        PathTracingGuideRrColor,
        PathTracingGuideRrDiffuseAlbedo,
        PathTracingGuideRrSpecularAlbedo,
        PathTracingGuideRrNormal,
        PathTracingGuideRrRoughness,
        PathTracingGuideRrLinearDepth,
        PathTracingGuideRrMotion,
        PathTracingGuideRrHitDistance,
        PathTracingGuideRrStatus,
        PathTracingGuideRrOutput,
        PathTracingGuideRrOutputAlternate,
#endif
        PathTracingGuideTextureCount,
    };
    static constexpr UINT kPathTracingDescriptorCount =
        2 * (2 + PathTracingGuideTextureCount); // Accumulation, scene color, and guide textures: SRV + UAV each
    static constexpr UINT kTlasDescriptorCount = 1;       // TLAS SRV

    // Descriptor allocation order is tracked by DescriptorHeapHandle.
    // Current persistent descriptors: GBuffer SRVs, depth SRV, LightPass SRV, temporal upscaler output SRV,
    // TLAS SRV, environment map SRVs, texture table, instance buffers, material buffer, constant buffers.
    // ShadowMask descriptors live in a StagedDescriptorAllocator whose GPU
    // copies are staged into a reserved range of the main shader-visible heap.
    static constexpr UINT kMainHeapDescriptorCount = kTextureDescriptorCapacity + kInstanceBufferCount +
                                                      kMaterialBufferCount + kEnvironmentMapDescriptorCount +
                                                      kConstantBufferCount + kLightConstantBufferCount +
                                                      Engine::GBuffer::kCount + PersistentSrvSlotCount +
                                                      kReflectionRayHitDescriptorCount +
                                                      kReflectionEvaluatedRadianceDescriptorCount +
                                                      kReflectionResolvedRadianceDescriptorCount +
                                                      kReflectionAuxiliaryHistoryDescriptorCount +
                                                      kReflectionEstimatorHistoryDescriptorCount +
                                                      kPathTracingDescriptorCount +
                                                      kTlasDescriptorCount;
    static constexpr UINT kStagedDescriptorReservedCount = 64;

    static constexpr int kGpuWorkMeterQueryCount = 100;

    struct alignas(256) ConstantBuffer
    {
        XMFLOAT4X4 viewProjection;
        XMFLOAT4X4 prevViewProjection;
        XMFLOAT4X4 invViewProjection;
        XMFLOAT3 cameraPosition = {0.0f, 0.0f, 0.0f};
        float padding = 0.0f;
        XMFLOAT2 motionVectorValueOffset = {};
        XMFLOAT2 motionVectorJitterCancellationNdc = {};
    };

    struct alignas(256) LightingConstants
    {
        XMFLOAT3 lightDirection = {0.0f, 1.0f, -1.0f};
        float iblIntensity = 0.10f;
        XMFLOAT3 lightColor = {1.0f, 1.0f, 1.0f};
        float diffuseIntensity = 1.0f;
        XMFLOAT4 backgroundColor = {0.0f, 0.2f, 0.4f, 1.0f};
        float skyboxEnabled = 1.0f;
        float skyboxPreview = 0.0f;
        float skyboxPreviewExposure = 1.0f;
        float lightPassDebugViewMode = 0.0f;
        float directLightEnabled = 1.0f;
        float diffuseIblEnabled = 1.0f;
        float specularIblEnabled = 1.0f;
        float emissiveEnabled = 1.0f;
        float iblDebugMip = 0.0f;
        float iblDebugExposure = 0.25f;
        float rayTracingSupported = 0.0f;
        float shadowMaskBlurEnabled = 0.0f;
        float reflectionHitOverlayEnabled = 0.0f;
        float reflectionHitOverlayIntensity = 0.2f;
        float reflectionHitOverlayMode = 0.0f;
        float reflectionContributionEnabled = 0.0f;
        float reflectionContributionIntensity = 0.25f;
        float reflectionContributionMaxDistance = 20.0f;
        uint32_t lightCount = 0;
        uint32_t primaryShadowLightIndex = RtPbrSurvey::kNoShadowLight;
        std::array<RtPbrSurvey::LightGpuData, RtPbrSurvey::kMaxDirectLights> lights = {};
        float reflectionRayNormalBias = 0.0f;
        uint32_t reflectionLightSamplingEnabled = 0;
        uint32_t reflectionLightSamplingFrame = 0;
        uint32_t mirrorEnvironmentOcclusionEnabled = 0;
        uint32_t roughEnvironmentOcclusionEnabled = 0;
        uint32_t roughEnvironmentIntegrateRgb = 0;
        uint32_t roughEnvironmentSpatialFilter = 0;
    };

    static_assert(offsetof(LightingConstants, lightCount) == 120);
    static_assert(offsetof(LightingConstants, primaryShadowLightIndex) == 124);
    static_assert(offsetof(LightingConstants, lights) == 128);
    static_assert(offsetof(LightingConstants, reflectionRayNormalBias) == 1152);
    static_assert(offsetof(LightingConstants, mirrorEnvironmentOcclusionEnabled) == 1164);
    static_assert(sizeof(LightingConstants) == 1280);

    LightingConstants MakeLightingConstants() const;
    bool IsRoughEnvironmentOcclusionActive() const;
    bool IsForcedMirrorEnvironmentOcclusionActive() const;

    struct ConstantBufferResource
    {
        ComPtr<ID3D12Resource> buffer;
        DescriptorHeapHandle cbv;
        UINT8* mappedData = nullptr;
    };

    struct FrameResource
    {
        ComPtr<ID3D12CommandAllocator> commandAllocator;
        ComPtr<ID3D12GraphicsCommandList> commandList;
        ComPtr<ID3D12Resource> instanceBuffer;
        ComPtr<ID3D12Resource> emissiveTriangleBuffer;
        UINT emissiveTriangleCapacity = 0;
        uint64_t emissiveTriangleVersion = 0;
        DescriptorAllocation instanceBufferSrv;
        InstanceData* pSrvDataBegin = nullptr;
        ComPtr<ID3D12Resource> tlasInstanceBuffer;
        ConstantBufferResource cameraCB;
        ConstantBufferResource lightCB;
#ifdef RTPBRSURVEY_NRD_RECONSTRUCTION_DIAGNOSTICS
        ComPtr<ID3D12Resource> nrdReconstructionConstants;
        void* nrdReconstructionMapped = nullptr;
#endif
        UINT64 fenceValue = 0;
        std::vector<MyDx12Util::GpuWorkMeter::CheckPoint> gpuWorkMeterCheckPoints;
        ComPtr<ID3D12QueryHeap> gbufferStatisticsHeap;
        ComPtr<ID3D12Resource> gbufferStatisticsReadback;
        bool gbufferStatisticsPending = false;
        Engine::PathTracingReconstructionPlan reconstructionPlan;
    };

    static constexpr UINT kSwapChainRTVCount = kFrameCount;
    static constexpr UINT kGBufferRTVBaseIndex = kSwapChainRTVCount;
    static constexpr UINT kLightPassRTVIndex = kGBufferRTVBaseIndex + Engine::GBuffer::kCount;
    static constexpr UINT kReflectionEvaluatedRadianceRTVIndex = kLightPassRTVIndex + 1;
    static constexpr UINT kReflectionSpecularEstimateRTVIndex = kReflectionEvaluatedRadianceRTVIndex + 1;
    static constexpr UINT kReflectionRoughnessRTVIndex = kReflectionSpecularEstimateRTVIndex + 1;
    static constexpr UINT kReflectionSpecularAlbedoRTVIndex = kReflectionRoughnessRTVIndex + 1;
    static constexpr UINT kReflectionSpecularHitDistanceRTVIndex = kReflectionSpecularAlbedoRTVIndex + 1;
    static constexpr UINT kReflectionResolvedRadianceRTVBaseIndex = kReflectionSpecularHitDistanceRTVIndex + 1;
    static constexpr UINT kReflectionHistoryDepthRTVBaseIndex = kReflectionResolvedRadianceRTVBaseIndex + 2;
    static constexpr UINT kReflectionHistoryNormalRTVBaseIndex = kReflectionHistoryDepthRTVBaseIndex + 2;
    static constexpr UINT kReflectionResolvedSpecularEstimateRTVBaseIndex = kReflectionHistoryNormalRTVBaseIndex + 2;
    static constexpr UINT kReflectionSpecularMomentsRTVBaseIndex =
        kReflectionResolvedSpecularEstimateRTVBaseIndex + 2;
    static constexpr UINT kReflectionSpecularConfidenceRTVBaseIndex = kReflectionSpecularMomentsRTVBaseIndex + 2;
    static constexpr UINT kReflectionDenoisedRadianceRTVIndex = kReflectionSpecularConfidenceRTVBaseIndex + 2;
    static constexpr UINT kTemporalUpscalerSceneColorRTVIndex = kReflectionDenoisedRadianceRTVIndex + 1;
    static constexpr UINT kDebugTexturePreviewRTVBaseIndex = kTemporalUpscalerSceneColorRTVIndex + 1;
    static constexpr UINT kRTVDescriptorCount = kDebugTexturePreviewRTVBaseIndex + kMaxDebugTextureOutputCount;

    struct DebugViewSettings
    {
        RenderViewMode renderViewMode = RenderViewMode::LightPass;
        bool requestHdrDump = false;
        bool hdrDumpPending = false;

        bool IsGBufferDebugView() const
        {
            return renderViewMode != RenderViewMode::LightPass &&
                   renderViewMode != RenderViewMode::DlssInputColor &&
                   renderViewMode != RenderViewMode::DiffuseEnvironmentVisibility &&
                   renderViewMode != RenderViewMode::ReflectionRayHit &&
                   renderViewMode != RenderViewMode::ReflectionRayDistance &&
                   renderViewMode != RenderViewMode::ReflectionRayNormal &&
                   renderViewMode != RenderViewMode::ReflectionRayColor &&
                   renderViewMode != RenderViewMode::ReflectionRayMaterial &&
                   renderViewMode != RenderViewMode::ReflectionRayEmission &&
                   renderViewMode != RenderViewMode::ReflectionRayDistanceFade &&
                   renderViewMode != RenderViewMode::ReflectionContributionStrength &&
                   renderViewMode != RenderViewMode::ShadowMask &&
                   renderViewMode != RenderViewMode::TlasDebug &&
                   renderViewMode != RenderViewMode::ReflectionEvaluatedRadiance &&
                   renderViewMode != RenderViewMode::ReflectionSpecularEstimate &&
                   renderViewMode != RenderViewMode::ReflectionResolvedSpecularEstimate &&
                   renderViewMode != RenderViewMode::ReflectionSpecularVariance &&
                   renderViewMode != RenderViewMode::ReflectionSpecularConfidence &&
                   renderViewMode != RenderViewMode::ReflectionSpatialPolicyInputs &&
                   renderViewMode != RenderViewMode::ReflectionResolvedRadiance &&
                   renderViewMode != RenderViewMode::ReflectionTemporalValidity &&
                   renderViewMode != RenderViewMode::ReflectionEvaluatedRadianceDirect &&
                   renderViewMode != RenderViewMode::ReflectionEvaluatedRadianceIblDiffuse &&
                   renderViewMode != RenderViewMode::ReflectionEvaluatedRadianceIblSpecular &&
                   renderViewMode != RenderViewMode::ReflectionEvaluatedRadianceEmissive &&
                   renderViewMode != RenderViewMode::RayReconstructionSpecularAlbedo &&
                   renderViewMode != RenderViewMode::RayReconstructionRoughness &&
                   renderViewMode != RenderViewMode::RayReconstructionSpecularHitDistance &&
                   !IsLightPassDebugView();
        }
        bool IsLightPassDebugView() const
        {
            return renderViewMode == RenderViewMode::ReflectionDirection ||
                   renderViewMode == RenderViewMode::ViewDirection ||
                   renderViewMode == RenderViewMode::WorldPosition ||
                   renderViewMode == RenderViewMode::NdotV ||
                   renderViewMode == RenderViewMode::IblEnvironment ||
                   renderViewMode == RenderViewMode::IblDiffuseIrradiance ||
                   renderViewMode == RenderViewMode::IblSpecularPrefilter ||
                   renderViewMode == RenderViewMode::IblBrdfLut;
        }
        UINT GetGBufferDebugTarget() const
        {
            assert(IsGBufferDebugView());
            return static_cast<UINT>(renderViewMode) - static_cast<UINT>(RenderViewMode::GBufferAlbedo);
        }
        UINT GetReflectionRayHitDebugTarget() const
        {
            assert(renderViewMode == RenderViewMode::ReflectionRayHit ||
                   renderViewMode == RenderViewMode::ReflectionRayDistance ||
                   renderViewMode == RenderViewMode::ReflectionRayNormal ||
                   renderViewMode == RenderViewMode::ReflectionRayColor ||
                   renderViewMode == RenderViewMode::ReflectionRayMaterial ||
                   renderViewMode == RenderViewMode::ReflectionRayEmission ||
                   renderViewMode == RenderViewMode::ReflectionRayDistanceFade ||
                   renderViewMode == RenderViewMode::ReflectionContributionStrength ||
                   renderViewMode == RenderViewMode::ReflectionEvaluatedRadiance ||
                   renderViewMode == RenderViewMode::ReflectionSpecularEstimate ||
                   renderViewMode == RenderViewMode::ReflectionResolvedSpecularEstimate ||
                   renderViewMode == RenderViewMode::ReflectionSpecularVariance ||
                   renderViewMode == RenderViewMode::ReflectionSpecularConfidence ||
                   renderViewMode == RenderViewMode::ReflectionSpatialPolicyInputs ||
                   renderViewMode == RenderViewMode::ReflectionResolvedRadiance ||
                   renderViewMode == RenderViewMode::ReflectionTemporalValidity ||
                   renderViewMode == RenderViewMode::ReflectionEvaluatedRadianceDirect ||
                   renderViewMode == RenderViewMode::ReflectionEvaluatedRadianceIblDiffuse ||
                   renderViewMode == RenderViewMode::ReflectionEvaluatedRadianceIblSpecular ||
                   renderViewMode == RenderViewMode::ReflectionEvaluatedRadianceEmissive ||
                   renderViewMode == RenderViewMode::RayReconstructionSpecularAlbedo ||
                   renderViewMode == RenderViewMode::RayReconstructionRoughness ||
                   renderViewMode == RenderViewMode::RayReconstructionSpecularHitDistance);
            if (renderViewMode == RenderViewMode::ReflectionRayHit)
            {
                return 0u;
            }
            if (renderViewMode == RenderViewMode::ReflectionRayDistance)
            {
                return 1u;
            }
            if (renderViewMode == RenderViewMode::ReflectionRayNormal)
            {
                return 2u;
            }
            if (renderViewMode == RenderViewMode::ReflectionRayColor)
            {
                return 3u;
            }
            if (renderViewMode == RenderViewMode::ReflectionRayMaterial)
            {
                return 6u;
            }
            if (renderViewMode == RenderViewMode::ReflectionRayEmission)
            {
                return 8u;
            }
            if (renderViewMode == RenderViewMode::ReflectionEvaluatedRadiance)
            {
                return 7u;
            }
            if (renderViewMode == RenderViewMode::ReflectionSpecularEstimate)
            {
                return 7u;
            }
            if (renderViewMode == RenderViewMode::ReflectionResolvedSpecularEstimate)
            {
                return 14u;
            }
            if (renderViewMode == RenderViewMode::ReflectionSpecularVariance)
            {
                return 15u;
            }
            if (renderViewMode == RenderViewMode::ReflectionSpecularConfidence)
            {
                return 16u;
            }
            if (renderViewMode == RenderViewMode::ReflectionSpatialPolicyInputs)
            {
                return 17u;
            }
            if (renderViewMode == RenderViewMode::ReflectionResolvedRadiance)
            {
                return 7u;
            }
            if (renderViewMode == RenderViewMode::ReflectionTemporalValidity)
            {
                return 13u;
            }
            if (renderViewMode == RenderViewMode::ReflectionEvaluatedRadianceDirect)
            {
                return 9u;
            }
            if (renderViewMode == RenderViewMode::ReflectionEvaluatedRadianceIblDiffuse)
            {
                return 10u;
            }
            if (renderViewMode == RenderViewMode::ReflectionEvaluatedRadianceIblSpecular)
            {
                return 11u;
            }
            if (renderViewMode == RenderViewMode::ReflectionEvaluatedRadianceEmissive)
            {
                return 12u;
            }
            if (renderViewMode == RenderViewMode::RayReconstructionSpecularAlbedo)
            {
                return 18u;
            }
            if (renderViewMode == RenderViewMode::RayReconstructionRoughness)
            {
                return 19u;
            }
            if (renderViewMode == RenderViewMode::RayReconstructionSpecularHitDistance)
            {
                return 20u;
            }
            return renderViewMode == RenderViewMode::ReflectionRayDistanceFade ? 4u : 5u;
        }
    };

    // Pipeline objects.
    GraphicsDevice& m_graphicsDevice;
    bool m_vSyncEnabled = true;
    UINT m_width = 0;
    UINT m_height = 0;
    Engine::SceneViewport m_sceneViewport;
    Engine::SceneViewport ResolvedSceneViewport() const
    {
        return Engine::ResolveSceneViewport(m_sceneViewport, m_width, m_height);
    }
    Engine::TemporalUpscalerQualityMode m_ptRrRenderQuality = Engine::TemporalUpscalerQualityMode::Native;
    UINT m_renderWidth = 0;
    UINT m_renderHeight = 0;
    float m_aspectRatio = 0.0f;
    UINT m_temporalFrameIndex = 0;
    UINT m_reflectionTemporalFrameIndex = 0;
    UINT m_temporalJitterSampleIndex = 0;
    XMFLOAT2 m_temporalJitterHalton = {};
    XMFLOAT2 m_jitterOffsetPixels = {};
    XMFLOAT2 m_previousJitterOffsetPixels = {};
    XMFLOAT4X4 m_jitterFreeViewProjection = {};
    XMFLOAT4X4 m_jitterFreePrevViewProjection = {};
    std::wstring m_assetsPath;
    std::wstring m_shaderPath;
    CD3DX12_VIEWPORT m_viewport;
    CD3DX12_RECT m_scissorRect;
    CD3DX12_VIEWPORT m_renderViewport;
    CD3DX12_RECT m_renderScissorRect;
    Engine::GBuffer m_gbuffer;
    ComPtr<ID3D12Resource> m_renderTargets[kFrameCount];
    ComPtr<ID3D12Resource> m_depthStencil;
    ComPtr<ID3D12Resource> m_lightPassRenderTarget;
    ComPtr<ID3D12Resource> m_reflectionEvaluatedRadiance;
    ComPtr<ID3D12Resource> m_reflectionSpecularEstimate;
    ComPtr<ID3D12Resource> m_reflectionRoughness;
    ComPtr<ID3D12Resource> m_reflectionSpecularAlbedo;
    ComPtr<ID3D12Resource> m_reflectionSpecularHitDistance;
    ComPtr<ID3D12Resource> m_reflectionResolvedRadiance[2];
    ComPtr<ID3D12Resource> m_reflectionHistoryDepth[2];
    ComPtr<ID3D12Resource> m_reflectionHistoryNormal[2];
    ComPtr<ID3D12Resource> m_reflectionResolvedSpecularEstimate[2];
    ComPtr<ID3D12Resource> m_reflectionSpecularMoments[2];
    ComPtr<ID3D12Resource> m_reflectionSpecularConfidence[2];
    ComPtr<ID3D12Resource> m_reflectionDenoisedRadiance;
    ComPtr<ID3D12Resource> m_temporalUpscalerSceneColor;
    ComPtr<ID3D12Resource> m_pathTracingAccumulation;
    ComPtr<ID3D12Resource> m_pathTracingSceneColor;
    std::array<ComPtr<ID3D12Resource>, PathTracingGuideTextureCount> m_pathTracingGuideTextures;
    std::array<ComPtr<ID3D12Resource>, kMaxDebugTextureOutputCount> m_debugTexturePreviews;
    ComPtr<ID3D12Resource> m_shadowMask;
    ComPtr<ID3D12Resource> m_diffuseEnvironmentVisibility;
    Engine::DiffuseEnvironmentVisibilityPass m_diffuseEnvironmentVisibilityPass;
    RtPbrSurvey::DiffuseEnvironmentVisibilitySettings m_diffuseEnvironmentVisibilitySettings;
    ComPtr<ID3D12Resource> m_reflectionRayHit;
    ComPtr<ID3D12Resource> m_reflectionRayColor;
    ComPtr<ID3D12Resource> m_reflectionRayMaterial;
    ComPtr<ID3D12Resource> m_reflectionRayEmission;
    ComPtr<ID3D12Resource> m_roughEnvironmentRgb;
    DescriptorHeapHandle m_roughEnvironmentRgbSrv;
    DescriptorHeapHandle m_roughEnvironmentRgbUav;
    DescriptorHeapHandle m_reflectionRayHitSrv;
    DescriptorHeapHandle m_reflectionRayHitUav;
    DescriptorHeapHandle m_reflectionRayColorSrv;
    DescriptorHeapHandle m_reflectionRayColorUav;
    DescriptorHeapHandle m_reflectionRayMaterialSrv;
    DescriptorHeapHandle m_reflectionRayMaterialUav;
    DescriptorHeapHandle m_reflectionRayEmissionSrv;
    DescriptorHeapHandle m_reflectionRayEmissionUav;
    DescriptorHeapHandle m_depthStencilSrv;
    DescriptorHeapHandle m_lightPassColorSrv;
    DescriptorHeapHandle m_temporalUpscalerSceneColorSrv;
    DescriptorHeapHandle m_pathTracingAccumulationSrv;
    DescriptorHeapHandle m_pathTracingAccumulationUav;
    D3D12_CPU_DESCRIPTOR_HANDLE m_pathTracingAccumulationClearUav = {};
    DescriptorHeapHandle m_pathTracingSceneColorSrv;
    DescriptorHeapHandle m_pathTracingSceneColorUav;
    D3D12_CPU_DESCRIPTOR_HANDLE m_pathTracingSceneColorClearUav = {};
    std::array<DescriptorHeapHandle, PathTracingGuideTextureCount> m_pathTracingGuideTextureSrvs;
    std::array<DescriptorHeapHandle, PathTracingGuideTextureCount> m_pathTracingGuideTextureUavs;
    std::array<D3D12_CPU_DESCRIPTOR_HANDLE, PathTracingGuideTextureCount> m_pathTracingGuideTextureClearUavs = {};
    std::array<DescriptorHeapHandle, kMaxDebugTextureOutputCount> m_debugTexturePreviewSrvs;
    UINT m_debugTexturePreviewActiveSlotMask = 0;
    UINT m_debugTexturePreviewUpdateSlotMask = 0;
    std::array<std::string, kMaxDebugTextureOutputCount> m_debugTexturePreviewSources = {
        kLightPassRenderTargetResourceName,
        kLightPassRenderTargetResourceName,
        kLightPassRenderTargetResourceName,
        kLightPassRenderTargetResourceName,
        kLightPassRenderTargetResourceName,
        kLightPassRenderTargetResourceName,
        kLightPassRenderTargetResourceName,
        kLightPassRenderTargetResourceName,
        kLightPassRenderTargetResourceName,
        kLightPassRenderTargetResourceName,
        kLightPassRenderTargetResourceName,
        kLightPassRenderTargetResourceName,
    };
    std::array<bool, kMaxDebugTextureOutputCount> m_debugTexturePreviewBufferSources = {};
    std::array<std::string, kMaxDebugTextureOutputCount> m_debugTexturePreviewSourceDescriptorNames;
    std::array<Engine::DebugTexturePreviewSettings, kMaxDebugTextureOutputCount> m_debugTexturePreviewSettings;
    Engine::DebugResourceViewRegistry m_debugResourceViewRegistry;
    DescriptorHeapHandle m_reflectionEvaluatedRadianceSrv;
    DescriptorHeapHandle m_reflectionSpecularEstimateSrv;
    DescriptorHeapHandle m_reflectionRoughnessSrv;
    DescriptorHeapHandle m_reflectionSpecularAlbedoSrv;
    DescriptorHeapHandle m_reflectionSpecularHitDistanceSrv;
    DescriptorHeapHandle m_reflectionResolvedRadianceSrv[2];
    DescriptorHeapHandle m_reflectionHistoryDepthSrv[2];
    DescriptorHeapHandle m_reflectionHistoryNormalSrv[2];
    DescriptorHeapHandle m_reflectionResolvedSpecularEstimateSrv[2];
    DescriptorHeapHandle m_reflectionSpecularMomentsSrv[2];
    DescriptorHeapHandle m_reflectionSpecularConfidenceSrv[2];
    DescriptorHeapHandle m_reflectionDenoisedRadianceSrv;
    StagedDescriptorRange m_shadowMaskRange;
    StagedDescriptorRange m_diffuseEnvironmentVisibilityRange;

    StagedDescriptorAllocator m_stageAllocator;

    bool m_pathTracingClassifiedShadows = false;
    bool m_pathTracingClassifiedPathRays = false;
    Engine::AccelerationStructureResources m_accelerationStructures;

    ComPtr<ID3D12RootSignature> m_rootSignature;
    ComPtr<ID3D12RootSignature> m_proceduralEnvRootSignature;
    ComPtr<ID3D12RootSignature> m_hybridReflectionRootSignature;
    ComPtr<ID3D12RootSignature> m_pathTracingRootSignature;
    ComPtr<ID3D12RootSignature> m_nrdConversionRootSignature;
    ComPtr<ID3D12PipelineState> m_nrdConversionPipeline;
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
    ComPtr<ID3D12RootSignature> m_rrConversionRootSignature;
    ComPtr<ID3D12PipelineState> m_rrConversionPipeline;
    bool m_rrConversionRecorded = false;
    UINT m_rrConversionHostGate = 6;
    uint64_t m_rrConversionFrameId = 0;
    uint32_t m_rrConversionSampleStartIndex = 0;
    Engine::PathTracingReconstructionInputs m_rrConversionInputs;
    std::unique_ptr<Engine::PathTracingRrLive> m_ptRrLive;
    std::array<std::vector<Engine::InstanceData>, 2> m_rrInstancePoses;
    std::array<uint64_t, 2> m_rrInstancePoseFrameIds = {};
#endif
    ComPtr<ID3D12RootSignature> m_nrdReconstructionRootSignature;
    ComPtr<ID3D12PipelineState> m_nrdReconstructionPipeline;
    ComPtr<ID3D12RootSignature> m_nrdAdmissionRootSignature;
    ComPtr<ID3D12PipelineState> m_nrdAdmissionPipeline;
#ifdef RTPBRSURVEY_NRD_SDK_DIAGNOSTICS
    std::unique_ptr<Engine::NrdRelaxD3D12> m_nrdGpu;
    Engine::NrdSdkFrame m_nrdPreviousFrame;
    bool m_nrdContinuousCameraHistory = false;
    Engine::NrdPrepassSettings m_nrdPrepass;
    std::string m_nrdPrepassProfile = "control";
    bool m_nrdAntilagDisabled = false;
    UINT m_pathTracingReferenceComponent = 0;
    std::string m_pathTracingReferenceComponentName;
    bool m_nrdComposedOutputValid = false;
    std::string m_nrdFailureReason;
    UINT m_nrdPreparedDispatches = 0;
    UINT m_nrdPlannedDispatches = 0;
    UINT m_nrdFailureCount = 0;
    bool m_nrdInjectInitializationFailure = false;
    UINT m_nrdInjectFailureAfterFrames = UINT_MAX;
    UINT m_nrdLastDispatchCount = 0;
    bool m_nrdLastEvaluationAttempted = false;
    bool m_nrdLastEvaluationRecorded = false;
    ComPtr<ID3D12RootSignature> m_nrdCompositionRootSignature;
    ComPtr<ID3D12PipelineState> m_nrdCompositionPipeline;
    UINT m_nrdFrameIndex = 0;
#endif
    ComPtr<ID3D12RootSignature> m_rayQueryShadowRootSignature;
    ComPtr<ID3D12RootSignature> m_specularDebugRayQueryRootSignature;
    ComPtr<ID3D12RootSignature> m_rayQueryTlasDebugRootSignature;
    ComPtr<ID3D12RootSignature> m_lightingRootSignature; // not used in this sample but created for future use

    ComPtr<ID3D12PipelineState> m_proceduralEnvPipeline;
    ComPtr<ID3D12PipelineState> m_hybridReflectionPipeline;
    ComPtr<ID3D12PipelineState> m_pathTracingPipeline;
    ComPtr<ID3D12PipelineState> m_pathTracingThinShadowPipeline;
    ComPtr<ID3D12PipelineState> m_pathTracingNativePipeline;
    ComPtr<ID3D12PipelineState> m_pathTracingNativeThinShadowPipeline;
    ComPtr<ID3D12PipelineState> m_rayQueryShadowPipeline;
    ComPtr<ID3D12PipelineState> m_specularDebugRayQueryPipeline;
    ComPtr<ID3D12PipelineState> m_rayQueryTlasDebugPipeline;

    ComPtr<ID3D12DescriptorHeap> m_rtvHeap;
    ComPtr<ID3D12DescriptorHeap> m_dsvHeap;

    ComPtr<ID3D12DescriptorHeap> m_heap;                     // CBV/SRV/UAV heap
    SimpleDescriptorHeapAllocator m_descriptorHeapAllocator; // Allocator for CBV/SRV/UAV heap
    ComPtr<ID3D12DescriptorHeap> m_pathTracingClearUavHeap;
    ComPtr<ID3D12DescriptorHeap> m_proceduralEnvUavHeap;
    ComPtr<ID3D12Resource> m_proceduralEnvSettingsBuffer;

    RenderingPath m_renderingPath = RenderingPath::Deferred;
    bool m_lightingPassDebugGradientEnabled = false;
    Engine::RayTracingSupportInfo m_rayTracingSupport;
    Engine::TemporalUpscalerSupportInfo m_temporalUpscalerSupport;
    Engine::TemporalUpscalerSettings m_temporalUpscalerSettings;
    Engine::RayReconstructionSupportInfo m_rayReconstructionSupport;
    Engine::RayReconstructionSettings m_rayReconstructionSettings;
    PathTracingSettings m_pathTracingSettings;
    PathTracingRuntimeState m_pathTracingRuntimeState;
    bool m_pathTracingHistoryClearRequired = true;
    bool m_ptGuidesCurrent = false;
    bool m_ptNrdOnlyGuidesCurrent = false;
    bool m_ptRrDistanceGuidesCurrent = false;
    bool m_pathTracingFrameAdvance = true;
    bool m_pathTracingSampleCommitPending = false;
    uint64_t m_pathTracingProductionFrameId = 0;
    Engine::PathTracingReconstructionProduction m_pathTracingProduction;
    Engine::PathTracingReconstructionHistoryState m_pathTracingReconstructionHistory;
    UINT m_pathTracingPendingSampleCount = 0;
    bool m_pathTracingPendingAccumulate = false;
    bool m_temporalUpscalerHistoryReset = true;
    struct ReflectionHistoryState
    {
        bool valid = false;
        UINT readIndex = 0;
    };
    // Reflection history is independent of swap-chain frame indices and temporal upscaler history.
    // readIndex advances only after a command list containing TemporalReflectionPass is submitted.
    ReflectionHistoryState m_reflectionHistoryState;
    bool m_reflectionHistoryCommitPending = false;
    UINT m_reflectionSamplingFrameIndex = 0;
    bool m_reflectionSamplingCommitPending = false;
    Engine::CameraProjection m_previousCameraProjection = Engine::CameraProjection::Perspective;
    float m_previousCameraFov = 60.0f;
    float m_previousCameraOrthographicHeight = 10.0f;
    float m_previousCameraNearZ = 0.1f;
    float m_previousCameraFarZ = 10000.0f;
    float m_previousCameraAspectRatio = 1.0f;
    DirectX::XMFLOAT3 m_previousCameraUp = {0.0f, 1.0f, 0.0f};
    bool m_cameraProjectionStateInitialized = false;
    bool m_temporalUpscalerOutputAvailable = false;
    Engine::StreamlineEvaluateResult m_temporalUpscalerLastEvaluateResult;
    Engine::ToneMapPass m_toneMapPass;
    Engine::DebugLinePass m_debugLinePass;
    Engine::ParticleRenderPass m_particlePass;
#ifdef RTPBRSURVEY_WATER_SURFACE
    Engine::WaterSurfacePass m_waterSurface;
    bool m_waterSurfaceEnabled = false;
    Engine::WaterMeshPass m_waterMesh;
    Engine::ParticleRenderPass m_waterDensityPass;
    Engine::WaterDensityDebugDesc m_waterDensityDebug;
    Engine::WaterDensityDebugDesc m_waterDensityCache;
    FluidStepProducer m_fluidStepProducer;
    FluidDebugProducer m_fluidDebugProducer;
    std::array<FluidDebugGlyph, FluidDebugGlyphCount> m_fluidDebugGlyphs;
    std::array<Engine::ParticleRenderPass, FluidDebugGlyphCount> m_fluidDebugPasses;
    std::array<std::uint64_t, FluidDebugGlyphCount> m_fluidDebugVersions{};
    std::array<bool, FluidDebugGlyphCount> m_fluidDebugValid{};
    bool m_fluidDebugDepthTest = true;
    bool m_fluidSnapshotValid = false;
    bool m_waterDensityDebugValid = false;
    Engine::ProceduralGridDesc m_waterDensityGrid;
    bool m_waterPathTracingEnabled = false;
    bool m_waterMeshDirty = true;
#endif
    ParticleGpuProducer m_particleGpuProducer;
    RtPbrSurvey::ParticleSystemSettings m_particleSettings;
    bool m_particleSettingsDirty = false;
    bool m_particleArrows = false;
    bool m_particleCells = false;
    bool m_particleArrowDepthTest = true;
    float m_particleArrowWidth = 2.0f;
    float m_particleArrowLengthScale = 1.0f;
    float m_particleArrowMaxLength = 0.0f;
    Engine::ProceduralGridPass m_proceduralGridPass;
    Engine::ProceduralGridDesc m_proceduralGridSettings;
    Engine::SvgfDenoiserPass m_svgfDenoiser;
    bool m_svgfOutputValid = false;
    uint64_t m_svgfHistoryFrameCount = 0;

    ComPtr<ID3D12GraphicsCommandList> m_commandList;
    UINT m_rtvDescriptorSize;
    DXGI_FORMAT m_backBufferFormat = kBackBufferFormat;
    HdrOutputPolicy m_hdrOutputPolicy;
    DebugViewSettings m_debugViewSettings;
    Engine::DepthVisualizationSettings m_depthVisualizationSettings;
    Engine::DebugDumpCapture m_debugDumpCapture;
    bool m_reflectionHdrDiagnosticRequested = false;
    bool m_reflectionHdrDiagnosticPending = false;
    Engine::ReflectionHdrDiagnosticRoi m_reflectionHdrDiagnosticRoi;
    Engine::ReflectionHdrDiagnosticCapture m_reflectionHdrDiagnosticCapture;
    std::optional<Engine::ReflectionHdrDiagnosticFrame> m_reflectionHdrDiagnosticFrame;
    struct PreToneMapCaptureSource
    {
        const char* resourceName = nullptr;
        ID3D12Resource* resource = nullptr;
        bool normalizeAccumulation = false;
    };
    struct PendingScreenshotCapture
    {
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
        Engine::PathTracingReconstructionInputs rrInputs;
        bool rrConversionRecorded = false;
#endif
        RtPbrSurvey::ScreenshotRequest request;
        Engine::ScreenshotReadback readback;
        UINT64 fenceValue = 0;
        UINT64 sequence = 0;
        bool active = false;
        bool detached = false;
    };
    Engine::ScreenshotRequestQueue m_screenshotRequestQueue;
    std::array<PendingScreenshotCapture, 2> m_screenshotCaptures;
    PreToneMapCaptureSource m_screenshotPreToneMapSource = {};
    bool m_resolveNrdScreenshotSourceAtExecution = false;
    UINT64 m_screenshotCaptureSequence = 0;
    UINT64 m_mp4ReadbackAllocations = 0;
    UINT64 m_mp4ReadbackReuses = 0;
    Engine::AnimatedGifEncoder m_animatedGifEncoder;
    Engine::Mp4EncoderWorker m_mp4Encoder;
    std::size_t m_mp4CaptureFrameBytes = 0;
    UINT m_mp4OutputWidth = 0;
    UINT m_mp4OutputHeight = 0;

    // Pixel pick (Ctrl+Click to inspect reflection vector)
    bool m_pixelPickRequested = false;
    bool m_pixelPickPending = false;
    int m_pixelPickScreenX = 0;
    int m_pixelPickScreenY = 0;
    PixelPickResult m_pixelPickResult;
    struct PixelPickReadback
    {
        ComPtr<ID3D12Resource> resource;
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout = {};
    };
    PixelPickReadback m_pixelPickDepthReadback;
    std::array<PixelPickReadback, Engine::GBuffer::kCount> m_pixelPickGBufferReadbacks;
    PixelPickReadback m_pixelPickShadowMaskReadback;

    bool m_specularDebugRayQueryRequested = false;
    bool m_specularDebugRayQueryPending = false;
    ComPtr<ID3D12Resource> m_specularDebugRayQueryResult;
    ComPtr<ID3D12Resource> m_specularDebugRayQueryReadback;

    // Debug line data derived from the picked pixel.
    RtPbrSurvey::DebugLineRegistry m_debugLineRegistry;
    RtPbrSurvey::DebugLineVertexGroups m_debugLineVertices;
    void UpdateDebugLines();

    std::array<float, 4> m_backBufferClearColor = {0.0f, 0.2f, 0.4f, 1.0f};

    DescriptorHeapHandle m_textureTableStart;
    std::vector<UINT> m_texIndex;
    std::array<UINT, Engine::kTextureSemanticCount> m_semanticFallbackTexIndex = {};

    Engine::Scene m_scene;
    std::vector<Engine::Material> m_materialData;
    std::vector<Engine::EmissiveMaterialOverride> m_resolvedEmissiveOverrides;
    LightingParams m_lightingParams;
    ShadowSettings m_shadowSettings;
    HybridReflectionSettings m_hybridReflectionSettings;
    SpecularDebugLineSettings m_specularDebugLineSettings;
    Engine::ProceduralEnvironmentSettings m_environmentSettings;

    ComPtr<ID3D12Resource> m_vertexBuffer;
    Engine::NrdRelaxGeometrySnapshot m_nrdGeometrySnapshot;
    uint64_t m_pathTracingGeometryToken = 0;
    D3D12_VERTEX_BUFFER_VIEW m_vertexBufferView;

    ComPtr<ID3D12Resource> m_indexBuffer;
    D3D12_INDEX_BUFFER_VIEW m_indexBufferView;
    ComPtr<ID3D12Resource> m_meshRangeBuffer;
    ComPtr<ID3D12Resource> m_pathTracingVertexBuffer;
    ComPtr<ID3D12Resource> m_pathTracingIndexBuffer;
    UINT m_pathTracingVertexCount = 0;
#ifdef RTPBRSURVEY_PT_VERTEX_BENCHMARK
    static constexpr UINT kPtVertexWarmupFrames = 120;
    static constexpr UINT kPtVertexBlockFrames = 240;
    struct PtVertexBenchmarkVariant
    {
        ComPtr<ID3D12Resource> vertices;
        ComPtr<ID3D12PipelineState> native;
        ComPtr<ID3D12PipelineState> thinShadows;
    };
    std::array<PtVertexBenchmarkVariant, 3> m_ptVertexBenchmarkVariants;
    std::string m_ptVertexBenchmarkOrder;
    size_t m_ptVertexBenchmarkBlock = 0;
    UINT m_ptVertexBenchmarkFrame = 0;
#endif
    std::vector<Engine::EmissiveTriangleGpu> m_emissiveTriangles;
    std::vector<InstanceData> m_emissiveSourceInstances;
    std::vector<Engine::SceneMaterial> m_emissiveSourceMaterials;
    const Engine::SceneMesh* m_emissiveSourceMesh = nullptr;
    uint64_t m_emissiveTriangleVersion = 0;
    std::string m_emissiveTableStatus = "not-built";
    std::vector<Engine::SceneMesh::Range> m_sceneMeshRanges;
    std::vector<Engine::AccelerationStructureMesh> m_accelerationStructureMeshes;
    mutable std::vector<Engine::SceneGeometryInstanceDraw> m_sceneGeometryDraws;

    UINT m_sceneTextureCount = 0;

    std::vector<ComPtr<ID3D12Resource>> m_texture;
    std::vector<DescriptorAllocation> m_textureSrvs;

    struct EnvironmentDescriptorTable
    {
        DescriptorHeapHandle environment;
        DescriptorHeapHandle diffuseIrradiance;
        DescriptorHeapHandle specularPrefilter;
        DescriptorHeapHandle brdfLut;

        bool IsValid() const
        {
            return environment.IsValid();
        }
    };

    Engine::EnvironmentMap m_environmentMap;
    Engine::EnvironmentMap m_diffuseIrradianceMap;
    Engine::EnvironmentMap m_specularPrefilterMap;
    Engine::BrdfLut m_brdfLut;
    EnvironmentDescriptorTable m_environmentDescriptorTable;
    Engine::DeferredGpuReleaseQueue m_deferredGpuReleaseQueue;

    UINT m_vertexCountPerInstance = 0;
    UINT m_indexCountPerInstance = 0;
    bool m_usesIndexedDraw = false;
    bool m_sceneHasMaterials = false;
    bool m_sceneHasThinTransmission = false;
    bool m_sceneHasAlphaMask = false;
    bool m_sceneHasVolumeTransmission = false;
    std::shared_ptr<RtPbrSurvey::ConvexVolumeBounds> m_importedVolumeBounds;
    std::string m_importedVolumeSceneError;
    std::string m_importedVolumeStatus;
    void RefreshImportedVolumeCameraStatus();
    bool m_sceneHasDoubleSided = false;
    bool m_sceneResourcesAvailable = false;

    int m_displayInstanceCount = static_cast<int>(kMaxInstanceCount);

    Engine::MaterialBuffer m_materialBuffer;

    ConstantBuffer m_constantBufferData;

    std::chrono::steady_clock::time_point m_prevTime;

    // Synchronization objects.
    UINT m_previousFrameIndex;
    UINT m_currentFrameIndex;

    FrameResource m_frameResources[kFrameCount];

    bool m_pendingResize = false;
    UINT m_pendingResizeWidth = 0;
    UINT m_pendingResizeHeight = 0;

    // CPU work meter
    MyDx12Util::WorkMeter m_workMeter;
    float m_cpuFrameTime = 0.f;
    float m_productionRenderGraphDocumentCpuMs = 0.0f;
    float m_renderGraphDocumentCpuMs = 0.0f;
    RtPbrSurvey::RendererCpuTimer m_cpuFrameTimer;
    bool m_rasterBenchmarkMode = false;
    bool m_geometryInstancing = false;
    bool m_constantGBufferBenchmark = false;
    bool m_depthPrepassEnabled = true;
    bool m_benchmarkPipelineStats = false;
    bool m_reverseGeometryDrawOrder = false;
    bool m_gbufferStatisticsAvailable = false;
    D3D12_QUERY_DATA_PIPELINE_STATISTICS m_gbufferStatistics = {};

    // GPU work meter
    MyDx12Util::GpuWorkMeter m_gpuWorkMeter;
    std::vector<MyDx12Util::GpuWorkMeter::CheckPoint> m_completedGpuWorkMeterCheckPoints;
    Engine::PathTracingReconstructionPlan m_completedReconstructionPlan;
    std::vector<Engine::RenderGraphBarrierEvent> m_renderGraphBarrierEvents;
    std::vector<Engine::RenderGraphBarrierEvent> m_completedRenderGraphBarrierEvents;
    Engine::RenderGraphDocument m_completedRenderGraphBarrierDocument;
    bool m_renderGraphBarrierDiagnosticsRequested = false;
    bool m_hasCompletedRenderGraphBarrierEvents = false;
    const UiRenderHandler* m_activeUiRenderHandler = nullptr;
    UpdateHandler m_updateHandler;
    bool m_nonblockingFrameAcquisition = false;
    bool m_frameAcquisitionPending = false;
    UINT64 m_nextFrameSignalValue = 0;
    uint64_t m_frameAcquisitionDeferrals = 0;
    uint64_t m_frameAcquisitionPolls = 0;
    uint64_t m_frameAcquisitionFallbackWaits = 0;
    bool m_rrEagerProduction = true;
    bool m_rrSafeInputs = false;
    bool m_rrChainedSchedule = false;
    bool m_rrSeparateCompletionFence = false;
    bool m_rrVerifiedPresent = false;
    uint64_t m_lastPresentedRrImage = 0;
    uint64_t m_rrImagesPresented = 0;
    bool m_lastPresentUsedRr = false;
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
    ComPtr<ID3D12Fence> m_rrCompletionFence;
    uint64_t m_rrCompletionFenceValue = 0;
    ComPtr<ID3D12CommandAllocator> m_rrProductionAllocator;
    ComPtr<ID3D12GraphicsCommandList> m_rrProductionCommandList;
    uint64_t m_rrProductionAllocatorFence = 0;
    uint64_t m_rrVerifiedFrameFence = 0;
    uint64_t m_rrVerifiedFrameEpoch = 0;
    uint64_t m_rrVerifiedFrameInputId = 0;
    std::unique_ptr<void, decltype(&CloseHandle)> m_rrProductionEvent{nullptr, &CloseHandle};
#endif
    unsigned int m_rrReservedOutputSlot = 0;
    Engine::RrRecoveryFault m_rrRecoveryFault = Engine::RrRecoveryFault::None;
    static constexpr const char* kBackBufferResourceName = "BackBuffer";
    static constexpr const char* kDepthStencilResourceName = "DepthStencil";
    static constexpr const char* kLightPassRenderTargetResourceName = "LightPass.RenderTarget";
    static constexpr const char* kTemporalUpscalerSceneColorResourceName = "TemporalUpscaler.SceneColor";
    static constexpr const char* kEnvironmentMapResourceName = "EnvironmentMap";
    static constexpr const char* kPathTracingAccumulationResourceName = "PathTracing.Accumulation";
    static constexpr const char* kPathTracingSceneColorResourceName = "PathTracing.SceneColor";
    static constexpr const char* kPathTracingGuideTextureResourceNames[PathTracingGuideTextureCount] = {
        "PathTracing.NormalRoughness",
        "PathTracing.ViewZ",
        "PathTracing.MotionVectors",
        "PathTracing.Albedo",
        "PathTracing.DiffuseRadianceHitT",
        "PathTracing.SpecularRadianceHitT",
        "PathTracing.CurrentFrameRadiance",
        "PathTracing.MaterialF0Metallic",
        "PathTracing.StableRadiance",
        "PathTracing.BackgroundRadiance",
        "PathTracing.SecondaryRayData",
        "PathTracing.PhysicalDiffuse",
        "PathTracing.PhysicalSpecular",
        "PathTracing.PrimaryContinuation",
        "PathTracing.SecondarySurfaceDistance",
        "PathTracing.DenoiserDiffuseDirection",
        "PathTracing.DenoiserSpecularDirection",
        "PathTracing.DenoiserDiffuseDistance",
        "PathTracing.DenoiserSpecularDistance",
        "PathTracing.DenoiserPrimaryPosition",
#ifdef RTPBRSURVEY_NRD_CONVERSION_DIAGNOSTICS
        "PathTracing.NrdDiffuseCandidate",
        "PathTracing.NrdSpecularCandidate",
        "PathTracing.NrdConversionDiagnostics",
        "PathTracing.NrdNormalRoughness",
        "PathTracing.NrdViewZ",
        "PathTracing.NrdValidity",
#ifdef RTPBRSURVEY_NRD_RECONSTRUCTION_DIAGNOSTICS
        "PathTracing.NrdTiles",
        "PathTracing.NrdReconstructedSpecular",
        "PathTracing.NrdReconstructedDiffuse",
        "PathTracing.NrdInputDiffuse",
        "PathTracing.NrdInputSpecular",
        "PathTracing.NrdInputViewZ",
        "PathTracing.NrdInputAdmission",
#ifdef RTPBRSURVEY_NRD_SDK_DIAGNOSTICS
        "PathTracing.NrdOutputDiffuse",
        "PathTracing.NrdOutputSpecular",
        "PathTracing.NrdDiffuseFactor",
        "PathTracing.NrdSpecularFactor",
        "PathTracing.NrdSceneColor",
        "PathTracing.NrdCompositionDiagnostics",
#endif
#endif
#endif
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
        "PathTracing.RrColor",
        "PathTracing.RrDiffuseAlbedo",
        "PathTracing.RrSpecularAlbedo",
        "PathTracing.RrNormal",
        "PathTracing.RrRoughness",
        "PathTracing.RrLinearDepth",
        "PathTracing.RrMotion",
        "PathTracing.RrHitDistance",
        "PathTracing.RrStatus",
        "PathTracing.RrOutput",
        "PathTracing.RrOutputAlternate",
#endif
    };
    static constexpr const char* kDebugTexturePreviewResourceNames[kMaxDebugTextureOutputCount] = {
        "DebugTexturePreview.Output.0",
        "DebugTexturePreview.Output.1",
        "DebugTexturePreview.Output.2",
        "DebugTexturePreview.Output.3",
        "DebugTexturePreview.Output.4",
        "DebugTexturePreview.Output.5",
        "DebugTexturePreview.Output.6",
        "DebugTexturePreview.Output.7",
        "DebugTextureThumbnail.Output.0",
        "DebugTextureThumbnail.Output.1",
        "DebugTextureThumbnail.Output.2",
        "DebugTextureThumbnail.Output.3",
    };
    static constexpr const wchar_t* kDebugTexturePreviewPassNames[kMaxDebugTextureOutputCount] = {
        L"DebugTexturePreviewPass.0",
        L"DebugTexturePreviewPass.1",
        L"DebugTexturePreviewPass.2",
        L"DebugTexturePreviewPass.3",
        L"DebugTexturePreviewPass.4",
        L"DebugTexturePreviewPass.5",
        L"DebugTexturePreviewPass.6",
        L"DebugTexturePreviewPass.7",
        L"DebugTextureThumbnailPass.0",
        L"DebugTextureThumbnailPass.1",
        L"DebugTextureThumbnailPass.2",
        L"DebugTextureThumbnailPass.3",
    };
    static constexpr const char* kDebugTexturePreviewDescriptorNames[kMaxDebugTextureOutputCount] = {
        "DebugTexturePreviewSourceSrv.0",
        "DebugTexturePreviewSourceSrv.1",
        "DebugTexturePreviewSourceSrv.2",
        "DebugTexturePreviewSourceSrv.3",
        "DebugTexturePreviewSourceSrv.4",
        "DebugTexturePreviewSourceSrv.5",
        "DebugTexturePreviewSourceSrv.6",
        "DebugTexturePreviewSourceSrv.7",
        "DebugTextureThumbnailSourceSrv.0",
        "DebugTextureThumbnailSourceSrv.1",
        "DebugTextureThumbnailSourceSrv.2",
        "DebugTextureThumbnailSourceSrv.3",
    };
    static constexpr const char* kDebugTexturePreviewRtvNames[kMaxDebugTextureOutputCount] = {
        "DebugTexturePreview.0",
        "DebugTexturePreview.1",
        "DebugTexturePreview.2",
        "DebugTexturePreview.3",
        "DebugTexturePreview.4",
        "DebugTexturePreview.5",
        "DebugTexturePreview.6",
        "DebugTexturePreview.7",
        "DebugTextureThumbnail.0",
        "DebugTextureThumbnail.1",
        "DebugTextureThumbnail.2",
        "DebugTextureThumbnail.3",
    };
    static constexpr const char* kDebugTexturePreviewConstantsNames[kMaxDebugTextureOutputCount] = {
        "DebugTexturePreview.0",
        "DebugTexturePreview.1",
        "DebugTexturePreview.2",
        "DebugTexturePreview.3",
        "DebugTexturePreview.4",
        "DebugTexturePreview.5",
        "DebugTexturePreview.6",
        "DebugTexturePreview.7",
        "DebugTextureThumbnail.0",
        "DebugTextureThumbnail.1",
        "DebugTextureThumbnail.2",
        "DebugTextureThumbnail.3",
    };
    static constexpr const char* kReflectionEvaluatedRadianceResourceName = "ReflectionEvaluatedRadiance";
    static constexpr const char* kReflectionDenoisedRadianceResourceName = "ReflectionDenoisedRadiance";
    static constexpr const char* kReflectionSpecularEstimateResourceName = "ReflectionSpecularEstimate";
    static constexpr const char* kReflectionRoughnessResourceName = "ReflectionRoughness";
    static constexpr const char* kReflectionSpecularAlbedoResourceName = "ReflectionSpecularAlbedo";
    static constexpr const char* kReflectionSpecularHitDistanceResourceName = "ReflectionSpecularHitDistance";
    static constexpr const char* kReflectionResolvedRadianceResourceNames[2] = {
        "ReflectionResolvedRadiance.0",
        "ReflectionResolvedRadiance.1",
    };
    static constexpr const char* kReflectionHistoryDepthResourceNames[2] = {
        "ReflectionHistoryDepth.0", "ReflectionHistoryDepth.1"};
    static constexpr const char* kReflectionHistoryNormalResourceNames[2] = {
        "ReflectionHistoryNormal.0", "ReflectionHistoryNormal.1"};
    static constexpr const char* kReflectionResolvedSpecularEstimateResourceNames[2] = {
        "ReflectionResolvedSpecularEstimate.0", "ReflectionResolvedSpecularEstimate.1"};
    static constexpr const char* kReflectionSpecularMomentsResourceNames[2] = {
        "ReflectionSpecularMoments.0", "ReflectionSpecularMoments.1"};
    static constexpr const char* kReflectionSpecularConfidenceResourceNames[2] = {
        "ReflectionSpecularConfidence.0", "ReflectionSpecularConfidence.1"};
    static constexpr const char* kGBufferResourceNames[Engine::GBuffer::kCount] = {
        "GBuffer.Albedo",
        "GBuffer.Normal",
        "GBuffer.Material",
        "GBuffer.MotionVector",
        "GBuffer.PBRParams",
        "GBuffer.Emissive",
        "GBuffer.ObjectId"};
    static constexpr const char* kShadowMaskResourceName = "ShadowMask";
    static constexpr const char* kDiffuseEnvironmentVisibilityResourceName = "DiffuseEnvironmentVisibility";
    static constexpr const char* kReflectionRayHitResourceName = "ReflectionRayHit";
    static constexpr const char* kReflectionRayColorResourceName = "ReflectionRayColor";
    static constexpr const char* kReflectionRayMaterialResourceName = "ReflectionRayMaterial";
    static constexpr const char* kReflectionRayEmissionResourceName = "ReflectionRayEmission";
    static constexpr const char* kRoughEnvironmentRgbResourceName = "RoughEnvironmentRgb";
    static constexpr const char* kSceneTlasResourceName = "Scene.TLAS";
    static constexpr const char* kSceneVertexBufferResourceName = "Scene.VertexBuffer";
    static constexpr const char* kSceneIndexBufferResourceName = "Scene.IndexBuffer";
    static constexpr const char* kSceneInstanceBufferResourceName = "Scene.InstanceBuffer";
    static constexpr const char* kSceneMeshRangeBufferResourceName = "Scene.MeshRangeBuffer";
    static constexpr const char* kPathTracingVertexBufferResourceName = "PathTracing.VertexBuffer";
    static constexpr const char* kPathTracingIndexBufferResourceName = "PathTracing.IndexBuffer";
    static constexpr const char* kSceneCameraConstantsResourceName = "Scene.CameraConstants";
    static constexpr const char* kNrdReconstructionConstantsResourceName = "PathTracing.NrdReconstructionConstants";
    static constexpr const char* kMaterialBufferResourceName = "MaterialBuffer";

    using TransientResourceState = Engine::TransientResourceState;

    struct TransientResource
    {
        TransientResourceState state = TransientResourceState::Uninitialized;

        std::string name;
        D3D12_RESOURCE_DESC desc = {};
        D3D12_CLEAR_VALUE clearValue = {};
        bool hasClearValue = false;
        D3D12_RESOURCE_STATES initialState = D3D12_RESOURCE_STATE_COMMON;
        bool createRtv = false;
        bool createSrv = false;
        DXGI_FORMAT srvFormat = DXGI_FORMAT_UNKNOWN;
        bool createUav = false;
        DXGI_FORMAT uavFormat = DXGI_FORMAT_UNKNOWN;

        ComPtr<ID3D12Resource> resource;

        bool persistent = false;
        UINT64 retireFenceValue = 0;
        bool pendingRelease = false; // false : waiting for settign retireFenceValue
        bool retired = false;        // false : waiting for GPU fence
    };

    struct ColorRenderTextureBinding
    {
        const char* resourceName = nullptr;
        ComPtr<ID3D12Resource> RtPbrSurveyEngine::*resource = nullptr;
        UINT rtvIndex = 0;
        DescriptorHeapHandle RtPbrSurveyEngine::*srv = nullptr;
    };

    using ResourceRegistry = Engine::ResourceRegistry<TransientResource>;
    using ResourceUsage = Engine::ResourceUsage;
    using ResourceUsages = Engine::ResourceUsages;
    using PassDescriptorBinding = Engine::PassDescriptorBinding;
    using PassRenderTargetBinding = Engine::PassRenderTargetBinding;
    using PassConstantsBinding = Engine::PassConstantsBinding;
    using RenderPass = Engine::RenderPass;
    using RenderPassGraph = Engine::RenderPassGraph;

    ResourceRegistry m_resourceRegistry;
    std::vector<ResourceUsage> m_resourceDefaultStates;
    using PassOperationHandler = void (RtPbrSurveyEngine::*)(const RenderPass& pass);
    using RenderGraphRuntime = Engine::RenderGraphRuntime<PassOperationHandler>;
    RenderGraphRuntime m_renderGraphRuntime;

    struct PipelineShaderBytecode
    {
        GraphicsPipelineShaderSet forward;
        GraphicsPipelineShaderSet depthPrePass;
        GraphicsPipelineShaderSet gbuffer;
        GraphicsPipelineShaderSet gbufferDebug;
        GraphicsPipelineShaderSet shadowMaskDebug;
        GraphicsPipelineShaderSet diffuseEnvironmentVisibilityDebug;
        GraphicsPipelineShaderSet reflectionRayHitDebug;
        GraphicsPipelineShaderSet lighting;
        GraphicsPipelineShaderSet lightingDebugGradient;
        GraphicsPipelineShaderSet reflectionEvaluate;
        GraphicsPipelineShaderSet rayReconstructionRoughness;
        GraphicsPipelineShaderSet rayReconstructionSpecularAlbedo;
        GraphicsPipelineShaderSet rayReconstructionSpecularHitDistance;
        GraphicsPipelineShaderSet temporalReflection;
        GraphicsPipelineShaderSet edgeAwareSpatialReflection;
        GraphicsPipelineShaderSet toneMap;
        GraphicsPipelineShaderSet debugTexturePreview;
        GraphicsPipelineShaderSet debugBufferPreview;
        ShaderBytecode hybridReflection;
        ShaderBytecode pathTracing;
        ShaderBytecode pathTracingThinShadows;
        ShaderBytecode pathTracingNative;
        ShaderBytecode pathTracingNativeThinShadows;
        ShaderBytecode proceduralEnv;
        ShaderBytecode rayQueryShadow;
        ShaderBytecode specularDebugRayQuery;
        ShaderBytecode rayQueryTlasDebug;
    };

    void LoadPipeline();
    void LoadAssets();
    void CreateRootSignature();
    void CreateProceduralEnvRootSignature();
    void CreateHybridReflectionRootSignature();
    void CreatePathTracingRootSignature();
    void CreateRayQueryShadowRootSignature();
    void CreateSpecularDebugRayQueryRootSignature();
    void CreateRayQueryTlasDebugRootSignature();
    void CreateSpecularDebugRayQueryResources();
    void CreatePipelineStates();
    ShaderBytecode LoadShaderBytecode(LPCWSTR assetName);
    PipelineShaderBytecode LoadPipelineShaderBytecode();
    void RegisterPipelineStates(const PipelineShaderBytecode& shaders);
    void CreateInitialCommandList();
    void CreateSceneGeometryBuffers(std::vector<ComPtr<ID3D12Resource>>& uploads);
    void CreateSceneTextureResources(std::vector<ComPtr<ID3D12Resource>>& textureUploadHeap);
    void CreateEnvironmentMapResources(ComPtr<ID3D12Resource>& environmentMapUploadHeap,
                                       ComPtr<ID3D12Resource>& diffuseIrradianceUploadHeap,
                                       ComPtr<ID3D12Resource>& specularPrefilterUploadHeap);
    void CreateEnvironmentMapResourcesGpu(ComPtr<ID3D12Resource>& diffuseIrradianceUploadHeap,
                                          ComPtr<ID3D12Resource>& specularPrefilterUploadHeap);
    void ReleaseEnvironmentMapResources();
    UINT64 SignalFenceForQueuedGpuWork();
    Engine::DeferredGpuRelease CreateActiveEnvironmentRelease(UINT64 retireFenceValue);
    void QueueActiveEnvironmentResourcesForRelease(UINT64 retireFenceValue);
    Engine::DeferredGpuRelease CreateProceduralEnvGenerationRelease(
        UINT64 retireFenceValue,
        ComPtr<ID3D12CommandAllocator> proceduralEnvCommandAllocator);
    void QueueProceduralEnvGenerationResourcesForRelease(
        UINT64 retireFenceValue,
        ComPtr<ID3D12CommandAllocator> proceduralEnvCommandAllocator);
    void CollectDeferredGpuReleases();
    std::vector<DescriptorHeapHandle> CreateEnvironmentDescriptorHandles(
        const EnvironmentDescriptorTable& table,
        DescriptorHeapHandle environmentSrv,
        DescriptorHeapHandle diffuseIrradianceSrv,
        DescriptorHeapHandle specularPrefilterSrv) const;
    EnvironmentDescriptorTable AllocateEnvironmentDescriptorTable();
    void FreeEnvironmentDescriptorTable(const EnvironmentDescriptorTable& table);
    void CreateEnvironmentDescriptorTableSrvs(ID3D12Resource* environmentMap,
                                              ID3D12Resource* diffuseIrradianceMap,
                                              ID3D12Resource* specularPrefilterMap,
                                              const EnvironmentDescriptorTable& table);
    void CreateEnvironmentBrdfLutSrv(const EnvironmentDescriptorTable& table);
    void ValidateEnvironmentMapDescriptorTable() const;
    void PrepareSceneInstanceData();
    void CreateSceneMaterialResources();
    void CreateInstanceBuffers();
    void UpdateEmissiveTriangleBuffer();
    void ResolveEmissiveOverrides();
    void BuildAccelerationStructures();
    void RebuildAccelerationStructures();
    void ReleaseSceneResources();
    void CreateFrameConstantBuffers();
    void ExecuteInitialGpuSetup();
    std::wstring GetAssetFullPath(LPCWSTR assetName);
    std::wstring GetShaderFullPath(LPCWSTR shaderName);
    void InitializeFrameResources();
    void InitResourceDefaultStates();
    void UpdateFrame(bool advanceFrame = true);
    void DestroyFrameResources();
    void RegisterFullscreenPipeline(const D3D12_GRAPHICS_PIPELINE_STATE_DESC& baseDesc,
                                    const FullscreenPipelineDefinition& definition);
    void RegisterFullscreenPipelines(const D3D12_GRAPHICS_PIPELINE_STATE_DESC& baseDesc,
                                     std::initializer_list<FullscreenPipelineDefinition> definitions);
    void RegisterForwardPipeline(D3D12_GRAPHICS_PIPELINE_STATE_DESC& baseDesc,
                                 const ForwardPipelineDefinition& definition);
    void RegisterGBufferPipeline(const D3D12_GRAPHICS_PIPELINE_STATE_DESC& baseDesc,
                                 const GBufferPipelineDefinition& definition);
    void RegisterDepthPrePassPipeline(const D3D12_GRAPHICS_PIPELINE_STATE_DESC& baseDesc,
                                      const DepthPrePassPipelineDefinition& definition);
    void UpdateHdr10DisplayMode();
    void UpdateCameraConstantBuffer();
    void InvalidateReflectionHistory();
    void CommitReflectionHistoryFrame();
    void CommitReflectionSamplingFrame();
    void CreateConstantBuffer(ConstantBufferResource& constantBuffer, const void* initialData, UINT sizeInBytes);
    void CreateDepthStencil(UINT width, UINT height);
    void RegisterDepthStencil();
    void RegisterLightPassRenderTarget();
    void RegisterReflectionEvaluatedRadiance();
    void RegisterReflectionSpecularEstimate();
    void RegisterReflectionRoughness();
    void RegisterReflectionSpecularAlbedo();
    void RegisterReflectionSpecularHitDistance();
    void RegisterReflectionResolvedRadiance();
    void RegisterReflectionAuxiliaryHistory();
    void RegisterReflectionEstimatorHistory();
    void RegisterReflectionDenoisedRadiance();
    void RegisterTemporalUpscalerSceneColor();
    void RegisterPathTracingResources();
    void RegisterDebugTexturePreview();
    void RegisterRenderTexture(const Engine::RenderTextureSpec& spec);
    UINT ResolveRenderTextureWidth(const Engine::RenderTextureSpec& spec) const;
    UINT ResolveRenderTextureHeight(const Engine::RenderTextureSpec& spec) const;
    D3D12_RESOURCE_DESC MakeRenderTextureDesc(const Engine::RenderTextureSpec& spec) const;
    void CreateCommittedRenderTexture(const Engine::RenderTextureSpec& spec,
                                      ComPtr<ID3D12Resource>& resource,
                                      const wchar_t* debugName);
    Engine::RenderTextureSpec MakeColorRenderTextureSpec(const char* name,
                                                         Engine::RenderTextureSizeClass sizeClass) const;
    Engine::RenderTextureSpec MakeRenderSizeTextureSpec(const char* name,
                                                        DXGI_FORMAT format,
                                                        D3D12_RESOURCE_FLAGS flags,
                                                        D3D12_RESOURCE_STATES initialState) const;
    void CreateDepthStencilDescriptors();
    void CreateShadowMask();
    void CreateDiffuseEnvironmentVisibility();
    void CreateShadowMaskDescriptors();
    void CreateReflectionRayHit();
    void CreateReflectionRayHitDescriptors();
    void CreateReflectionRayColor();
    void CreateReflectionRayColorDescriptors();
    void CreateReflectionRayMaterial();
    void CreateReflectionRayMaterialDescriptors();
    void CreateReflectionRayEmission();
    void CreateReflectionRayEmissionDescriptors();
    D3D12_CPU_DESCRIPTOR_HANDLE GetBackBufferRtv() const;
    D3D12_CPU_DESCRIPTOR_HANDLE GetRtv(UINT rtvIndex) const;
    D3D12_CPU_DESCRIPTOR_HANDLE GetDepthDsv() const;
    D3D12_CPU_DESCRIPTOR_HANDLE GetGBufferRTV(UINT index) const;
    D3D12_CPU_DESCRIPTOR_HANDLE GetLightPassRTV() const;
    D3D12_CPU_DESCRIPTOR_HANDLE GetReflectionEvaluatedRadianceRTV() const;
    D3D12_CPU_DESCRIPTOR_HANDLE GetReflectionSpecularEstimateRTV() const;
    D3D12_CPU_DESCRIPTOR_HANDLE GetReflectionRoughnessRTV() const;
    D3D12_CPU_DESCRIPTOR_HANDLE GetReflectionSpecularAlbedoRTV() const;
    D3D12_CPU_DESCRIPTOR_HANDLE GetReflectionSpecularHitDistanceRTV() const;
    D3D12_CPU_DESCRIPTOR_HANDLE GetReflectionResolvedRadianceCurrentRTV() const;
    D3D12_CPU_DESCRIPTOR_HANDLE GetReflectionHistoryDepthCurrentRTV() const;
    D3D12_CPU_DESCRIPTOR_HANDLE GetReflectionHistoryNormalCurrentRTV() const;
    D3D12_CPU_DESCRIPTOR_HANDLE GetReflectionResolvedSpecularEstimateCurrentRTV() const;
    D3D12_CPU_DESCRIPTOR_HANDLE GetReflectionSpecularMomentsCurrentRTV() const;
    D3D12_CPU_DESCRIPTOR_HANDLE GetReflectionSpecularConfidenceCurrentRTV() const;
    D3D12_CPU_DESCRIPTOR_HANDLE GetReflectionDenoisedRadianceRTV() const;
    D3D12_CPU_DESCRIPTOR_HANDLE GetTemporalUpscalerSceneColorRTV() const;
    D3D12_CPU_DESCRIPTOR_HANDLE GetDebugTexturePreviewRTV(UINT previewIndex) const;
    D3D12_GPU_DESCRIPTOR_HANDLE ResolveDebugTexturePreviewSourceSrv(UINT previewIndex) const;
    void RegisterPassBindingResolvers();
    void RegisterDebugResourceViews();
    void RegisterPassConstantsHandlers();
    void RegisterResourceResolvers();
    Engine::TemporalUpscalerFrameConstants MakeStreamlineFrameConstants() const;
    Engine::RayReconstructionFrameConstants MakeRayReconstructionFrameConstants() const;
    Engine::TemporalUpscalerQualityMode RequestedPtRrRenderQuality() const;
    void RequestResizeForPtRrQualityChange(Engine::TemporalUpscalerQualityMode previousQuality);
    void ResolveRenderDimensions(UINT outputWidth, UINT outputHeight, UINT& renderWidth, UINT& renderHeight);
    void UpdateRenderDimensions();
    bool IsTemporalJitterEnabled() const;
    bool IsPtRrFrameJitterEnabled() const;
    bool ShouldRunTemporalUpscaler() const;
    bool ShouldRunRayReconstruction() const;
    D3D12_GPU_DESCRIPTOR_HANDLE ResolveToneMapSceneColorSrv() const;
    PreToneMapCaptureSource ResolvePreToneMapCaptureSource() const;
    Engine::NrdRelaxPresentationStatus ResolvePathTracingNrdPresentation() const;
    Engine::PathTracingReconstructionPresentation ResolvePathTracingReconstructionPresentation() const;
    Engine::PathTracingReconstructionPlan MakePathTracingReconstructionPlan() const;

    std::vector<UINT8> GenerateCheckerboardTextureData();
    std::vector<UINT8> GenerateSolidTextureData(UINT8 r, UINT8 g, UINT8 b, UINT8 a);
    std::vector<UINT8> GenerateSemanticFallbackTextureData(Engine::TextureSemantic semantic);
    enum class FramePasses
    {
        Combined,
        Production,
        Presentation,
    };
    void RenderFrame(const UiRenderHandler& uiRenderHandler, FramePasses passes, uint64_t expectedRrInputId = 0);
    void PopulateCommandList(ID3D12CommandAllocator& allocator, FramePasses passes);

    void AddPass(RenderPass pass);
    ResourceUsages MakeResourceUsages(std::initializer_list<ResourceUsage> usages) const;
    ResourceUsages MakeGBufferReadUsages() const;
    PipelineKey PipelineId(const std::string& name);
    DescriptorKey DescriptorId(const std::string& name);
    RenderPass MakeClearPass();
    RenderPass MakePathTracingHistoryClearPass();
    RenderPass MakePathTracingPass(bool writeGuides, bool writeNrdOnlyGuides);
    RenderPass MakeNrdConversionPass();
    RenderPass MakeRrConversionPass();
    RenderPass MakePtRrValidationPass();
    RenderPass MakePtRrEvaluatePass();
    RenderPass MakeNrdReconstructionPass();
    RenderPass MakeNrdAdmissionPass();
    RenderPass MakeNrdRelaxPass();
    RenderPass MakeNrdCompositionPass();
    RenderPass MakeSvgfTemporalPass();
    RenderPass MakeSvgfAtrousPass();
    RenderPass MakeDepthPrePass();
    RenderPass MakeGBufferPass();
    RenderPass MakeHybridReflectionPass();
    RenderPass MakeRayQueryShadowPass();
    RenderPass MakeDiffuseEnvironmentVisibilityPass();
    RenderPass MakeDiffuseEnvironmentVisibilityDebugPass();
    RenderPass MakeSpecularDebugRayQueryPass();
    RenderPass MakeRayQueryTlasDebugPass();
    RenderPass MakeForwardPass();
    RenderPass MakeLightingPass();
    RenderPass MakeReflectionEvaluatePass();
    RenderPass MakeRayReconstructionRoughnessPass();
    RenderPass MakeRayReconstructionSpecularAlbedoPass();
    RenderPass MakeRayReconstructionSpecularHitDistancePass();
    RenderPass MakeTemporalReflectionPass();
    RenderPass MakeDlssRayReconstructionPass();
    RenderPass MakeEdgeAwareSpatialReflectionPass();
    RenderPass MakeLightingDebugGradientPass();
    RenderPass MakeTemporalUpscalerPass();
    RenderPass MakeDebugTexturePreviewPass(UINT previewIndex);
    RenderPass MakeToneMapPass();
    RenderPass MakeDebugDumpPass();
    RenderPass MakeReflectionHdrDiagnosticPass();
    RenderPass MakePixelPickPass();
    RenderPass MakeGBufferDebugPass();
    RenderPass MakeReflectionRayHitDebugPass();
    RenderPass MakeShadowMaskDebugPass();
    RenderPass MakeDebugLinePass(bool presentation = false);
    bool CanCompositeDebugLinesAfterToneMap() const;
    bool m_compositeDebugLinesAfterToneMap = false;
    RenderPass MakeParticlePass();
#ifdef RTPBRSURVEY_WATER_SURFACE
    bool HasFluidDebugDisplay() const;
    RenderPass MakeFluidSimulationPass();
    RenderPass MakeFluidDebugPresentationPass();
#endif
    RenderPass MakeProceduralGridPass();
    RenderPass MakeImGuiPass();
    RenderPass MakeScreenshotPass();
    void BuildRenderPasses(FramePasses passes);
    void AddFrameScenePasses(const Engine::PathTracingReconstructionPlan& reconstruction);
    void AddFramePresentationPasses();
    void AddSceneRenderPasses();
    void AddDeferredSceneOutputPass();
    void ValidateRenderPassGraph() const;
    void AnalyzeResourceLifetimes();
    void DebugPrintLifetimes();
    void ExecutePasses(FramePasses passes);
    void ExecutePassOperation(const RenderPass& pass);
    void CreateResourcesForPass(int passIndex);
    void CreateCommittedTransientResource(TransientResource& resource);
    void BindCreatedTransientResource(const std::string& name, ID3D12Resource* resource);
    bool BindCreatedColorRenderTexture(const std::string& name, ID3D12Resource* resource);
    void CreateColorRenderTextureDescriptors(const TransientResource& transientResource,
                                             ID3D12Resource* resource,
                                             UINT rtvIndex,
                                             DescriptorHeapHandle srv);
    void CreatePathTracingTextureDescriptors(const TransientResource& transientResource,
                                             ID3D12Resource* resource,
                                             DescriptorHeapHandle srv,
                                             DescriptorHeapHandle uav,
                                             D3D12_CPU_DESCRIPTOR_HANDLE clearUav);
    void CreateDsvHeap();

    void CreateGBuffer();

    DescriptorAllocation CreateTextureFromRGBA8(const UINT8* pixels,
                                                 UINT width,
                                                 UINT height,
                                                 bool generateMipmaps,
                                                 Engine::TextureColorSpace colorSpace,
                                                 ComPtr<ID3D12Resource>& texture,
                                                ComPtr<ID3D12Resource>& uploadHeap);

    void ReleaseResourcesAfterPass(int passIndex);
    void ResetResourceStates();

    ID3D12PipelineState* GetPipelineState(PipelineKey pipeline) const;
    Engine::ResourceTransitionContext MakeResourceTransitionContext(
        const std::vector<int>* visiblePassIndices = nullptr);
    static bool IsRenderGraphThumbnailPass(const wchar_t* passName);
    void TransitionPassResources(const RenderPass& pass);
    void TransitionResource(const ResourceUsage& usage);
    ID3D12Resource* FindTransientD3DResource(const std::string& name) const;

    D3D12_RESOURCE_STATES GetResourceState(const std::string& name) const;
    void SetResourceState(const std::string& name, D3D12_RESOURCE_STATES state);
    void MarkPendingTransientResources(UINT64 fenceValue);
    void CollectGarbageTransientResources();

    void UpdatePerFrameRenderSettings();
    UINT GetVisibleCubeCount() const;

    void BeginFrame(ID3D12CommandAllocator& allocator);
    void ExecuteClearPass(const RenderPass& pass);
    void ExecutePathTracingHistoryClearPass(const RenderPass& pass);
    void ExecuteNrdConversionPass(const RenderPass& pass);
    void ExecuteRrConversionPass(const RenderPass& pass);
    void ExecutePtRrValidationPass(const RenderPass& pass);
    void ExecutePtRrEvaluatePass(const RenderPass& pass);
    bool IsPtRrNativeRequested() const;
    bool CanRunPtRrNative() const;
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
    uint64_t CompletedRrFenceValue() const;
    bool CanUseRrProductionAllocator() const;
    bool IsVerifiedRrProductionReady() const;
    bool CanSplitRrFrame() const;
#endif
    bool SupportsPathTracingReconstructionSurfaces() const;
    bool SupportsPtRrSurfaces() const;
    void ExecuteNrdReconstructionPass(const RenderPass& pass);
    void ExecuteNrdAdmissionPass(const RenderPass& pass);
    void ExecuteNrdRelaxPass(const RenderPass& pass);
    void ExecuteNrdCompositionPass(const RenderPass& pass);
    void ExecuteSvgfTemporalPass(const RenderPass& pass);
    void ExecuteSvgfAtrousPass(const RenderPass& pass);
    Engine::SvgfDenoiserInputs MakeSvgfDenoiserInputs() const;
    Engine::SvgfDenoiserSettings MakeSvgfDenoiserSettings() const;
    void RestoreDescriptorHeapAfterSvgf();
    void ExecutePathTracingPass(const RenderPass& pass);
    static bool IsPtNrdOnlyGuide(std::string_view name);
    static bool IsPtGuide(std::string_view name);
    bool ShouldWritePtGuides(const Engine::PathTracingReconstructionPlan& plan) const;
    bool ShouldWritePtNrdOnlyGuides(const Engine::PathTracingReconstructionPlan& plan) const;
    Engine::PathTracingInputResources GetPathTracingReconstructionResources() const;
    static UINT GetPathTracingGuideIndex(Engine::PathTracingInputSignal signal);
    bool CanPreservePtRrCameraHistory(const CameraState& camera) const;
    void InvalidatePathTracingHistory(PathTracingResetReason reason, bool preserveNrdCameraHistory = false,
                                     bool preserveRrCameraHistory = false);
    bool ShouldAdvancePathTracingFrame() const;
    void CommitPathTracingFrame();
    void ExecuteDepthPrePass(const RenderPass& pass);
    void ExecuteGBufferPass(const RenderPass& pass);
    void ExecuteHybridReflectionPass(const RenderPass& pass);
    void ExecuteRayQueryShadowPass(const RenderPass& pass);
    void ExecuteDiffuseEnvironmentVisibilityPass(const RenderPass& pass);
    void ExecuteSpecularDebugRayQueryPass(const RenderPass& pass);
    void ExecuteRayQueryTlasDebugPass(const RenderPass& pass);
    void ExecuteForwardPass(const RenderPass& pass);
    void ExecuteLightingPass(const RenderPass& pass);
    void ExecuteReflectionEvaluatePass(const RenderPass& pass);
    void ExecuteRayReconstructionRoughnessPass(const RenderPass& pass);
    void ExecuteRayReconstructionSpecularAlbedoPass(const RenderPass& pass);
    void ExecuteRayReconstructionSpecularHitDistancePass(const RenderPass& pass);
    void ExecuteTemporalReflectionPass(const RenderPass& pass);
    void ExecuteDlssRayReconstructionPass(const RenderPass& pass);
    void ExecuteEdgeAwareSpatialReflectionPass(const RenderPass& pass);
    void ExecuteLightingDebugGradientPass(const RenderPass& pass);
    void ExecuteTemporalUpscalerPass(const RenderPass& pass);
    void ExecuteDebugTexturePreviewPass(const RenderPass& pass);
    void ExecuteToneMapPass(const RenderPass& pass);
    void ExecuteDebugDumpPass(const RenderPass& pass);
    void ExecuteReflectionHdrDiagnosticPass(const RenderPass& pass);
    void ExecutePixelPickPass(const RenderPass& pass);
    void ExecuteGBufferDebugPass(const RenderPass& pass);
    void ExecuteReflectionRayHitDebugPass(const RenderPass& pass);
    void ExecuteShadowMaskDebugPass(const RenderPass& pass);
    void ExecuteDebugLinePass(const RenderPass& pass);
    void ExecuteParticlePass(const RenderPass& pass);
#ifdef RTPBRSURVEY_WATER_SURFACE
    void ExecuteFluidSimulationPass(const RenderPass& pass);
    void ExecuteFluidDebugPresentationPass(const RenderPass& pass);
#endif
    void ExecuteProceduralGridPass(const RenderPass& pass);
    void ExecuteImGuiPass(const RenderPass& pass);
    void ExecuteScreenshotPass(const RenderPass& pass);
    void RecordDebugDumpPass();
    void RecordReflectionHdrDiagnosticPass();
    void RecordPixelPickPass();
    void ReadbackPixelPick();
    void ReadbackSpecularDebugRayQuery();
    void ResetPixelPickReadbacks();
    void CreatePixelPickReadback(ID3D12Resource* source, PixelPickReadback& readback) const;
    void CopyPixelPickSource(ID3D12Resource* source, const PixelPickReadback& readback, UINT x, UINT y);
    void RecordImGuiPass();
    void ProcessCompletedScreenshot();
    void EndFrame();
    void PrintDebugDump();

    Engine::SceneGeometryDrawDesc MakeSceneGeometryDrawDesc() const;
    Engine::RayQuerySceneBindings MakeRayQuerySceneBindings() const;
    Engine::ResolvedRenderTargets ResolveRenderTargets(const PassRenderTargetBinding& renderTargets) const;

    void ApplyResize(UINT width, UINT height);

    void WaitForGpu(bool logShutdownDrain = false);
    UINT64 MoveToNextFrame();
    void FlushGpu();

    DescriptorAllocation AllocateTextureSRV(ID3D12Resource* texture);
};
