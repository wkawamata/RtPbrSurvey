#include "stdafx.h"

#include "StreamlineAdapter.h"
#include "Runtime/RrCrashLog.h"

#if defined(RTPBRSURVEY_HAS_STREAMLINE_SDK)
#include <sl.h>
#include <sl_dlss.h>
#include <sl_dlss_d.h>
#include <sl_helpers.h>
#endif

namespace Engine
{

namespace
{

struct StreamlineAdapterState
{
    TemporalUpscalerSupportStatus status =
#if defined(RTPBRSURVEY_HAS_STREAMLINE_SDK)
        TemporalUpscalerSupportStatus::DeviceNotSet;
#else
        TemporalUpscalerSupportStatus::NotIntegrated;
#endif
    RayReconstructionSupportStatus rayReconstructionStatus =
#if defined(RTPBRSURVEY_HAS_STREAMLINE_SDK)
        RayReconstructionSupportStatus::DeviceNotSet;
#else
        RayReconstructionSupportStatus::NotIntegrated;
#endif
    bool sdkInitialized = false;
    bool rayReconstructionResourcesAllocated = false;
    bool initialized = false;
    bool lastRayReconstructionInputReadinessAvailable = false;
    bool lastRayReconstructionInputReady = false;
    RayReconstructionReadinessReason lastRayReconstructionInputReadinessReason =
        RayReconstructionReadinessReason::NativeEvaluationDisabled;
    const char* lastRayReconstructionSupportQueryResultName = "Unavailable";
    bool lastRayReconstructionEvaluateAvailable = false;
    bool lastRayReconstructionEvaluateOutputAvailable = false;
    RayReconstructionSupportStatus lastRayReconstructionEvaluateStatus =
        RayReconstructionSupportStatus::NotIntegrated;
    const char* lastRayReconstructionEvaluateResultName = "Unavailable";
    std::uint64_t rayReconstructionNativeEvaluateCallCount = 0;
};

StreamlineAdapterState g_streamlineAdapterState;

TemporalUpscalerSupportInfo MakeSupportInfo(TemporalUpscalerSupportStatus status)
{
    TemporalUpscalerSupportInfo info;
    info.backend = TemporalUpscalerBackend::Streamline;
    info.available = status == TemporalUpscalerSupportStatus::Available;
    info.status = status;
    return info;
}

RayReconstructionSupportInfo MakeRayReconstructionSupportInfo(RayReconstructionSupportStatus status)
{
    RayReconstructionSupportInfo info;
    info.backend = RayReconstructionBackend::Streamline;
    info.available = status == RayReconstructionSupportStatus::Available;
    info.status = status;
    return info;
}

StreamlineEvaluateResult MakeUnavailableEvaluateResult(TemporalUpscalerSupportStatus status,
                                                         const char* failureStage = nullptr,
                                                         std::int32_t nativeResult = 0)
{
    StreamlineEvaluateResult result;
    result.outputAvailable = false;
    result.status = status;
    result.failureStage = failureStage;
    result.nativeResult = nativeResult;
    return result;
}

StreamlineEvaluateResult MakeAvailableEvaluateResult()
{
    StreamlineEvaluateResult result;
    result.outputAvailable = true;
    result.status = TemporalUpscalerSupportStatus::Available;
    return result;
}

RayReconstructionEvaluateResult MakeUnavailableRayReconstructionEvaluateResult(
    RayReconstructionSupportStatus status)
{
    RayReconstructionEvaluateResult result;
    result.outputAvailable = false;
    result.status = status;
    result.inputReady = g_streamlineAdapterState.lastRayReconstructionInputReady;
    result.inputReadinessReason = g_streamlineAdapterState.lastRayReconstructionInputReadinessReason;
    return result;
}

RayReconstructionEvaluateResult MakeAvailableRayReconstructionEvaluateResult()
{
    RayReconstructionEvaluateResult result;
    result.outputAvailable = true;
    result.status = RayReconstructionSupportStatus::Available;
    result.inputReady = true;
    result.inputReadinessReason = RayReconstructionReadinessReason::Ready;
    return result;
}

RayReconstructionEvaluateResult StoreRayReconstructionEvaluateResult(
    const RayReconstructionEvaluateResult& result,
    const char* rawResultName)
{
    g_streamlineAdapterState.lastRayReconstructionEvaluateAvailable = true;
    g_streamlineAdapterState.lastRayReconstructionEvaluateOutputAvailable = result.outputAvailable;
    g_streamlineAdapterState.lastRayReconstructionEvaluateStatus = result.status;
    g_streamlineAdapterState.lastRayReconstructionEvaluateResultName = rawResultName;
    return result;
}

struct RayReconstructionInputReadiness
{
    bool ready = false;
    RayReconstructionReadinessReason reason = RayReconstructionReadinessReason::NativeEvaluationDisabled;
};

bool IsFormat(ID3D12Resource* resource, DXGI_FORMAT expectedFormat)
{
    return resource != nullptr && resource->GetDesc().Format == expectedFormat;
}

bool IsAnyFormat(ID3D12Resource* resource, std::initializer_list<DXGI_FORMAT> expectedFormats)
{
    if (resource == nullptr)
    {
        return false;
    }

    const DXGI_FORMAT actualFormat = resource->GetDesc().Format;
    for (DXGI_FORMAT expectedFormat : expectedFormats)
    {
        if (actualFormat == expectedFormat)
        {
            return true;
        }
    }
    return false;
}

bool HasRenderSize(ID3D12Resource* resource, std::uint32_t width, std::uint32_t height)
{
    if (resource == nullptr)
    {
        return false;
    }

    const D3D12_RESOURCE_DESC desc = resource->GetDesc();
    return desc.Width == width && desc.Height == height;
}

bool HasAnyMatrixValue(const std::array<float, 16>& values)
{
    for (float value : values)
    {
        if (value != 0.0f)
        {
            return true;
        }
    }
    return false;
}

RayReconstructionInputReadiness ValidateRayReconstructionEvaluateInputs(
    const RayReconstructionEvaluateInputs& inputs)
{
    if (inputs.commandList == nullptr)
    {
        return {false, RayReconstructionReadinessReason::MissingCommandList};
    }
    if (inputs.renderWidth == 0 || inputs.renderHeight == 0)
    {
        return {false, RayReconstructionReadinessReason::InvalidRenderSize};
    }
    if (!inputs.pathTracingDiagnostic && inputs.reflectionEvaluatedRadiance == nullptr)
    {
        return {false, RayReconstructionReadinessReason::MissingReflectionEvaluatedRadiance};
    }
    if ((inputs.pathTracingDiagnostic ? inputs.scalingOutputColor : inputs.reflectionResolvedRadiance) == nullptr)
    {
        return {false,
                inputs.pathTracingDiagnostic ? RayReconstructionReadinessReason::MissingScalingOutputColor
                                             : RayReconstructionReadinessReason::MissingReflectionResolvedRadiance};
    }
    if (inputs.scalingInputColor == nullptr)
    {
        return {false, RayReconstructionReadinessReason::MissingScalingInputColor};
    }
    if (inputs.depth == nullptr)
    {
        return {false, RayReconstructionReadinessReason::MissingDepth};
    }
    if (inputs.motionVectors == nullptr)
    {
        return {false, RayReconstructionReadinessReason::MissingMotionVectors};
    }
    if (inputs.normal == nullptr)
    {
        return {false, RayReconstructionReadinessReason::MissingNormal};
    }
    if (inputs.roughness == nullptr)
    {
        return {false, RayReconstructionReadinessReason::MissingRoughness};
    }
    if (inputs.albedo == nullptr)
    {
        return {false, RayReconstructionReadinessReason::MissingAlbedo};
    }
    if (inputs.specularAlbedo == nullptr)
    {
        return {false, RayReconstructionReadinessReason::MissingSpecularAlbedo};
    }
    if (inputs.specularHitDistance == nullptr)
    {
        return {false, RayReconstructionReadinessReason::MissingSpecularHitDistance};
    }
    if (!inputs.pathTracingDiagnostic && !IsFormat(inputs.reflectionEvaluatedRadiance, DXGI_FORMAT_R16G16B16A16_FLOAT))
    {
        return {false, RayReconstructionReadinessReason::InvalidReflectionEvaluatedRadianceFormat};
    }
    if (!inputs.pathTracingDiagnostic &&
        !HasRenderSize(inputs.reflectionEvaluatedRadiance, inputs.renderWidth, inputs.renderHeight))
    {
        return {false, RayReconstructionReadinessReason::InvalidRenderSize};
    }
    ID3D12Resource* output =
        inputs.pathTracingDiagnostic ? inputs.scalingOutputColor : inputs.reflectionResolvedRadiance;
    if (inputs.pathTracingDiagnostic ? !IsFormat(output, DXGI_FORMAT_R32G32B32A32_FLOAT)
                                     : !IsFormat(output, DXGI_FORMAT_R16G16B16A16_FLOAT))
    {
        return {false,
                inputs.pathTracingDiagnostic
                    ? RayReconstructionReadinessReason::InvalidScalingOutputColorFormat
                    : RayReconstructionReadinessReason::InvalidReflectionResolvedRadianceFormat};
    }
    const auto outputWidth = inputs.outputWidth ? inputs.outputWidth : inputs.renderWidth;
    const auto outputHeight = inputs.outputHeight ? inputs.outputHeight : inputs.renderHeight;
    if (!HasRenderSize(output, outputWidth, outputHeight))
    {
        return {false, RayReconstructionReadinessReason::InvalidRenderSize};
    }
    if (!IsAnyFormat(inputs.scalingInputColor, {DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R32G32B32A32_FLOAT}))
    {
        return {false, RayReconstructionReadinessReason::InvalidScalingInputColorFormat};
    }
    if (!HasRenderSize(inputs.scalingInputColor, inputs.renderWidth, inputs.renderHeight))
    {
        return {false, RayReconstructionReadinessReason::InvalidRenderSize};
    }
    if (inputs.pathTracingDiagnostic
            ? !IsFormat(inputs.depth, DXGI_FORMAT_R32_FLOAT)
            : !IsAnyFormat(inputs.depth, {DXGI_FORMAT_R32_TYPELESS, DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_D32_FLOAT}))
    {
        return {false, RayReconstructionReadinessReason::InvalidDepthFormat};
    }
    if (!HasRenderSize(inputs.depth, inputs.renderWidth, inputs.renderHeight))
    {
        return {false, RayReconstructionReadinessReason::InvalidRenderSize};
    }
    if (!IsAnyFormat(inputs.motionVectors, {DXGI_FORMAT_R16G16_FLOAT, DXGI_FORMAT_R32G32_FLOAT}))
    {
        return {false, RayReconstructionReadinessReason::InvalidMotionVectorFormat};
    }
    if (!HasRenderSize(inputs.motionVectors, inputs.renderWidth, inputs.renderHeight))
    {
        return {false, RayReconstructionReadinessReason::InvalidRenderSize};
    }
    if (!IsAnyFormat(inputs.normal, {DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R32G32B32A32_FLOAT}))
    {
        return {false, RayReconstructionReadinessReason::InvalidNormalFormat};
    }
    if (!HasRenderSize(inputs.normal, inputs.renderWidth, inputs.renderHeight))
    {
        return {false, RayReconstructionReadinessReason::InvalidRenderSize};
    }
    if (!IsAnyFormat(inputs.roughness, {DXGI_FORMAT_R16_FLOAT, DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_R8_UNORM}))
    {
        return {false, RayReconstructionReadinessReason::InvalidRoughnessFormat};
    }
    if (!HasRenderSize(inputs.roughness, inputs.renderWidth, inputs.renderHeight))
    {
        return {false, RayReconstructionReadinessReason::InvalidRenderSize};
    }
    if (inputs.pathTracingDiagnostic
            ? !IsFormat(inputs.albedo, DXGI_FORMAT_R32G32B32A32_FLOAT)
            : !IsAnyFormat(inputs.albedo, {DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R16G16B16A16_FLOAT}))
    {
        return {false, RayReconstructionReadinessReason::InvalidAlbedoFormat};
    }
    if (!HasRenderSize(inputs.albedo, inputs.renderWidth, inputs.renderHeight))
    {
        return {false, RayReconstructionReadinessReason::InvalidRenderSize};
    }
    if (inputs.pathTracingDiagnostic
            ? !IsFormat(inputs.specularAlbedo, DXGI_FORMAT_R32G32B32A32_FLOAT)
            : !IsAnyFormat(inputs.specularAlbedo, {DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R16G16B16A16_FLOAT}))
    {
        return {false, RayReconstructionReadinessReason::InvalidSpecularAlbedoFormat};
    }
    if (!HasRenderSize(inputs.specularAlbedo, inputs.renderWidth, inputs.renderHeight))
    {
        return {false, RayReconstructionReadinessReason::InvalidRenderSize};
    }
    if (!IsAnyFormat(inputs.specularHitDistance, {DXGI_FORMAT_R16_FLOAT, DXGI_FORMAT_R32_FLOAT}))
    {
        return {false, RayReconstructionReadinessReason::InvalidSpecularHitDistanceFormat};
    }
    if (!HasRenderSize(inputs.specularHitDistance, inputs.renderWidth, inputs.renderHeight))
    {
        return {false, RayReconstructionReadinessReason::InvalidRenderSize};
    }
    if (!HasAnyMatrixValue(inputs.frameConstants.temporal.cameraViewToClip) ||
        !HasAnyMatrixValue(inputs.frameConstants.temporal.clipToCameraView) ||
        !HasAnyMatrixValue(inputs.frameConstants.temporal.clipToPrevClip) ||
        !HasAnyMatrixValue(inputs.frameConstants.temporal.prevClipToClip) ||
        !HasAnyMatrixValue(inputs.frameConstants.worldToCameraView) ||
        !HasAnyMatrixValue(inputs.frameConstants.cameraViewToWorld))
    {
        return {false, RayReconstructionReadinessReason::MissingCameraConstants};
    }

    return {true, RayReconstructionReadinessReason::Ready};
}

void StoreRayReconstructionInputReadiness(const RayReconstructionInputReadiness& readiness)
{
    g_streamlineAdapterState.lastRayReconstructionInputReadinessAvailable = true;
    g_streamlineAdapterState.lastRayReconstructionInputReady = readiness.ready;
    g_streamlineAdapterState.lastRayReconstructionInputReadinessReason = readiness.reason;
}

StreamlineDlssOptimalSettingsResult MakeUnavailableOptimalSettingsResult(TemporalUpscalerSupportStatus status)
{
    StreamlineDlssOptimalSettingsResult result;
    result.available = false;
    result.status = status;
    return result;
}

#if defined(RTPBRSURVEY_HAS_STREAMLINE_SDK)
RayReconstructionSupportStatus ToRayReconstructionSupportStatus(sl::Result result)
{
    switch (result)
    {
        case sl::Result::eOk:
            return RayReconstructionSupportStatus::Available;
        case sl::Result::eErrorAdapterNotSupported:
        case sl::Result::eErrorNoSupportedAdapterFound:
        case sl::Result::eErrorFeatureNotSupported:
            return RayReconstructionSupportStatus::UnsupportedAdapter;
        case sl::Result::eErrorDriverOutOfDate:
            return RayReconstructionSupportStatus::DriverOutOfDate;
        case sl::Result::eErrorOSOutOfDate:
            return RayReconstructionSupportStatus::OperatingSystemOutOfDate;
        case sl::Result::eErrorOSDisabledHWS:
            return RayReconstructionSupportStatus::HardwareSchedulingDisabled;
        case sl::Result::eErrorDeviceNotCreated:
        case sl::Result::eErrorNotInitialized:
        case sl::Result::eErrorInitNotCalled:
            return RayReconstructionSupportStatus::DeviceNotSet;
        case sl::Result::eErrorIO:
        case sl::Result::eErrorNoPlugins:
        case sl::Result::eErrorMissingProxy:
        case sl::Result::eErrorFeatureMissing:
        case sl::Result::eErrorFeatureFailedToLoad:
        case sl::Result::eErrorFeatureMissingDependency:
            return RayReconstructionSupportStatus::MissingRuntime;
        case sl::Result::eErrorMissingResourceState:
        case sl::Result::eErrorInvalidIntegration:
        case sl::Result::eErrorMissingInputParameter:
        case sl::Result::eErrorInvalidParameter:
        case sl::Result::eErrorMissingConstants:
        case sl::Result::eErrorDuplicatedConstants:
        case sl::Result::eErrorMissingOrInvalidAPI:
        case sl::Result::eErrorCommonConstantsMissing:
        case sl::Result::eErrorUnsupportedInterface:
        case sl::Result::eErrorFeatureMissingHooks:
        case sl::Result::eErrorFeatureWrongPriority:
        case sl::Result::eErrorFeatureManagerInvalidState:
        case sl::Result::eErrorInvalidState:
            return RayReconstructionSupportStatus::InvalidIntegration;
        default:
            return RayReconstructionSupportStatus::InitializationFailed;
    }
}

sl::DLSSMode ToStreamlineDlssMode(TemporalUpscalerQualityMode qualityMode)
{
    switch (qualityMode)
    {
        case TemporalUpscalerQualityMode::Native:
            return sl::DLSSMode::eDLAA;
        case TemporalUpscalerQualityMode::Quality:
            return sl::DLSSMode::eMaxQuality;
        case TemporalUpscalerQualityMode::Balanced:
            return sl::DLSSMode::eBalanced;
        case TemporalUpscalerQualityMode::Performance:
            return sl::DLSSMode::eMaxPerformance;
        case TemporalUpscalerQualityMode::UltraPerformance:
            return sl::DLSSMode::eUltraPerformance;
        default:
            return sl::DLSSMode::eOff;
    }
}

sl::DLSSPreset ToStreamlineDlssPreset(TemporalUpscalerPreset preset)
{
    switch (preset)
    {
        case TemporalUpscalerPreset::J:
            return sl::DLSSPreset::ePresetJ;
        case TemporalUpscalerPreset::K:
            return sl::DLSSPreset::ePresetK;
        case TemporalUpscalerPreset::L:
            return sl::DLSSPreset::ePresetL;
        case TemporalUpscalerPreset::M:
            return sl::DLSSPreset::ePresetM;
        case TemporalUpscalerPreset::Default:
        default:
            return sl::DLSSPreset::eDefault;
    }
}

sl::DLSSDPreset ToStreamlineDlssdPreset(TemporalUpscalerPreset preset)
{
    switch (preset)
    {
        case TemporalUpscalerPreset::J:
            return sl::DLSSDPreset::ePresetJ;
        case TemporalUpscalerPreset::K:
            return sl::DLSSDPreset::ePresetK;
        case TemporalUpscalerPreset::L:
            return sl::DLSSDPreset::ePresetL;
        case TemporalUpscalerPreset::M:
            return sl::DLSSDPreset::ePresetM;
        case TemporalUpscalerPreset::Default:
        default:
            return sl::DLSSDPreset::eDefault;
    }
}

void SetStreamlineDlssPreset(sl::DLSSOptions& options,
                             TemporalUpscalerQualityMode qualityMode,
                             TemporalUpscalerPreset preset)
{
    const sl::DLSSPreset streamlinePreset = ToStreamlineDlssPreset(preset);
    switch (qualityMode)
    {
        case TemporalUpscalerQualityMode::Native:
            options.dlaaPreset = streamlinePreset;
            break;
        case TemporalUpscalerQualityMode::Quality:
            options.qualityPreset = streamlinePreset;
            break;
        case TemporalUpscalerQualityMode::Balanced:
            options.balancedPreset = streamlinePreset;
            break;
        case TemporalUpscalerQualityMode::Performance:
            options.performancePreset = streamlinePreset;
            break;
        case TemporalUpscalerQualityMode::UltraPerformance:
            options.ultraPerformancePreset = streamlinePreset;
            break;
    }
}

void SetStreamlineDlssdPreset(sl::DLSSDOptions& options,
                              TemporalUpscalerQualityMode qualityMode,
                              TemporalUpscalerPreset preset)
{
    const sl::DLSSDPreset streamlinePreset = ToStreamlineDlssdPreset(preset);
    switch (qualityMode)
    {
        case TemporalUpscalerQualityMode::Native:
            options.dlaaPreset = streamlinePreset;
            break;
        case TemporalUpscalerQualityMode::Quality:
            options.qualityPreset = streamlinePreset;
            break;
        case TemporalUpscalerQualityMode::Balanced:
            options.balancedPreset = streamlinePreset;
            break;
        case TemporalUpscalerQualityMode::Performance:
            options.performancePreset = streamlinePreset;
            break;
        case TemporalUpscalerQualityMode::UltraPerformance:
            options.ultraPerformancePreset = streamlinePreset;
            break;
    }
}

sl::float4x4 ToStreamlineMatrix(const std::array<float, 16>& values)
{
    sl::float4x4 matrix = {};
    for (std::uint32_t row = 0; row < 4; ++row)
    {
        const std::uint32_t offset = row * 4;
        matrix.setRow(row, {values[offset], values[offset + 1], values[offset + 2], values[offset + 3]});
    }
    return matrix;
}

sl::Constants ToStreamlineConstants(const TemporalUpscalerFrameConstants& source,
                                    const TemporalUpscalerSettings& settings,
                                    bool historyReset)
{
    sl::Constants constants = {};
    constants.cameraViewToClip = ToStreamlineMatrix(source.cameraViewToClip);
    constants.clipToCameraView = ToStreamlineMatrix(source.clipToCameraView);
    constants.clipToPrevClip = ToStreamlineMatrix(source.clipToPrevClip);
    constants.prevClipToClip = ToStreamlineMatrix(source.prevClipToClip);
    constants.jitterOffset = {source.jitterOffset[0], source.jitterOffset[1]};
    constants.mvecScale = {settings.motionVectorScale[0], settings.motionVectorScale[1]};
    constants.cameraPinholeOffset = {0.0f, 0.0f};
    constants.cameraPos = {source.cameraPosition[0], source.cameraPosition[1], source.cameraPosition[2]};
    constants.cameraUp = {source.cameraUp[0], source.cameraUp[1], source.cameraUp[2]};
    constants.cameraRight = {source.cameraRight[0], source.cameraRight[1], source.cameraRight[2]};
    constants.cameraFwd = {source.cameraForward[0], source.cameraForward[1], source.cameraForward[2]};
    constants.cameraNear = source.cameraNear;
    constants.cameraFar = source.cameraFar;
    constants.cameraFOV = source.cameraFovRadians;
    constants.cameraAspectRatio = source.cameraAspectRatio;
    constants.depthInverted = source.depthInverted ? sl::Boolean::eTrue : sl::Boolean::eFalse;
    constants.cameraMotionIncluded = source.cameraMotionIncluded ? sl::Boolean::eTrue : sl::Boolean::eFalse;
    constants.motionVectors3D = sl::Boolean::eFalse;
    constants.reset = historyReset ? sl::Boolean::eTrue : sl::Boolean::eFalse;
    constants.orthographicProjection = source.orthographicProjection ? sl::Boolean::eTrue : sl::Boolean::eFalse;
    constants.motionVectorsDilated = sl::Boolean::eFalse;
    constants.motionVectorsJittered = sl::Boolean::eFalse;
    return constants;
}

TemporalUpscalerSupportStatus ToSupportStatus(sl::Result result)
{
    switch (result)
    {
        case sl::Result::eOk:
            return TemporalUpscalerSupportStatus::Available;
        case sl::Result::eErrorAdapterNotSupported:
        case sl::Result::eErrorNoSupportedAdapterFound:
        case sl::Result::eErrorFeatureNotSupported:
            return TemporalUpscalerSupportStatus::UnsupportedAdapter;
        case sl::Result::eErrorDriverOutOfDate:
            return TemporalUpscalerSupportStatus::DriverOutOfDate;
        case sl::Result::eErrorOSOutOfDate:
            return TemporalUpscalerSupportStatus::OperatingSystemOutOfDate;
        case sl::Result::eErrorOSDisabledHWS:
            return TemporalUpscalerSupportStatus::HardwareSchedulingDisabled;
        case sl::Result::eErrorDeviceNotCreated:
        case sl::Result::eErrorNotInitialized:
        case sl::Result::eErrorInitNotCalled:
            return TemporalUpscalerSupportStatus::DeviceNotSet;
        case sl::Result::eErrorIO:
        case sl::Result::eErrorNoPlugins:
        case sl::Result::eErrorMissingProxy:
        case sl::Result::eErrorFeatureMissing:
        case sl::Result::eErrorFeatureFailedToLoad:
        case sl::Result::eErrorFeatureMissingDependency:
            return TemporalUpscalerSupportStatus::MissingRuntime;
        case sl::Result::eErrorMissingResourceState:
        case sl::Result::eErrorInvalidIntegration:
        case sl::Result::eErrorMissingInputParameter:
        case sl::Result::eErrorInvalidParameter:
        case sl::Result::eErrorMissingConstants:
        case sl::Result::eErrorDuplicatedConstants:
        case sl::Result::eErrorMissingOrInvalidAPI:
        case sl::Result::eErrorCommonConstantsMissing:
        case sl::Result::eErrorUnsupportedInterface:
        case sl::Result::eErrorFeatureMissingHooks:
        case sl::Result::eErrorFeatureWrongPriority:
        case sl::Result::eErrorFeatureManagerInvalidState:
        case sl::Result::eErrorInvalidState:
            return TemporalUpscalerSupportStatus::InvalidIntegration;
        default:
            return TemporalUpscalerSupportStatus::InitializationFailed;
    }
}

TemporalUpscalerSupportStatus InitializeStreamlineAdapterWithSdk(const StreamlineAdapterInitDesc& desc)
{
    if (g_streamlineAdapterState.sdkInitialized)
    {
        return g_streamlineAdapterState.status;
    }

    const sl::Feature featuresToLoad[] = {sl::kFeatureDLSS, sl::kFeatureDLSS_RR};
    sl::Preferences preferences = {};
    preferences.featuresToLoad = featuresToLoad;
    preferences.numFeaturesToLoad = _countof(featuresToLoad);
    preferences.flags |= sl::PreferenceFlags::eUseFrameBasedResourceTagging;
    preferences.engine = sl::EngineType::eCustom;
    preferences.engineVersion = desc.engineVersion != nullptr ? desc.engineVersion : "1.0.0";
    preferences.projectId =
        desc.projectId != nullptr ? desc.projectId : "a0f57b54-1daf-4934-90ae-c4035c19df04";
    preferences.renderAPI = sl::RenderAPI::eD3D12;
    if (desc.logDirectory != nullptr)
    {
        preferences.logLevel = sl::LogLevel::eVerbose;
        preferences.pathToLogsAndData = desc.logDirectory;
    }

    const sl::Result initResult = slInit(preferences);
    if (initResult != sl::Result::eOk)
    {
        return ToSupportStatus(initResult);
    }

    g_streamlineAdapterState.sdkInitialized = true;
    return TemporalUpscalerSupportStatus::DeviceNotSet;
}

TemporalUpscalerSupportStatus SetStreamlineD3DDeviceWithSdk(ID3D12Device* device)
{
    if (!g_streamlineAdapterState.sdkInitialized || device == nullptr)
    {
        return TemporalUpscalerSupportStatus::DeviceNotSet;
    }

    const sl::Result setDeviceResult = slSetD3DDevice(device);
    if (setDeviceResult != sl::Result::eOk)
    {
        return ToSupportStatus(setDeviceResult);
    }

    LUID adapterLuid = device->GetAdapterLuid();
    sl::AdapterInfo adapterInfo = {};
    adapterInfo.deviceLUID = reinterpret_cast<std::uint8_t*>(&adapterLuid);
    adapterInfo.deviceLUIDSizeInBytes = sizeof(adapterLuid);
    const sl::Result rayReconstructionSupportResult =
        slIsFeatureSupported(sl::kFeatureDLSS_RR, adapterInfo);
    g_streamlineAdapterState.lastRayReconstructionSupportQueryResultName =
        sl::getResultAsStr(rayReconstructionSupportResult);
    g_streamlineAdapterState.rayReconstructionStatus =
        ToRayReconstructionSupportStatus(rayReconstructionSupportResult);
    return ToSupportStatus(slIsFeatureSupported(sl::kFeatureDLSS, adapterInfo));
}

void ShutdownStreamlineAdapterWithSdk()
{
    if (g_streamlineAdapterState.sdkInitialized)
    {
        // Callers drain submitted GPU work before shutdown. Release viewport feature
        // allocations while the device and tagged resources are still alive.
        if (!ReleaseStreamlineRayReconstructionResources())
            OutputDebugStringA("RR resource release failed during shutdown.\n");
        RtPbrSurvey::g_rrCrashLog.Record("streamline.shutdown.begin");
        const sl::Result result = slShutdown();
        RtPbrSurvey::g_rrCrashLog.Record("streamline.shutdown.end", static_cast<uint32_t>(result));
    }
}

TemporalUpscalerSupportInfo QueryStreamlineSupportWithSdk()
{
    return MakeSupportInfo(g_streamlineAdapterState.status);
}

RayReconstructionSupportInfo QueryStreamlineRayReconstructionSupportWithSdk()
{
    return MakeRayReconstructionSupportInfo(g_streamlineAdapterState.rayReconstructionStatus);
}

StreamlineEvaluateResult EvaluateStreamlineWithSdk(const StreamlineEvaluateInputs& inputs)
{
    if (!g_streamlineAdapterState.initialized ||
        g_streamlineAdapterState.status != TemporalUpscalerSupportStatus::Available)
    {
        return MakeUnavailableEvaluateResult(g_streamlineAdapterState.status, "availability");
    }

    if (inputs.commandList == nullptr || inputs.inputSceneColor == nullptr || inputs.depth == nullptr ||
        inputs.motionVectors == nullptr || inputs.outputSceneColor == nullptr || inputs.renderWidth == 0 ||
        inputs.renderHeight == 0 || inputs.outputWidth == 0 || inputs.outputHeight == 0)
    {
        return MakeUnavailableEvaluateResult(TemporalUpscalerSupportStatus::InvalidIntegration, "input-validation");
    }

    sl::FrameToken* frameToken = nullptr;
    const sl::Result frameTokenResult = slGetNewFrameToken(frameToken);
    if (frameTokenResult != sl::Result::eOk || frameToken == nullptr)
    {
        return MakeUnavailableEvaluateResult(
            ToSupportStatus(frameTokenResult), "frame-token", static_cast<std::int32_t>(frameTokenResult));
    }

    const sl::ViewportHandle viewport = 0;
    sl::DLSSOptions options = {};
    options.mode = ToStreamlineDlssMode(inputs.settings.qualityMode);
    options.outputWidth = inputs.outputWidth;
    options.outputHeight = inputs.outputHeight;
    options.colorBuffersHDR = sl::Boolean::eTrue;
    options.useAutoExposure = inputs.settings.autoExposure ? sl::Boolean::eTrue : sl::Boolean::eFalse;
    SetStreamlineDlssPreset(options, inputs.settings.qualityMode, inputs.settings.preset);
    const sl::Result optionsResult = slDLSSSetOptions(viewport, options);
    if (optionsResult != sl::Result::eOk)
    {
        return MakeUnavailableEvaluateResult(
            ToSupportStatus(optionsResult), "set-options", static_cast<std::int32_t>(optionsResult));
    }

    sl::Constants constants = ToStreamlineConstants(inputs.frameConstants, inputs.settings, inputs.historyReset);

    const sl::Result constantsResult = slSetConstants(constants, *frameToken, viewport);
    if (constantsResult != sl::Result::eOk)
    {
        return MakeUnavailableEvaluateResult(
            ToSupportStatus(constantsResult), "set-constants", static_cast<std::int32_t>(constantsResult));
    }

    sl::Extent renderExtent = {};
    renderExtent.width = inputs.renderWidth;
    renderExtent.height = inputs.renderHeight;
    sl::Extent outputExtent = {};
    outputExtent.width = inputs.outputWidth;
    outputExtent.height = inputs.outputHeight;

    sl::Resource inputColor(sl::ResourceType::eTex2d, inputs.inputSceneColor, D3D12_RESOURCE_STATE_COPY_SOURCE);
    sl::Resource depth(sl::ResourceType::eTex2d, inputs.depth, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    sl::Resource motionVectors(
        sl::ResourceType::eTex2d, inputs.motionVectors, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    sl::Resource outputColor(sl::ResourceType::eTex2d, inputs.outputSceneColor, D3D12_RESOURCE_STATE_COPY_DEST);
    const sl::ResourceTag tags[] = {
        {&inputColor, sl::kBufferTypeScalingInputColor, sl::ResourceLifecycle::eOnlyValidNow, &renderExtent},
        {&depth, sl::kBufferTypeDepth, sl::ResourceLifecycle::eOnlyValidNow, &renderExtent},
        {&motionVectors, sl::kBufferTypeMotionVectors, sl::ResourceLifecycle::eOnlyValidNow, &renderExtent},
        {&outputColor, sl::kBufferTypeScalingOutputColor, sl::ResourceLifecycle::eOnlyValidNow, &outputExtent},
    };
    const sl::Result tagResult = slSetTagForFrame(*frameToken, viewport, tags, _countof(tags), inputs.commandList);
    if (tagResult != sl::Result::eOk)
    {
        return MakeUnavailableEvaluateResult(
            ToSupportStatus(tagResult), "set-tags", static_cast<std::int32_t>(tagResult));
    }

    const sl::BaseStructure* evaluateInputs[] = {&viewport};
    const sl::Result evaluateResult =
        slEvaluateFeature(sl::kFeatureDLSS, *frameToken, evaluateInputs, _countof(evaluateInputs), inputs.commandList);
    if (evaluateResult != sl::Result::eOk)
    {
        return MakeUnavailableEvaluateResult(
            ToSupportStatus(evaluateResult), "evaluate", static_cast<std::int32_t>(evaluateResult));
    }

    return MakeAvailableEvaluateResult();
}

RayReconstructionEvaluateResult EvaluateStreamlineRayReconstructionWithSdk(
    const RayReconstructionEvaluateInputs& inputs)
{
    const RayReconstructionInputReadiness readiness = ValidateRayReconstructionEvaluateInputs(inputs);
    StoreRayReconstructionInputReadiness(readiness);

    if (!g_streamlineAdapterState.initialized ||
        g_streamlineAdapterState.rayReconstructionStatus != RayReconstructionSupportStatus::Available)
    {
        return StoreRayReconstructionEvaluateResult(
            MakeUnavailableRayReconstructionEvaluateResult(g_streamlineAdapterState.rayReconstructionStatus),
            g_streamlineAdapterState.lastRayReconstructionSupportQueryResultName);
    }

    if (!readiness.ready)
    {
        return StoreRayReconstructionEvaluateResult(
            MakeUnavailableRayReconstructionEvaluateResult(RayReconstructionSupportStatus::InvalidIntegration),
            "InputReadinessNotReady");
    }

    if (!inputs.enableNativeEvaluation)
    {
        return StoreRayReconstructionEvaluateResult(
            MakeUnavailableRayReconstructionEvaluateResult(RayReconstructionSupportStatus::InvalidIntegration),
            "NativeEvaluationDisabled");
    }

    sl::FrameToken* frameToken = nullptr;
    const sl::Result frameTokenResult = slGetNewFrameToken(frameToken);
    if (frameTokenResult != sl::Result::eOk || frameToken == nullptr)
    {
        return StoreRayReconstructionEvaluateResult(
            MakeUnavailableRayReconstructionEvaluateResult(ToRayReconstructionSupportStatus(frameTokenResult)),
            sl::getResultAsStr(frameTokenResult));
    }

    const sl::ViewportHandle viewport = 0;
    sl::DLSSDOptions options = {};
    options.mode = ToStreamlineDlssMode(inputs.qualityMode);
    options.outputWidth = inputs.outputWidth ? inputs.outputWidth : inputs.renderWidth;
    options.outputHeight = inputs.outputHeight ? inputs.outputHeight : inputs.renderHeight;
    options.colorBuffersHDR = sl::Boolean::eTrue;
    options.normalRoughnessMode = sl::DLSSDNormalRoughnessMode::eUnpacked;
    options.worldToCameraView = ToStreamlineMatrix(inputs.frameConstants.worldToCameraView);
    options.cameraViewToWorld = ToStreamlineMatrix(inputs.frameConstants.cameraViewToWorld);
    options.preExposure = inputs.frameConstants.preExposure;
    options.exposureScale = inputs.frameConstants.exposureScale;
    SetStreamlineDlssdPreset(options, inputs.qualityMode, inputs.preset);
    const sl::Result optionsResult = slDLSSDSetOptions(viewport, options);
    if (optionsResult != sl::Result::eOk)
    {
        return StoreRayReconstructionEvaluateResult(
            MakeUnavailableRayReconstructionEvaluateResult(ToRayReconstructionSupportStatus(optionsResult)),
            sl::getResultAsStr(optionsResult));
    }

    TemporalUpscalerSettings constantsSettings;
    constantsSettings.motionVectorScale = inputs.frameConstants.motionVectorScale;
    constantsSettings.motionVectorValueOffset = inputs.frameConstants.motionVectorValueOffset;
    sl::Constants constants =
        ToStreamlineConstants(inputs.frameConstants.temporal, constantsSettings, inputs.historyReset);
    const sl::Result constantsResult = slSetConstants(constants, *frameToken, viewport);
    if (constantsResult != sl::Result::eOk)
    {
        return StoreRayReconstructionEvaluateResult(
            MakeUnavailableRayReconstructionEvaluateResult(ToRayReconstructionSupportStatus(constantsResult)),
            sl::getResultAsStr(constantsResult));
    }

    sl::Extent renderExtent = {};
    renderExtent.width = inputs.renderWidth;
    renderExtent.height = inputs.renderHeight;

    sl::Extent outputExtent = {};
    outputExtent.width = options.outputWidth;
    outputExtent.height = options.outputHeight;

    sl::Resource denoisedSpecular(
        sl::ResourceType::eTex2d,
        inputs.pathTracingDiagnostic ? inputs.scalingOutputColor : inputs.reflectionResolvedRadiance,
        inputs.pathTracingDiagnostic ? D3D12_RESOURCE_STATE_UNORDERED_ACCESS : D3D12_RESOURCE_STATE_COPY_DEST);
    sl::Resource scalingInputColor(
        sl::ResourceType::eTex2d, inputs.scalingInputColor, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    sl::Resource depth(sl::ResourceType::eTex2d, inputs.depth, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    sl::Resource motionVectors(
        sl::ResourceType::eTex2d, inputs.motionVectors, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    sl::Resource albedo(sl::ResourceType::eTex2d, inputs.albedo, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    sl::Resource specularAlbedo(
        sl::ResourceType::eTex2d, inputs.specularAlbedo, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    sl::Resource normal(sl::ResourceType::eTex2d, inputs.normal, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    sl::Resource roughness(sl::ResourceType::eTex2d, inputs.roughness, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    sl::Resource specularHitDistance(
        sl::ResourceType::eTex2d, inputs.specularHitDistance, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    const sl::ResourceTag tags[] = {
        {&scalingInputColor, sl::kBufferTypeScalingInputColor, sl::ResourceLifecycle::eOnlyValidNow, &renderExtent},
        {&denoisedSpecular, sl::kBufferTypeScalingOutputColor, sl::ResourceLifecycle::eOnlyValidNow, &outputExtent},
        {&depth,
         inputs.pathTracingDiagnostic ? sl::kBufferTypeLinearDepth : sl::kBufferTypeDepth,
         sl::ResourceLifecycle::eOnlyValidNow,
         &renderExtent},
        {&motionVectors, sl::kBufferTypeMotionVectors, sl::ResourceLifecycle::eOnlyValidNow, &renderExtent},
        {&albedo, sl::kBufferTypeAlbedo, sl::ResourceLifecycle::eOnlyValidNow, &renderExtent},
        {&specularAlbedo, sl::kBufferTypeSpecularAlbedo, sl::ResourceLifecycle::eOnlyValidNow, &renderExtent},
        {&normal, sl::kBufferTypeNormals, sl::ResourceLifecycle::eOnlyValidNow, &renderExtent},
        {&roughness, sl::kBufferTypeRoughness, sl::ResourceLifecycle::eOnlyValidNow, &renderExtent},
        {&specularHitDistance, sl::kBufferTypeSpecularHitDistance, sl::ResourceLifecycle::eOnlyValidNow, &renderExtent},
    };
    const sl::Result tagResult = slSetTagForFrame(*frameToken, viewport, tags, _countof(tags), inputs.commandList);
    if (tagResult != sl::Result::eOk)
    {
        return StoreRayReconstructionEvaluateResult(
            MakeUnavailableRayReconstructionEvaluateResult(ToRayReconstructionSupportStatus(tagResult)),
            sl::getResultAsStr(tagResult));
    }

    const sl::BaseStructure* evaluateInputs[] = {&viewport};
    const bool firstEvaluateForResources = !g_streamlineAdapterState.rayReconstructionResourcesAllocated;
    if (firstEvaluateForResources)
    {
        RtPbrSurvey::g_rrCrashLog.Record("rr.evaluate.first.begin");
    }
    g_streamlineAdapterState.rayReconstructionResourcesAllocated = true;
    ++g_streamlineAdapterState.rayReconstructionNativeEvaluateCallCount;
    if (inputs.crashLogPacketId)
        RtPbrSurvey::g_rrCrashLog.Record("rr.packet.sdk.begin", inputs.crashLogPacketId);
    const sl::Result evaluateResult =
        slEvaluateFeature(sl::kFeatureDLSS_RR, *frameToken, evaluateInputs, _countof(evaluateInputs), inputs.commandList);
    if (inputs.crashLogPacketId)
        RtPbrSurvey::g_rrCrashLog.Record("rr.packet.sdk.end", inputs.crashLogPacketId,
                                       static_cast<uint32_t>(evaluateResult));
    if (firstEvaluateForResources)
    {
        RtPbrSurvey::g_rrCrashLog.Record("rr.evaluate.first.end", static_cast<uint32_t>(evaluateResult));
    }
    // Streamline v2.12 commonInterface.cpp returns eWarnOutOfVRAM only
    // after a successful evaluate. Preserve the warning in diagnostics, but
    // let the PT GPU output validation decide whether the result can publish.
    if (evaluateResult != sl::Result::eOk && evaluateResult != sl::Result::eWarnOutOfVRAM)
    {
        return StoreRayReconstructionEvaluateResult(
            MakeUnavailableRayReconstructionEvaluateResult(ToRayReconstructionSupportStatus(evaluateResult)),
            sl::getResultAsStr(evaluateResult));
    }

    return StoreRayReconstructionEvaluateResult(
        MakeAvailableRayReconstructionEvaluateResult(), sl::getResultAsStr(evaluateResult));
}

StreamlineDlssOptimalSettingsResult
QueryStreamlineDlssOptimalSettingsWithSdk(const StreamlineDlssOptimalSettingsInputs& inputs)
{
    if (!g_streamlineAdapterState.initialized ||
        g_streamlineAdapterState.status != TemporalUpscalerSupportStatus::Available)
    {
        return MakeUnavailableOptimalSettingsResult(g_streamlineAdapterState.status);
    }

    sl::DLSSOptions options = {};
    options.mode = ToStreamlineDlssMode(inputs.qualityMode);
    options.outputWidth = inputs.outputWidth;
    options.outputHeight = inputs.outputHeight;
    options.colorBuffersHDR = sl::Boolean::eTrue;
    options.useAutoExposure = sl::Boolean::eTrue;
    SetStreamlineDlssPreset(options, inputs.qualityMode, inputs.preset);

    sl::DLSSOptimalSettings settings = {};
    const sl::Result queryResult = slDLSSGetOptimalSettings(options, settings);
    if (queryResult != sl::Result::eOk)
    {
        return MakeUnavailableOptimalSettingsResult(ToSupportStatus(queryResult));
    }

    StreamlineDlssOptimalSettingsResult result;
    result.available = true;
    result.status = TemporalUpscalerSupportStatus::Available;
    result.recommendedRenderWidth = settings.optimalRenderWidth;
    result.recommendedRenderHeight = settings.optimalRenderHeight;
    result.minRenderWidth = settings.renderWidthMin;
    result.minRenderHeight = settings.renderHeightMin;
    result.maxRenderWidth = settings.renderWidthMax;
    result.maxRenderHeight = settings.renderHeightMax;
    return result;
}

StreamlineDlssDiagnostics QueryStreamlineDlssDiagnosticsWithSdk(const StreamlineDlssOptimalSettingsInputs& inputs)
{
    StreamlineDlssDiagnostics diagnostics;
    diagnostics.sdkMajor = SL_VERSION_MAJOR;
    diagnostics.sdkMinor = SL_VERSION_MINOR;
    diagnostics.sdkPatch = SL_VERSION_PATCH;

    if (!g_streamlineAdapterState.initialized ||
        g_streamlineAdapterState.status != TemporalUpscalerSupportStatus::Available)
    {
        return diagnostics;
    }

    sl::FeatureVersion featureVersion = {};
    if (slGetFeatureVersion(sl::kFeatureDLSS, featureVersion) == sl::Result::eOk)
    {
        diagnostics.featureVersionAvailable = true;
        diagnostics.pluginMajor = featureVersion.versionSL.major;
        diagnostics.pluginMinor = featureVersion.versionSL.minor;
        diagnostics.pluginPatch = featureVersion.versionSL.build;
        diagnostics.ngxMajor = featureVersion.versionNGX.major;
        diagnostics.ngxMinor = featureVersion.versionNGX.minor;
        diagnostics.ngxPatch = featureVersion.versionNGX.build;
    }

    const StreamlineDlssOptimalSettingsResult optimalSettings =
        QueryStreamlineDlssOptimalSettingsWithSdk(inputs);
    if (optimalSettings.available)
    {
        diagnostics.optimalSettingsAvailable = true;
        diagnostics.optimalRenderWidth = optimalSettings.recommendedRenderWidth;
        diagnostics.optimalRenderHeight = optimalSettings.recommendedRenderHeight;
        diagnostics.minRenderWidth = optimalSettings.minRenderWidth;
        diagnostics.minRenderHeight = optimalSettings.minRenderHeight;
        diagnostics.maxRenderWidth = optimalSettings.maxRenderWidth;
        diagnostics.maxRenderHeight = optimalSettings.maxRenderHeight;
    }

    sl::DLSSState state = {};
    if (slDLSSGetState(sl::ViewportHandle(0), state) == sl::Result::eOk)
    {
        diagnostics.stateAvailable = true;
        diagnostics.estimatedVramUsageInBytes = state.estimatedVRAMUsageInBytes;
    }

    return diagnostics;
}

RayReconstructionDiagnostics QueryStreamlineRayReconstructionDiagnosticsWithSdk()
{
    RayReconstructionDiagnostics diagnostics;
    diagnostics.status = g_streamlineAdapterState.rayReconstructionStatus;
    diagnostics.inputReadinessAvailable = g_streamlineAdapterState.lastRayReconstructionInputReadinessAvailable;
    diagnostics.inputReady = g_streamlineAdapterState.lastRayReconstructionInputReady;
    diagnostics.inputReadinessReason = g_streamlineAdapterState.lastRayReconstructionInputReadinessReason;
    diagnostics.supportQueryResultName = g_streamlineAdapterState.lastRayReconstructionSupportQueryResultName;
    diagnostics.lastEvaluateAvailable = g_streamlineAdapterState.lastRayReconstructionEvaluateAvailable;
    diagnostics.lastEvaluateOutputAvailable = g_streamlineAdapterState.lastRayReconstructionEvaluateOutputAvailable;
    diagnostics.lastEvaluateStatus = g_streamlineAdapterState.lastRayReconstructionEvaluateStatus;
    diagnostics.lastEvaluateResultName = g_streamlineAdapterState.lastRayReconstructionEvaluateResultName;
    diagnostics.nativeEvaluateCallCount = g_streamlineAdapterState.rayReconstructionNativeEvaluateCallCount;
    diagnostics.sdkMajor = SL_VERSION_MAJOR;
    diagnostics.sdkMinor = SL_VERSION_MINOR;
    diagnostics.sdkPatch = SL_VERSION_PATCH;

    if (!g_streamlineAdapterState.initialized ||
        g_streamlineAdapterState.rayReconstructionStatus != RayReconstructionSupportStatus::Available)
    {
        return diagnostics;
    }

    sl::FeatureVersion featureVersion = {};
    if (slGetFeatureVersion(sl::kFeatureDLSS_RR, featureVersion) == sl::Result::eOk)
    {
        diagnostics.featureVersionAvailable = true;
        diagnostics.pluginMajor = featureVersion.versionSL.major;
        diagnostics.pluginMinor = featureVersion.versionSL.minor;
        diagnostics.pluginPatch = featureVersion.versionSL.build;
        diagnostics.ngxMajor = featureVersion.versionNGX.major;
        diagnostics.ngxMinor = featureVersion.versionNGX.minor;
        diagnostics.ngxPatch = featureVersion.versionNGX.build;
    }

    return diagnostics;
}
#else
TemporalUpscalerSupportStatus InitializeStreamlineAdapterWithoutSdk(const StreamlineAdapterInitDesc& desc)
{
    UNREFERENCED_PARAMETER(desc);
    return TemporalUpscalerSupportStatus::NotIntegrated;
}

TemporalUpscalerSupportStatus SetStreamlineD3DDeviceWithoutSdk(ID3D12Device* device)
{
    UNREFERENCED_PARAMETER(device);
    return TemporalUpscalerSupportStatus::NotIntegrated;
}

void ShutdownStreamlineAdapterWithoutSdk() {}

TemporalUpscalerSupportInfo QueryStreamlineSupportWithoutSdk()
{
    return MakeSupportInfo(g_streamlineAdapterState.status);
}

RayReconstructionSupportInfo QueryStreamlineRayReconstructionSupportWithoutSdk()
{
    return MakeRayReconstructionSupportInfo(g_streamlineAdapterState.rayReconstructionStatus);
}

StreamlineEvaluateResult EvaluateStreamlineWithoutSdk(const StreamlineEvaluateInputs& inputs)
{
    UNREFERENCED_PARAMETER(inputs);
    return MakeUnavailableEvaluateResult(g_streamlineAdapterState.status, "availability");
}

StreamlineDlssOptimalSettingsResult
QueryStreamlineDlssOptimalSettingsWithoutSdk(const StreamlineDlssOptimalSettingsInputs& inputs)
{
    UNREFERENCED_PARAMETER(inputs);
    return MakeUnavailableOptimalSettingsResult(g_streamlineAdapterState.status);
}

StreamlineDlssDiagnostics QueryStreamlineDlssDiagnosticsWithoutSdk(
    const StreamlineDlssOptimalSettingsInputs& inputs)
{
    UNREFERENCED_PARAMETER(inputs);
    return {};
}

RayReconstructionDiagnostics QueryStreamlineRayReconstructionDiagnosticsWithoutSdk()
{
    RayReconstructionDiagnostics diagnostics;
    diagnostics.status = g_streamlineAdapterState.rayReconstructionStatus;
    diagnostics.inputReadinessAvailable = g_streamlineAdapterState.lastRayReconstructionInputReadinessAvailable;
    diagnostics.inputReady = g_streamlineAdapterState.lastRayReconstructionInputReady;
    diagnostics.inputReadinessReason = g_streamlineAdapterState.lastRayReconstructionInputReadinessReason;
    diagnostics.supportQueryResultName = g_streamlineAdapterState.lastRayReconstructionSupportQueryResultName;
    diagnostics.lastEvaluateAvailable = g_streamlineAdapterState.lastRayReconstructionEvaluateAvailable;
    diagnostics.lastEvaluateOutputAvailable = g_streamlineAdapterState.lastRayReconstructionEvaluateOutputAvailable;
    diagnostics.lastEvaluateStatus = g_streamlineAdapterState.lastRayReconstructionEvaluateStatus;
    diagnostics.lastEvaluateResultName = g_streamlineAdapterState.lastRayReconstructionEvaluateResultName;
    diagnostics.nativeEvaluateCallCount = g_streamlineAdapterState.rayReconstructionNativeEvaluateCallCount;
    return diagnostics;
}

RayReconstructionEvaluateResult EvaluateStreamlineRayReconstructionWithoutSdk(
    const RayReconstructionEvaluateInputs& inputs)
{
    StoreRayReconstructionInputReadiness(ValidateRayReconstructionEvaluateInputs(inputs));
    return StoreRayReconstructionEvaluateResult(
        MakeUnavailableRayReconstructionEvaluateResult(g_streamlineAdapterState.rayReconstructionStatus),
        "SDKDisabled");
}
#endif

} // namespace

TemporalUpscalerSupportInfo InitializeStreamlineAdapter(const StreamlineAdapterInitDesc& desc)
{
#if defined(RTPBRSURVEY_HAS_STREAMLINE_SDK)
    g_streamlineAdapterState.status = InitializeStreamlineAdapterWithSdk(desc);
#else
    g_streamlineAdapterState.status = InitializeStreamlineAdapterWithoutSdk(desc);
#endif
    g_streamlineAdapterState.initialized = g_streamlineAdapterState.status == TemporalUpscalerSupportStatus::Available;
    return MakeSupportInfo(g_streamlineAdapterState.status);
}

TemporalUpscalerSupportInfo SetStreamlineD3DDevice(ID3D12Device* device)
{
#if defined(RTPBRSURVEY_HAS_STREAMLINE_SDK)
    g_streamlineAdapterState.status = SetStreamlineD3DDeviceWithSdk(device);
#else
    g_streamlineAdapterState.status = SetStreamlineD3DDeviceWithoutSdk(device);
#endif
    g_streamlineAdapterState.initialized = g_streamlineAdapterState.status == TemporalUpscalerSupportStatus::Available;
    return MakeSupportInfo(g_streamlineAdapterState.status);
}

bool ReleaseStreamlineRayReconstructionResources()
{
#if defined(RTPBRSURVEY_HAS_STREAMLINE_SDK)
    if (g_streamlineAdapterState.sdkInitialized && g_streamlineAdapterState.rayReconstructionResourcesAllocated)
    {
        RtPbrSurvey::g_rrCrashLog.Record("rr.resources.free.begin");
        const sl::Result result = slFreeResources(sl::kFeatureDLSS_RR, sl::ViewportHandle(0));
        RtPbrSurvey::g_rrCrashLog.Record("rr.resources.free.end", static_cast<uint32_t>(result));
        if (result != sl::Result::eOk)
            return false;
        g_streamlineAdapterState.rayReconstructionResourcesAllocated = false;
        g_streamlineAdapterState.lastRayReconstructionEvaluateOutputAvailable = false;
    }
#endif
    return true;
}

void ShutdownStreamlineAdapter()
{
#if defined(RTPBRSURVEY_HAS_STREAMLINE_SDK)
    ShutdownStreamlineAdapterWithSdk();
#else
    ShutdownStreamlineAdapterWithoutSdk();
#endif
    g_streamlineAdapterState = {};
}

TemporalUpscalerSupportInfo QueryStreamlineSupport()
{
#if defined(RTPBRSURVEY_HAS_STREAMLINE_SDK)
    return QueryStreamlineSupportWithSdk();
#else
    return QueryStreamlineSupportWithoutSdk();
#endif
}

RayReconstructionSupportInfo QueryStreamlineRayReconstructionSupport()
{
#if defined(RTPBRSURVEY_HAS_STREAMLINE_SDK)
    return QueryStreamlineRayReconstructionSupportWithSdk();
#else
    return QueryStreamlineRayReconstructionSupportWithoutSdk();
#endif
}

StreamlineDlssOptimalSettingsResult
QueryStreamlineDlssOptimalSettings(const StreamlineDlssOptimalSettingsInputs& inputs)
{
#if defined(RTPBRSURVEY_HAS_STREAMLINE_SDK)
    return QueryStreamlineDlssOptimalSettingsWithSdk(inputs);
#else
    return QueryStreamlineDlssOptimalSettingsWithoutSdk(inputs);
#endif
}

bool QueryStreamlineRayReconstructionRenderSize(const StreamlineDlssOptimalSettingsInputs& inputs,
                                                 std::uint32_t& renderWidth,
                                                 std::uint32_t& renderHeight)
{
#if defined(RTPBRSURVEY_HAS_STREAMLINE_SDK)
    if (!g_streamlineAdapterState.initialized ||
        g_streamlineAdapterState.rayReconstructionStatus != RayReconstructionSupportStatus::Available)
    {
        return false;
    }

    sl::DLSSDOptions options = {};
    options.mode = ToStreamlineDlssMode(inputs.qualityMode);
    options.outputWidth = inputs.outputWidth;
    options.outputHeight = inputs.outputHeight;
    SetStreamlineDlssdPreset(options, inputs.qualityMode, inputs.preset);

    sl::DLSSDOptimalSettings settings = {};
    if (slDLSSDGetOptimalSettings(options, settings) != sl::Result::eOk ||
        settings.optimalRenderWidth == 0 || settings.optimalRenderHeight == 0 ||
        settings.optimalRenderWidth > inputs.outputWidth || settings.optimalRenderHeight > inputs.outputHeight)
    {
        return false;
    }
    renderWidth = settings.optimalRenderWidth;
    renderHeight = settings.optimalRenderHeight;
    return true;
#else
    UNREFERENCED_PARAMETER(inputs);
    UNREFERENCED_PARAMETER(renderWidth);
    UNREFERENCED_PARAMETER(renderHeight);
    return false;
#endif
}

StreamlineDlssDiagnostics QueryStreamlineDlssDiagnostics(const StreamlineDlssOptimalSettingsInputs& inputs)
{
#if defined(RTPBRSURVEY_HAS_STREAMLINE_SDK)
    return QueryStreamlineDlssDiagnosticsWithSdk(inputs);
#else
    return QueryStreamlineDlssDiagnosticsWithoutSdk(inputs);
#endif
}

RayReconstructionDiagnostics QueryStreamlineRayReconstructionDiagnostics()
{
#if defined(RTPBRSURVEY_HAS_STREAMLINE_SDK)
    return QueryStreamlineRayReconstructionDiagnosticsWithSdk();
#else
    return QueryStreamlineRayReconstructionDiagnosticsWithoutSdk();
#endif
}

RayReconstructionEvaluateResult EvaluateStreamlineRayReconstruction(
    const RayReconstructionEvaluateInputs& inputs)
{
#if defined(RTPBRSURVEY_HAS_STREAMLINE_SDK)
    return EvaluateStreamlineRayReconstructionWithSdk(inputs);
#else
    return EvaluateStreamlineRayReconstructionWithoutSdk(inputs);
#endif
}

StreamlineEvaluateResult EvaluateStreamline(const StreamlineEvaluateInputs& inputs)
{
#if defined(RTPBRSURVEY_HAS_STREAMLINE_SDK)
    return EvaluateStreamlineWithSdk(inputs);
#else
    return EvaluateStreamlineWithoutSdk(inputs);
#endif
}

} // namespace Engine
