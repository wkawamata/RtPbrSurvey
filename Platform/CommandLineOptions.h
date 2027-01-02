#pragma once

#include <Windows.h>

#include <filesystem>
#include <array>
#include <optional>
#include <string>
#include <vector>

namespace RtPbrSurvey
{
    struct CaptureSessionConfig;
}

namespace Platform
{

enum class ReflectionCaptureDebugView
{
    Lit,
    ResolvedRadiance,
    TemporalValidity,
    GBufferAlbedo,
    GBufferPbrParams,
    GBufferNormal,
    GBufferMotionVector,
    Depth,
    RayReconstructionSpecularAlbedo,
    RayReconstructionRoughness,
    RayReconstructionSpecularHitDistance,
    ReflectionRayMaterial,
    EvaluatedRadiance,
    SpecularEstimate,
    ResolvedSpecularEstimate,
    SpecularVariance,
};

enum class DlssSrQualityMode
{
    Dlaa,
    Quality,
    Balanced,
    Performance,
    UltraPerformance,
};

struct ReflectionCaptureCameraKeyframe
{
    UINT64 frame = 0;
    float yawDegrees = 0.0f;
};

struct ReflectionCaptureRequest
{
    UINT64 frame = 0;
    std::string caseId;
    std::filesystem::path path;
};

struct ReflectionCapturePlan
{
    UINT version = 0;
    std::vector<ReflectionCaptureCameraKeyframe> cameraKeyframes;
    std::vector<ReflectionCaptureRequest> captures;
};

struct CommandLineOptions
{
    bool useWarpDevice = false;
    UINT windowWidth = 0;
    UINT windowHeight = 0;
    std::wstring logFilePath;
    UINT logFpsInterval = 0;
    bool autoSelectGltfDamagedHelmet = false;
    std::filesystem::path benchmarkReportPath;
    UINT benchmarkInstances = 121;
    UINT benchmarkWarmupFrames = 120;
    UINT benchmarkFrames = 120;
    bool benchmarkHybrid = false;
    bool benchmarkInstancing = false;
    bool benchmarkConstantGBuffer = false;
    bool benchmarkDepthPrepass = true;
    bool benchmarkReverseDrawOrder = false;
    std::wstring autoSelectGltfAssetName;
    bool autoSelectHybridReflectionEstimatorTest = false;
    bool autoSelectParticleTest = false;
    std::optional<std::array<float, 9>> fluidConfiguration;
    int fluidDemoObstacle = 0;
    enum class FluidTransferMode { Pic, Flip, Apic };
    std::optional<FluidTransferMode> fluidTransfer;
    std::optional<float> fluidFlipRatio;
    int fluidField = -1;
    int fluidWaterMode = -1;
    int fluidDebugMask = -1;
    std::array<int, 3> fluidSliceFirst = {-1, -1, -1};
    std::array<int, 3> fluidSliceLast = {-1, -1, -1};
    int fluidStride = 0;
    bool showFluidGrid = false;
    bool showWaterDensityGrid = false;
    bool checkFluidSimulationControls = false;
    bool checkFluidPlaybackSpeed = false;
    bool checkFluidCaptureWait = false;
    bool checkFluidApply = false;
    bool checkFluidDebugCounts = false;
    bool checkFluidWaterApply = false;
    bool checkFluidWaterMesh = false;
    UINT fluidMeshTriangleBudget = 0;
    int fluidPlaybackDivisor = 0;
    std::wstring evaluationCaseName;
    std::filesystem::path sceneFilePath;
    std::filesystem::path renderPresetPath;
    bool useSceneDefaults = false;
    bool enablePathTracing = false;
    std::string pathTracingReconstruction;
    bool disableVSync = true;
    bool disablePresentTearing = false;
    bool disableD3D12DebugLayer = false;
    UINT pathTracingSampleTarget = 0;
    std::filesystem::path pathTracingHistoryValidationDirectory;
    std::filesystem::path pathTracingCapturePlanPath;
    bool hasPathTracingRandomSeed = false;
    UINT pathTracingRandomSeed = 1;
    std::optional<float> pathTracingThroughputThreshold;
    bool hasPathTracingObjectMotion = false;
    bool nrdContinuousCameraHistory = false;
    bool nrdPreview = false;
    bool pathTracingRrContinuous = false;
    bool pathTracingRrStrictSchedule = false;
    bool nonblockingFrameAcquisition = false;
    std::filesystem::path rrFenceTracePath;
    std::filesystem::path rrCrashLogPath;
    std::filesystem::path streamlineLogDirectory;
    UINT rrFenceTraceWarmup = 5;
    UINT rrFenceTraceSeconds = 30;
    bool rrFenceTraceTimingOnly = false;
    bool rrFenceTraceCalibrateVerifiedGpu = false;
    bool rrFenceTraceVSyncCycle = false;
    bool rrFenceTraceNonblockingCycle = false;
    bool pathTracingRrSeparateCompletionFence = false;
    bool pathTracingRrVerifiedPresent = false;
    bool pathTracingClassifiedShadows = true;
    bool pathTracingClassifiedPathRays = true;
    bool pathTracingPrimaryGlass16Bounces = false;
    bool rrFenceTraceCameraMotion = false;
    bool pathTracingRrSafeSerial = false;
    bool pathTracingRrChained = false;
    bool pathTracingRrThinExperiment = false;
    bool pathTracingRrSmoothVolumeExperiment = false;
    bool pathTracingRrRoughVolumeExperiment = false;
    bool pathTracingRrTransmissionMotionExperiment = false;
    bool pathTracingRrPlanarReflectionPsr = false;
    UINT pathTracingRrGlassGuideMode = 0;
    std::filesystem::path pathTracingRrLifecycleValidationDirectory;
    std::filesystem::path pathTracingRrRecoveryValidationDirectory;
    std::filesystem::path pathTracingRrRegressionValidationDirectory;
    std::filesystem::path pathTracingRrComparisonCaptureDirectory;
    bool pathTracingRrComparisonCamera = false;
    UINT pathTracingRrRecoveryMaxCheckpoints = 0;
    std::filesystem::path pathTracingRrInputCaptureDirectory;
    std::string nrdDiagnosticFailure;
    std::string nrdPrepassProfile;
    bool nrdDisableAntilag = false;
    std::string pathTracingReferenceComponent;
    float pathTracingObjectMotionX = 0.0f;
    UINT pathTracingEnvironmentMode = 0;
    bool hasPathTracingEnvironmentMode = false;
    bool enableDlssSr = false;
    bool enableDebugTexturePreview = false;
    std::string debugPreviewResourceName;
    DlssSrQualityMode dlssSrQualityMode = DlssSrQualityMode::Quality;
    std::filesystem::path capturePath;
    UINT captureAfterFrames = 0;
    bool captureSessionEnabled = false;
    std::filesystem::path captureSessionOutputDirectory;
    std::filesystem::path captureSessionOutputSubdirectory;
    std::wstring captureSessionBaseName;
    std::wstring captureSessionFormat = L"png";
    std::wstring captureSessionGifRepeat = L"infinite";
    std::wstring captureSessionGifDisposal = L"keep";
    UINT captureSessionFramesPerSecond = 60;
    UINT captureSessionMp4BitrateMbps = 12;
    UINT captureSessionFrameLimit = 0;
    UINT captureSessionWarmupFrames = 0;
    bool captureSessionFixedStep = false;
    bool hasCaptureSessionOrbit = false;
    double captureSessionOrbitDegreesPerSecond = 0.0;
    UINT captureSessionEncoderDelayMilliseconds = 0;
    bool hasCaptureSessionRoi = false;
    UINT captureSessionRoiX = 0;
    UINT captureSessionRoiY = 0;
    UINT captureSessionRoiWidth = 0;
    UINT captureSessionRoiHeight = 0;
    bool hasCaptureSessionDuration = false;
    double captureSessionDurationSeconds = 0.0;
    bool exitAfterCapture = false;
    bool enableDlssRayReconstruction = false;
    bool enableExperimentalNativeRayReconstruction = false;
    bool captureReflectionResolvedRadiance = false;
    bool captureReflectionTemporalValidity = false;
    ReflectionCaptureDebugView reflectionCaptureDebugView = ReflectionCaptureDebugView::ResolvedRadiance;
    bool reflectionStochasticSampling = false;
    bool reflectionEstimatorConstantIncidentRadiance = false;
    bool reflectionRejectedPixelNeighborhood = false;
    bool reflectionSurfaceVarianceFilter = false;
    bool reflectionSpatiotemporalSpatialPolicy = false;
    bool reflectionVarianceGuidedTemporal = false;
    float reflectionCameraDistanceScale = 1.0f;
    bool hasReflectionTemporalWeight = false;
    float reflectionTemporalWeight = 0.0f;
    float reflectionOrbitDegrees = 0.0f;
    UINT reflectionOrbitFrames = 0;
    bool hasReflectionTemporalNoiseStrength = false;
    float reflectionTemporalNoiseStrength = 0.0f;
    std::filesystem::path reflectionCapturePlanPath;
    std::string reflectionCaptureVariant;
    std::filesystem::path reflectionHdrDiagnosticsPath;
    UINT reflectionHdrDiagnosticsWarmupFrames = 32;
    UINT reflectionHdrDiagnosticsFrames = 64;
    UINT reflectionHdrDiagnosticsRoiX = 895;
    UINT reflectionHdrDiagnosticsRoiY = 278;
    UINT reflectionHdrDiagnosticsRoiWidth = 75;
    UINT reflectionHdrDiagnosticsRoiHeight = 85;
    UINT reflectionConfidenceForceStableAfterMeasurementFrames = 0;
    UINT reflectionHistoryResetAfterMeasurementFrames = 0;
};

CommandLineOptions ParseCommandLineOptions(_In_reads_(argc) WCHAR* argv[], int argc);
bool HasPathTracingDlssConflict(const CommandLineOptions& options);
bool BuildCaptureSessionConfig(const CommandLineOptions& options,
                               RtPbrSurvey::CaptureSessionConfig& config,
                               std::string& error);
bool LoadReflectionCapturePlan(const std::filesystem::path& path,
                               const std::string& variant,
                               ReflectionCapturePlan& plan,
                               std::string& error);
bool LoadPathTracingCapturePlan(const std::filesystem::path& path, ReflectionCapturePlan& plan, std::string& error);

} // namespace Platform
