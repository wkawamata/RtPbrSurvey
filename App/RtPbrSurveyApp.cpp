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

#include <algorithm>
#include <cmath>
#include <ctime>
#include <fcntl.h>
#include <fstream>
#include <iomanip>
#include <io.h>
#include <nlohmann/json.hpp>
#include <share.h>
#include <sstream>
#include <stdexcept>
#include <sys/stat.h>
#include "RtPbrSurveyApp.h"
#include "App/RenderPresetStore.h"
#include "../Platform/Win32Application.h"
#include "../Platform/AssetPath.h"
#include "../Renderer/StreamlineAdapter.h"
#include "../Renderer/ReflectionHdrDiagnosticStatistics.h"
#include "../Scene/SceneFactory.h"
#include "../Scene/SceneBuilder.h"
#include "../Scene/SceneGraph.h"
#include "../Scene/SceneDocumentJson.h"
#include "../Scene/SceneDocumentRuntimeScene.h"
#include "../Scene/CameraView.h"
#include "imgui.h"
#include "ImGuiWidgets.h"
#include "Platform/OpenOutputDirectory.h"

#include <nlohmann/json.hpp>

void RunStagedAllocatorTests(ID3D12Device* device);

namespace
{
class ParticleTestScene : public Engine::SampleScene
{
public:
    explicit ParticleTestScene(bool fluid = false) : m_fluid(fluid) {}
#ifdef RTPBRSURVEY_WITH_RTFLUID
    explicit ParticleTestScene(const RtFluid::PicSimulationSettings& settings) : m_fluid(true), m_settings(&settings) {}
#endif
    const char* Name() const override { return m_fluid ? "Fluid Particle Test" : "Particle Test"; }

    void Load() override
    {
        m_builder.Clear();
#ifdef RTPBRSURVEY_WITH_RTFLUID
        if (m_fluid)
        {
            App::FluidParticleTest::BuildScene(m_builder, *m_settings);
            Reset();
            return;
        }
#endif
        const Engine::SceneMeshId cube = m_builder.AddCube(1.0f);
        const uint32_t floor = m_builder.AddSolidColorMaterial(70, 76, 86, 255);
        const uint32_t blocker = m_builder.AddSolidColorMaterial(130, 140, 155, 255);
        const uint32_t backdrop = m_builder.AddSolidColorMaterial(24, 28, 36, 255);
        m_builder.AddInstance(cube, DirectX::XMMatrixScaling(8.0f, 0.1f, 8.0f) *
            DirectX::XMMatrixTranslation(0.0f, -0.7f, 0.0f), floor);
        m_builder.AddInstance(cube, DirectX::XMMatrixScaling(0.85f, 1.2f, 0.35f) *
            DirectX::XMMatrixTranslation(0.0f, -0.05f, 0.0f), blocker);
        m_builder.AddInstance(cube, DirectX::XMMatrixScaling(16.0f, 8.0f, 0.1f) *
            DirectX::XMMatrixTranslation(0.0f, 2.0f, -4.0f), backdrop);
        Reset();
    }

    void Reset() override
    {
        Engine::Scene& scene = m_builder.GetScene();
        scene.camera = {};
        scene.camera.fov = 50.0f;
        if (m_fluid)
        {
            // Initial Dam Break camera from Evaluation Cases / Fluid02.
            scene.camera.pos = {-0.030105235f, 1.064844251f, 4.180840969f};
            scene.camera.rot = {0.135436386f, -3.150922775f, -0.000000053274306f};
            scene.camera.up = {0.001259695f, 0.990842521f, -0.135016844f};
#ifdef RTPBRSURVEY_WITH_RTFLUID
            const auto extent = m_settings->Extent();
            const float scale = (std::max)({extent[0] / 1.6f, extent[1] / 1.2f, extent[2] / 1.0f});
            scene.camera.pos.x *= scale;
            scene.camera.pos.y *= scale;
            scene.camera.pos.z *= scale;
#endif
            const auto rotation = DirectX::XMMatrixRotationRollPitchYaw(
                scene.camera.rot.x, scene.camera.rot.y, scene.camera.rot.z);
            const auto forward = DirectX::XMVector3TransformNormal(
                DirectX::XMVectorSet(0.0f, 0.0f, 1.0f, 0.0f), rotation);
            DirectX::XMStoreFloat3(&scene.camera.gazePoint, DirectX::XMLoadFloat3(&scene.camera.pos) + forward);
        }
        else
        {
            scene.camera.pos = {0.0f, 0.0f, 5.5f};
        }
    }

    void Update(float, const Engine::SampleSceneUpdateContext&) override
    {
    }

    Engine::Scene& GetScene() override { return m_builder.GetScene(); }
    const Engine::Scene& GetScene() const override { return m_builder.GetScene(); }
    Engine::SceneMesh& GetMesh() override { return m_builder.GetMesh(); }
    const Engine::SceneMesh& GetMesh() const override { return m_builder.GetMesh(); }
    int DisplayInstanceCount() const override { return static_cast<int>(m_builder.GetScene().instances.size()); }
    int MaxDisplayInstanceCount() const override { return DisplayInstanceCount(); }
    void SetDisplayInstanceCount(int) override {}
    float DefaultMeshScale() const override { return 1.0f; }

private:
    Engine::SceneBuilder m_builder;
    bool m_fluid;
#ifdef RTPBRSURVEY_WITH_RTFLUID
    const RtFluid::PicSimulationSettings* m_settings = nullptr;
#endif
};

const char* RenderingPathMetadataName(RtPbrSurveyEngine::RenderingPath renderingPath)
{
    switch (renderingPath)
    {
        case RtPbrSurveyEngine::RenderingPath::Forward:
            return "forward";
        case RtPbrSurveyEngine::RenderingPath::PathTracing:
            return "path-tracing";
        default:
            return "deferred";
    }
}

std::string WideToUtf8(const std::wstring& value)
{
    if (value.empty())
    {
        return {};
    }

    const int length = WideCharToMultiByte(
        CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
    if (length <= 0)
    {
        throw std::runtime_error("Failed to convert command-line text to UTF-8.");
    }
    std::string result(static_cast<size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8,
                        0,
                        value.c_str(),
                        static_cast<int>(value.size()),
                        result.data(),
                        length,
                        nullptr,
                        nullptr);
    return result;
}

static_assert(Engine::ImGuiSystem::kMaxTextureCount >= RtPbrSurveyEngine::kMaxDebugTextureOutputCount);

RtPbrSurveyEngine::RenderViewMode GetReflectionCaptureRenderViewMode(
    Platform::ReflectionCaptureDebugView debugView)
{
    switch (debugView)
    {
        case Platform::ReflectionCaptureDebugView::Lit:
            return RtPbrSurveyEngine::RenderViewMode::LightPass;
        case Platform::ReflectionCaptureDebugView::TemporalValidity:
            return RtPbrSurveyEngine::RenderViewMode::ReflectionTemporalValidity;
        case Platform::ReflectionCaptureDebugView::GBufferAlbedo:
            return RtPbrSurveyEngine::RenderViewMode::GBufferAlbedo;
        case Platform::ReflectionCaptureDebugView::GBufferPbrParams:
            return RtPbrSurveyEngine::RenderViewMode::GBufferPBRParams;
        case Platform::ReflectionCaptureDebugView::GBufferNormal:
            return RtPbrSurveyEngine::RenderViewMode::GBufferNormal;
        case Platform::ReflectionCaptureDebugView::GBufferMotionVector:
            return RtPbrSurveyEngine::RenderViewMode::GBufferMotionVector;
        case Platform::ReflectionCaptureDebugView::Depth:
            return RtPbrSurveyEngine::RenderViewMode::Depth;
        case Platform::ReflectionCaptureDebugView::RayReconstructionSpecularAlbedo:
            return RtPbrSurveyEngine::RenderViewMode::RayReconstructionSpecularAlbedo;
        case Platform::ReflectionCaptureDebugView::RayReconstructionRoughness:
            return RtPbrSurveyEngine::RenderViewMode::RayReconstructionRoughness;
        case Platform::ReflectionCaptureDebugView::RayReconstructionSpecularHitDistance:
            return RtPbrSurveyEngine::RenderViewMode::RayReconstructionSpecularHitDistance;
        case Platform::ReflectionCaptureDebugView::ReflectionRayMaterial:
            return RtPbrSurveyEngine::RenderViewMode::ReflectionRayMaterial;
        case Platform::ReflectionCaptureDebugView::EvaluatedRadiance:
            return RtPbrSurveyEngine::RenderViewMode::ReflectionEvaluatedRadiance;
        case Platform::ReflectionCaptureDebugView::SpecularEstimate:
            return RtPbrSurveyEngine::RenderViewMode::ReflectionSpecularEstimate;
        case Platform::ReflectionCaptureDebugView::ResolvedSpecularEstimate:
            return RtPbrSurveyEngine::RenderViewMode::ReflectionResolvedSpecularEstimate;
        case Platform::ReflectionCaptureDebugView::SpecularVariance:
            return RtPbrSurveyEngine::RenderViewMode::ReflectionSpecularVariance;
        case Platform::ReflectionCaptureDebugView::ResolvedRadiance:
        default:
            return RtPbrSurveyEngine::RenderViewMode::ReflectionResolvedRadiance;
    }
}

Engine::TemporalUpscalerQualityMode GetDlssSrQualityMode(Platform::DlssSrQualityMode qualityMode)
{
    switch (qualityMode)
    {
        case Platform::DlssSrQualityMode::Dlaa:
            return Engine::TemporalUpscalerQualityMode::Native;
        case Platform::DlssSrQualityMode::Quality:
            return Engine::TemporalUpscalerQualityMode::Quality;
        case Platform::DlssSrQualityMode::Balanced:
            return Engine::TemporalUpscalerQualityMode::Balanced;
        case Platform::DlssSrQualityMode::Performance:
            return Engine::TemporalUpscalerQualityMode::Performance;
        case Platform::DlssSrQualityMode::UltraPerformance:
            return Engine::TemporalUpscalerQualityMode::UltraPerformance;
        default:
            return Engine::TemporalUpscalerQualityMode::Quality;
    }
}

} // namespace

RtPbrSurveyApp::RtPbrSurveyApp(UINT width, UINT height, std::wstring name)
    : m_windowInfo(Platform::CreateWindowInfo(width, height, name)), m_prevTime(std::chrono::steady_clock::now()), m_sceneRenderer(m_graphicsDevice)
{
}

_Use_decl_annotations_ void RtPbrSurveyApp::ParseCommandLineArgs(WCHAR* argv[], int argc)
{
    m_commandLineOptions = Platform::ParseCommandLineOptions(argv, argc);
    if (m_commandLineOptions.benchmarkReverseDrawOrder &&
        (m_commandLineOptions.benchmarkReportPath.empty() || m_commandLineOptions.benchmarkInstancing))
    {
        throw std::invalid_argument("Reverse order requires benchmark automation with instancing OFF.");
    }
    m_sceneRenderer.EngineForDebugTools().SetBenchmarkPipelineStats(
        !m_commandLineOptions.benchmarkReportPath.empty(), m_commandLineOptions.benchmarkReverseDrawOrder);
    if (!m_commandLineOptions.benchmarkDepthPrepass && m_commandLineOptions.benchmarkReportPath.empty())
    {
        throw std::invalid_argument("Depth prepass OFF is restricted to benchmark automation.");
    }
    m_sceneRenderer.EngineForDebugTools().SetDepthPrepass(m_commandLineOptions.benchmarkDepthPrepass);
    if (m_commandLineOptions.benchmarkConstantGBuffer &&
        (m_commandLineOptions.benchmarkReportPath.empty() || m_commandLineOptions.benchmarkHybrid))
    {
        throw std::invalid_argument("Constant GBuffer is restricted to raster benchmark automation.");
    }
    m_sceneRenderer.EngineForDebugTools().SetConstantGBufferBenchmark(m_commandLineOptions.benchmarkConstantGBuffer);
    m_sceneRenderer.EngineForDebugTools().SetGeometryInstancing(m_commandLineOptions.benchmarkInstancing);
    m_sceneRenderer.EngineForDebugTools().SetRasterBenchmarkMode(
        !m_commandLineOptions.benchmarkReportPath.empty() && !m_commandLineOptions.benchmarkHybrid);
    if (m_commandLineOptions.windowWidth != 0)
    {
        m_windowInfo.width = m_commandLineOptions.windowWidth;
        m_windowInfo.height = m_commandLineOptions.windowHeight;
        m_windowInfo.aspectRatio = static_cast<float>(m_windowInfo.width) / m_windowInfo.height;
    }
    m_sceneRenderer.EngineForDebugTools().SetVSyncEnabled(!m_commandLineOptions.disableVSync);
    m_sceneRenderer.EngineForDebugTools().SetPresentTearingEnabled(!m_commandLineOptions.disablePresentTearing);
    if (m_commandLineOptions.hasPathTracingObjectMotion &&
        (m_commandLineOptions.sceneFilePath.empty() || m_commandLineOptions.capturePath.empty()))
    {
        throw std::invalid_argument("-PathTracingObjectMotionX requires -SceneFile and -CapturePath.");
    }
    if (!m_commandLineOptions.reflectionHdrDiagnosticsPath.empty() &&
        (!m_commandLineOptions.capturePath.empty() || m_commandLineOptions.captureSessionEnabled ||
         !m_commandLineOptions.reflectionCapturePlanPath.empty()))
    {
        throw std::invalid_argument(
            "-ReflectionHdrDiagnostics is mutually exclusive with screenshot capture automation.");
    }
    const UINT autoSelectModeCount =
        static_cast<UINT>(!m_commandLineOptions.benchmarkReportPath.empty()) +
        static_cast<UINT>(m_commandLineOptions.autoSelectGltfDamagedHelmet) +
        static_cast<UINT>(!m_commandLineOptions.autoSelectGltfAssetName.empty()) +
        static_cast<UINT>(m_commandLineOptions.autoSelectHybridReflectionEstimatorTest) +
        static_cast<UINT>(!m_commandLineOptions.evaluationCaseName.empty()) +
        static_cast<UINT>(!m_commandLineOptions.sceneFilePath.empty());
    if (autoSelectModeCount > 1)
    {
        throw std::invalid_argument(
            "-AutoSelectGltfDamagedHelmet, -AutoSelectGltfAsset, "
            "-AutoSelectHybridReflectionEstimatorTest, -EvaluationCase, and -SceneFile are mutually exclusive.");
    }
    if (!m_commandLineOptions.benchmarkReportPath.empty() &&
        (m_commandLineOptions.enablePathTracing || m_commandLineOptions.enableDlssSr ||
         (!m_commandLineOptions.capturePath.empty() &&
          (m_commandLineOptions.exitAfterCapture ||
           m_commandLineOptions.captureAfterFrames + 10 >= m_commandLineOptions.benchmarkWarmupFrames)) ||
         m_commandLineOptions.captureSessionEnabled ||
         !m_commandLineOptions.reflectionCapturePlanPath.empty() ||
         !m_commandLineOptions.reflectionHdrDiagnosticsPath.empty()))
    {
        throw std::invalid_argument("Benchmark automation cannot be combined with capture, PT, or DLSS automation.");
    }
    if (!m_commandLineOptions.evaluationCaseName.empty() && m_commandLineOptions.useSceneDefaults)
    {
        throw std::invalid_argument("-EvaluationCase and -UseSceneDefaults are mutually exclusive.");
    }
    if (m_commandLineOptions.pathTracingSampleTarget > 0 && m_commandLineOptions.capturePath.empty())
    {
        throw std::invalid_argument("-PathTracingSamples requires -CapturePath.");
    }
    if (!m_commandLineOptions.pathTracingRrComparisonCaptureDirectory.empty() &&
        (m_commandLineOptions.sceneFilePath.empty() || m_commandLineOptions.logFilePath.empty() ||
         !m_commandLineOptions.enableExperimentalNativeRayReconstruction ||
         !m_commandLineOptions.pathTracingRrRecoveryValidationDirectory.empty() ||
         !m_commandLineOptions.pathTracingRrRegressionValidationDirectory.empty() ||
         !m_commandLineOptions.pathTracingRrInputCaptureDirectory.empty() ||
         !m_commandLineOptions.pathTracingRrLifecycleValidationDirectory.empty() ||
         !m_commandLineOptions.pathTracingHistoryValidationDirectory.empty() ||
         !m_commandLineOptions.capturePath.empty() || m_commandLineOptions.captureSessionEnabled ||
         !m_commandLineOptions.pathTracingCapturePlanPath.empty() ||
         !m_commandLineOptions.reflectionCapturePlanPath.empty()))
        throw std::invalid_argument("RR comparison capture requires an exclusive PT/RR scene and log.");
    if (!m_commandLineOptions.pathTracingRrRegressionValidationDirectory.empty() &&
        (m_commandLineOptions.sceneFilePath.empty() || m_commandLineOptions.logFilePath.empty() ||
         !m_commandLineOptions.enableExperimentalNativeRayReconstruction ||
         !m_commandLineOptions.pathTracingRrRecoveryValidationDirectory.empty() ||
         !m_commandLineOptions.pathTracingRrInputCaptureDirectory.empty() ||
         !m_commandLineOptions.pathTracingRrLifecycleValidationDirectory.empty() ||
         !m_commandLineOptions.pathTracingHistoryValidationDirectory.empty() ||
         !m_commandLineOptions.capturePath.empty() || m_commandLineOptions.captureSessionEnabled ||
         !m_commandLineOptions.pathTracingCapturePlanPath.empty() ||
         !m_commandLineOptions.reflectionCapturePlanPath.empty()))
        throw std::invalid_argument("RR regression validation requires an exclusive PT/RR scene and log.");
    if (!m_commandLineOptions.pathTracingRrRecoveryValidationDirectory.empty() &&
        (m_commandLineOptions.sceneFilePath.empty() || m_commandLineOptions.logFilePath.empty() ||
         !m_commandLineOptions.enableExperimentalNativeRayReconstruction ||
         !m_commandLineOptions.pathTracingRrInputCaptureDirectory.empty() ||
         !m_commandLineOptions.pathTracingRrLifecycleValidationDirectory.empty() ||
         !m_commandLineOptions.pathTracingHistoryValidationDirectory.empty() ||
         !m_commandLineOptions.capturePath.empty() || m_commandLineOptions.captureSessionEnabled ||
         !m_commandLineOptions.pathTracingCapturePlanPath.empty() ||
         !m_commandLineOptions.reflectionCapturePlanPath.empty()))
        throw std::invalid_argument("RR recovery validation requires an exclusive running PT/RR scene and log.");
    if (!m_commandLineOptions.pathTracingRrInputCaptureDirectory.empty() &&
        (m_commandLineOptions.sceneFilePath.empty() || m_commandLineOptions.logFilePath.empty() ||
         !m_commandLineOptions.enableExperimentalNativeRayReconstruction ||
         m_commandLineOptions.pathTracingReconstruction != "rr" ||
         !m_commandLineOptions.pathTracingRrLifecycleValidationDirectory.empty() ||
         !m_commandLineOptions.capturePath.empty() || m_commandLineOptions.captureSessionEnabled ||
         !m_commandLineOptions.pathTracingHistoryValidationDirectory.empty() ||
         !m_commandLineOptions.pathTracingCapturePlanPath.empty() ||
         !m_commandLineOptions.reflectionCapturePlanPath.empty()))
        throw std::invalid_argument("RR input capture requires SceneFile, LogToFile, native RR and exclusive capture control.");
    if (!m_commandLineOptions.pathTracingRrLifecycleValidationDirectory.empty() &&
        (m_commandLineOptions.sceneFilePath.empty() || m_commandLineOptions.logFilePath.empty() ||
         !m_commandLineOptions.enableExperimentalNativeRayReconstruction || !m_commandLineOptions.capturePath.empty() ||
         !m_commandLineOptions.pathTracingHistoryValidationDirectory.empty()))
        throw std::invalid_argument(
            "RR lifecycle validation requires SceneFile, LogToFile, native opt-in and exclusive capture control.");
    if (!m_commandLineOptions.pathTracingHistoryValidationDirectory.empty())
    {
        if (m_commandLineOptions.sceneFilePath.empty() || m_commandLineOptions.logFilePath.empty() ||
            !m_commandLineOptions.capturePath.empty() || m_commandLineOptions.captureSessionEnabled ||
            !m_commandLineOptions.reflectionCapturePlanPath.empty() ||
            !m_commandLineOptions.pathTracingCapturePlanPath.empty() ||
            !m_commandLineOptions.reflectionHdrDiagnosticsPath.empty() ||
            m_commandLineOptions.pathTracingSampleTarget != 0)
        {
            throw std::invalid_argument(
                "-PathTracingHistoryValidation requires -SceneFile and -LogToFile, "
                "and is mutually exclusive with other capture automation.");
        }
    }
    if (m_commandLineOptions.checkFluidCaptureWait &&
        (!m_commandLineOptions.captureSessionEnabled || m_commandLineOptions.captureSessionFrameLimit < 66))
    {
        throw std::invalid_argument("-CheckFluidCaptureWait requires a Capture Session of at least 66 frames.");
    }
    if (m_commandLineOptions.captureSessionEnabled)
    {
        if (!m_sceneRenderer.EngineForDebugTools().SetMp4DiagnosticAppendDelay(
            m_commandLineOptions.captureSessionEncoderDelayMilliseconds))
            throw std::runtime_error("Could not configure MP4 diagnostic append delay.");
        if (!m_commandLineOptions.capturePath.empty() || !m_commandLineOptions.reflectionCapturePlanPath.empty() ||
            !m_commandLineOptions.pathTracingCapturePlanPath.empty())
        {
            throw std::invalid_argument("Capture Session is mutually exclusive with existing screenshot automation.");
        }
        RtPbrSurvey::CaptureSessionConfig config;
        std::string error;
        if (!Platform::BuildCaptureSessionConfig(m_commandLineOptions, config, error))
        {
            throw std::invalid_argument(error);
        }
    }
    if (Platform::HasPathTracingDlssConflict(m_commandLineOptions))
    {
        throw std::invalid_argument(
            "-EnablePathTracing is mutually exclusive with DLSS SR and reflection capture automation.");
    }
    if (!m_commandLineOptions.pathTracingCapturePlanPath.empty())
    {
        if (m_commandLineOptions.sceneFilePath.empty() || m_commandLineOptions.logFilePath.empty() ||
            !m_commandLineOptions.debugPreviewResourceName.starts_with("PathTracing.") ||
            !m_commandLineOptions.capturePath.empty() || !m_commandLineOptions.reflectionCapturePlanPath.empty() ||
            !m_commandLineOptions.reflectionHdrDiagnosticsPath.empty() ||
            m_commandLineOptions.reflectionOrbitFrames != 0)
        {
            throw std::invalid_argument(
                "-PathTracingCapturePlan requires -SceneFile, -LogToFile and a PathTracing debug resource, "
                "and cannot be combined with other camera/capture automation.");
        }
        std::string error;
        if (!Platform::LoadPathTracingCapturePlan(
                m_commandLineOptions.pathTracingCapturePlanPath, m_reflectionCapturePlan, error))
        {
            throw std::invalid_argument(error);
        }
    }
    if (!m_commandLineOptions.reflectionCapturePlanPath.empty())
    {
        if (!m_commandLineOptions.capturePath.empty())
        {
            throw std::invalid_argument("-CapturePath and -ReflectionCapturePlan are mutually exclusive.");
        }

        std::string error;
        if (!Platform::LoadReflectionCapturePlan(m_commandLineOptions.reflectionCapturePlanPath,
                                                 m_commandLineOptions.reflectionCaptureVariant,
                                                 m_reflectionCapturePlan,
                                                 error))
        {
            throw std::invalid_argument(error);
        }
    }
    if (m_commandLineOptions.useWarpDevice)
    {
        m_windowInfo.title = m_windowInfo.title + L" (WARP)";
    }
}

void RtPbrSurveyApp::OnInit()
{
    auto& crashLog = RtPbrSurvey::g_rrCrashLog;
    if (!m_commandLineOptions.rrCrashLogPath.empty())
    {
        crashLog.Open(m_commandLineOptions.rrCrashLogPath);
    }
    crashLog.Record("app.init.begin", GetWidth(), GetHeight());
    // Streamline needs the device at startup even when an interactive session starts in NRD or Native PT.
    const bool initializeStreamline = !m_commandLineOptions.enablePathTracing ||
        m_commandLineOptions.enableExperimentalNativeRayReconstruction || !m_commandLineOptions.exitAfterCapture;
    if (initializeStreamline)
    {
        Engine::StreamlineAdapterInitDesc streamlineInitDesc = {L"RtPbrSurvey"};
        if (!m_commandLineOptions.streamlineLogDirectory.empty())
        {
            streamlineInitDesc.logDirectory = m_commandLineOptions.streamlineLogDirectory.c_str();
        }
        crashLog.Record("streamline.init.begin");
        Engine::InitializeStreamlineAdapter(streamlineInitDesc);
        crashLog.Record("streamline.init.end");
    }

    CreateSampleScenes();

    GraphicsDeviceDesc deviceDesc = {};
    deviceDesc.hwnd = Win32Application::GetHwnd();
    deviceDesc.swapChainWidth = GetWidth();
    deviceDesc.swapChainHeight = GetHeight();
    deviceDesc.bufferCount = RtPbrSurveyEngine::kSwapChainBufferCount;
    deviceDesc.swapChainFormat = RtPbrSurveyEngine::kSwapChainFormat;
    deviceDesc.useWarpDevice = m_commandLineOptions.useWarpDevice;
    deviceDesc.enableDebugLayer = !m_commandLineOptions.disableD3D12DebugLayer;
    if (initializeStreamline)
    {
        deviceDesc.deviceCreatedHandler = [](ID3D12Device* device) { Engine::SetStreamlineD3DDevice(device); };
    }
    crashLog.Record("graphics.init.begin");
    m_graphicsDevice.Initialize(deviceDesc);
    crashLog.Record("graphics.init.end");
#ifdef RTPBRSURVEY_WITH_RTFLUID
    if (m_commandLineOptions.fluidConfiguration || m_commandLineOptions.fluidTransfer || m_commandLineOptions.fluidFlipRatio)
    {
        const std::string error = App::FluidParticleTest::CheckMemoryBudget(
            m_graphicsDevice.Device(), m_graphicsDevice.DxgiFactory(), m_fluidParticleTest.Configuration());
        if (!error.empty())
            throw std::invalid_argument(error);
    }
#endif

    // Open debug log file and query ID3D12InfoQueue for D3D12 message capture.
    if (!m_commandLineOptions.logFilePath.empty())
    {
        const std::filesystem::path logPath(m_commandLineOptions.logFilePath);
        if (logPath.has_parent_path())
        {
            std::error_code directoryError;
            std::filesystem::create_directories(logPath.parent_path(), directoryError);
        }
        int fd = -1;
        errno_t err = _wsopen_s(&fd, m_commandLineOptions.logFilePath.c_str(), _O_WRONLY | _O_CREAT | _O_TRUNC | _O_TEXT,
                                _SH_DENYNO, _S_IREAD | _S_IWRITE);
        if (err == 0)
        {
            m_logFile = _fdopen(fd, "wt");
            if (m_logFile == nullptr)
            {
                _close(fd);
            }
        }
        if (m_logFile)
        {
            m_graphicsDevice.Device()->QueryInterface(IID_PPV_ARGS(&m_d3d12InfoQueue));
            if (m_d3d12InfoQueue)
            {
                m_d3d12InfoQueue->SetMessageCountLimit(100000);
                FlushD3D12DebugMessages();
            }
        }
        else
        {
            const std::wstring message = L"Failed to open -LogToFile: " + logPath.wstring() + L"\n";
            OutputDebugStringW(message.c_str());
        }
    }

    InitializeImGui();
    m_sceneRenderer.EngineForDebugTools().SetNonblockingFrameAcquisition(
        m_commandLineOptions.nonblockingFrameAcquisition);
    m_sceneRenderer.EngineForDebugTools().SetPathTracingClassifiedShadows(
        m_commandLineOptions.pathTracingClassifiedShadows);
    m_sceneRenderer.EngineForDebugTools().SetPathTracingClassifiedPathRays(
        m_commandLineOptions.pathTracingClassifiedPathRays);
    m_sceneRenderer.EngineForDebugTools().SetRrSafeInputs(m_commandLineOptions.pathTracingRrSafeSerial);
    if (m_commandLineOptions.pathTracingRrChained &&
        (m_commandLineOptions.pathTracingRrStrictSchedule ||
         !m_commandLineOptions.pathTracingRrInputCaptureDirectory.empty() ||
         !m_commandLineOptions.pathTracingRrLifecycleValidationDirectory.empty() ||
         !m_commandLineOptions.pathTracingHistoryValidationDirectory.empty()))
        throw std::invalid_argument("Chained RR cannot use strict first-output/lifecycle validators.");
    m_sceneRenderer.EngineForDebugTools().SetRrChainedSchedule(m_commandLineOptions.pathTracingRrChained);
    m_sceneRenderer.EngineForDebugTools().SetRrSeparateCompletionFence(
        m_commandLineOptions.pathTracingRrSeparateCompletionFence);
    m_sceneRenderer.EngineForDebugTools().SetRrVerifiedPresent(m_commandLineOptions.pathTracingRrVerifiedPresent);
    // First-output/lifecycle validators require the observable Ready phase.
    m_sceneRenderer.EngineForDebugTools().SetRrEagerProduction(
        !m_commandLineOptions.pathTracingRrStrictSchedule &&
        m_commandLineOptions.pathTracingRrInputCaptureDirectory.empty() &&
        m_commandLineOptions.pathTracingRrLifecycleValidationDirectory.empty() &&
        m_commandLineOptions.pathTracingHistoryValidationDirectory.empty());
    m_sceneRenderer.SetUpdateHandler([this]()
    {
        UpdateSampleState();
        UpdateCaptureSessionTiming();
    });
    m_sceneRenderer.SetLightingParams(m_lightingParams);
    m_sceneRenderer.SetRenderingPath(m_renderingPath);
    m_sceneRenderer.SetLightingPassDebugGradient(m_lightingPassDebugGradient);
    m_sceneRenderer.SetBackBufferClearColor(m_backBufferClearColor);
    m_sceneRenderer.SetDisplayInstanceCount(0);
    m_sceneRenderer.SetToneMapParams(m_toneMapParams);
    m_sceneRenderer.SetRenderViewMode(m_renderViewMode);

#ifdef RTPBRSURVEY_NRD_SDK_DIAGNOSTICS
    if (!m_commandLineOptions.pathTracingReferenceComponent.empty())
        m_sceneRenderer.EngineForDebugTools().SetPathTracingReferenceComponentForDiagnostics(
            m_commandLineOptions.pathTracingReferenceComponent);
    if (!m_commandLineOptions.nrdPrepassProfile.empty())
        m_sceneRenderer.EngineForDebugTools().SetNrdPrepassProfileForDiagnostics(
            m_commandLineOptions.nrdPrepassProfile);
    m_sceneRenderer.EngineForDebugTools().SetNrdAntilagDisabledForDiagnostics(
        m_commandLineOptions.nrdDisableAntilag);
    m_sceneRenderer.EngineForDebugTools().SetNrdFailureInjectionForDiagnostics(
        m_commandLineOptions.nrdDiagnosticFailure == "initialization",
        m_commandLineOptions.nrdDiagnosticFailure == "last-dispatch"       ? 0u
        : m_commandLineOptions.nrdDiagnosticFailure == "after-four-frames" ? 4u
                                                                           : UINT_MAX);
#else
    if (m_commandLineOptions.nrdDisableAntilag)
        throw std::invalid_argument("-NrdDisableAntilag requires NRD SDK diagnostics.");
    if (!m_commandLineOptions.nrdDiagnosticFailure.empty())
        throw std::invalid_argument("-NrdDiagnosticFailure requires NRD SDK diagnostics.");
    if (!m_commandLineOptions.nrdPrepassProfile.empty())
        throw std::invalid_argument("-NrdPrepassProfile requires NRD SDK diagnostics.");
    if (!m_commandLineOptions.pathTracingReferenceComponent.empty())
        throw std::invalid_argument("-PathTracingReferenceComponent requires NRD SDK diagnostics.");
#endif
    m_sceneRenderer.Initialize(GetWidth(), GetHeight());

    // Initialize scene config paths
    {
        const std::filesystem::path exeDir(Platform::GetApplicationAssetsPath());
        const auto relativeDefaults = std::filesystem::path(L"Assets/Config/scene_config_default.json");
        std::filesystem::path defaultsPath = exeDir / relativeDefaults;
        // Development builds can live at different depths inside the checkout.
        for (auto dir = exeDir; !dir.empty(); dir = dir.parent_path())
        {
            std::error_code error;
            if (std::filesystem::is_regular_file(dir / L"RtPbrSurvey.vcxproj", error) &&
                std::filesystem::is_regular_file(dir / relativeDefaults, error))
            {
                defaultsPath = dir / relativeDefaults;
                break;
            }
            if (dir == dir.parent_path())
                break;
        }
        const auto defaultsPathUtf8 = defaultsPath.make_preferred().u8string();
        const std::string defaultsPathA(defaultsPathUtf8.begin(), defaultsPathUtf8.end());

        char appDataPath[MAX_PATH];
        DWORD appDataLen = GetEnvironmentVariableA("APPDATA", appDataPath, MAX_PATH);
        std::string userConfigPath;
        if (appDataLen > 0 && appDataLen < MAX_PATH)
        {
            userConfigPath = std::string(appDataPath) + "\\RtPbrSurvey";
            CreateDirectoryA(userConfigPath.c_str(), nullptr);
            userConfigPath += "\\scene_config.json";
        }
        else
        {
            userConfigPath = std::string(defaultsPathA);
            size_t pos = userConfigPath.rfind('\\');
            if (pos != std::string::npos)
                userConfigPath.resize(pos + 1);
            userConfigPath += "scene_config.json";
        }

        m_sceneConfig.SetPaths(defaultsPathA, userConfigPath);
        std::string evaluationStatePath = userConfigPath;
        const size_t separator = evaluationStatePath.find_last_of("\\/");
        if (separator != std::string::npos)
        {
            evaluationStatePath.resize(separator + 1);
        }
        else
        {
            evaluationStatePath.clear();
        }
        evaluationStatePath += "evaluation_states.json";
        m_evaluationStates.SetPath(evaluationStatePath);
        std::string evaluationLoadError;
        if (!m_evaluationStates.Load(&evaluationLoadError))
        {
            m_evaluationStatus = "Load failed: " + evaluationLoadError;
            DBG_PRINT("Evaluation state load failed: %s\n", evaluationLoadError.c_str());
        }
        const std::filesystem::path bundledCases = defaultsPath.parent_path() / L"EvaluationCases" / L"Bistro.json";
        if (!m_evaluationStates.LoadBundled(bundledCases, &evaluationLoadError))
        {
            m_evaluationStatus = "Bundled evaluation cases failed to load: " + evaluationLoadError;
            DBG_PRINT("Bundled evaluation case load failed: %s\n", evaluationLoadError.c_str());
        }
    }

    if (!m_commandLineOptions.sceneFilePath.empty())
    {
        OpenFileScene();
        m_debugUiVisible = m_commandLineOptions.enableDebugTexturePreview;
    }
    else if (!m_commandLineOptions.benchmarkReportPath.empty() || m_commandLineOptions.autoSelectGltfDamagedHelmet ||
        !m_commandLineOptions.autoSelectGltfAssetName.empty() ||
        m_commandLineOptions.autoSelectHybridReflectionEstimatorTest || m_commandLineOptions.autoSelectParticleTest ||
        !m_commandLineOptions.evaluationCaseName.empty())
    {
        if (!m_commandLineOptions.evaluationCaseName.empty())
        {
            const std::string evaluationCaseName = WideToUtf8(m_commandLineOptions.evaluationCaseName);
            const auto state = std::find_if(m_evaluationStates.States().begin(),
                                            m_evaluationStates.States().end(),
                                            [&evaluationCaseName](const RtPbrSurvey::EvaluationState& candidate)
                                            { return candidate.name == evaluationCaseName; });
            if (state == m_evaluationStates.States().end())
            {
                throw std::runtime_error("Saved Evaluation Case is unavailable: " + evaluationCaseName);
            }
            const auto duplicate = std::find_if(std::next(state),
                                                m_evaluationStates.States().end(),
                                                [&evaluationCaseName](const RtPbrSurvey::EvaluationState& candidate)
                                                { return candidate.name == evaluationCaseName; });
            if (duplicate != m_evaluationStates.States().end())
            {
                throw std::runtime_error("Saved Evaluation Case name is ambiguous: " + evaluationCaseName);
            }

            std::string error;
            if (!RestoreEvaluationState(*state, &error))
            {
                throw std::runtime_error("Failed to restore Evaluation Case: " + error);
            }
            m_selectedEvaluationStateIndex =
                static_cast<int>(std::distance(m_evaluationStates.States().begin(), state));
            ApplyPathTracingCommandLineOptions();
        }
        else if (!m_commandLineOptions.benchmarkReportPath.empty())
        {
            m_selectedSceneIndex = m_gltfViewerCount;
        }
        else if (m_commandLineOptions.autoSelectParticleTest)
        {
            const auto scene = std::find_if(m_sampleScenes.begin(), m_sampleScenes.end(),
                                            [this](const auto& candidate)
                                            {
#ifdef RTPBRSURVEY_WITH_RTFLUID
                                                return candidate.get() == m_fluidParticleTestScene;
#else
                                                return candidate.get() == m_particleTestScene;
#endif
                                            });
            if (scene == m_sampleScenes.end())
            {
                throw std::runtime_error("Particle Test scene is unavailable.");
            }
            m_selectedSceneIndex = static_cast<int>(std::distance(m_sampleScenes.begin(), scene));
        }
        else if (m_commandLineOptions.autoSelectHybridReflectionEstimatorTest)
        {
            const auto scene = std::find_if(
                m_sampleScenes.begin(),
                m_sampleScenes.end(),
                [](const std::unique_ptr<Engine::SampleScene>& candidate)
                {
                    return strcmp(candidate->Name(), "Hybrid Reflection Estimator Test") == 0;
                });
            if (scene == m_sampleScenes.end())
            {
                throw std::runtime_error("Hybrid Reflection Estimator Test scene is unavailable.");
            }
            m_selectedSceneIndex = static_cast<int>(std::distance(m_sampleScenes.begin(), scene));
        }
        else if (!m_commandLineOptions.autoSelectGltfAssetName.empty())
        {
            const auto scene = std::find_if(
                m_sampleScenes.begin(),
                m_sampleScenes.end(),
                [this](const std::unique_ptr<Engine::SampleScene>& candidate)
                {
                    const char* candidateName = candidate->Name();
                    const int requiredLength = MultiByteToWideChar(
                        CP_UTF8, 0, candidateName, -1, nullptr, 0);
                    if (requiredLength <= 1)
                    {
                        return false;
                    }
                    std::wstring wideCandidateName(static_cast<size_t>(requiredLength), L'\0');
                    MultiByteToWideChar(
                        CP_UTF8, 0, candidateName, -1, wideCandidateName.data(), requiredLength);
                    return _wcsicmp(
                               wideCandidateName.c_str(),
                               m_commandLineOptions.autoSelectGltfAssetName.c_str()) == 0;
                });
            if (scene == m_sampleScenes.end() || !(*scene)->Available() ||
                !IsGltfViewerSceneIndex(static_cast<int>(std::distance(m_sampleScenes.begin(), scene))))
            {
                throw std::runtime_error("Requested glTF viewer asset is unavailable.");
            }
            m_selectedSceneIndex = static_cast<int>(std::distance(m_sampleScenes.begin(), scene));
        }
        else
        {
            m_selectedSceneIndex = kDefaultSceneIndex;
        }
        if (m_commandLineOptions.evaluationCaseName.empty())
        {
            OpenSelectedScene();
        }

        // HDR diagnostics must not inherit interactive user camera overrides. The
        // manifest ROIs and camera motion are defined against versioned scene defaults.
        if (m_commandLineOptions.evaluationCaseName.empty() &&
            (m_commandLineOptions.useSceneDefaults || !m_commandLineOptions.benchmarkReportPath.empty() ||
             !m_commandLineOptions.reflectionHdrDiagnosticsPath.empty()))
        {
            m_sceneConfig.LoadDefaultsForScene(
                m_selectedSceneIndex, *this, m_sceneRenderer.EngineForDebugTools(), LoadedScene());
            ApplyRayReconstructionCommandLineOverrides();
            ApplyDlssSrCommandLineOptions();
            ApplyPathTracingCommandLineOptions();
        }

        if (m_debugCamera.GetMode() == RtPbrSurvey::DebugCameraController::Mode::Arcball &&
            m_commandLineOptions.reflectionCameraDistanceScale != 1.0f)
        {
            m_debugCamera.SetObjectViewerState(
                m_debugCamera.ObjectViewerYaw(),
                m_debugCamera.ObjectViewerPitch(),
                (std::max)(0.1f,
                           m_debugCamera.ObjectViewerDistance() *
                               m_commandLineOptions.reflectionCameraDistanceScale),
                m_debugCamera.ObjectViewerPivot());
            m_debugCamera.UpdateObjectViewerCamera();
        }
        m_debugUiVisible = m_commandLineOptions.enableDebugTexturePreview;

        const bool automatedSingleCaptureOrbit = !m_commandLineOptions.capturePath.empty() &&
            m_commandLineOptions.reflectionOrbitFrames > 0;
        if (automatedSingleCaptureOrbit)
        {
            if (m_debugCamera.GetMode() != RtPbrSurvey::DebugCameraController::Mode::Arcball)
            {
                m_debugCamera.SetMode(RtPbrSurvey::DebugCameraController::Mode::Arcball);
                m_debugCamera.InitObjectViewerFromCamera();
            }
            m_automationOrbitStartYaw = m_debugCamera.ObjectViewerYaw();
            m_automationOrbitDistance = m_debugCamera.ObjectViewerDistance();
        }

        if (m_commandLineOptions.captureReflectionResolvedRadiance)
        {
            if (!m_commandLineOptions.reflectionHdrDiagnosticsPath.empty() &&
                m_commandLineOptions.reflectionOrbitFrames > 0 &&
                m_debugCamera.GetMode() != RtPbrSurvey::DebugCameraController::Mode::Arcball)
            {
                m_debugCamera.SetMode(RtPbrSurvey::DebugCameraController::Mode::Arcball);
                m_debugCamera.InitObjectViewerFromCamera();
            }
            m_renderingPath = RtPbrSurveyEngine::RenderingPath::Deferred;
            m_renderViewMode =
                GetReflectionCaptureRenderViewMode(m_commandLineOptions.reflectionCaptureDebugView);
            m_sceneRenderer.SetRenderingPath(m_renderingPath);
            m_sceneRenderer.SetRenderViewMode(m_renderViewMode);

            RtPbrSurveyEngine::HybridReflectionSettings reflectionSettings =
                m_sceneRenderer.GetHybridReflectionSettings();
            reflectionSettings.enabled = true;
            if (!m_commandLineOptions.reflectionHdrDiagnosticsPath.empty() ||
                m_commandLineOptions.reflectionCaptureDebugView == Platform::ReflectionCaptureDebugView::Lit)
            {
                reflectionSettings.contributionEnabled = true;
            }
            reflectionSettings.stochasticSamplingEnabled = m_commandLineOptions.reflectionStochasticSampling;
            reflectionSettings.estimatorConstantIncidentRadianceEnabled =
                m_commandLineOptions.reflectionEstimatorConstantIncidentRadiance;
            reflectionSettings.rejectedPixelNeighborhoodEnabled =
                m_commandLineOptions.reflectionRejectedPixelNeighborhood;
            reflectionSettings.surfaceVarianceFilterEnabled =
                m_commandLineOptions.reflectionSurfaceVarianceFilter;
            reflectionSettings.spatiotemporalSpatialPolicyEnabled =
                m_commandLineOptions.reflectionSpatiotemporalSpatialPolicy;
            reflectionSettings.varianceGuidedTemporalEnabled =
                m_commandLineOptions.reflectionVarianceGuidedTemporal;
            if (m_commandLineOptions.hasReflectionTemporalWeight)
            {
                reflectionSettings.temporalHistoryWeight =
                    std::clamp(m_commandLineOptions.reflectionTemporalWeight, 0.0f, 0.98f);
            }
            if (m_commandLineOptions.hasReflectionTemporalNoiseStrength)
            {
                reflectionSettings.temporalNoiseStrength =
                    std::clamp(m_commandLineOptions.reflectionTemporalNoiseStrength, 0.0f, 1.0f);
            }
            m_sceneRenderer.SetHybridReflectionSettings(reflectionSettings);
            m_automationOrbitStartYaw = m_debugCamera.ObjectViewerYaw();
            m_automationOrbitDistance = (std::max)(
                0.1f,
                m_debugCamera.ObjectViewerDistance() * m_commandLineOptions.reflectionCameraDistanceScale);
        }
    }
    if (!m_commandLineOptions.benchmarkReportPath.empty())
    {
        m_isPlaying = false;
        m_displayInstanceCount = static_cast<int>(m_commandLineOptions.benchmarkInstances);
        LoadedScene().SetDisplayInstanceCount(m_displayInstanceCount);
        m_sceneRenderer.SetDisplayInstanceCount(m_displayInstanceCount);
        m_renderingPath = RtPbrSurveyEngine::RenderingPath::Deferred;
        m_renderViewMode = RtPbrSurveyEngine::RenderViewMode::LightPass;
        m_sceneRenderer.SetRenderingPath(m_renderingPath);
        m_sceneRenderer.SetRenderViewMode(m_renderViewMode);
        auto reflection = m_sceneRenderer.GetHybridReflectionSettings();
        reflection.enabled = m_commandLineOptions.benchmarkHybrid;
        reflection.contributionEnabled = m_commandLineOptions.benchmarkHybrid;
        m_sceneRenderer.SetHybridReflectionSettings(reflection);
        if (!m_commandLineOptions.benchmarkHybrid)
        {
            auto settings = m_sceneRenderer.CaptureSettings();
            settings.shadow.enabled = false;
            settings.diffuseEnvironmentVisibility.enabled = false;
            settings.temporalUpscaler.enabled = false;
            settings.rayReconstruction.enabled = false;
            m_sceneRenderer.ApplySettings(settings);
        }
        m_debugUiVisible = false;
    }

    if (m_commandLineOptions.captureSessionEnabled)
    {
        RtPbrSurvey::CaptureSessionConfig config;
        std::string error;
        if (!Platform::BuildCaptureSessionConfig(m_commandLineOptions, config, error) ||
            !m_sceneRenderer.StartCaptureSession(config, error))
        {
            throw std::runtime_error("Failed to start Capture Session: " + error);
        }
        m_captureSessionActive = true;
        InitializeCaptureSessionClock(config, m_commandLineOptions.hasCaptureSessionOrbit
                                                  ? std::optional<double>(m_commandLineOptions.captureSessionOrbitDegreesPerSecond)
                                                  : std::nullopt);
    }
    if (!m_commandLineOptions.rrFenceTracePath.empty())
    {
        auto& trace = RtPbrSurvey::g_rrFenceTrace;
        trace.Configure(m_commandLineOptions.rrFenceTracePath,
                        m_commandLineOptions.rrFenceTraceWarmup,
                        m_commandLineOptions.rrFenceTraceSeconds,
                        m_commandLineOptions.rrFenceTraceTimingOnly,
                        m_commandLineOptions.rrFenceTraceCalibrateVerifiedGpu);
        RtPbrSurvey::EvaluationState state;
        std::string error;
        if (!CaptureEvaluationState(state, &error))
            throw std::runtime_error(error);
        const auto context = m_sceneRenderer.GetUiFrameContext();
        const auto& ptSettings = m_sceneRenderer.GetPathTracingSettings();
        trace.metadata = {{"evaluation", nlohmann::json::parse(RtPbrSurvey::SerializeEvaluationStates({state}))},
                          {"schedule",
                           m_commandLineOptions.pathTracingRrChained          ? "chained"
                           : m_commandLineOptions.pathTracingRrSafeSerial     ? "safe-serial"
                           : m_commandLineOptions.pathTracingRrStrictSchedule ? "strict"
                                                                              : "eager"},
                          {"nonblocking", m_commandLineOptions.nonblockingFrameAcquisition},
                          {"rrSeparateCompletionFence", m_commandLineOptions.pathTracingRrSeparateCompletionFence},
                          {"rrVerifiedPresent", m_commandLineOptions.pathTracingRrVerifiedPresent},
                          {"primaryGlass16Bounces", ptSettings.primaryGlassBounceOverride &&
                                                       ptSettings.primaryGlassMaxBounces == 16u},
                          {"primaryGlassMaxBounces", ptSettings.primaryGlassBounceOverride ?
                                                        ptSettings.primaryGlassMaxBounces : 0u},
                          {"vsync", m_sceneRenderer.EngineForDebugTools().VSyncEnabled()},
                          {"renderWidth", context.renderWidth},
                          {"renderHeight", context.renderHeight},
                          {"outputWidth", context.outputWidth},
                          {"outputHeight", context.outputHeight},
                          {"cameraMotion", m_commandLineOptions.rrFenceTraceCameraMotion},
                          {"cameraStartX", m_sceneRenderer.GetCamera().pos.x}};
    }
    crashLog.Record("app.init.end");
}

void RtPbrSurveyApp::UpdateSampleState()
{
    if (m_appMode != AppMode::Running && m_appMode != AppMode::SceneEditorEdit)
    {
        m_sceneRenderer.SetDisplayInstanceCount(0);
        return;
    }

    const float deltaTime = m_captureFrameClock.AdvanceSceneUpdate(m_frameUpdateMode, m_sceneDeltaTime);
    UpdateSceneInteraction(deltaTime);
    UpdateSceneSimulation(deltaTime);
}

void RtPbrSurveyApp::UpdateSceneInteraction(float deltaTime)
{
    if (RtPbrSurvey::g_rrFenceTrace.Running() && m_commandLineOptions.rrFenceTraceCameraMotion)
    {
        auto& camera = LoadedScene().GetScene().camera;
        camera.pos.x = RtPbrSurvey::g_rrFenceTrace.metadata.at("cameraStartX").get<float>() +
                       0.4f * std::sin(static_cast<float>(RtPbrSurvey::g_rrFenceTrace.ElapsedSeconds()));
        return;
    }
    if (IsCaptureOrbitActive())
        return;
    m_debugCamera.SetPrimaryDragButton(m_appMode == AppMode::SceneEditorEdit ? VK_RBUTTON : VK_LBUTTON);

    if (m_sceneEditorObjectPickPending)
    {
        const RtPbrSurveyEngine::PixelPickResult& pick = m_sceneRenderer.GetPixelPickResult();
        if (pick.valid)
        {
            m_sceneEditorObjectPickPending = false;
            if (pick.objectId == 0 || !m_sceneEditorPreviewScene)
            {
                m_sceneEditorStatus = "No scene node was selected.";
            }
            else if (const std::optional<std::string> nodeId =
                         m_sceneEditorPreviewScene->FindNodeIdByInstanceIndex(pick.objectId - 1))
            {
                m_sceneEditorSession->SelectNode(*nodeId);
                UpdateSceneEditorSelectionOverlay();
                m_sceneEditorStatus = "Selected from 3D preview: " + *nodeId;
            }
            else
            {
                m_sceneEditorStatus = "The selected object is not a Scene Document node.";
            }
        }
    }

    UpdateAutomatedCaptureCamera();

    if (GetForegroundWindow() == Win32Application::GetHwnd() &&
        (GetAsyncKeyState(VK_LWIN) & 0x8000) == 0 && (GetAsyncKeyState(VK_RWIN) & 0x8000) == 0 &&
        (!ImGui::GetCurrentContext() || !ImGui::GetIO().WantCaptureKeyboard))
    {
        const bool shiftDown = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
        const bool moveLeft = (GetAsyncKeyState('A') & 0x8000) != 0;
        const bool moveRight = (GetAsyncKeyState('D') & 0x8000) != 0;
        const bool wDown = (GetAsyncKeyState('W') & 0x8000) != 0;
        const bool sDown = (GetAsyncKeyState('S') & 0x8000) != 0;
        const bool eDown = (GetAsyncKeyState('E') & 0x8000) != 0;
        const bool qDown = (GetAsyncKeyState('Q') & 0x8000) != 0;
        const bool moveUp = wDown && shiftDown;
        const bool moveDown = sDown && shiftDown;
        const bool moveForward = wDown && !shiftDown;
        const bool moveBackward = sDown && !shiftDown;
        if (m_debugCamera.IsRightDragging())
        {
            m_debugCamera.UpdateRightDragKeyboard(
                moveLeft, moveRight, wDown, sDown, eDown, qDown, false, false);
        }
        else if (m_debugCamera.GetMode() == RtPbrSurvey::DebugCameraController::Mode::FreeLook)
        {
            m_debugCamera.UpdateFreeLookKeyboard(
                deltaTime, moveLeft, moveRight, moveForward, moveBackward, moveUp, moveDown, false, false);
            m_debugCamera.PanVertical(eDown, qDown);
        }
        else
        {
            m_debugCamera.UpdateObjectViewerCamera();
            m_debugCamera.PanVertical(eDown, qDown);
        }
    }
}

void RtPbrSurveyApp::UpdateSceneSimulation(float deltaTime)
{
    Engine::SampleSceneUpdateContext sceneUpdate = {};
    sceneUpdate.isPlaying = m_isPlaying;
    sceneUpdate.meshScale = m_meshScale;
    sceneUpdate.dragRotation = m_dragRotation;
    LoadedScene().Update(deltaTime, sceneUpdate);
    // Push scene document particle settings to the renderer once per
    // document load; file scenes without a particles block clear any
    // previous system, and non-document scenes leave it untouched.
    if (const auto* documentScene = dynamic_cast<const Engine::SceneDocumentRuntimeScene*>(&LoadedScene()))
    {
        if (documentScene->DocumentGeneration() != m_particleSettingsGeneration)
        {
            m_particleSettingsGeneration = documentScene->DocumentGeneration();
            m_sceneRenderer.SetParticleSystem(documentScene->BuildParticleSystemSettings());
        }
    }
    else if (m_particleSettingsGeneration != 0)
    {
        m_particleSettingsGeneration = 0;
        m_sceneRenderer.SetParticleSystem(RtPbrSurvey::ParticleSystemSettings{});
    }
    if (dynamic_cast<const Engine::GltfGridBenchmarkScene*>(&LoadedScene()) == nullptr)
    {
        m_sceneRenderer.EngineForDebugTools().SetGeometryInstancing(false);
    }

    if (m_commandLineOptions.hasPathTracingObjectMotion)
    {
        Engine::Scene& scene = LoadedScene().GetScene();
        if (scene.instances.size() != 1)
        {
            throw std::invalid_argument("-PathTracingObjectMotionX requires a single-instance scene.");
        }
        Engine::InstanceData& instance = scene.instances.front();
        instance.prevWorld = instance.world;
        const DirectX::XMMATRIX world = DirectX::XMMatrixTranspose(DirectX::XMLoadFloat4x4(&instance.world));
        const DirectX::XMMATRIX translated = world * DirectX::XMMatrixTranslation(m_commandLineOptions.pathTracingObjectMotionX, 0.0f, 0.0f);
        DirectX::XMStoreFloat4x4(&instance.world, DirectX::XMMatrixTranspose(translated));
    }

    if (IsCaptureOrbitActive())
        ApplyCaptureOrbitCamera();
    m_sceneRenderer.SetScene(LoadedScene().GetScene());
    m_sceneRenderer.SetDisplayInstanceCount(LoadedScene().DisplayInstanceCount());
}

void RtPbrSurveyApp::OnKeyDown(UINT8 key)
{
    if (m_captureSessionUiState.selectingRegion)
    {
        if (key == VK_ESCAPE)
        {
            RtPbrSurvey::CaptureSessionUi::CancelRegionSelection(m_captureSessionUiState);
        }
        return;
    }
    if (ImGui::GetCurrentContext() && ImGui::GetIO().WantCaptureKeyboard)
    {
        return;
    }
    if (m_appMode == AppMode::TopMenu && key == VK_ESCAPE)
    {
        RequestCloseApplication();
        return;
    }

    if (m_appMode == AppMode::Running && key == VK_ESCAPE)
    {
        RequestCloseRunningScene();
        return;
    }

    if ((m_appMode == AppMode::SceneEditorStart || m_appMode == AppMode::SceneEditorEdit) && key == VK_ESCAPE)
    {
        RequestReturnToTopMenu();
        return;
    }

    if (m_appMode == AppMode::Running && key == VK_SPACE)
    {
        m_isPlaying = !m_isPlaying;
    }

    if (m_appMode == AppMode::Running && key == 'P')
    {
        m_framePaused = !m_framePaused;
        m_forwardStepRequested = false;
    }

    if (m_appMode == AppMode::Running && m_framePaused && key == 'F')
    {
        m_forwardStepRequested = true;
    }

    if ((m_appMode == AppMode::Running || m_appMode == AppMode::SceneEditorEdit) && key == VK_F8)
    {
        const bool active = RtPbrSurvey::CaptureSessionUi::IsActive(m_sceneRenderer.GetCaptureSessionStatus());
        ApplyCaptureSessionUiAction(active ? RtPbrSurvey::CaptureSessionUiAction::Stop :
                                             RtPbrSurvey::CaptureSessionUiAction::Start);
        return;
    }

    if (m_appMode == AppMode::Running && key == VK_F1)
    {
        m_debugUiVisible = !m_debugUiVisible;
    }

    if (m_appMode == AppMode::Running && key == VK_TAB)
    {
        using CameraMode = RtPbrSurvey::DebugCameraController::Mode;
        m_debugCamera.SetMode(m_debugCamera.GetMode() == CameraMode::Arcball ? CameraMode::FreeLook : CameraMode::Arcball);
    }
}

void RtPbrSurveyApp::OnKeyUp(UINT8 key) {}

bool RtPbrSurveyApp::OnCloseRequested()
{
    RequestCloseApplication();
    return false;
}

void RtPbrSurveyApp::OnMouseDown(UINT8 button, int x, int y)
{
    if (button == VK_LBUTTON && m_captureSessionUiState.regionLabelHovered)
    {
        return;
    }
    if (m_appMode == AppMode::SceneEditorEdit && m_sceneEditorGizmoCapturesMouse)
    {
        return;
    }
    if (m_captureSessionUiState.selectingRegion)
    {
        return;
    }
    if (m_appMode != AppMode::Running && m_appMode != AppMode::SceneEditorEdit)
    {
        return;
    }

    if (m_appMode == AppMode::Running &&
        ((button == VK_LBUTTON && (GetKeyState(VK_RBUTTON) & 0x8000) != 0) ||
         (button == VK_RBUTTON && (GetKeyState(VK_LBUTTON) & 0x8000) != 0)))
    {
        m_debugUiVisible = !m_debugUiVisible;
        m_debugCamera.ResetInputState();
        return;
    }

    if (button == VK_LBUTTON)
    {
        if (m_appMode == AppMode::SceneEditorEdit)
        {
            if (m_renderingPath != RtPbrSurveyEngine::RenderingPath::Deferred)
            {
                m_sceneEditorStatus = "3D selection requires Deferred rendering.";
                return;
            }
            m_sceneEditorObjectPickPending = true;
            m_sceneRenderer.RequestPixelPick(x, y);
            return;
        }
        if (m_renderingPath == RtPbrSurveyEngine::RenderingPath::Deferred && (GetAsyncKeyState(VK_CONTROL) & 0x8000))
        {
            m_sceneRenderer.RequestPixelPick(x, y);
            return;
        }
    }

    if (!IsCaptureOrbitActive())
        m_debugCamera.OnMouseDown(button, x, y);
}

void RtPbrSurveyApp::OnMouseUp(UINT8 button, int x, int y)
{
    if (m_captureSessionUiState.selectingRegion)
    {
        return;
    }
    if (m_appMode != AppMode::Running && m_appMode != AppMode::SceneEditorEdit)
    {
        return;
    }
    if (m_appMode == AppMode::SceneEditorEdit && button == VK_LBUTTON)
    {
        return;
    }
    if (!IsCaptureOrbitActive())
        m_debugCamera.OnMouseUp(button, x, y);
}

void RtPbrSurveyApp::OnMouseMove(int x, int y)
{
    if (m_captureSessionUiState.draggingRegionLabel)
    {
        return;
    }
    if (m_appMode == AppMode::SceneEditorEdit && m_sceneEditorGizmoCapturesMouse)
    {
        return;
    }
    if (m_captureSessionUiState.selectingRegion)
    {
        return;
    }
    if (m_appMode != AppMode::Running && m_appMode != AppMode::SceneEditorEdit)
    {
        return;
    }

    if (IsCaptureOrbitActive())
        return;
    m_debugCamera.OnMouseMove(x, y);
    m_sceneRenderer.SetCamera(LoadedScene().GetScene().camera);
    if (m_logFile && RtPbrSurvey::CaptureSessionUi::IsActive(m_sceneRenderer.GetCaptureSessionStatus()))
    {
        const double elapsedSeconds = std::chrono::duration<double>(
            std::chrono::steady_clock::now() - m_captureSessionStartTime).count();
        const Engine::CameraState& camera = LoadedScene().GetScene().camera;
        fprintf(m_logFile,
                "[CAPTURE_CAMERA_INPUT] real=%.9f x=%d y=%d position=%.9f,%.9f,%.9f gaze=%.9f,%.9f,%.9f\n",
                elapsedSeconds, x, y, camera.pos.x, camera.pos.y, camera.pos.z,
                camera.gazePoint.x, camera.gazePoint.y, camera.gazePoint.z);
        fflush(m_logFile);
    }
}

void RtPbrSurveyApp::OnMouseWheel(int wheelDelta)
{
    if (m_captureSessionUiState.selectingRegion)
    {
        return;
    }
    if (m_appMode != AppMode::Running && m_appMode != AppMode::SceneEditorEdit)
    {
        return;
    }

    if (IsCaptureOrbitActive())
        return;
    m_debugCamera.OnMouseWheel(wheelDelta, (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0);
    m_sceneRenderer.SetCamera(LoadedScene().GetScene().camera);
}

void RtPbrSurveyApp::OnWindowSizeChanged(UINT width, UINT height)
{
    m_sceneRenderer.RequestResize(width, height);
    m_debugCamera.SetWindowSize(width, height);
    m_imguiSystem.SetDisplaySize(width, height);
}

void RtPbrSurveyApp::OnIdle()
{
    if (RtPbrSurvey::g_rrFenceTrace.Running())
    {
        auto& trace = RtPbrSurvey::g_rrFenceTrace;
        if (!trace.metadata.contains("windowVisibleAtFirstTick"))
        {
            trace.metadata["windowVisibleAtFirstTick"] = IsWindowVisible(Win32Application::GetHwnd()) != FALSE;
            trace.metadata["iconicAtFirstTick"] = IsIconic(Win32Application::GetHwnd()) != FALSE;
        }
        const auto& engine = m_sceneRenderer.EngineForDebugTools();
        const bool verifiedRrFramePending = engine.HasPendingVerifiedRrFrame();
        trace.Tick(verifiedRrFramePending);
        if (trace.Finished())
        {
            trace.metadata["endedWithPendingVerifiedRrFrame"] = verifiedRrFramePending;
            trace.metadata["presentInterval"] = engine.LastPresentInterval();
            trace.metadata["presentFlags"] = engine.LastPresentFlags();
            const auto& rr = m_sceneRenderer.GetUiFrameContext().pathTracingDiagnostics;
            trace.metadata["finalRr"] = {{"completed", rr.rrCompletedCount}, {"cancelled", rr.rrCancelledCount},
                                        {"inputRejected", rr.rrInputRejectionCount}, {"outputRejected", rr.rrOutputRejected},
                                        {"sdkFailures", rr.rrSdkFailures}, {"resets", rr.rrResetCount}};
            RequestCloseApplication();
            return;
        }
        if (m_commandLineOptions.rrFenceTraceVSyncCycle)
        {
            const double phaseDuration = m_commandLineOptions.rrFenceTraceSeconds / 3.0;
            const double elapsed = trace.MeasurementElapsedSeconds();
            const bool vsync = elapsed < phaseDuration || elapsed >= 2.0 * phaseDuration;
            m_sceneRenderer.EngineForDebugTools().SetVSyncEnabled(vsync);
        }
    }
    if (!m_sceneRenderer.EngineForDebugTools().WaitForVerifiedRrProduction())
    {
        return;
    }
    if (m_commandLineOptions.nonblockingFrameAcquisition &&
        !m_sceneRenderer.EngineForDebugTools().AcquireFrameResources())
    {
        // Return to the outer message loop before any UI, scene or capture clock
        // advances. Wake on input, or retry readiness after a bounded idle wait.
        MsgWaitForMultipleObjectsEx(0, nullptr, 1, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        return;
    }
    if (m_commandLineOptions.rrFenceTraceNonblockingCycle)
    {
        // Finish any acquisition deferred by the old mode before switching.
        const double phaseDuration = m_commandLineOptions.rrFenceTraceSeconds / 3.0;
        const double elapsed = RtPbrSurvey::g_rrFenceTrace.MeasurementElapsedSeconds();
        const bool nonblocking = elapsed >= phaseDuration && elapsed < 2.0 * phaseDuration;
        m_commandLineOptions.nonblockingFrameAcquisition = nonblocking;
        m_sceneRenderer.EngineForDebugTools().SetNonblockingFrameAcquisition(nonblocking);
    }
    if (!m_commandLineOptions.pathTracingRrComparisonCaptureDirectory.empty())
    {
        RunPathTracingRrComparisonCapture();
        return;
    }
    if (!m_commandLineOptions.pathTracingRrRegressionValidationDirectory.empty())
    {
        RunPathTracingRrRegressionValidation();
        return;
    }
    if (!m_commandLineOptions.pathTracingRrRecoveryValidationDirectory.empty())
    {
        RunPathTracingRrRecoveryValidation();
        return;
    }
    if (!m_commandLineOptions.pathTracingRrInputCaptureDirectory.empty())
    {
        RunPathTracingRrInputCapture();
        return;
    }
    if (!m_commandLineOptions.pathTracingRrLifecycleValidationDirectory.empty())
    {
        RunPathTracingRrLifecycleValidation();
        return;
    }
    if (!m_commandLineOptions.pathTracingHistoryValidationDirectory.empty())
    {
        RunPathTracingHistoryValidation();
        return;
    }
    UpdateCaptureRequestGate();

    // Restoring a case can replace the scene referenced by the Debug UI.
    if (m_pendingEvaluationRestore.has_value())
    {
        const auto state = std::move(*m_pendingEvaluationRestore);
        m_pendingEvaluationRestore.reset();
        try
        {
            std::string error;
            if (CanStartCaptureSession(error) && RestoreEvaluationState(state, &error))
            {
                m_evaluationStatus = "Evaluation case restored.";
            }
            else
            {
                m_evaluationStatus = "Restore failed: " + error;
            }
        }
        catch (const std::exception& exception)
        {
            m_evaluationStatus = std::string("Restore failed: ") + exception.what();
        }
    }

    if (!m_reflectionHdrDiagnosticsComplete)
    {
        UpdateReflectionHdrDiagnostics();
    }

    const auto now = std::chrono::steady_clock::now();
    m_sceneDeltaTime = std::chrono::duration<float>(now - m_prevTime).count();
    m_prevTime = now;

    if (m_captureSessionActive)
    {
        const RtPbrSurvey::CaptureSessionStatus& status = m_sceneRenderer.GetCaptureSessionStatus();
        if (status.state == RtPbrSurvey::CaptureSessionState::Completed ||
            status.state == RtPbrSurvey::CaptureSessionState::Failed)
        {
            if (m_logFile)
            {
                const double elapsedSeconds = std::chrono::duration<double>(
                    std::chrono::steady_clock::now() - m_captureSessionStartTime).count();
                fprintf(m_logFile,
                        "[CAPTURE_SESSION_END] state=%s accepted=%llu saved=%llu dropped=%llu elapsed=%.9f\n",
                        status.state == RtPbrSurvey::CaptureSessionState::Completed ? "Completed" : "Failed",
                        static_cast<unsigned long long>(status.acceptedFrameCount),
                        static_cast<unsigned long long>(status.savedFrameCount),
                        static_cast<unsigned long long>(status.droppedFrameCount), elapsedSeconds);
                fprintf(m_logFile,
                        "[CAPTURE_PIPELINE_END] accepted=%llu saved=%llu encoder_pending=%zu encoder_bytes=%zu "
                        "gpu_pending=%zu readback_bytes=%zu readback_allocations=%llu readback_reuses=%llu\n",
                        static_cast<unsigned long long>(status.acceptedFrameCount),
                        static_cast<unsigned long long>(status.savedFrameCount),
                        status.encoder.outstandingFrames,
                        status.encoder.outstandingBytes,
                        status.encoder.gpuPendingFrames,
                        status.encoder.gpuReadbackBytes,
                        static_cast<unsigned long long>(status.encoder.gpuReadbackAllocations),
                        static_cast<unsigned long long>(status.encoder.gpuReadbackReuses));
                fprintf(m_logFile, "[CAPTURE_ENCODER] delay_ms=%u max_append_ms=%.6f last_append_ms=%.6f finalize_ms=%.6f\n",
                    m_commandLineOptions.captureSessionEncoderDelayMilliseconds,
                    status.encoder.maxAppendMilliseconds, status.encoder.lastAppendMilliseconds,
                    status.encoder.finalizeMilliseconds);
                fflush(m_logFile);
            }
            m_captureSessionActive = false;
            m_screenshotStatus = status.state == RtPbrSurvey::CaptureSessionState::Completed
                                     ? "Capture session completed: " + status.lastOutputPath.string()
                                     : "Capture session failed: " + status.error;
            if (status.state == RtPbrSurvey::CaptureSessionState::Failed)
            {
                m_exitCode = 1;
                if (m_logFile)
                {
                    fprintf(m_logFile, "[ERROR] %s\n", m_screenshotStatus.c_str());
                    fflush(m_logFile);
                }
            }
            if (m_commandLineOptions.exitAfterCapture)
            {
                RequestCloseApplication();
                return;
            }
        }
    }
    else if (IsAutomatedCaptureBlocking())
    {
        if (const std::optional<RtPbrSurvey::ScreenshotResult> result = m_sceneRenderer.ConsumeScreenshotResult())
        {
            m_screenshotStatus = result->succeeded ?
                "Saved: " + result->path.string() :
                "Capture failed: " + result->error;

            if (m_reflectionCapturePlan.captures.empty())
            {
                m_automatedCaptureCompleted = true;
            }

            if (!result->succeeded)
            {
                m_exitCode = 1;
                if (m_logFile)
                {
                    fprintf(m_logFile, "[ERROR] %s\n", m_screenshotStatus.c_str());
                    fflush(m_logFile);
                }
            }

            if (!m_reflectionCapturePlan.captures.empty())
            {
                m_reflectionCaptureInFlight = false;
                if (!result->succeeded)
                {
                    FailAutomatedCapture(result->error);
                }
                else
                {
                    ++m_completedReflectionCaptureCount;
                }
            }

            const bool singleCaptureComplete = m_reflectionCapturePlan.captures.empty();
            const bool capturePlanComplete =
                !m_reflectionCapturePlan.captures.empty() &&
                m_completedReflectionCaptureCount == m_reflectionCapturePlan.captures.size();
            if (m_logFile)
            {
                fprintf(m_logFile,
                        "[Capture] complete=%s exitAfterCapture=%s path=%s\n",
                        (singleCaptureComplete || capturePlanComplete) ? "true" : "false",
                        m_commandLineOptions.exitAfterCapture ? "true" : "false",
                        result->path.string().c_str());
                fflush(m_logFile);
            }
            if (m_commandLineOptions.exitAfterCapture && (singleCaptureComplete || capturePlanComplete))
            {
                RequestCloseApplication();
                return;
            }
        }
    }

    UpdateCaptureRequestGate();
    if (ResolvePendingHostAction())
    {
        return;
    }
    ExecutePendingSceneEditorRebuild();

    if (m_reflectionHdrDiagnosticsComplete)
    {
        return;
    }

    if (!m_reflectionCapturePlan.captures.empty() && !m_reflectionCapturePlanFailed &&
        m_nextReflectionCaptureIndex < m_reflectionCapturePlan.captures.size())
    {
        const Platform::ReflectionCaptureRequest& capture =
            m_reflectionCapturePlan.captures[m_nextReflectionCaptureIndex];
        if (m_automationFrameCounter > capture.frame)
        {
            FailAutomatedCapture("Missed requested capture frame for case " + capture.caseId + ".");
        }
        else if (m_automationFrameCounter == capture.frame)
        {
            if (m_reflectionCaptureInFlight)
            {
                FailAutomatedCapture("Previous screenshot is still in flight at case " + capture.caseId + ".");
            }
            else
            {
                RtPbrSurvey::ScreenshotRequest request = {capture.path};
                if (!m_commandLineOptions.pathTracingCapturePlanPath.empty())
                {
                    if (m_logFile == nullptr)
                    {
                        FailAutomatedCapture("Path Tracing timeline requires an open log file.");
                        return;
                    }
                    request.debugResourceName = m_commandLineOptions.debugPreviewResourceName;
                    const nlohmann::json scheduled = {
                        {"case", capture.caseId}, {"frame", capture.frame}, {"path", capture.path.string()}};
                    fprintf(m_logFile, "[PathTracingTimeline] %s\n", scheduled.dump().c_str());
                    fflush(m_logFile);
                }
                m_sceneRenderer.RequestScreenshot(std::move(request));
                m_reflectionCaptureInFlight = true;
                ++m_nextReflectionCaptureIndex;
            }
        }
    }
    else if (m_reflectionCapturePlan.captures.empty() && !m_commandLineOptions.capturePath.empty() &&
             !m_automationScreenshotRequested)
    {
        const RtPbrSurveyEngine::UiFrameContext context = m_sceneRenderer.GetUiFrameContext();
        bool singleCaptureReady = false;
        if (m_commandLineOptions.pathTracingSampleTarget > 0)
        {
            const uint64_t accumulatedSamples = context.pathTracingRuntimeState.accumulatedSampleCount;
            if (accumulatedSamples > m_commandLineOptions.pathTracingSampleTarget)
            {
                FailAutomatedCapture("Path Tracing exceeded the requested accumulated sample target.");
                return;
            }
            singleCaptureReady = accumulatedSamples == m_commandLineOptions.pathTracingSampleTarget;
            if (singleCaptureReady)
            {
                m_sceneRenderer.SetPathTracingAccumulationPaused(true);
                LogPathTracingCaptureDiagnostics(context);
            }
        }
        else
        {
            singleCaptureReady = m_automationFrameCounter >= m_commandLineOptions.captureAfterFrames;
            if (singleCaptureReady && m_renderingPath == RtPbrSurveyEngine::RenderingPath::PathTracing)
            {
                LogPathTracingCaptureDiagnostics(context);
            }
        }

        if (singleCaptureReady && m_commandLineOptions.enableDlssSr && !context.temporalUpscalerOutputAvailable)
        {
            const Engine::StreamlineEvaluateResult& result = context.temporalUpscalerLastEvaluateResult;
            const Engine::TemporalUpscalerSettings& settings = m_sceneRenderer.GetTemporalUpscalerSettings();
            const RtPbrSurveyEngine& engine = m_sceneRenderer.EngineForDebugTools();
            const std::string failureStage = result.failureStage != nullptr ? result.failureStage : "not-scheduled";
            FailAutomatedCapture(
                "DLSS SR did not produce an output frame (stage=" + failureStage +
                ", result=" + std::to_string(result.nativeResult) +
                ", enabled=" + (settings.enabled ? "true" : "false") +
                ", view=" + std::to_string(static_cast<int>(engine.GetRenderViewMode())) +
                ", path=" + std::to_string(static_cast<int>(engine.GetRenderingPath())) + ").");
            return;
        }
        if (singleCaptureReady)
        {
            RtPbrSurvey::ScreenshotRequest request = {m_commandLineOptions.capturePath};
            if (request.path.extension() == L".ptbuf")
            {
                request.debugResourceName = m_commandLineOptions.debugPreviewResourceName;
            }
            else if (request.path.extension() == L".exr")
            {
                request.outputFormat = RtPbrSurvey::ScreenshotOutputFormat::Exr;
                request.source = RtPbrSurvey::ScreenshotCaptureSource::PreToneMapSceneColor;
            }
            m_sceneRenderer.RequestScreenshot(std::move(request));
            m_automationScreenshotRequested = true;
        }
    }

    if (m_reflectionCapturePlanFailed && m_commandLineOptions.exitAfterCapture)
    {
        return;
    }

    m_sceneRenderer.PollCaptureSession();
    // Both displays use the sample taken before this frame's UI and Present.
    UpdateWindowFpsTitle(now);
    UpdateUiFrame();
    m_frameUpdateMode = m_captureFrameClock.ChooseUpdateMode(m_sceneRenderer.GetCaptureSessionStatus().state,
                                                             !m_framePaused || m_forwardStepRequested,
                                                             m_sceneRenderer.CanAdvanceCaptureSessionFixedStep());
    const bool advanceFrame = RtPbrSurvey::CaptureFrameClock::AdvancesScene(m_frameUpdateMode);
    const bool logCapturePt = m_logFile && m_renderingPath == RtPbrSurveyEngine::RenderingPath::PathTracing &&
                              RtPbrSurvey::CaptureSessionUi::IsActive(m_sceneRenderer.GetCaptureSessionStatus());
    const auto ptBefore = m_sceneRenderer.GetPathTracingRuntimeState();
    const std::uint64_t acceptedBefore = m_sceneRenderer.GetCaptureSessionStatus().acceptedFrameCount;
    if (advanceFrame)
    {
        m_forwardStepRequested = false;
    }
    else
    {
        // Poll/save without advancing the scene pose or its fixed-step clock.
        UpdateCaptureSessionTiming();
    }
    bool uiFrameFinalized = false;
    m_sceneRenderer.RunFrame([this, &uiFrameFinalized](ID3D12GraphicsCommandList* commandList)
    {
        if (!uiFrameFinalized)
        {
            // Camera/animation update and RR publication have completed. Project
            // the overlay against the image selected for this display frame.
            if (m_appMode == AppMode::Running || m_appMode == AppMode::SceneEditorEdit)
                App::DrawWireframeOverlay(m_sceneRenderer.EngineForDebugTools(), false);
            m_imguiSystem.EndFrame();
            uiFrameFinalized = true;
        }
        m_imguiSystem.Render(commandList, m_sceneRenderer.EngineForDebugTools().IsHdr10OutputActive());
    }, advanceFrame);
#ifdef RTPBRSURVEY_WITH_RTFLUID
    if (m_commandLineOptions.checkFluidWaterMesh &&
        (m_automationFrameCounter == 4 || m_automationFrameCounter == 40 || m_automationFrameCounter == 100))
    {
        const auto stats = m_sceneRenderer.EngineForDebugTools().ReadWaterMeshValidation();
        if (stats && m_logFile)
        {
            fprintf(m_logFile, "[FLUID_WATER_MESH] frame=%llu chunks=%u capacity=%u active=%u invalid=%u clearedTail=%u fallback=%u\n",
                    static_cast<unsigned long long>(m_automationFrameCounter), stats->chunks, stats->capacity,
                    stats->active, stats->invalid, stats->clearedTail, stats->fallback ? 1u : 0u);
            fflush(m_logFile);
        }
        if (!stats || stats->invalid != 0)
            FailAutomatedCapture("Water mesh chunk validation failed.");
    }
    if (m_commandLineOptions.checkFluidDebugCounts &&
        (m_automationFrameCounter == 4 || m_automationFrameCounter == 8 || m_automationFrameCounter == 22))
    {
        auto& engine = m_sceneRenderer.EngineForDebugTools();
        const auto& settings = m_fluidParticleTest.Configuration();
        bool match = true;
        const UINT mask = m_fluidParticleTest.DebugMask();
        for (UINT field = 0; field < RtPbrSurveyEngine::FluidDebugGlyphCount; ++field)
        {
            if ((mask & (1u << (field < 6 ? field : field + 3))) == 0)
                continue;
            const UINT expected = field == 0 || field == 5 ? settings.particleCount : settings.CellCount();
            match &= engine.FluidDebugGlyphCapacity(field) == expected;
        }
        const auto count = engine.ReadFluidDebugInstanceCount(0);
        if (m_logFile)
        {
            fprintf(m_logFile, "[FLUID_DEBUG_COUNT] frame=%llu expected=%u capacity=%u drawn=%u\n",
                    static_cast<unsigned long long>(m_automationFrameCounter), settings.particleCount,
                    engine.FluidDebugGlyphCapacity(0), count.value_or(0));
            fflush(m_logFile);
        }
        if (!match || count != settings.particleCount)
            FailAutomatedCapture("Fluid debug count or capacity mismatch.");
    }
#endif
    UpdateAutomatedBenchmark();
    if (!uiFrameFinalized)
    {
        // A custom graph may omit the ImGui pass; still finish its UI frame.
        m_imguiSystem.EndFrame();
    }
    if (logCapturePt)
    {
        const auto& pt = m_sceneRenderer.GetPathTracingRuntimeState();
        const auto& capture = m_sceneRenderer.GetCaptureSessionStatus();
        const auto& camera = m_sceneRenderer.GetCamera();
        const long long output =
            capture.acceptedFrameCount > acceptedBefore ? static_cast<long long>(capture.acceptedFrameCount - 1) : -1;
        const char* mode = "LiveScene";
        switch (m_frameUpdateMode)
        {
            case RtPbrSurvey::CaptureFrameUpdateMode::FixedCapture:
                mode = "FixedCapture";
                break;
            case RtPbrSurvey::CaptureFrameUpdateMode::Paused:
                mode = "Paused";
                break;
            case RtPbrSurvey::CaptureFrameUpdateMode::CapacityWait:
                mode = "CapacityWait";
                break;
            case RtPbrSurvey::CaptureFrameUpdateMode::DrainOnly:
                mode = "DrainOnly";
                break;
            default:
                break;
        }
        fprintf(m_logFile,
                "[CAPTURE_PT] render=%llu output=%lld advanced=%u mode=%s before_samples=%llu "
                "samples=%llu before_index=%u sample_index=%u history=%u reset=\"%s\" spp=%u "
                "position=%.9f,%.9f,%.9f\n",
                static_cast<unsigned long long>(m_automationFrameCounter),
                output,
                advanceFrame ? 1u : 0u,
                mode,
                static_cast<unsigned long long>(ptBefore.accumulatedSampleCount),
                static_cast<unsigned long long>(pt.accumulatedSampleCount),
                ptBefore.frameSampleIndex,
                pt.frameSampleIndex,
                pt.historyValid ? 1u : 0u,
                pt.ResetReasonText(),
                m_sceneRenderer.GetPathTracingSettings().samplesPerFrame,
                camera.pos.x,
                camera.pos.y,
                camera.pos.z);
        fflush(m_logFile);
    }
    LogRayReconstructionDiagnostics();
    AccumulatePathTracingCaptureDiagnostics();

    ++m_automationFrameCounter;

    // Poll D3D12 debug messages and FPS logging.
    if (m_logFile)
    {
        if (m_d3d12InfoQueue)
        {
            FlushD3D12DebugMessages();
        }
        if (m_commandLineOptions.logFpsInterval > 0)
        {
            ++m_fpsLogFrameCounter;
            if (m_fpsLogFrameCounter % m_commandLineOptions.logFpsInterval == 0)
            {
                LogFpsToFile(m_sceneRenderer.CpuFrameTimeMs());
            }
        }
    }
}

void RtPbrSurveyApp::UpdateWindowFpsTitle(std::chrono::steady_clock::time_point now)
{
    const auto& ptSettings = m_sceneRenderer.GetPathTracingSettings();
    const bool rrSelected = m_renderingPath == RtPbrSurveyEngine::RenderingPath::PathTracing &&
        Engine::EffectivePathTracingBackend(ptSettings.reconstructionBackend, ptSettings.nrdPreview) ==
            Engine::PathTracingReconstructionBackend::Rr;
    const uint64_t rrImageCount = m_sceneRenderer.EngineForDebugTools().RrImagesPresented();
    const bool modeChanged = rrSelected != m_titleFpsRrSelected;
    double fps = 0.0;
    if (m_titleFpsSampleStart == std::chrono::steady_clock::time_point{} || modeChanged)
    {
        m_titleFpsSampleStart = now;
        m_titleFpsFrameCount = 0;
        m_titleFpsRrStartCount = rrImageCount;
        m_titleFpsRrSelected = rrSelected;
        m_rrImageFps = 0.0;
        if (!modeChanged)
        {
            return;
        }
    }
    else
    {
        ++m_titleFpsFrameCount;
        const double intervalSeconds = std::chrono::duration<double>(now - m_titleFpsSampleStart).count();
        if (intervalSeconds < (rrSelected ? 1.0 : 0.5))
        {
            return;
        }

        fps = m_titleFpsFrameCount / intervalSeconds;
        if (rrSelected)
        {
            m_rrImageFps = (rrImageCount - m_titleFpsRrStartCount) / intervalSeconds;
        }
        m_titleFpsSampleStart = now;
        m_titleFpsFrameCount = 0;
        m_titleFpsRrStartCount = rrImageCount;
    }

    std::wostringstream stream;
    stream << GetTitle() << L" (D3D12) - " << std::fixed;
    if (rrSelected)
    {
        stream << std::setprecision(1) << m_rrImageFps << L" RR FPS | ";
    }
    stream << std::setprecision(fps <= 20.0 ? 1 : 0) << fps << (rrSelected ? L" loop FPS" : L" FPS");
    std::wstring title = stream.str();
    if (title != m_lastFpsTitle && SetWindowTextW(Win32Application::GetHwnd(), title.c_str()))
    {
        m_lastFpsTitle = std::move(title);
    }
}

void RtPbrSurveyApp::UpdateAutomatedCaptureCamera()
{
    const bool automatedSingleCaptureOrbit = !m_commandLineOptions.capturePath.empty() &&
        m_commandLineOptions.reflectionOrbitFrames > 0;
    const bool automatedPathTracingPlan = !m_commandLineOptions.pathTracingCapturePlanPath.empty() &&
        IsAutomatedCaptureBlocking();
    if ((!m_commandLineOptions.captureReflectionResolvedRadiance && !automatedSingleCaptureOrbit &&
         !automatedPathTracingPlan) ||
        m_debugCamera.GetMode() != RtPbrSurvey::DebugCameraController::Mode::Arcball)
    {
        return;
    }

    if (!m_reflectionCapturePlan.cameraKeyframes.empty())
    {
        const std::vector<Platform::ReflectionCaptureCameraKeyframe>& keyframes =
            m_reflectionCapturePlan.cameraKeyframes;
        const auto upper = std::upper_bound(
            keyframes.begin(), keyframes.end(), m_automationFrameCounter,
            [](UINT64 frame, const Platform::ReflectionCaptureCameraKeyframe& keyframe)
            {
                return frame < keyframe.frame;
            });

        float yawDegrees = keyframes.back().yawDegrees;
        if (upper != keyframes.begin() && upper != keyframes.end())
        {
            const Platform::ReflectionCaptureCameraKeyframe& next = *upper;
            const Platform::ReflectionCaptureCameraKeyframe& previous = *(upper - 1);
            const float progress = static_cast<float>(m_automationFrameCounter - previous.frame) /
                                   static_cast<float>(next.frame - previous.frame);
            yawDegrees = previous.yawDegrees + (next.yawDegrees - previous.yawDegrees) * progress;
        }
        else if (upper == keyframes.begin())
        {
            yawDegrees = keyframes.front().yawDegrees;
        }

        m_debugCamera.SetObjectViewerState(
            m_automationOrbitStartYaw + DirectX::XMConvertToRadians(yawDegrees),
            m_debugCamera.ObjectViewerPitch(),
            m_automationOrbitDistance,
            m_debugCamera.ObjectViewerPivot());
        m_debugCamera.UpdateObjectViewerCamera();
        return;
    }

    if (!m_commandLineOptions.reflectionHdrDiagnosticsPath.empty() &&
        m_commandLineOptions.reflectionOrbitFrames > 0)
    {
        const UINT64 warmupFrames = m_commandLineOptions.reflectionHdrDiagnosticsWarmupFrames;
        if (m_automationFrameCounter < warmupFrames)
        {
            return;
        }

        const UINT64 motionFrames = m_commandLineOptions.reflectionOrbitFrames;
        const UINT64 diagnosticFrame = m_automationFrameCounter - warmupFrames;
        float progress = 0.0f;
        if (diagnosticFrame < motionFrames)
        {
            progress = static_cast<float>(diagnosticFrame + 1) / static_cast<float>(motionFrames);
        }
        else if (diagnosticFrame < motionFrames * 2)
        {
            progress = 1.0f -
                       static_cast<float>(diagnosticFrame - motionFrames + 1) / static_cast<float>(motionFrames);
        }

        const float yawOffset =
            DirectX::XMConvertToRadians(m_commandLineOptions.reflectionOrbitDegrees) * progress;
        m_debugCamera.SetObjectViewerState(m_automationOrbitStartYaw + yawOffset,
                                           m_debugCamera.ObjectViewerPitch(),
                                           m_automationOrbitDistance,
                                           m_debugCamera.ObjectViewerPivot());
        m_debugCamera.UpdateObjectViewerCamera();
        return;
    }

    if (m_commandLineOptions.capturePath.empty() || m_commandLineOptions.reflectionOrbitFrames == 0)
    {
        return;
    }

    const UINT64 captureFrame = m_commandLineOptions.captureAfterFrames;
    const UINT64 orbitFrameCount =
        (std::min)(static_cast<UINT64>(m_commandLineOptions.reflectionOrbitFrames), captureFrame + 1);
    const UINT64 firstOrbitFrame = captureFrame + 1 - orbitFrameCount;
    if (m_automationFrameCounter < firstOrbitFrame || m_automationFrameCounter > captureFrame)
    {
        return;
    }

    const UINT64 orbitFrame = m_automationFrameCounter - firstOrbitFrame + 1;
    const float progress = static_cast<float>(orbitFrame) / static_cast<float>(orbitFrameCount);
    const float yawOffset = DirectX::XMConvertToRadians(m_commandLineOptions.reflectionOrbitDegrees) * progress;
    m_debugCamera.SetObjectViewerState(m_automationOrbitStartYaw + yawOffset,
                                       m_debugCamera.ObjectViewerPitch(),
                                       m_automationOrbitDistance,
                                       m_debugCamera.ObjectViewerPivot());
    m_debugCamera.UpdateObjectViewerCamera();
}

void RtPbrSurveyApp::InitializeCaptureSessionClock(const RtPbrSurvey::CaptureSessionConfig& config,
                                                std::optional<double> orbitDegreesPerSecond)
{
    m_captureSessionStartTime = std::chrono::steady_clock::now();
    m_captureFrameClock.Reset(config.clock, config.framesPerSecond);
    m_captureOrbitTrack.reset();
    if (orbitDegreesPerSecond && config.clock == RtPbrSurvey::CaptureSessionClock::FixedStep)
    {
        m_debugCamera.ResetInputState();
        m_debugCamera.InitObjectViewerFromCamera(LoadedScene().GetScene().camera.gazePoint);
        const RtPbrSurvey::CaptureOrbitPose baseline = {0.0,
                                                        m_debugCamera.ObjectViewerYaw(),
                                                        m_debugCamera.ObjectViewerPitch(),
                                                        m_debugCamera.ObjectViewerDistance(),
                                                        m_debugCamera.ObjectViewerPivot()};
        m_captureOrbitTrack.emplace(baseline, *orbitDegreesPerSecond, config.framesPerSecond);
        ApplyCaptureOrbitCamera();
        m_sceneRenderer.SetCamera(LoadedScene().GetScene().camera);
    }
}

bool RtPbrSurveyApp::IsCaptureOrbitActive() const
{
    return m_captureOrbitTrack.has_value() &&
           RtPbrSurvey::CaptureSessionUi::IsActive(m_sceneRenderer.GetCaptureSessionStatus());
}

void RtPbrSurveyApp::ApplyCaptureOrbitCamera()
{
    m_captureOrbitPose =
        m_captureOrbitTrack->EvaluateFrame(m_sceneRenderer.GetCaptureSessionStatus().acceptedFrameCount);
    m_debugCamera.SetObjectViewerState(
        m_captureOrbitPose.yaw, m_captureOrbitPose.pitch, m_captureOrbitPose.distance, m_captureOrbitPose.pivot);
    m_debugCamera.UpdateObjectViewerCamera();
}

void RtPbrSurveyApp::UpdateCaptureSessionTiming()
{
    if (!RtPbrSurvey::CaptureSessionUi::IsActive(m_sceneRenderer.GetCaptureSessionStatus()))
    {
        return;
    }
    const double realSeconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - m_captureSessionStartTime).count();
    const std::uint64_t previousAccepted = m_sceneRenderer.GetCaptureSessionStatus().acceptedFrameCount;
    // Called after publishing the scene pose, or with a frozen pose while polling.
    m_sceneRenderer.UpdateCaptureSession(m_captureFrameClock.MakeTiming(realSeconds),
                                        RtPbrSurvey::CaptureFrameClock::AdvancesScene(m_frameUpdateMode));
    const auto& status = m_sceneRenderer.GetCaptureSessionStatus();
    if (m_logFile && status.acceptedFrameCount != previousAccepted)
    {
        fprintf(m_logFile,
                "[CAPTURE_FRAME] index=%llu simulation=%.9f render=%llu real=%.9f dropped=%llu\n",
                static_cast<unsigned long long>(status.acceptedFrameCount - 1),
                m_captureFrameClock.GetSimulationSeconds(),
                static_cast<unsigned long long>(m_automationFrameCounter), realSeconds,
                static_cast<unsigned long long>(status.droppedFrameCount));
        const Engine::CameraState& camera = LoadedScene().GetScene().camera;
        fprintf(m_logFile,
                "[CAPTURE_CAMERA_POSE] index=%llu real=%.9f position=%.9f,%.9f,%.9f gaze=%.9f,%.9f,%.9f\n",
                static_cast<unsigned long long>(status.acceptedFrameCount - 1), realSeconds,
                camera.pos.x, camera.pos.y, camera.pos.z,
                camera.gazePoint.x, camera.gazePoint.y, camera.gazePoint.z);
        if (m_captureOrbitTrack)
        {
            fprintf(m_logFile,
                    "[CAPTURE_CAMERA] index=%llu time=%.9f yaw=%.9f pitch=%.9f distance=%.9f "
                    "position=%.9f,%.9f,%.9f pivot=%.9f,%.9f,%.9f\n",
                    static_cast<unsigned long long>(status.acceptedFrameCount - 1),
                    m_captureOrbitPose.timeSeconds,
                    m_captureOrbitPose.yaw,
                    m_captureOrbitPose.pitch,
                    m_captureOrbitPose.distance,
                    camera.pos.x,
                    camera.pos.y,
                    camera.pos.z,
                    m_captureOrbitPose.pivot.x,
                    m_captureOrbitPose.pivot.y,
                    m_captureOrbitPose.pivot.z);
        }
        fprintf(m_logFile,
                "[CAPTURE_PIPELINE] accepted=%llu saved=%llu encoder_pending=%zu encoder_bytes=%zu "
                "gpu_pending=%zu readback_bytes=%zu readback_allocations=%llu readback_reuses=%llu\n",
                static_cast<unsigned long long>(status.acceptedFrameCount),
                static_cast<unsigned long long>(status.savedFrameCount),
                status.encoder.outstandingFrames,
                status.encoder.outstandingBytes,
                status.encoder.gpuPendingFrames,
                status.encoder.gpuReadbackBytes,
                static_cast<unsigned long long>(status.encoder.gpuReadbackAllocations),
                static_cast<unsigned long long>(status.encoder.gpuReadbackReuses));
        fflush(m_logFile);
    }
}

bool RtPbrSurveyApp::DrawParticleTestUi()
{
    bool changed = false;
    ImGui::SetNextWindowPos(ImVec2(475.0f, 60.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(410.0f, 0.0f), ImGuiCond_FirstUseEver);
    const char* title = "Particle Test###ParticleTestControls";
#ifdef RTPBRSURVEY_WITH_RTFLUID
    if (m_loadedScene == m_fluidParticleTestScene)
        title = "Fluid Simulation###ParticleTestControls";
#endif
    if (ImGui::Begin(title))
    {
        const bool pathTracing = m_renderingPath == RtPbrSurveyEngine::RenderingPath::PathTracing;
#ifdef RTPBRSURVEY_WITH_RTFLUID
        if (m_loadedScene == m_fluidParticleTestScene)
        {
            const bool allowApply = !m_pendingFluidConfiguration && !IsCaptureWorkPending() &&
                                    m_captureRequestGate.GetPendingAction() == RtPbrSurvey::PendingHostAction::None;
            if (const auto settings = m_fluidParticleTest.DrawConfiguration(allowApply, m_fluidConfigurationStatus))
            {
                m_pendingFluidConfiguration = *settings;
                m_fluidConfigurationStatus = "Applying...";
            }
            m_fluidParticleTest.DrawControls([this]() -> std::optional<std::uint64_t>
            {
                if (!RtPbrSurvey::CaptureSessionUi::IsActive(m_sceneRenderer.GetCaptureSessionStatus()))
                {
                    ApplyCaptureSessionUiAction(RtPbrSurvey::CaptureSessionUiAction::Start);
                }
                const auto& status = m_sceneRenderer.GetCaptureSessionStatus();
                if (status.state == RtPbrSurvey::CaptureSessionState::Delaying ||
                    status.state == RtPbrSurvey::CaptureSessionState::Warmup ||
                    status.state == RtPbrSurvey::CaptureSessionState::Recording)
                {
                    return status.acceptedFrameCount;
                }
                return std::nullopt;
            });
            ImGui::End();
            return changed;
        }
        else
#endif
        {
            if (!pathTracing)
            {
                int display = m_useParticleTestBillboards ? 1 : 0;
                if (ImGui::Combo("Display", &display, "Cross markers\0Billboards\0"))
                {
                    m_useParticleTestBillboards = display == 1;
                    changed = true;
                }
            }
            else
            {
                ImGui::TextUnformatted("Display: Cross markers (Billboards require raster rendering)");
            }
            ImGui::SliderInt("Particle", &m_selectedParticleTestMarker, 0, _countof(m_particleTestMarkers) - 1);
            ParticleTestMarker& marker = m_particleTestMarkers[m_selectedParticleTestMarker];
            changed |= ImGui::DragFloat3("Position (XYZ)", &marker.position.x, 0.025f);
            changed |= ImGui::DragFloat("Diameter (world units)", &marker.diameter, 0.01f, 0.01f, 10000.0f,
                                        "%.2f", ImGuiSliderFlags_AlwaysClamp);
            changed |= ImGui::ColorEdit4("RGBA", &marker.color.x);
            if (m_useParticleTestBillboards && !pathTracing)
            {
                changed |= ImGui::Checkbox("Additive blend", &m_particleTestAdditive);
                ImGui::TextUnformatted("Billboards use scene depth.");
            }
            else
            {
                changed |= ImGui::Checkbox("Depth test", &m_particleTestDepth);
            }
        }
        ImGui::SeparatorText("3D Grid");
        if (pathTracing)
        {
            ImGui::TextUnformatted("Grid is available in raster rendering.");
        }
        ImGui::BeginDisabled(pathTracing);
        ImGui::Checkbox("Show grid", &m_particleTestGridEnabled);
#ifdef RTPBRSURVEY_WITH_RTFLUID
        const bool picGrid = m_loadedScene == m_fluidParticleTestScene;
        if (picGrid)
        {
            const auto& cells = RtFluid::PicGridConfig::Cells;
            ImGui::Text("MAC grid: %u x %u x %u cells", cells[0], cells[1], cells[2]);
            ImGui::Text("Cell spacing: %.3f m", RtFluid::PicGridConfig::Spacing);
            ImGui::Text("Grid lines: %u", RtFluid::PicGridConfig::LineCount);
        }
        else
#endif
        {
            ImGui::DragFloat("Cell spacing", &m_particleTestGridSpacing, 0.01f, 0.01f, 1000.0f,
                             "%.2f", ImGuiSliderFlags_AlwaysClamp);
            ImGui::InputInt("Half extent", &m_particleTestGridHalfExtent);
            m_particleTestGridHalfExtent = (std::clamp)(m_particleTestGridHalfExtent, 1, 18918);
            ImGui::InputInt("Grid max lines", &m_particleTestGridMaxLines);
            m_particleTestGridMaxLines = (std::clamp)(m_particleTestGridMaxLines, 1, 715827882);
            const unsigned long long side = static_cast<unsigned long long>(m_particleTestGridHalfExtent) * 2ull + 1ull;
            const unsigned long long requestedLines = 3ull * side * side;
            if (requestedLines > static_cast<unsigned long long>(m_particleTestGridMaxLines))
            {
                ImGui::Text("Showing %d of %llu grid lines. Increase the limit for a denser grid.",
                            m_particleTestGridMaxLines, requestedLines);
            }
            else
            {
                ImGui::Text("Showing all %llu grid lines.", requestedLines);
            }
        }
        float* gridWidth = &m_particleTestGridLineWidth;
        float* gridColor = m_particleTestGridColor;
#ifdef RTPBRSURVEY_WITH_RTFLUID
        if (picGrid)
        {
            gridWidth = &m_fluidGridLineWidth;
            gridColor = m_fluidGridColor;
        }
#endif
        ImGui::DragFloat("Line width (pixels)", gridWidth, 0.1f, 0.5f, 128.0f,
                         "%.1f", ImGuiSliderFlags_AlwaysClamp);
        ImGui::ColorEdit4("Grid RGBA", gridColor);
        ImGui::EndDisabled();
        if (pathTracing)
        {
            ImGui::TextUnformatted("Path tracing markers require full-size rendering and Native reconstruction.");
        }
    }
    ImGui::End();
    return changed;
}

void RtPbrSurveyApp::UpdateParticleTestLines()
{
    for (ParticleTestMarker& marker : m_particleTestMarkers)
    {
        const auto depthMode = m_particleTestDepth ? RtPbrSurvey::DebugLineDepthMode::DepthTested
                                                  : RtPbrSurvey::DebugLineDepthMode::Overlay;
        const auto lines = RtPbrSurvey::MakeDebugParticleLines(marker.position, marker.diameter, marker.color, depthMode);
        for (size_t axis = 0; axis < lines.size(); ++axis)
        {
            const auto& line = lines[axis];
            auto& handle = marker.lines[axis];
            if (handle == RtPbrSurvey::kInvalidDebugLineHandle || !m_sceneRenderer.UpdateDebugLine(handle, line))
            {
                handle = m_sceneRenderer.AddDebugLine(line);
            }
        }
    }
}

void RtPbrSurveyApp::ClearParticleTestLines()
{
    for (ParticleTestMarker& marker : m_particleTestMarkers)
    {
        for (auto& line : marker.lines)
        {
            if (line != RtPbrSurvey::kInvalidDebugLineHandle)
            {
                m_sceneRenderer.RemoveDebugLine(line);
                line = RtPbrSurvey::kInvalidDebugLineHandle;
            }
        }
    }
}

void RtPbrSurveyApp::UpdateParticleTestBillboards()
{
    RtPbrSurvey::ParticleSystemSettings settings;
    settings.enabled = true;
    settings.capacity = _countof(m_particleTestMarkers);
    settings.blendMode = m_particleTestAdditive ? RtPbrSurvey::ParticleBlendMode::Additive
                                               : RtPbrSurvey::ParticleBlendMode::Alpha;
    settings.particles.reserve(settings.capacity);
    for (const ParticleTestMarker& marker : m_particleTestMarkers)
    {
        RtPbrSurvey::ParticleGpuData particle;
        particle.position = marker.position;
        particle.size = {marker.diameter, marker.diameter};
        particle.color = marker.color;
        settings.particles.push_back(particle);
    }
    m_sceneRenderer.SetParticleSystem(settings);
    m_particleTestBillboardsActive = true;
}

void RtPbrSurveyApp::ClearParticleTestBillboards()
{
    if (m_particleTestBillboardsActive)
    {
        m_sceneRenderer.SetParticleSystem({});
        m_particleTestBillboardsActive = false;
    }
}

void RtPbrSurveyApp::DrawCaptureSessionUi()
{
    const RtPbrSurvey::CaptureSessionStatus& status = m_sceneRenderer.GetCaptureSessionStatus();
    std::string reason;
    const bool canCapture = CanStartCaptureSession(reason);
    const bool canStart = canCapture && ValidateCaptureOrbitSettings(reason);
    const auto frame = m_sceneRenderer.GetUiFrameContext();
    const RtPbrSurvey::CaptureSessionUiAction action =
        RtPbrSurvey::CaptureSessionUi::Draw(status, m_captureSessionUiState, canStart ? nullptr : reason.c_str(),
                                           true, !canCapture, frame.outputWidth, frame.outputHeight);
    if (action == RtPbrSurvey::CaptureSessionUiAction::CapturePng)
    {
        const std::time_t now = std::time(nullptr);
        std::tm localTime = {};
        localtime_s(&localTime, &now);
        std::ostringstream filename;
        filename << "RtPbrSurvey_" << std::put_time(&localTime, "%Y-%m-%d_%H%M%S") << ".png";
        const std::filesystem::path path = std::filesystem::current_path() / "Screenshots" / filename.str();
        m_sceneRenderer.RequestScreenshot({path});
        m_screenshotLocation.clear();
        m_screenshotStatus = "Capture requested: " + path.string();
    }
    if (!m_screenshotStatus.empty())
    {
        ImGui::TextWrapped("%s", m_screenshotStatus.c_str());
    }
    if (!m_screenshotLocation.empty() && ImGui::Button("Open Location Path##screenshot"))
    {
        if (!RtPbrSurvey::OpenOutputDirectory(m_screenshotLocation))
        {
            m_screenshotStatus = "Unable to open screenshot location.";
        }
    }
    ImGui::BeginDisabled(RtPbrSurvey::CaptureSessionUi::IsActive(status));
    ImGui::SeparatorText("Camera track");
    if (ImGui::Checkbox("Orbit camera", &m_captureSessionOrbitEnabled) && m_captureSessionOrbitEnabled)
    {
        m_captureSessionUiState.fixedStep = true;
    }
    if (m_captureSessionOrbitEnabled)
    {
        float speed = static_cast<float>(m_captureSessionOrbitDegreesPerSecond);
        if (ImGuiWidgets::SliderFloatWithControls("Speed (deg/s)", &speed, -360.0f, 360.0f, 5.0f, 90.0f, "%.2f"))
        {
            m_captureSessionOrbitDegreesPerSecond = speed;
        }
    }
    ImGui::EndDisabled();
    ApplyCaptureSessionUiAction(action);
    ImGui::TextUnformatted("F8: Start Capture Session / Stop active session");
    ImGui::TextUnformatted("Left + Right Mouse: Toggle ImGui visibility");
    ImGui::TextWrapped("Fixed-step advances scene and camera by 1/FPS. P pauses the clock; F advances one step. Space pauses scene animation only.");
}

void RtPbrSurveyApp::UpdateCaptureRequestGate()
{
    RtPbrSurvey::CaptureRequestGate::Inputs inputs;
    inputs.captureSessionActive = RtPbrSurvey::CaptureSessionUi::IsActive(m_sceneRenderer.GetCaptureSessionStatus());
    inputs.singleScreenshotInFlight = !m_sceneRenderer.IsScreenshotCaptureIdle();
    inputs.automatedCaptureBlocking = IsAutomatedCaptureBlocking();
    inputs.diagnosticCaptureInFlight = m_reflectionHdrDiagnosticInFlight;
    inputs.sceneEditorDecisionRequired = NeedsSceneEditorDecision();
    m_captureRequestGate.Update(inputs);
}

bool RtPbrSurveyApp::IsCaptureWorkPending()
{
    UpdateCaptureRequestGate();
    return m_captureRequestGate.IsWorkPending();
}

bool RtPbrSurveyApp::CanStartCaptureSession(std::string& reason)
{
    UpdateCaptureRequestGate();
    return m_captureRequestGate.CanStart(reason);
}

bool RtPbrSurveyApp::ValidateCaptureOrbitSettings(std::string& reason) const
{
    if (m_captureSessionOrbitEnabled &&
        (!m_captureSessionUiState.fixedStep || !std::isfinite(m_captureSessionOrbitDegreesPerSecond) ||
         std::abs(m_captureSessionOrbitDegreesPerSecond) > 360.0))
    {
        reason = "Orbit camera requires a fixed-step clock and a finite speed in [-360, 360] degrees/sec.";
        return false;
    }
    return true;
}

bool RtPbrSurveyApp::NeedsSceneEditorDecision() const
{
    return m_captureRequestGate.GetPendingAction() != RtPbrSurvey::PendingHostAction::None &&
           m_appMode == AppMode::SceneEditorEdit && m_sceneEditorSession.has_value() &&
           m_sceneEditorSession->IsModified() && !m_sceneEditorPendingDecisionApplied;
}

bool RtPbrSurveyApp::CanEditSceneEditorDocument(std::string& reason)
{
    if (IsCaptureWorkPending() || m_captureRequestGate.GetPendingAction() != RtPbrSurvey::PendingHostAction::None)
    {
        reason = "Scene editing is not allowed while capture output is being saved.";
        return false;
    }
    reason.clear();
    return true;
}

bool RtPbrSurveyApp::RequestHostAction(RtPbrSurvey::PendingHostAction action, const std::string& loadPath)
{
    const RtPbrSurvey::PendingHostAction previous = m_captureRequestGate.GetPendingAction();
    const RtPbrSurvey::PendingHostAction chosen = m_captureRequestGate.RequestPendingAction(action);
    if (previous == RtPbrSurvey::PendingHostAction::None || chosen != previous)
    {
        m_sceneEditorPendingDecisionApplied = false;
        m_sceneEditorPendingLoadPath = chosen == RtPbrSurvey::PendingHostAction::SceneEditorLoadDocument ? loadPath : "";
        m_pendingSelectedSceneIndex = m_selectedSceneIndex;
    }
    // Keep the first operation and its payload. A higher-priority exit replaces it.
    StopCaptureForPendingAction();
    UpdateCaptureRequestGate();
    return !m_captureRequestGate.CanExecutePendingAction();
}

void RtPbrSurveyApp::StopCaptureForPendingAction()
{
    if (RtPbrSurvey::CaptureSessionUi::IsActive(m_sceneRenderer.GetCaptureSessionStatus()))
    {
        m_sceneRenderer.StopCaptureSession();
    }
}

std::string RtPbrSurveyApp::PendingHostActionMessage()
{
    std::string message = std::string("Pending ") + m_captureRequestGate.GetPendingActionName();
    message += NeedsSceneEditorDecision() ? " waits for the Scene Document decision."
                                          : " waits for capture output to complete.";
    return message;
}

const char* RtPbrSurveyApp::GetPendingHostActionName() const
{
    return m_captureRequestGate.GetPendingActionName();
}

bool RtPbrSurveyApp::ExecutePendingHostAction(RtPbrSurvey::PendingHostAction action)
{
    switch (action)
    {
    case RtPbrSurvey::PendingHostAction::CloseApplication:
        PostQuitMessage(GetExitCode());
        return true;
    case RtPbrSurvey::PendingHostAction::CloseRunningScene:
        CloseRunningScene();
        break;
    case RtPbrSurvey::PendingHostAction::OpenSelectedScene:
        m_selectedSceneIndex = m_pendingSelectedSceneIndex;
        ExecuteOpenSelectedScene();
        break;
    case RtPbrSurvey::PendingHostAction::SceneEditorNewDocument:
        CreateNewSceneEditorDocument();
        break;
    case RtPbrSurvey::PendingHostAction::SceneEditorLoadDocument:
    {
        std::string error;
        if (!LoadSceneEditorDocument(m_sceneEditorPendingLoadPath, &error))
        {
            m_sceneEditorStatus = "Load failed: " + error;
        }
        break;
    }
    case RtPbrSurvey::PendingHostAction::SceneEditorReturnToTopMenu:
        ReturnToTopMenu();
        break;
    default:
        break;
    }
    return false;
}

bool RtPbrSurveyApp::ResolvePendingHostAction()
{
    // Keep processing window messages while a pending action waits for the loader.
    if (m_menuSceneLoad.valid())
    {
        return false;
    }
    UpdateCaptureRequestGate();
    const RtPbrSurvey::PendingHostAction action = m_captureRequestGate.TakeResolvedAction();
    if (action == RtPbrSurvey::PendingHostAction::None)
    {
        return false;
    }
    return ExecutePendingHostAction(action);
}

void RtPbrSurveyApp::UpdateAutomatedBenchmark()
{
    if (m_commandLineOptions.benchmarkReportPath.empty())
    {
        return;
    }
    ++m_benchmarkFrameCounter;
    if (m_benchmarkFrameCounter <= m_commandLineOptions.benchmarkWarmupFrames)
    {
        return;
    }
    const auto add = [this](const std::string& name, double value)
    {
        if (!std::isfinite(value) || value < 0.0)
        {
            return;
        }
        auto& metric = m_benchmarkMetrics[name];
        if (metric.is_null())
        {
            metric = nlohmann::json::object();
        }
        const UINT count = metric.value("samples", 0u);
        metric["sum"] = metric.value("sum", 0.0) + value;
        metric["samples"] = count + 1;
        metric["min"] = count == 0 ? value : (std::min)(metric["min"].get<double>(), value);
        metric["max"] = count == 0 ? value : (std::max)(metric["max"].get<double>(), value);
    };
    const auto& statisticsEngine = m_sceneRenderer.EngineForDebugTools();
    if (statisticsEngine.GBufferStatisticsAvailable())
    {
        m_benchmarkPsSum += static_cast<double>(statisticsEngine.GBufferStatistics().PSInvocations);
        ++m_benchmarkPsSamples;
    }
    const auto frame = m_sceneRenderer.GetUiFrameContext();
    add("CPU Frame", frame.cpuFrameTime);
    add("Wall Frame", ImGui::GetIO().DeltaTime * 1000.0);
    const auto& cpu = m_sceneRenderer.CpuFrameTiming();
    if (cpu.available)
    {
        for (size_t i = 0; i < RtPbrSurvey::kRendererCpuPhaseCount; ++i)
        {
            add(std::string("CPU ") + RtPbrSurvey::kRendererCpuPhaseNames[i], cpu.ms[i]);
        }
    }
    const auto& points = frame.gpuCheckPoints;
    if (points.size() >= 2)
    {
        add("GPU Total", points.back().timeStamp);
        for (size_t i = 1; i + 1 < points.size(); ++i)
        {
            add("GPU[" + std::to_string(i) + "] " + points[i].name,
                points[i].timeStamp - points[i - 1].timeStamp);
        }
    }
    if (m_benchmarkFrameCounter - m_commandLineOptions.benchmarkWarmupFrames < m_commandLineOptions.benchmarkFrames)
    {
        return;
    }
    try
    {
        for (auto& metric : m_benchmarkMetrics)
        {
            metric["averageMs"] = metric["sum"].get<double>() / metric["samples"].get<UINT>();
            metric.erase("sum");
        }
        nlohmann::json report = {
            {"version", 1}, {"scene", "Grid/DamagedHelmet"},
            {"mode", m_commandLineOptions.benchmarkHybrid ? "hybrid" : "raster"},
            {"geometryHeap", "default"},
            {"depthPrepass", m_commandLineOptions.benchmarkDepthPrepass},
            {"drawOrder", m_commandLineOptions.benchmarkReverseDrawOrder ? "reverse" : "forward"},
            {"gbufferPipelineStatistics", {{"samples", m_benchmarkPsSamples},
                {"averagePsInvocations", m_benchmarkPsSamples ? m_benchmarkPsSum / m_benchmarkPsSamples : 0.0}}},
            {"gbufferShader", m_commandLineOptions.benchmarkConstantGBuffer ? "constant" : "full"},
            {"instancing", m_commandLineOptions.benchmarkInstancing},
            {"instances", m_displayInstanceCount}, {"frames", m_commandLineOptions.benchmarkFrames},
            {"warmupFrames", m_commandLineOptions.benchmarkWarmupFrames},
            {"renderWidth", frame.renderWidth}, {"renderHeight", frame.renderHeight},
            {"outputWidth", frame.outputWidth}, {"outputHeight", frame.outputHeight},
            {"gpuSampling", "latest completed GPU frame after each rendered frame; delayed readback"},
            {"uiVisible", false}, {"vsync", m_sceneRenderer.EngineForDebugTools().VSyncEnabled()},
            {"presentInterval", m_sceneRenderer.EngineForDebugTools().LastPresentInterval()},
            {"presentFlags", m_sceneRenderer.EngineForDebugTools().LastPresentFlags()},
            {"tearingSupported", m_sceneRenderer.EngineForDebugTools().TearingSupported()},
            {"sceneConfig", nlohmann::json::parse(m_sceneConfig.CaptureCurrentSceneJson(
                *this, m_sceneRenderer.EngineForDebugTools(), LoadedScene()))},
            {"metrics", m_benchmarkMetrics}};
        const auto& adapter = m_sceneRenderer.EngineForDebugTools().AdapterDescription();
        report["adapter"] = {{"name", WideToUtf8(adapter.Description)},
            {"vendorId", adapter.VendorId}, {"deviceId", adapter.DeviceId},
            {"dedicatedVideoMemory", adapter.DedicatedVideoMemory}};
        const auto path = std::filesystem::absolute(m_commandLineOptions.benchmarkReportPath);
        std::filesystem::create_directories(path.parent_path());
        const auto temporary = std::filesystem::path(path.wstring() + L".tmp");
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        output << report.dump(2) << '\n';
        output.close();
        if (!output || !MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING))
        {
            throw std::runtime_error("Benchmark report write failed.");
        }
    }
    catch (const std::exception& error)
    {
        OutputDebugStringA(error.what());
        m_exitCode = 1;
    }
    RequestCloseApplication();
}

void RtPbrSurveyApp::RequestCloseApplication()
{
    if (RequestHostAction(RtPbrSurvey::PendingHostAction::CloseApplication))
    {
        m_captureSessionUiState.message = PendingHostActionMessage();
        return;
    }
    ResolvePendingHostAction();
}

void RtPbrSurveyApp::RequestCloseRunningScene()
{
    if (RequestHostAction(RtPbrSurvey::PendingHostAction::CloseRunningScene))
    {
        m_captureSessionUiState.message = PendingHostActionMessage();
        return;
    }
    ResolvePendingHostAction();
}

void RtPbrSurveyApp::ExecutePendingSceneEditorRebuild()
{
    UpdateCaptureRequestGate();
    if (!m_captureRequestGate.TakePendingPreviewRebuild(
            m_sceneEditorPreviewRebuildPending, m_appMode == AppMode::SceneEditorEdit))
    {
        return;
    }

    std::string error;
    if (!RebuildSceneEditorPreview(&error))
    {
        m_sceneEditorStatus = "Pending preview rebuild failed: " + error;
        return;
    }
    m_sceneEditorStatus = "Pending preview rebuild completed from the latest Document.";
}

void RtPbrSurveyApp::ApplyCaptureSessionUiAction(RtPbrSurvey::CaptureSessionUiAction action)
{
    if (action == RtPbrSurvey::CaptureSessionUiAction::Stop)
    {
        m_sceneRenderer.StopCaptureSession();
        m_captureSessionUiState.message = "Capture session is draining queued output.";
    }
    else if (action == RtPbrSurvey::CaptureSessionUiAction::Start)
    {
        std::string reason;
        if (!CanStartCaptureSession(reason) || !ValidateCaptureOrbitSettings(reason))
        {
            m_captureSessionUiState.message = "Unable to start capture session: " + reason;
            return;
        }
        RtPbrSurvey::CaptureSessionUi::CancelRegionSelection(m_captureSessionUiState);
        std::string error;
        const RtPbrSurvey::CaptureSessionConfig config = RtPbrSurvey::CaptureSessionUi::BuildConfig(m_captureSessionUiState);
        if (m_sceneRenderer.StartCaptureSession(config, error))
        {
            m_captureSessionActive = true;
            InitializeCaptureSessionClock(config, m_captureSessionOrbitEnabled
                                                      ? std::optional<double>(m_captureSessionOrbitDegreesPerSecond)
                                                      : std::nullopt);
            m_captureSessionUiState.message = "Capture session started.";
        }
        else
        {
            m_captureSessionUiState.message = "Unable to start capture session: " + error;
        }
    }
}

bool RtPbrSurveyApp::IsAutomatedCaptureBlocking() const
{
    // A completed or failed automation is released, so a later GUI session or single screenshot
    // can start. Only a future reservation or in-flight output keeps a request blocked.
    if (!m_commandLineOptions.capturePath.empty() && !m_automatedCaptureCompleted)
    {
        return true;
    }
    if (!m_reflectionCapturePlan.captures.empty() && !m_reflectionCapturePlanFailed &&
        m_nextReflectionCaptureIndex < m_reflectionCapturePlan.captures.size())
    {
        return true;
    }
    if (m_reflectionCaptureInFlight)
    {
        return true;
    }
    if (!m_commandLineOptions.reflectionHdrDiagnosticsPath.empty() && !m_reflectionHdrDiagnosticsComplete)
    {
        return true;
    }
    return m_captureSessionActive;
}

void RtPbrSurveyApp::ApplyRayReconstructionCommandLineOverrides()
{
    if (!m_commandLineOptions.enableDlssRayReconstruction &&
        !m_commandLineOptions.enableExperimentalNativeRayReconstruction)
    {
        return;
    }

    Engine::RayReconstructionSettings settings = m_sceneRenderer.GetRayReconstructionSettings();
    settings.enabled = true;
    settings.experimentalNativeEvaluationEnabled =
        m_commandLineOptions.enableExperimentalNativeRayReconstruction;
    settings.backend = Engine::RayReconstructionBackend::Streamline;
    m_sceneRenderer.SetRayReconstructionSettings(settings);
}

void RtPbrSurveyApp::LogRayReconstructionDiagnostics()
{
    if (m_logFile == nullptr)
    {
        return;
    }

    const RtPbrSurveyEngine::UiFrameContext context = m_sceneRenderer.GetUiFrameContext();
    const Engine::RayReconstructionDiagnostics& diagnostics = context.rayReconstructionDiagnostics;
    const bool changed =
        m_lastLoggedRayReconstructionAvailable != context.rayReconstructionAvailable ||
        m_lastLoggedRayReconstructionStatus != diagnostics.status ||
        m_lastLoggedRayReconstructionSupportQueryResultName != diagnostics.supportQueryResultName ||
        m_lastLoggedRayReconstructionInputReadinessAvailable != diagnostics.inputReadinessAvailable ||
        m_lastLoggedRayReconstructionInputReady != diagnostics.inputReady ||
        m_lastLoggedRayReconstructionReadinessReason != diagnostics.inputReadinessReason ||
        m_lastLoggedRayReconstructionEvaluateAvailable != diagnostics.lastEvaluateAvailable ||
        m_lastLoggedRayReconstructionEvaluateOutputAvailable != diagnostics.lastEvaluateOutputAvailable ||
        m_lastLoggedRayReconstructionEvaluateStatus != diagnostics.lastEvaluateStatus ||
        m_lastLoggedRayReconstructionEvaluateResultName != diagnostics.lastEvaluateResultName;
    if (!changed)
    {
        return;
    }

    const char* lastEvaluateOutput = "unavailable";
    if (diagnostics.lastEvaluateAvailable)
    {
        lastEvaluateOutput = diagnostics.lastEvaluateOutputAvailable ? "native-output" : "fallback";
    }

    const auto& adapter = m_sceneRenderer.EngineForDebugTools().AdapterDescription();
    fprintf(m_logFile,
            "[RR] support=%s status=%s supportQueryResult=%s inputReadiness=%s inputReason=%s "
            "lastEvaluate=%s lastEvaluateStatus=%s lastEvaluateResult=%s lastEvaluateOutput=%s "
            "adapter=\"%ls\" vendor=0x%04X device=0x%04X luid=%08lX:%08lX\n",
            context.rayReconstructionAvailable ? "available" : "unavailable",
            diagnostics.StatusText(),
            diagnostics.supportQueryResultName,
            diagnostics.inputReadinessAvailable ? (diagnostics.inputReady ? "ready" : "not-ready") : "unavailable",
            diagnostics.InputReadinessText(),
            diagnostics.lastEvaluateAvailable ? "available" : "unavailable",
            diagnostics.LastEvaluateStatusText(),
            diagnostics.lastEvaluateResultName,
            lastEvaluateOutput,
            adapter.Description,
            adapter.VendorId,
            adapter.DeviceId,
            static_cast<unsigned long>(adapter.AdapterLuid.HighPart),
            static_cast<unsigned long>(adapter.AdapterLuid.LowPart));
    fflush(m_logFile);

    m_lastLoggedRayReconstructionAvailable = context.rayReconstructionAvailable;
    m_lastLoggedRayReconstructionStatus = diagnostics.status;
    m_lastLoggedRayReconstructionSupportQueryResultName = diagnostics.supportQueryResultName;
    m_lastLoggedRayReconstructionInputReadinessAvailable = diagnostics.inputReadinessAvailable;
    m_lastLoggedRayReconstructionInputReady = diagnostics.inputReady;
    m_lastLoggedRayReconstructionReadinessReason = diagnostics.inputReadinessReason;
    m_lastLoggedRayReconstructionEvaluateAvailable = diagnostics.lastEvaluateAvailable;
    m_lastLoggedRayReconstructionEvaluateOutputAvailable = diagnostics.lastEvaluateOutputAvailable;
    m_lastLoggedRayReconstructionEvaluateStatus = diagnostics.lastEvaluateStatus;
    m_lastLoggedRayReconstructionEvaluateResultName = diagnostics.lastEvaluateResultName;
}

void RtPbrSurveyApp::UpdateReflectionHdrDiagnostics()
{
    if (m_commandLineOptions.reflectionHdrDiagnosticsPath.empty())
    {
        return;
    }

    if (std::optional<Engine::ReflectionHdrDiagnosticFrame> frame =
            m_sceneRenderer.ConsumeReflectionHdrDiagnosticFrame())
    {
        frame->automationFrameIndex = m_reflectionHdrDiagnosticCaptureAutomationFrame;
        m_reflectionHdrDiagnosticFrames.push_back(std::move(*frame));
        m_reflectionHdrDiagnosticInFlight = false;
    }

    const UINT stableEvidenceFrame =
        m_commandLineOptions.reflectionConfidenceForceStableAfterMeasurementFrames;
    if (!m_reflectionConfidenceStableEvidenceApplied && stableEvidenceFrame > 0 &&
        m_reflectionHdrDiagnosticFrames.size() >= stableEvidenceFrame)
    {
        RtPbrSurveyEngine::HybridReflectionSettings reflectionSettings =
            m_sceneRenderer.GetHybridReflectionSettings();
        reflectionSettings.confidenceForceStableEvidence = true;
        m_sceneRenderer.SetHybridReflectionSettings(reflectionSettings);
        m_reflectionConfidenceStableEvidenceApplied = true;
    }

    const UINT resetFrame = m_commandLineOptions.reflectionHistoryResetAfterMeasurementFrames;
    if (!m_reflectionHistoryDiagnosticResetApplied && resetFrame > 0 &&
        m_reflectionHdrDiagnosticFrames.size() >= resetFrame)
    {
        m_sceneRenderer.ResetHybridReflectionHistoryForDiagnostics();
        m_reflectionHistoryDiagnosticResetApplied = true;
    }

    if (m_reflectionHdrDiagnosticFrames.size() >= m_commandLineOptions.reflectionHdrDiagnosticsFrames)
    {
        WriteReflectionHdrDiagnosticsReport();
        m_reflectionHdrDiagnosticsComplete = true;
        RequestCloseApplication();
        return;
    }

    if (!m_reflectionHdrDiagnosticInFlight &&
        m_automationFrameCounter >= m_commandLineOptions.reflectionHdrDiagnosticsWarmupFrames)
    {
        const Engine::ReflectionHdrDiagnosticRoi roi = {
            m_commandLineOptions.reflectionHdrDiagnosticsRoiX,
            m_commandLineOptions.reflectionHdrDiagnosticsRoiY,
            m_commandLineOptions.reflectionHdrDiagnosticsRoiWidth,
            m_commandLineOptions.reflectionHdrDiagnosticsRoiHeight};
        if (m_reflectionHdrDiagnosticFrames.empty())
        {
            const RtPbrSurveyEngine::UiFrameContext context = m_sceneRenderer.GetUiFrameContext();
            const float renderCenterX = static_cast<float>(roi.x) + static_cast<float>(roi.width) * 0.5f;
            const float renderCenterY = static_cast<float>(roi.y) + static_cast<float>(roi.height) * 0.5f;
            const int screenX = static_cast<int>(renderCenterX * static_cast<float>(context.outputWidth) /
                                                 static_cast<float>(context.renderWidth));
            const int screenY = static_cast<int>(renderCenterY * static_cast<float>(context.outputHeight) /
                                                 static_cast<float>(context.renderHeight));
            m_sceneRenderer.RequestPixelPick(screenX, screenY);
        }
        m_sceneRenderer.RequestReflectionHdrDiagnosticCapture(roi);
        m_reflectionHdrDiagnosticCaptureAutomationFrame = m_automationFrameCounter;
        m_reflectionHdrDiagnosticInFlight = true;
    }
}

void RtPbrSurveyApp::WriteReflectionHdrDiagnosticsReport()
{
    using json = nlohmann::json;

    const Engine::ReflectionHdrDiagnosticRoi roi = m_reflectionHdrDiagnosticFrames.front().roi;
    const RtPbrSurveyEngine::UiFrameContext context = m_sceneRenderer.GetUiFrameContext();
    const RtPbrSurveyEngine::HybridReflectionSettings reflectionSettings =
        m_sceneRenderer.GetHybridReflectionSettings();
    const RtPbrSurveyEngine::CameraState& camera = m_sceneRenderer.GetCamera();

    const auto meanLuminance = [](const std::vector<Engine::ReflectionHdrDiagnosticSample>& samples)
    {
        double sum = 0.0;
        for (const Engine::ReflectionHdrDiagnosticSample& sample : samples)
        {
            sum += 0.2126 * sample.r + 0.7152 * sample.g + 0.0722 * sample.b;
        }
        return samples.empty() ? 0.0 : sum / static_cast<double>(samples.size());
    };
    const auto momentsSummary = [](const std::vector<Engine::ReflectionHdrDiagnosticSample>& samples)
    {
        double firstMomentSum = 0.0;
        double secondMomentSum = 0.0;
        double varianceSum = 0.0;
        double maximumVariance = 0.0;
        for (const Engine::ReflectionHdrDiagnosticSample& sample : samples)
        {
            const double variance = (std::max)(
                static_cast<double>(sample.g) - static_cast<double>(sample.r) * sample.r, 0.0);
            firstMomentSum += sample.r;
            secondMomentSum += sample.g;
            varianceSum += variance;
            maximumVariance = (std::max)(maximumVariance, variance);
        }
        const double count = static_cast<double>(samples.size());
        return json{{"meanFirstMoment", count > 0.0 ? firstMomentSum / count : 0.0},
                    {"meanSecondMoment", count > 0.0 ? secondMomentSum / count : 0.0},
                    {"meanEstimatedVariance", count > 0.0 ? varianceSum / count : 0.0},
                    {"maximumEstimatedVariance", maximumVariance}};
    };
    const auto scalarSummary = [](const std::vector<double>& values)
    {
        std::vector<double> sortedValues = values;
        double sum = 0.0;
        for (const double value : sortedValues)
        {
            sum += value;
        }
        std::sort(sortedValues.begin(), sortedValues.end());
        const double count = static_cast<double>(sortedValues.size());
        const double mean = count > 0.0 ? sum / count : 0.0;
        double variance = 0.0;
        for (const double value : sortedValues)
        {
            const double difference = value - mean;
            variance += difference * difference;
        }
        variance = count > 0.0 ? variance / count : 0.0;
        const auto percentile = [&sortedValues](double fraction)
        {
            if (sortedValues.empty())
            {
                return 0.0;
            }
            const size_t index = static_cast<size_t>(fraction * static_cast<double>(sortedValues.size() - 1));
            return sortedValues[index];
        };
        return json{{"mean", mean},
                    {"standardDeviation", std::sqrt(variance)},
                    {"minimum", sortedValues.empty() ? 0.0 : sortedValues.front()},
                    {"p95", percentile(0.95)},
                    {"p99", percentile(0.99)},
                    {"maximum", sortedValues.empty() ? 0.0 : sortedValues.back()}};
    };
    const auto confidenceValues = [](const std::vector<Engine::ReflectionHdrDiagnosticSample>& samples)
    {
        std::vector<double> values;
        values.reserve(samples.size());
        for (const Engine::ReflectionHdrDiagnosticSample& sample : samples)
        {
            values.push_back(sample.r);
        }
        return values;
    };
    const auto policyWeightValues = [&reflectionSettings](
                                        const std::vector<Engine::ReflectionHdrDiagnosticSample>& confidenceSamples)
    {
        std::vector<double> weights;
        weights.reserve(confidenceSamples.size());
        for (const Engine::ReflectionHdrDiagnosticSample& sample : confidenceSamples)
        {
            double weight = reflectionSettings.temporalHistoryWeight;
            if (reflectionSettings.varianceGuidedTemporalEnabled)
            {
                double confidenceWeight = std::clamp((static_cast<double>(sample.r) - 0.5) / 0.4, 0.0, 1.0);
                confidenceWeight = confidenceWeight * confidenceWeight * (3.0 - 2.0 * confidenceWeight);
                weight += ((std::max)(weight, 0.94) - weight) * confidenceWeight;
            }
            weights.push_back(weight);
        }
        return weights;
    };

    json frameValues = json::array();
    for (size_t frameIndex = 0; frameIndex < m_reflectionHdrDiagnosticFrames.size(); ++frameIndex)
    {
        const Engine::ReflectionHdrDiagnosticFrame& frame = m_reflectionHdrDiagnosticFrames[frameIndex];
        const UINT64 warmupFrames = m_commandLineOptions.reflectionHdrDiagnosticsWarmupFrames;
        const UINT64 motionFrames = m_commandLineOptions.reflectionOrbitFrames;
        const UINT64 diagnosticFrame = frame.automationFrameIndex >= warmupFrames ?
            frame.automationFrameIndex - warmupFrames : 0;
        const char* cameraMotionPhase = "stationary";
        float cameraYawOffsetDegrees = 0.0f;
        if (motionFrames > 0 && diagnosticFrame < motionFrames)
        {
            cameraMotionPhase = "forward";
            cameraYawOffsetDegrees = m_commandLineOptions.reflectionOrbitDegrees *
                                     static_cast<float>(diagnosticFrame + 1) / static_cast<float>(motionFrames);
        }
        else if (motionFrames > 0 && diagnosticFrame < motionFrames * 2)
        {
            cameraMotionPhase = "reverse";
            cameraYawOffsetDegrees = m_commandLineOptions.reflectionOrbitDegrees *
                                     (1.0f - static_cast<float>(diagnosticFrame - motionFrames + 1) /
                                                   static_cast<float>(motionFrames));
        }
        size_t hitCount = 0;
        size_t acceptedCount = 0;
        size_t noHistoryCount = 0;
        size_t outsideHistoryCount = 0;
        size_t depthRejectCount = 0;
        size_t normalRejectCount = 0;
        double hitDistanceSum = 0.0;
        double motionMagnitudeSum = 0.0;
        double maximumMotionMagnitude = 0.0;
        for (size_t sampleIndex = 0; sampleIndex < frame.rayHit.size(); ++sampleIndex)
        {
            const bool rayHit = frame.rayHit[sampleIndex].g >= 0.5f;
            hitCount += rayHit ? 1 : 0;
            hitDistanceSum += rayHit ? frame.rayHit[sampleIndex].r : 0.0;
            const float status = frame.resolvedRadiance[sampleIndex].a;
            acceptedCount += status >= 0.875f ? 1 : 0;
            noHistoryCount += status < 0.125f ? 1 : 0;
            outsideHistoryCount += status >= 0.125f && status < 0.375f ? 1 : 0;
            depthRejectCount += status >= 0.375f && status < 0.625f ? 1 : 0;
            normalRejectCount += status >= 0.625f && status < 0.875f ? 1 : 0;
            const double motionX = frame.motionVector[sampleIndex].r;
            const double motionY = frame.motionVector[sampleIndex].g;
            const double motionMagnitude = std::sqrt(motionX * motionX + motionY * motionY);
            motionMagnitudeSum += motionMagnitude;
            maximumMotionMagnitude = (std::max)(maximumMotionMagnitude, motionMagnitude);
        }
        const double sampleCount = static_cast<double>(frame.rayHit.size());
        frameValues.push_back({
            {"index", frameIndex},
            {"automationFrameIndex", frame.automationFrameIndex},
            {"cameraMotionPhase", cameraMotionPhase},
            {"cameraYawOffsetDegrees", cameraYawOffsetDegrees},
            {"samplingFrameIndex", frame.samplingFrameIndex},
            {"temporalFrameIndex", frame.temporalFrameIndex},
            {"evaluatedMeanLuminance", meanLuminance(frame.evaluatedRadiance)},
            {"specularEstimateMeanLuminance", meanLuminance(frame.specularEstimate)},
            {"resolvedSpecularEstimateMeanLuminance", meanLuminance(frame.resolvedSpecularEstimate)},
            {"resolvedMeanLuminance", meanLuminance(frame.resolvedRadiance)},
            {"denoisedMeanLuminance", meanLuminance(frame.denoisedRadiance)},
            {"specularMoments", momentsSummary(frame.specularMoments)},
            {"specularConfidence", scalarSummary(confidenceValues(frame.specularConfidence))},
            {"appliedHistoryPolicyWeight", scalarSummary(policyWeightValues(frame.specularConfidence))},
            {"hitRate", sampleCount > 0.0 ? static_cast<double>(hitCount) / sampleCount : 0.0},
            {"meanHitDistance", hitCount > 0 ? hitDistanceSum / static_cast<double>(hitCount) : 0.0},
            {"meanMotionVectorMagnitudeNdc", sampleCount > 0.0 ? motionMagnitudeSum / sampleCount : 0.0},
            {"maximumMotionVectorMagnitudeNdc", maximumMotionMagnitude},
            {"temporalAcceptanceRate", sampleCount > 0.0 ? static_cast<double>(acceptedCount) / sampleCount : 0.0},
            {"noHistoryRate", sampleCount > 0.0 ? static_cast<double>(noHistoryCount) / sampleCount : 0.0},
            {"outsideHistoryRate", sampleCount > 0.0 ? static_cast<double>(outsideHistoryCount) / sampleCount : 0.0},
            {"depthRejectRate", sampleCount > 0.0 ? static_cast<double>(depthRejectCount) / sampleCount : 0.0},
            {"normalRejectRate", sampleCount > 0.0 ? static_cast<double>(normalRejectCount) / sampleCount : 0.0},
        });
    }

    const RtPbrSurveyEngine::PixelPickResult& referenceSurface = m_sceneRenderer.GetPixelPickResult();
    const float referenceNdotV = referenceSurface.valid ?
        std::clamp(referenceSurface.normal.x * referenceSurface.viewDir.x +
                       referenceSurface.normal.y * referenceSurface.viewDir.y +
                       referenceSurface.normal.z * referenceSurface.viewDir.z,
                   0.0f,
                   1.0f) :
        0.0f;
    const XMFLOAT3 referenceF0 = {
        0.04f + (referenceSurface.albedo.x - 0.04f) * referenceSurface.metallic,
        0.04f + (referenceSurface.albedo.y - 0.04f) * referenceSurface.metallic,
        0.04f + (referenceSurface.albedo.z - 0.04f) * referenceSurface.metallic};
    const auto statisticsToJson = [](const Engine::ReflectionHdrDiagnosticStatistics& statistics)
    {
        json value = {
            {"temporalMeanLuminance", statistics.temporalMeanLuminance},
            {"temporalVariance", statistics.temporalVariance},
            {"temporalStandardDeviation", statistics.temporalStandardDeviation},
            {"coefficientOfVariationMeanEpsilon", 1.0e-6},
            {"frameAbsoluteDifferenceMean", statistics.frameAbsoluteDifferenceMean},
            {"frameAbsoluteDifferenceP95", statistics.frameAbsoluteDifferenceP95},
            {"frameAbsoluteDifferenceP99", statistics.frameAbsoluteDifferenceP99},
            {"maximumLuminance", statistics.maximumLuminance},
        };
        value["coefficientOfVariation"] = statistics.coefficientOfVariationValid ?
            json(statistics.coefficientOfVariation) : json(nullptr);
        return value;
    };
    const Engine::ReflectionHdrDiagnosticStatistics evaluatedStatistics =
        Engine::CalculateReflectionHdrDiagnosticStatistics(
            m_reflectionHdrDiagnosticFrames, Engine::ReflectionHdrDiagnosticSignal::EvaluatedRadiance);
    const Engine::ReflectionHdrDiagnosticStatistics resolvedStatistics =
        Engine::CalculateReflectionHdrDiagnosticStatistics(
            m_reflectionHdrDiagnosticFrames, Engine::ReflectionHdrDiagnosticSignal::ResolvedRadiance);
    const Engine::ReflectionHdrDiagnosticStatistics denoisedStatistics =
        Engine::CalculateReflectionHdrDiagnosticStatistics(
            m_reflectionHdrDiagnosticFrames, Engine::ReflectionHdrDiagnosticSignal::DenoisedRadiance);
    const Engine::ReflectionHdrDiagnosticStatistics specularEstimateStatistics =
        Engine::CalculateReflectionHdrDiagnosticStatistics(
            m_reflectionHdrDiagnosticFrames, Engine::ReflectionHdrDiagnosticSignal::SpecularEstimate);
    const Engine::ReflectionHdrDiagnosticStatistics resolvedSpecularEstimateStatistics =
        Engine::CalculateReflectionHdrDiagnosticStatistics(
            m_reflectionHdrDiagnosticFrames, Engine::ReflectionHdrDiagnosticSignal::ResolvedSpecularEstimate);
    std::vector<Engine::ReflectionHdrDiagnosticSample> allSpecularMoments;
    std::vector<Engine::ReflectionHdrDiagnosticSample> allSpecularConfidence;
    for (const Engine::ReflectionHdrDiagnosticFrame& frame : m_reflectionHdrDiagnosticFrames)
    {
        allSpecularMoments.insert(
            allSpecularMoments.end(), frame.specularMoments.begin(), frame.specularMoments.end());
        allSpecularConfidence.insert(
            allSpecularConfidence.end(), frame.specularConfidence.begin(), frame.specularConfidence.end());
    }
    const Engine::ReflectionHdrDiagnosticBaselineComparison baselineComparison =
        Engine::CompareReflectionHdrDiagnosticsToCurrentEstimatorMeanBaseline(m_reflectionHdrDiagnosticFrames);
    json settlingDiagnostic = {
        {"enabled", false},
        {"signal", "resolved-radiance-roi-mean-luminance"},
        {"settledValueWindow", "last-8-stationary-samples"},
        {"requiredConsecutiveSamples", 3},
        {"valid", false},
        {"t50Frames", nullptr},
        {"t90Frames", nullptr},
        {"t95Frames", nullptr},
    };
    const UINT64 stopAutomationFrame = m_commandLineOptions.reflectionHdrDiagnosticsWarmupFrames +
                                       static_cast<UINT64>(m_commandLineOptions.reflectionOrbitFrames) * 2;
    std::vector<const Engine::ReflectionHdrDiagnosticFrame*> stationaryFrames;
    if (m_commandLineOptions.reflectionOrbitFrames > 0)
    {
        for (const Engine::ReflectionHdrDiagnosticFrame& frame : m_reflectionHdrDiagnosticFrames)
        {
            if (frame.automationFrameIndex >= stopAutomationFrame)
            {
                stationaryFrames.push_back(&frame);
            }
        }
    }
    if (!stationaryFrames.empty())
    {
        constexpr size_t kSettledWindowSamples = 8;
        constexpr size_t kRequiredConsecutiveSamples = 3;
        const size_t settledWindowStart = stationaryFrames.size() > kSettledWindowSamples ?
            stationaryFrames.size() - kSettledWindowSamples : 0;
        double settledMean = 0.0;
        for (size_t index = settledWindowStart; index < stationaryFrames.size(); ++index)
        {
            settledMean += meanLuminance(stationaryFrames[index]->resolvedRadiance);
        }
        settledMean /= static_cast<double>(stationaryFrames.size() - settledWindowStart);
        const double initialMean = meanLuminance(stationaryFrames.front()->resolvedRadiance);
        const double initialError = std::abs(initialMean - settledMean);
        const double minimumMeaningfulError = (std::max)(std::abs(settledMean) * 0.01, 1.0e-6);
        const auto findSettlingFrame = [&](double remainingErrorFraction) -> json
        {
            const double threshold = initialError * remainingErrorFraction;
            for (size_t index = 0; index + kRequiredConsecutiveSamples <= stationaryFrames.size(); ++index)
            {
                bool withinThreshold = true;
                for (size_t consecutive = 0; consecutive < kRequiredConsecutiveSamples; ++consecutive)
                {
                    const double value = meanLuminance(stationaryFrames[index + consecutive]->resolvedRadiance);
                    withinThreshold &= std::abs(value - settledMean) <= threshold;
                }
                if (withinThreshold)
                {
                    return stationaryFrames[index]->automationFrameIndex - stopAutomationFrame;
                }
            }
            return nullptr;
        };
        const bool settlingValid = initialError > minimumMeaningfulError &&
                                   stationaryFrames.size() >= kRequiredConsecutiveSamples;
        settlingDiagnostic = {
            {"enabled", true},
            {"signal", "resolved-radiance-roi-mean-luminance"},
            {"settledValueWindow", "last-8-stationary-samples"},
            {"requiredConsecutiveSamples", kRequiredConsecutiveSamples},
            {"stationarySampleCount", stationaryFrames.size()},
            {"stopAutomationFrame", stopAutomationFrame},
            {"settledMeanLuminance", settledMean},
            {"initialStationaryMeanLuminance", initialMean},
            {"initialAbsoluteError", initialError},
            {"minimumMeaningfulError", minimumMeaningfulError},
            {"valid", settlingValid},
            {"t50Frames", settlingValid ? findSettlingFrame(0.5) : json(nullptr)},
            {"t90Frames", settlingValid ? findSettlingFrame(0.1) : json(nullptr)},
            {"t95Frames", settlingValid ? findSettlingFrame(0.05) : json(nullptr)},
        };
    }
    const json report = {
        {"schemaVersion", 15},
        {"signalDomain", "linear-hdr"},
        {"reference", "none"},
        {"comparisonMetadata",
         {{"renderingPath", RenderingPathMetadataName(m_renderingPath)},
          {"signalBoundaries",
           {{"evaluatedRadiance", "current-reflection-unweighted-linear-hdr"},
            {"resolvedRadiance", "resolved-reflection-unweighted-linear-hdr"},
            {"denoisedRadiance", "spatial-reflection-unweighted-linear-hdr"}}},
          {"reflectionSettings",
           {{"enabled", reflectionSettings.enabled},
            {"materialGateEnabled", reflectionSettings.materialGateEnabled},
            {"maximumRoughness", reflectionSettings.maxRoughness},
            {"minimumMetallic", reflectionSettings.minMetallic},
            {"contributionEnabled", reflectionSettings.contributionEnabled},
            {"contributionIntensity", reflectionSettings.contributionIntensity},
            {"contributionMaximumDistance", reflectionSettings.contributionMaxDistance}}},
          {"outputSize", {{"width", context.outputWidth}, {"height", context.outputHeight}}},
          {"camera",
           {{"position", {camera.pos.x, camera.pos.y, camera.pos.z}},
            {"rotation", {camera.rot.x, camera.rot.y, camera.rot.z}},
            {"gazePoint", {camera.gazePoint.x, camera.gazePoint.y, camera.gazePoint.z}},
            {"up", {camera.up.x, camera.up.y, camera.up.z}},
            {"projection", camera.projection == Engine::CameraProjection::Perspective ? "perspective" : "orthographic"},
            {"fovYDegrees", camera.fov},
            {"orthographicHeight", camera.orthographicHeight},
            {"nearZ", camera.nearZ},
            {"farZ", camera.farZ}}},
          {"presentation",
           {{"toneMapOperator",
             m_toneMapParams.operatorIndex == 0 ? "none" :
             m_toneMapParams.operatorIndex == 1 ? "reinhard" : "aces"},
            {"toneMapOperatorIndex", m_toneMapParams.operatorIndex},
            {"exposure", m_toneMapParams.exposure},
            {"paperWhiteNits", m_toneMapParams.paperWhiteNits},
            {"maxDisplayNits", m_toneMapParams.maxDisplayNits}}}}},
        {"specularEstimateIncidentRadiance",
         reflectionSettings.estimatorConstantIncidentRadianceEnabled ? "constant-white-1" : "traced-scene"},
        {"stochasticSamplingEnabled", reflectionSettings.stochasticSamplingEnabled},
        {"hitNormalSource",
         reflectionSettings.hitNormalSource == 0 ? "gbuffer-world-normal" : "attribute-geometric-normal"},
        {"varianceGuidedTemporalEnabled", reflectionSettings.varianceGuidedTemporalEnabled},
        {"edgeAwareSpatialFilterEnabled", reflectionSettings.surfaceVarianceFilterEnabled},
        {"spatiotemporalSpatialPolicyEnabled", reflectionSettings.spatiotemporalSpatialPolicyEnabled},
        {"denoisedRadianceSource",
         reflectionSettings.surfaceVarianceFilterEnabled ? "ReflectionDenoisedRadiance" :
                                                           "ReflectionResolvedRadiance identity fallback"},
        {"temporalHistoryWeight", reflectionSettings.temporalHistoryWeight},
        {"varianceGuidedTemporalPolicy",
         "persistent-confidence-relative-variance-0.5-confidence-history-0.9-weight-0.94"},
        {"confidenceEvidenceTransition",
         {{"enabled", m_commandLineOptions.reflectionConfidenceForceStableAfterMeasurementFrames > 0},
          {"forceStableAfterMeasurementFrames",
           m_commandLineOptions.reflectionConfidenceForceStableAfterMeasurementFrames},
          {"historyInvalidated", false}}},
        {"historyResetTransition",
         {{"enabled", m_commandLineOptions.reflectionHistoryResetAfterMeasurementFrames > 0},
          {"resetAfterMeasurementFrames",
           m_commandLineOptions.reflectionHistoryResetAfterMeasurementFrames}}},
        {"policyWeightDiagnostic",
         {{"scope", "applied-current-frame"},
          {"motionReprojectionApplied", true},
          {"confidence", scalarSummary(confidenceValues(allSpecularConfidence))},
          {"effectiveWeight", scalarSummary(policyWeightValues(allSpecularConfidence))}}},
        {"scene", LoadedScene().Name()},
        {"warmupFrames", m_commandLineOptions.reflectionHdrDiagnosticsWarmupFrames},
        {"measurementFrames", m_reflectionHdrDiagnosticFrames.size()},
        {"cameraMotionTimeline",
         {{"enabled", m_commandLineOptions.reflectionOrbitFrames > 0},
          {"type", "arcball-forward-reverse-stop"},
          {"orbitDegrees", m_commandLineOptions.reflectionOrbitDegrees},
          {"framesPerDirection", m_commandLineOptions.reflectionOrbitFrames},
          {"stopBeginsAtMeasurementFrame", m_commandLineOptions.reflectionOrbitFrames * 2}}},
        {"settlingDiagnostic", std::move(settlingDiagnostic)},
        {"coordinateSpace", "render-pixels"},
        {"motionVectorDiagnostic",
         {{"storedCoordinateSpace", "ndc"},
          {"reportedMagnitude", "length-of-stored-motion-vector"},
          {"jitterAndConfiguredOffsetRemovalApplied", false}}},
        {"temporalStatusDiagnostic",
         {{"source", "ReflectionResolvedRadiance.alpha"},
          {"values",
           {{"noHistory", 0.0},
            {"outsideHistory", 0.25},
            {"depthReject", 0.5},
            {"normalReject", 0.75},
            {"accepted", 1.0}}}}},
        {"renderSize", {{"width", context.renderWidth}, {"height", context.renderHeight}}},
        {"roi", {{"x", roi.x}, {"y", roi.y}, {"width", roi.width}, {"height", roi.height}}},
        {"referenceSurfaceSample",
         {{"scope", "roi-center-pixel"},
          {"valid", referenceSurface.valid},
          {"screen", {{"x", referenceSurface.screenX}, {"y", referenceSurface.screenY}}},
          {"depthNdc", referenceSurface.depthNdc},
          {"normal", {referenceSurface.normal.x, referenceSurface.normal.y, referenceSurface.normal.z}},
          {"viewDirection",
           {referenceSurface.viewDir.x, referenceSurface.viewDir.y, referenceSurface.viewDir.z}},
          {"ndotv", referenceNdotV},
          {"albedo",
           {referenceSurface.albedo.x, referenceSurface.albedo.y, referenceSurface.albedo.z}},
          {"metallic", referenceSurface.metallic},
          {"roughness", referenceSurface.roughness},
          {"f0", {referenceF0.x, referenceF0.y, referenceF0.z}}}},
        {"statistics",
         {{"evaluatedRadiance", statisticsToJson(evaluatedStatistics)},
          {"specularEstimate", statisticsToJson(specularEstimateStatistics)},
          {"resolvedSpecularEstimate", statisticsToJson(resolvedSpecularEstimateStatistics)},
          {"specularMoments", momentsSummary(allSpecularMoments)},
          {"resolvedRadiance", statisticsToJson(resolvedStatistics)},
          {"denoisedRadiance", statisticsToJson(denoisedStatistics)}}},
        {"currentEstimatorMeanBaseline",
         {{"name", "High-SPP Current-Estimator Mean Baseline"},
          {"physicalReference", false},
          {"sampleCount", m_reflectionHdrDiagnosticFrames.size()},
          {"meanLuminance", baselineComparison.baselineMeanLuminance},
          {"evaluatedRmse", baselineComparison.evaluatedRmse},
          {"resolvedRmse", baselineComparison.resolvedRmse},
          {"evaluatedRmseByFrame", baselineComparison.evaluatedRmseByFrame},
          {"resolvedRmseByFrame", baselineComparison.resolvedRmseByFrame}}},
        {"frames", std::move(frameValues)},
    };

    const std::filesystem::path outputPath =
        std::filesystem::absolute(m_commandLineOptions.reflectionHdrDiagnosticsPath);
    if (!outputPath.parent_path().empty())
    {
        std::filesystem::create_directories(outputPath.parent_path());
    }
    std::ofstream output(outputPath);
    if (!output)
    {
        throw std::runtime_error("Failed to open reflection HDR diagnostics report path.");
    }
    output << report.dump(2) << '\n';
}

void RtPbrSurveyApp::FailAutomatedCapture(const std::string& error)
{
    m_reflectionCapturePlanFailed = true;
    m_exitCode = 1;
    m_screenshotStatus = "Capture failed: " + error;
    if (m_logFile)
    {
        fprintf(m_logFile, "[ERROR] %s\n", m_screenshotStatus.c_str());
        fflush(m_logFile);
    }
    if (m_commandLineOptions.exitAfterCapture)
    {
        RequestCloseApplication();
    }
}

void RtPbrSurveyApp::OnDestroy()
{
    if (m_menuSceneLoad.valid())
    {
        m_menuSceneLoad.wait();
    }
    auto& crashLog = RtPbrSurvey::g_rrCrashLog;
    crashLog.Record("app.shutdown.begin");
    if (m_logFile)
    {
        FlushD3D12DebugMessages();
    }
    auto& trace = RtPbrSurvey::g_rrFenceTrace;
    bool traceWritten = false;
    if (trace.FinishedTimingOnly())
    {
        try
        {
            trace.Write();
            traceWritten = true;
            crashLog.Record("shutdown.trace.written");
        }
        catch (const std::exception&)
        {
            crashLog.Record("shutdown.trace.write_failed");
        }
    }
    m_sceneRenderer.Shutdown();
    if (!traceWritten)
    {
        trace.Write();
    }
    m_imguiSystem.Shutdown();
    m_imguiHeap.Reset();
    if (m_logFile)
    {
        FlushD3D12DebugMessages();
        fclose(m_logFile);
        m_logFile = nullptr;
    }
    m_d3d12InfoQueue.Reset();
    crashLog.Record("app.shutdown.end");
    crashLog.Close();
}

void RtPbrSurveyApp::FlushD3D12DebugMessages()
{
    if (!m_d3d12InfoQueue || !m_logFile)
    {
        return;
    }

    const UINT64 count = m_d3d12InfoQueue->GetNumStoredMessages();
    if (count == 0)
    {
        return;
    }

    for (UINT64 i = 0; i < count; ++i)
    {
        SIZE_T len = 0;
        m_d3d12InfoQueue->GetMessage(static_cast<UINT>(i), nullptr, &len);
        std::vector<BYTE> buf(len);
        D3D12_MESSAGE* msg = reinterpret_cast<D3D12_MESSAGE*>(buf.data());
        if (SUCCEEDED(m_d3d12InfoQueue->GetMessage(static_cast<UINT>(i), msg, &len)))
        {
            const char* severity = "INFO";
            switch (msg->Severity)
            {
                case D3D12_MESSAGE_SEVERITY_CORRUPTION: severity = "CORRUPTION"; break;
                case D3D12_MESSAGE_SEVERITY_ERROR:      severity = "ERROR";      break;
                case D3D12_MESSAGE_SEVERITY_WARNING:    severity = "WARNING";    break;
                case D3D12_MESSAGE_SEVERITY_INFO:       severity = "INFO";       break;
                case D3D12_MESSAGE_SEVERITY_MESSAGE:    severity = "MESSAGE";    break;
            }
            fprintf(m_logFile, "[%s] %s\n", severity, msg->pDescription);
        }
    }
    m_d3d12InfoQueue->ClearStoredMessages();
    fflush(m_logFile);
}

void RtPbrSurveyApp::LogFpsToFile(float cpuFrameTimeMs)
{
    if (!m_logFile || cpuFrameTimeMs <= 0.0f)
    {
        return;
    }
    const float fps = 1000.0f / cpuFrameTimeMs;
    fprintf(m_logFile, "[FPS] Frame %llu: %.1f FPS (%.2f ms)\n",
            static_cast<unsigned long long>(m_fpsLogFrameCounter), fps, cpuFrameTimeMs);
    // These timestamps belong to the latest completed GPU frame, not the CPU frame above.
    const RtPbrSurveyEngine::UiFrameContext context = m_sceneRenderer.GetUiFrameContext();
    const double wallSeconds = std::chrono::duration<double>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    fprintf(m_logFile, "[PT Progress] frame=%llu wall=%.9f sampleIndex=%u rrCompleted=%llu rrResets=%llu\n",
            static_cast<unsigned long long>(m_fpsLogFrameCounter), wallSeconds,
            context.pathTracingRuntimeState.frameSampleIndex,
            static_cast<unsigned long long>(context.pathTracingDiagnostics.rrCompletedCount),
            static_cast<unsigned long long>(context.pathTracingDiagnostics.rrResetCount));
    const auto& rr = context.pathTracingDiagnostics;
    if (rr.rrChainedPacket)
        fprintf(m_logFile, "[RR Packet] completed=%llu frameId=%llu inputPolls=0 outputPolls=%llu inputWaitMs=N/A admittedWaitMs=N/A evaluateCpuMs=%.6f outputWaitMs=N/A finalGpuWaitMs=%.6f totalMs=%.6f\n",
                static_cast<unsigned long long>(rr.rrCompletedCount),
                static_cast<unsigned long long>(rr.rrLatencyFrameId),
                static_cast<unsigned long long>(rr.rrOutputPolls),
                rr.rrEvaluateCpuMs, rr.rrOutputWaitMs, rr.rrPacketMs);
    else
        fprintf(m_logFile, "[RR Packet] completed=%llu frameId=%llu inputPolls=%llu outputPolls=%llu inputWaitMs=%.6f admittedWaitMs=%.6f evaluateCpuMs=%.6f outputWaitMs=%.6f totalMs=%.6f\n",
                static_cast<unsigned long long>(rr.rrCompletedCount),
                static_cast<unsigned long long>(rr.rrLatencyFrameId),
                static_cast<unsigned long long>(rr.rrInputPolls),
                static_cast<unsigned long long>(rr.rrOutputPolls),
                rr.rrInputWaitMs, rr.rrAdmittedWaitMs, rr.rrEvaluateCpuMs, rr.rrOutputWaitMs, rr.rrPacketMs);
    const auto& checkPoints = context.gpuCheckPoints;
    const auto graph = m_sceneRenderer.CaptureRenderGraphDocument();
    nlohmann::json scheduled = nlohmann::json::array();
    for (const auto& node : graph.nodes)
        if (node.kind == Engine::RenderGraphNodeKind::Pass)
            scheduled.push_back(node.name);
    nlohmann::json measured = nlohmann::json::array();
    for (const auto& point : checkPoints)
        if (point.passIndex >= 0)
            measured.push_back(point.name);
    nlohmann::json observation = {
        {"uiFrame", m_fpsLogFrameCounter},
        {"gpuPacket", checkPoints.empty() ? 0 : checkPoints.front().frameId},
        {"rrPhase", rr.rrLivePhase}, {"rrInput", rr.rrInputFrameId},
        {"rrPublished", rr.rrRetainedFrameId}, {"rrCompleted", rr.rrCompletedCount},
        {"rrRetainedAgeMs", rr.rrRetainedAgeMs},
        {"nativeEvaluateCalls", context.rayReconstructionDiagnostics.nativeEvaluateCallCount},
        {"scheduled", scheduled}, {"measured", measured}};
    const auto& acquisition = m_sceneRenderer.EngineForDebugTools();
    observation["frameAcquisition"] = {
        {"deferrals", acquisition.FrameAcquisitionDeferrals()},
        {"pendingPolls", acquisition.FrameAcquisitionPolls()},
        {"fallbackWaits", acquisition.FrameAcquisitionFallbackWaits()}};
    const auto& cpu = m_sceneRenderer.CpuFrameTiming();
    if (cpu.available)
    {
        observation["rendererCpuMs"] = cpu.totalMs;
        nlohmann::json phases = nlohmann::json::object();
        for (size_t i = 0; i < RtPbrSurvey::kRendererCpuPhaseCount; ++i)
        {
            phases[RtPbrSurvey::kRendererCpuPhaseNames[i]] = cpu.ms[i];
        }
        observation["rendererCpuPhaseMs"] = std::move(phases);
    }
#ifdef RTPBRSURVEY_WITH_RTFLUID
    if (m_loadedScene == m_fluidParticleTestScene && m_fluidParticleTest.Active())
    {
        Microsoft::WRL::ComPtr<IDXGIAdapter3> adapter;
        DXGI_QUERY_VIDEO_MEMORY_INFO local{};
        if (SUCCEEDED(m_graphicsDevice.DxgiFactory()->EnumAdapterByLuid(
                m_graphicsDevice.Device()->GetAdapterLuid(), IID_PPV_ARGS(&adapter))) &&
            SUCCEEDED(adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &local)))
        {
            const auto& settings = m_fluidParticleTest.Configuration();
            observation["fluidMemory"] = {
                {"particles", settings.particleCount}, {"cells", settings.cells},
                {"transfer", RtFluid::PicTransferName(settings.transfer)},
                {"flipRatio", settings.flipRatio}, {"flipHistoryBytes", settings.FlipHistoryBytes()},
                {"apicAffineBytes", settings.ApicAffineBytes()},
                {"localUsageBytes", local.CurrentUsage}, {"localBudgetBytes", local.Budget}};
        }
    }
#endif
    fprintf(m_logFile, "[RenderGraphFrame] %s\n", observation.dump().c_str());
    if (checkPoints.size() >= 2)
    {
        fprintf(m_logFile, "[GPU] Frame %llu: latest completed total %.6f ms\n",
                static_cast<unsigned long long>(m_fpsLogFrameCounter), checkPoints.back().timeStamp);
        for (size_t i = 1; i + 1 < checkPoints.size(); ++i)
        {
            fprintf(m_logFile, "[GPU Pass] %s: %.6f ms\n", checkPoints[i].name.c_str(),
                    checkPoints[i].timeStamp - checkPoints[i - 1].timeStamp);
        }
    }
    fflush(m_logFile);
}

void RtPbrSurveyApp::LogPathTracingCaptureDiagnostics(const RtPbrSurveyEngine::UiFrameContext& context)
{
    if (!m_logFile)
    {
        return;
    }

    const RtPbrSurveyEngine::PathTracingSettings& settings = m_sceneRenderer.GetPathTracingSettings();
    const DXGI_ADAPTER_DESC1& adapter = m_graphicsDevice.AdapterDescription();
    const double gpuTimeAverageMs = m_pathTracingGpuTimingSampleCount > 0 ?
        m_pathTracingGpuTimeSumMs / static_cast<double>(m_pathTracingGpuTimingSampleCount) :
        0.0;
    const double averagePrimarySamplesPerSecond = gpuTimeAverageMs > 0.0 ?
        static_cast<double>(context.pathTracingDiagnostics.primarySamplesPerFrame) * 1000.0 / gpuTimeAverageMs :
        0.0;
    nlohmann::json evaluationCase = nullptr;
    if (m_selectedEvaluationStateIndex >= 0 &&
        m_selectedEvaluationStateIndex < static_cast<int>(m_evaluationStates.States().size()))
    {
        const RtPbrSurvey::EvaluationState& state =
            m_evaluationStates.States()[static_cast<size_t>(m_selectedEvaluationStateIndex)];
        const RtPbrSurvey::EvaluationRun* activeRun = state.runs.empty() ? nullptr : &state.runs.back();
        nlohmann::json testItems = nlohmann::json::array();
        for (const RtPbrSurvey::EvaluationTestItem& item : state.testItems)
        {
            nlohmann::json value = nullptr;
            if (activeRun != nullptr)
            {
                const auto result = std::find_if(activeRun->results.begin(),
                                                 activeRun->results.end(),
                                                 [&item](const RtPbrSurvey::EvaluationTestResult& candidate)
                                                 { return candidate.testItemId == item.id; });
                if (result != activeRun->results.end())
                {
                    value = item.judgmentKind == RtPbrSurvey::EvaluationJudgmentKind::Boolean ?
                        nlohmann::json(result->booleanValue) :
                        nlohmann::json((std::clamp)(result->score, 1, 5));
                }
            }
            testItems.push_back({
                {"prompt", item.prompt},
                {"judgment",
                 item.judgmentKind == RtPbrSurvey::EvaluationJudgmentKind::Boolean ? "boolean" : "score1To5"},
                {"value", std::move(value)},
            });
        }
        evaluationCase = {
            {"name", state.name},
            {"comment", state.comment},
            {"roi",
             {{"enabled", state.roi.enabled},
              {"x", state.roi.x},
              {"y", state.roi.y},
              {"width", state.roi.width},
              {"height", state.roi.height}}},
            {"testItems", std::move(testItems)},
        };
    }

    const auto stageTime = [](const Engine::PathTracingStageTiming& timing) -> nlohmann::json
    { return timing.available ? nlohmann::json(timing.milliseconds) : nlohmann::json(nullptr); };
    const auto& stages = context.pathTracingDiagnostics.reconstructionTimings;
    const auto& completedPlan = context.pathTracingDiagnostics.completedReconstructionPlan;
    nlohmann::json stageTimes = nlohmann::json::object();
    for (const auto& stage : Engine::kPathTracingReconstructionStages)
    {
        stageTimes[stage.key] = stageTime(stages.*(stage.timing));
    }
    const auto& presentation = context.pathTracingDiagnostics.reconstructionPresentation;
    const nlohmann::json diagnostics = {
        {"schemaVersion", 1},
        {"scene", m_loadedScene != nullptr ? m_loadedScene->Name() : ""},
        {"reconstructionRequested",
         Engine::PathTracingReconstructionBackendName(
             Engine::EffectivePathTracingBackend(settings.reconstructionBackend, settings.nrdPreview))},
        {"reconstructionCompletedBackend", Engine::PathTracingReconstructionBackendName(completedPlan.backend)},
        {"reconstructionDiagnosticWork", completedPlan.diagnosticWork},
        {"reconstructionGpuMs", std::move(stageTimes)},
        {"reconstructionOutput", Engine::PathTracingReconstructionBackendName(presentation.output)},
        {"reconstructionStatus", Engine::PathTracingReconstructionStatusName(presentation.status)},
        {"ptRr",
         {{"phase", context.pathTracingDiagnostics.rrLivePhase},
          {"failure", context.pathTracingDiagnostics.rrLiveFailure},
          {"retainedFrameId", context.pathTracingDiagnostics.rrRetainedFrameId},
          {"inputFrameId", context.pathTracingDiagnostics.rrInputFrameId},
          {"completedCount", context.pathTracingDiagnostics.rrCompletedCount},
          {"continuousCount", context.pathTracingDiagnostics.rrContinuousCount},
          {"resetCount", context.pathTracingDiagnostics.rrResetCount},
          {"cancelledCount", context.pathTracingDiagnostics.rrCancelledCount},
          {"inputRejectedCount", context.pathTracingDiagnostics.rrInputRejectionCount},
          {"lastReset", context.pathTracingDiagnostics.rrLastReset},
          {"outputVerified", context.pathTracingDiagnostics.rrRetainedOutputVerified},
          {"chained", context.pathTracingDiagnostics.rrChainedPacket},
          {"historyDirty", context.pathTracingDiagnostics.rrHistoryDirty},
          {"finalFence", context.pathTracingDiagnostics.rrFinalFence},
          {"outputRejected", context.pathTracingDiagnostics.rrOutputRejected},
          {"sdkFailures", context.pathTracingDiagnostics.rrSdkFailures},
          {"retainedAgeMs", context.pathTracingDiagnostics.rrRetainedAgeMs},
          {"nativeEvaluateCallCount", context.rayReconstructionDiagnostics.nativeEvaluateCallCount}}},
        {"adapter",
         {{"name", WideToUtf8(adapter.Description)},
          {"vendorId", adapter.VendorId},
          {"deviceId", adapter.DeviceId},
          {"dedicatedVideoMemory", adapter.DedicatedVideoMemory}}},
        {"capturePath", std::filesystem::absolute(m_commandLineOptions.capturePath).string()},
        {"accumulatedSamples", context.pathTracingRuntimeState.accumulatedSampleCount},
        {"targetSamples", m_commandLineOptions.pathTracingSampleTarget},
        {"d3d12DebugLayerRequested", !m_commandLineOptions.disableD3D12DebugLayer},
        {"d3d12DebugLayerEnabledByApp", m_graphicsDevice.DebugLayerEnabledByApp()},
        {"randomSeed", settings.randomSeed},
        {"environmentSamplingMode", settings.environmentSamplingMode},
        {"environmentEnabled", settings.environmentEnabled},
        {"emissiveEnabled", settings.emissiveEnabled},
        {"emissiveSamplingMode", settings.emissiveSamplingMode},
        {"directLightingEnabled", settings.directLightingEnabled},
        {"emissiveTriangleCount", context.pathTracingDiagnostics.emissiveTriangleCount},
        {"emissiveTableStatus", context.pathTracingDiagnostics.emissiveTableStatus},
        {"samplesPerFrame", settings.samplesPerFrame},
        {"pixelCenterPrimary", settings.pixelCenterPrimary},
        {"denoiserDistanceDiagnostics", settings.denoiserDistanceDiagnostics},
        {"nrdPreviewRequested", settings.nrdPreview},
        {"nrdPresentation",
         Engine::NrdRelaxPresentationStatusText(context.pathTracingDiagnostics.nrdPresentationStatus)},
        {"nrdFailure", context.pathTracingDiagnostics.nrdFailureReason},
        {"nrdPreparedDispatches", context.pathTracingDiagnostics.nrdPreparedDispatches},
        {"nrdPlannedDispatches", context.pathTracingDiagnostics.nrdPlannedDispatches},
        {"nrdFailureCount", context.pathTracingDiagnostics.nrdFailureCount},
        {"maxBounces", settings.maxBounces},
        {"throughputThreshold", settings.throughputThreshold},
        {"russianRoulette", settings.russianRouletteEnabled},
        {"classifiedBinaryShadows", m_commandLineOptions.pathTracingClassifiedShadows},
        {"classifiedPathRays", m_commandLineOptions.pathTracingClassifiedPathRays},
        {"russianRouletteRtxgi", settings.russianRouletteRtxgi},
        {"russianRouletteLuminanceEarly", settings.russianRouletteLuminanceEarly},
        {"renderWidth", context.renderWidth},
        {"renderHeight", context.renderHeight},
        {"gpuTimingAvailable", context.pathTracingDiagnostics.gpuTimingAvailable},
        {"gpuTimeMs", context.pathTracingDiagnostics.gpuTimeMs},
        {"gpuTimingSampleCount", m_pathTracingGpuTimingSampleCount},
        {"gpuTimeAverageMs", gpuTimeAverageMs},
        {"gpuTimeMinMs", m_pathTracingGpuTimeMinMs},
        {"gpuTimeMaxMs", m_pathTracingGpuTimeMaxMs},
        {"primarySamplesPerFrame", context.pathTracingDiagnostics.primarySamplesPerFrame},
        {"maxPathSegmentsPerFrame", context.pathTracingDiagnostics.maxPathSegmentsPerFrame},
        {"maxRayQueriesPerFrame", context.pathTracingDiagnostics.maxRayQueriesPerFrame},
        {"primarySamplesPerSecond", context.pathTracingDiagnostics.primarySamplesPerSecond},
        {"averagePrimarySamplesPerSecond", averagePrimarySamplesPerSecond},
        {"evaluationCase", std::move(evaluationCase)},
    };
    fprintf(m_logFile, "[PathTracing] %s\n", diagnostics.dump().c_str());
    fflush(m_logFile);
}

void RtPbrSurveyApp::AccumulatePathTracingCaptureDiagnostics()
{
    if (m_commandLineOptions.pathTracingSampleTarget == 0 || m_automationScreenshotRequested)
    {
        return;
    }

    const RtPbrSurveyEngine::UiFrameContext context = m_sceneRenderer.GetUiFrameContext();
    if (!context.pathTracingDiagnostics.gpuTimingAvailable || context.pathTracingDiagnostics.gpuTimeMs <= 0.0f ||
        context.pathTracingRuntimeState.accumulatedSampleCount == 0 ||
        context.pathTracingRuntimeState.accumulatedSampleCount > m_commandLineOptions.pathTracingSampleTarget)
    {
        return;
    }

    const float gpuTimeMs = context.pathTracingDiagnostics.gpuTimeMs;
    m_pathTracingGpuTimeSumMs += gpuTimeMs;
    if (m_pathTracingGpuTimingSampleCount == 0)
    {
        m_pathTracingGpuTimeMinMs = gpuTimeMs;
        m_pathTracingGpuTimeMaxMs = gpuTimeMs;
    }
    else
    {
        m_pathTracingGpuTimeMinMs = (std::min)(m_pathTracingGpuTimeMinMs, gpuTimeMs);
        m_pathTracingGpuTimeMaxMs = (std::max)(m_pathTracingGpuTimeMaxMs, gpuTimeMs);
    }
    ++m_pathTracingGpuTimingSampleCount;
}

void RtPbrSurveyApp::CreateSampleScenes()
{
    m_sampleScenes.clear();

    constexpr const char* bistroPath = "Assets\\Models\\Bistro\\glTF\\Bistro.gltf";
    std::error_code bistroError;
    const bool bistroAvailable = std::filesystem::is_regular_file(
        std::filesystem::path(Platform::GetAssetFullPath(L"Models\\Bistro\\glTF\\Bistro.gltf")),
        bistroError);

    // RTXGI Bistro DefaultCamera pose, with glTF's Z axis reflected.
    // The RTXGI Pathtracer uses a 45-degree vertical FOV and a 0.1 near plane.
    static const Engine::CameraState bistroCamera = {
        .pos = {-12.63f, 1.71f, -21.66f},
        .gazePoint = {-12.63f, 1.71f, -20.66f},
        .fov = 45.0f,
    };

    const Engine::GltfAssetDesc gltfAssets[] = {
        {"DamagedHelmet", "Assets\\Models\\DamagedHelmet\\glTF\\DamagedHelmet.gltf", -10.0f, 0.5f},
        {"Avocado", "Assets\\Models\\Avocado\\glTF\\Avocado.gltf", -10.0f, 0.35f},
        {"BoomBox", "Assets\\Models\\BoomBox\\glTF\\BoomBox.gltf", -6.0f, 1.0f},
        {"Lantern", "Assets\\Models\\Lantern\\glTF\\Lantern.gltf", -10.0f, 0.5f},
        {"Sponza", "Assets\\Models\\Sponza\\glTF\\Sponza.gltf", -10.0f, 0.01f},
        {"FlightHelmet", nullptr, -10.0f, 0.5f},
        {"Suzanne", nullptr, -10.0f, 0.5f},
        {"BoxTextured", nullptr, -10.0f, 0.5f},
        {"CesiumMan", nullptr, -10.0f, 0.5f},
        {"Bistro", bistroAvailable ? bistroPath : nullptr, -10.0f, 1.0f, &bistroCamera},
    };
    const int gltfAssetCount = ARRAYSIZE(gltfAssets);

    m_gltfViewerCount = gltfAssetCount;
    for (int i = 0; i < m_gltfViewerCount; i++)
    {
        m_sampleScenes.push_back(std::make_unique<Engine::GltfObjectViewerScene>(gltfAssets[i]));
    }

    // Viewer-only night entry: not part of gltfAssets, so no night Grid Benchmark appears.
    const Engine::GltfAssetDesc bistroNightAsset = {
        "Bistro Night", bistroAvailable ? bistroPath : nullptr, -10.0f, 1.0f, &bistroCamera};
    m_sampleScenes.push_back(std::make_unique<Engine::GltfObjectViewerScene>(bistroNightAsset));
    ++m_gltfViewerCount;

    m_gltfSceneCount = gltfAssetCount;
    for (int i = 0; i < m_gltfSceneCount; i++)
    {
        auto scene = std::make_unique<Engine::GltfGridBenchmarkScene>(
            gltfAssets[i], Engine::GltfGridBenchmarkScene::kMaxInstanceCount);
        if (strcmp(gltfAssets[i].name, "DamagedHelmet") == 0)
        {
            scene->SetDisplayInstanceCount(121);
        }
        m_sampleScenes.push_back(std::move(scene));
    }

    m_sampleScenes.push_back(std::make_unique<Engine::MetallicRoughnessSphereScene>(
        Engine::MetallicRoughnessSphereScene::kMaxInstanceCount));
    m_sampleScenes.push_back(std::make_unique<Engine::ShadowTestGroundCubesScene>(
        Engine::ShadowTestGroundCubesScene::kMaxInstanceCount));
    m_sampleScenes.push_back(
        std::make_unique<Engine::AnimatedShadowGridScene>(Engine::AnimatedShadowGridScene::kMaxInstanceCount));
    m_sampleScenes.push_back(
        std::make_unique<Engine::ContactShadowTestScene>(Engine::ContactShadowTestScene::kMaxInstanceCount));
    m_sampleScenes.push_back(
        std::make_unique<Engine::OccluderWallTestScene>(Engine::OccluderWallTestScene::kMaxInstanceCount));

    m_sampleScenes.push_back(Engine::SceneFactory::CreateCornellBox());
    m_sampleScenes.push_back(Engine::SceneFactory::CreateHostPrimitiveMeshes());
    m_sampleScenes.push_back(Engine::SceneFactory::CreateHybridReflectionEstimatorTest());
    m_sampleScenes.push_back(Engine::SceneFactory::CreateHybridReflectionSpatialFilterTest());
    m_sampleScenes.push_back(std::make_unique<ParticleTestScene>());
    m_particleTestScene = m_sampleScenes.back().get();
#ifdef RTPBRSURVEY_WITH_RTFLUID
    RtFluid::PicSimulationSettings settings;
    if (m_commandLineOptions.fluidConfiguration)
    {
        const auto& values = *m_commandLineOptions.fluidConfiguration;
        settings.particleCount = static_cast<unsigned int>(values[0]);
        settings.cells = {static_cast<unsigned int>(values[1]), static_cast<unsigned int>(values[2]), static_cast<unsigned int>(values[3])};
        settings.cellSpacing = values[4];
        settings.gravity = {values[5], values[6], values[7]};
        settings.timeStep = values[8];
    }
    if (m_commandLineOptions.fluidDemoObstacle)
        settings.obstacle = App::FluidParticleTest::DemoObstacle(
            settings, static_cast<RtFluid::PicObstacleType>(m_commandLineOptions.fluidDemoObstacle));
    using Transfer = decltype(m_commandLineOptions)::FluidTransferMode;
    if (m_commandLineOptions.fluidTransfer == Transfer::Flip)
        settings.transfer = RtFluid::PicTransfer::Flip;
    else if (m_commandLineOptions.fluidTransfer == Transfer::Apic)
        settings.transfer = RtFluid::PicTransfer::Apic;
    settings.flipRatio = m_commandLineOptions.fluidFlipRatio.value_or(settings.flipRatio);
    if (const char* error = settings.ValidationError())
        throw std::invalid_argument(error);
    m_fluidParticleTest.SetConfiguration(settings);
    m_sampleScenes.push_back(std::make_unique<ParticleTestScene>(m_fluidParticleTest.Configuration()));
    m_fluidParticleTestScene = m_sampleScenes.back().get();
#endif
}

void RtPbrSurveyApp::LoadSceneCpuData(int sceneIndex, bool cpuDataLoaded)
{
    m_pathTracingBeforeRr.reset();
    assert(sceneIndex >= 0 && sceneIndex < static_cast<int>(m_sampleScenes.size()));

    m_loadedSceneIndex = sceneIndex;
    m_loadedScene = m_sampleScenes[static_cast<size_t>(m_loadedSceneIndex)].get();
    m_selectedSceneIndex = m_loadedSceneIndex;
    if (!cpuDataLoaded)
    {
        m_loadedScene->Load();
    }
    m_meshScale = m_loadedScene->DefaultMeshScale();
    m_displayInstanceCount = m_loadedScene->DisplayInstanceCount();
    m_selectedMaterialIndex = 0;
    m_dragRotation = {0.0f, 0.0f, 0.0f, 1.0f};
    m_sceneResourcesLoaded = false;
    m_debugCamera.SetCameraState(&m_loadedScene->GetScene().camera);
    m_debugCamera.SetWindowSize(GetWidth(), GetHeight());

    using CameraMode = RtPbrSurvey::DebugCameraController::Mode;
    CameraMode cameraMode = IsGltfViewerSceneIndex(m_loadedSceneIndex) ? CameraMode::Arcball : CameraMode::FreeLook;
    if (strstr(m_loadedScene->Name(), "Sponza") != nullptr)
    {
        cameraMode = CameraMode::FreeLook;
    }
    m_debugCamera.SetMode(cameraMode);
    if (cameraMode == CameraMode::Arcball)
    {
        m_debugCamera.InitObjectViewerFromCamera(m_loadedScene->GetScene().camera.gazePoint);
    }
    else
    {
        auto& camera = LoadedScene().GetScene().camera;
        XMFLOAT3 target{};
#ifdef RTPBRSURVEY_WITH_RTFLUID
        if (m_loadedScene == m_fluidParticleTestScene)
        {
            // Dam Break supplies a complete FreeLook camera pose.
            return;
        }
#endif
        const XMVECTOR camPos = XMLoadFloat3(&camera.pos);
        const XMVECTOR dir = XMVector3Normalize(XMLoadFloat3(&target) - camPos);
        XMFLOAT3 dirF;
        XMStoreFloat3(&dirF, dir);
        camera.rot.x = std::asin(std::clamp(dirF.y, -1.0f, 1.0f));
        camera.rot.y = std::atan2(dirF.x, dirF.z);
        camera.gazePoint = target;
    }
}

void RtPbrSurveyApp::LoadFileSceneCpuData(const std::filesystem::path& path)
{
    m_pathTracingBeforeRr.reset();
    const std::filesystem::path documentPath = std::filesystem::absolute(
        path.empty() ? std::filesystem::path(m_commandLineOptions.sceneFilePath) : path);
    auto scene = std::make_unique<Engine::SceneDocumentRuntimeScene>(documentPath);
    std::string error;
    if (!scene->LoadFromFile(&error))
    {
        throw std::runtime_error("Could not load scene '" + documentPath.generic_string() + "': " + error);
    }

    m_fileScene = std::move(scene);
    m_particleSettingsGeneration = 0;
    m_loadedScene = m_fileScene.get();
    m_loadedSceneIndex = -1;
    m_sceneResourcesLoaded = false;
    m_meshScale = 1.0f;
    m_displayInstanceCount = m_loadedScene->DisplayInstanceCount();
    m_selectedMaterialIndex = 0;
    m_dragRotation = {0.0f, 0.0f, 0.0f, 1.0f};

    Engine::CameraState& camera = m_loadedScene->GetScene().camera;
    const XMVECTOR direction = XMVector3Normalize(XMLoadFloat3(&camera.gazePoint) - XMLoadFloat3(&camera.pos));
    XMFLOAT3 directionFloat = {};
    XMStoreFloat3(&directionFloat, direction);
    camera.rot.x = -std::asin(std::clamp(directionFloat.y, -1.0f, 1.0f));
    camera.rot.y = std::atan2(directionFloat.x, directionFloat.z);
    camera.rot.z = 0.0f;
    m_debugCamera.SetCameraState(&camera);
    m_debugCamera.SetWindowSize(GetWidth(), GetHeight());
    m_debugCamera.SetMode(RtPbrSurvey::DebugCameraController::Mode::FreeLook);
}

void RtPbrSurveyApp::CreateNewSceneEditorDocument()
{
    static uint64_t nextSceneId = 1;
    const std::string name = m_sceneEditorNewName.empty() ? "New Test Scene" : m_sceneEditorNewName;
    const uint64_t timestamp = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count());
    RtPbrSurvey::SceneDocument document = RtPbrSurvey::CreateEmptySceneDocument(
        "scene-" + std::to_string(timestamp) + "-" + std::to_string(nextSceneId++), name);
    document.renderPresetPath = "RenderPresets/test-scene-default.json";
    m_sceneEditorSession.emplace(std::move(document), true);
    m_sceneEditorDocumentPath.clear();
    m_appMode = AppMode::SceneEditorEdit;
    std::string error;
    if (!RebuildSceneEditorPreview(&error, false))
    {
        m_sceneEditorStatus = "Could not create preview: " + error;
        return;
    }
    m_sceneEditorStatus = "New unsaved Scene Document created.";
}

void RtPbrSurveyApp::RequestNewSceneEditorDocument()
{
    if (RequestHostAction(RtPbrSurvey::PendingHostAction::SceneEditorNewDocument))
    {
        return;
    }
    ResolvePendingHostAction();
}

void RtPbrSurveyApp::RequestLoadSceneEditorDocument(const std::string& path)
{
    if (RequestHostAction(RtPbrSurvey::PendingHostAction::SceneEditorLoadDocument, path))
    {
        return;
    }

    ResolvePendingHostAction();
}

void RtPbrSurveyApp::RequestReturnToTopMenu()
{
    if (RequestHostAction(RtPbrSurvey::PendingHostAction::SceneEditorReturnToTopMenu))
    {
        return;
    }
    ResolvePendingHostAction();
}

bool RtPbrSurveyApp::SaveSceneEditorDocument(bool saveAs, std::string* error)
{
    if (!m_sceneEditorSession.has_value())
    {
        if (error != nullptr)
        {
            *error = "No Scene Document is selected.";
        }
        return false;
    }

    const bool createsNewScene = saveAs || m_sceneEditorDocumentPath.empty();
    const std::string targetPathText = createsNewScene ? m_sceneEditorSavePath : m_sceneEditorDocumentPath;
    if (targetPathText.empty())
    {
        if (error != nullptr)
        {
            *error = "Save path is empty.";
        }
        return false;
    }

    const std::filesystem::path targetPath = std::filesystem::absolute(targetPathText);
    std::error_code filesystemError;
    std::filesystem::create_directories(targetPath.parent_path(), filesystemError);
    if (filesystemError)
    {
        if (error != nullptr)
        {
            *error = "Could not create scene directory: " + targetPath.parent_path().generic_string();
        }
        return false;
    }

    RtPbrSurvey::SceneDocument document = m_sceneEditorSession->Document();
    if (saveAs && !m_sceneEditorDocumentPath.empty() &&
        !RtPbrSurvey::RebaseSceneDocumentPaths(document,
                                                std::filesystem::path(m_sceneEditorDocumentPath).parent_path(),
                                                targetPath.parent_path(),
                                                error))
    {
        return false;
    }
    if (createsNewScene)
    {
        static uint64_t nextSavedSceneId = 1;
        const uint64_t timestamp = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
        document.sceneId = "scene-" + std::to_string(timestamp) + "-" + std::to_string(nextSavedSceneId++);
        document.renderPresetPath = "render-preset.json";

        const std::filesystem::path presetPath = targetPath.parent_path() / document.renderPresetPath;
        if (!App::SaveRenderPresetFile(presetPath, m_sceneRenderer.CaptureSettings(), error))
        {
            return false;
        }
    }

    std::string saveError;
    if (!RtPbrSurvey::SaveSceneDocumentFile(targetPath.generic_string(), document, &saveError))
    {
        if (error != nullptr)
        {
            *error = createsNewScene ?
                         "Render preset was saved, but scene save failed: " + saveError :
                         saveError;
        }
        return false;
    }

    m_sceneEditorSession->CommitEdit();
    m_sceneEditorSession->Document() = std::move(document);
    m_sceneEditorSession->MarkSaved();
    if (createsNewScene)
    {
        m_sceneEditorPresetDirty = false;
    }
    m_sceneEditorDocumentPath = targetPath.generic_string();
    m_sceneEditorSavePath = m_sceneEditorDocumentPath;
    std::string previewError;
    if (!RebuildSceneEditorPreview(&previewError))
    {
        m_sceneEditorStatus = "Saved, but preview update failed: " + previewError;
    }
    else
    {
        m_sceneEditorStatus = "Saved: " + m_sceneEditorDocumentPath;
    }
    if (error != nullptr)
    {
        error->clear();
    }
    return true;
}

bool RtPbrSurveyApp::SaveSceneEditorRenderPreset(std::string* error)
{
    if (!m_sceneEditorSession.has_value() || m_sceneEditorDocumentPath.empty())
    {
        if (error != nullptr)
        {
            *error = "Save the Scene Document before saving its render preset.";
        }
        return false;
    }

    std::filesystem::path presetPath;
    if (!App::ResolveRenderPresetPath(m_sceneEditorDocumentPath,
                                      m_sceneEditorSession->Document().renderPresetPath,
                                      {},
                                      presetPath,
                                      error))
    {
        return false;
    }
    if (!App::SaveRenderPresetFile(presetPath, m_sceneRenderer.CaptureSettings(), error))
    {
        return false;
    }
    m_sceneEditorPresetDirty = false;
    if (error != nullptr)
    {
        error->clear();
    }
    return true;
}

bool RtPbrSurveyApp::ReloadSceneEditorRenderPreset(std::string* error)
{
    if (!m_sceneEditorSession.has_value() || m_sceneEditorDocumentPath.empty())
    {
        if (error != nullptr)
        {
            *error = "Save or load a Scene Document before reloading its render preset.";
        }
        return false;
    }

    std::filesystem::path presetPath;
    if (!App::ResolveRenderPresetPath(m_sceneEditorDocumentPath,
                                      m_sceneEditorSession->Document().renderPresetPath,
                                      {},
                                      presetPath,
                                      error))
    {
        return false;
    }
    App::LoadedRenderPreset preset;
    if (!App::LoadRenderPresetFile(presetPath, m_sceneRenderer.CaptureSettings(), preset, error))
    {
        return false;
    }
    m_sceneRenderer.ApplySettings(preset.settings);
    m_renderingPath = preset.settings.renderingPath;
    m_renderViewMode = preset.settings.renderViewMode;
    m_sceneEditorPresetDirty = false;
    if (error != nullptr)
    {
        error->clear();
    }
    return true;
}

bool RtPbrSurveyApp::AddSceneEditorGltfNode(const std::string& relativePath, std::string* error)
{
    if (!m_sceneEditorSession.has_value())
    {
        if (error != nullptr)
        {
            *error = "No Scene Document is selected.";
        }
        return false;
    }

    const std::filesystem::path assetPath(relativePath);
    if (assetPath.empty() || assetPath.is_absolute())
    {
        if (error != nullptr)
        {
            *error = "glTF asset path must be non-empty and relative.";
        }
        return false;
    }

    const std::filesystem::path documentPath = m_sceneEditorDocumentPath.empty() ?
                                                    std::filesystem::current_path() :
                                                    std::filesystem::path(m_sceneEditorDocumentPath);
    const std::filesystem::path sceneDirectory = m_sceneEditorDocumentPath.empty() ?
                                                        documentPath :
                                                        documentPath.parent_path();
    App::SceneEditorSession candidateSession(m_sceneEditorSession->Document(), m_sceneEditorSession->IsModified());
    std::string buildError;
    if (!candidateSession.AddGltfNode(relativePath, &buildError))
    {
        if (error != nullptr)
        {
            *error = buildError;
        }
        return false;
    }

    Engine::SceneDocumentRuntimeScene candidate(documentPath);
    if (!candidate.LoadFromDocument(candidateSession.Document(), sceneDirectory, &buildError))
    {
        if (error != nullptr)
        {
            *error = buildError;
        }
        return false;
    }

    if (!m_sceneEditorSession->AddGltfNode(relativePath, error))
    {
        return false;
    }
    return RebuildSceneEditorPreview(error);
}

void RtPbrSurveyApp::ResolveSceneEditorPendingAction(bool saveChanges, bool discardChanges)
{
    if (m_captureRequestGate.GetPendingAction() == RtPbrSurvey::PendingHostAction::None)
    {
        return;
    }
    if (!saveChanges && !discardChanges)
    {
        // Cancel releases the pending action so editing continues.
        m_captureRequestGate.ClearPendingAction();
        m_sceneEditorPendingLoadPath.clear();
        m_sceneEditorPendingDecisionApplied = false;
        return;
    }
    if (saveChanges)
    {
        std::string error;
        if (!SaveSceneEditorDocument(false, &error))
        {
            m_sceneEditorStatus = "Save failed: " + error;
            return;
        }
    }
    else if (discardChanges && m_sceneEditorSession.has_value())
    {
        m_sceneEditorSession->MarkSaved();
    }

    // Order: capture output, then the document decision, then the pending operation.
    m_sceneEditorPendingDecisionApplied = true;
    ResolvePendingHostAction();
}

bool RtPbrSurveyApp::LoadSceneEditorDocument(const std::string& path, std::string* error)
{
    if (path.empty())
    {
        if (error != nullptr)
        {
            *error = "Scene file path is empty.";
        }
        return false;
    }

    const std::filesystem::path documentPath = std::filesystem::absolute(path);
    Engine::SceneDocumentRuntimeScene candidate(documentPath);
    std::string loadError;
    if (!candidate.LoadFromFile(&loadError))
    {
        if (error != nullptr)
        {
            *error = loadError;
        }
        return false;
    }

    std::filesystem::path presetPath;
    if (!App::ResolveRenderPresetPath(documentPath, candidate.Document().renderPresetPath, {}, presetPath, &loadError))
    {
        if (error != nullptr)
        {
            *error = loadError;
        }
        return false;
    }
    App::LoadedRenderPreset preset;
    if (!App::LoadRenderPresetFile(presetPath, m_sceneRenderer.CaptureSettings(), preset, &loadError))
    {
        if (error != nullptr)
        {
            *error = loadError;
        }
        return false;
    }

    m_sceneEditorSession.emplace(candidate.Document());
    m_sceneEditorDocumentPath = documentPath.generic_string();
    m_sceneEditorSavePath = m_sceneEditorDocumentPath;
    m_appMode = AppMode::SceneEditorEdit;
    if (!RebuildSceneEditorPreview(&loadError, false))
    {
        if (error != nullptr)
        {
            *error = loadError;
        }
        return false;
    }
    m_sceneRenderer.ApplySettings(preset.settings);
    m_renderingPath = preset.settings.renderingPath;
    m_renderViewMode = preset.settings.renderViewMode;
    m_sceneEditorPresetDirty = false;
    m_sceneEditorStatus = "Loaded and validated: " + m_sceneEditorDocumentPath;
    if (error != nullptr)
    {
        error->clear();
    }
    return true;
}

bool RtPbrSurveyApp::RebuildSceneEditorPreview(std::string* error, bool preserveCamera)
{
    if (IsCaptureWorkPending())
    {
        // Keep the request instead of dropping it. ExecutePendingSceneEditorRebuild runs it from
        // the latest Document once capture output is processed.
        m_sceneEditorPreviewRebuildPending = true;
        if (error != nullptr)
        {
            *error = "Preview rebuild is pending until capture output completes.";
        }
        return false;
    }

    if (!m_sceneEditorSession.has_value())
    {
        if (error != nullptr)
        {
            *error = "No Scene Document is selected.";
        }
        return false;
    }

    const std::filesystem::path documentPath = m_sceneEditorDocumentPath.empty() ?
                                                    std::filesystem::current_path() :
                                                    std::filesystem::path(m_sceneEditorDocumentPath);
    const std::filesystem::path sceneDirectory = m_sceneEditorDocumentPath.empty() ?
                                                        documentPath :
                                                        documentPath.parent_path();
    auto candidate = std::make_unique<Engine::SceneDocumentRuntimeScene>(documentPath);
    std::string buildError;
    if (!candidate->LoadFromDocument(m_sceneEditorSession->Document(), sceneDirectory, &buildError))
    {
        if (error != nullptr)
        {
            *error = buildError;
        }
        return false;
    }

    const bool retainCamera = preserveCamera && m_sceneEditorPreviewScene != nullptr &&
        m_loadedScene == m_sceneEditorPreviewScene.get();
    if (retainCamera)
    {
        candidate->GetScene().camera = m_loadedScene->GetScene().camera;
    }
    m_sceneRenderer.ReloadSceneResources(candidate->GetScene());
    m_sceneEditorPreviewScene = std::move(candidate);
    m_particleSettingsGeneration = 0;
    m_loadedScene = m_sceneEditorPreviewScene.get();
    m_loadedSceneIndex = -1;
    m_sceneResourcesLoaded = true;
    m_displayInstanceCount = m_loadedScene->DisplayInstanceCount();
    m_sceneRenderer.SetDisplayInstanceCount(m_displayInstanceCount);
    m_sceneRenderer.ResetHybridReflectionHistoryForDiagnostics();
    ApplySceneEditorEnvironmentSettings();

    Engine::CameraState& camera = m_loadedScene->GetScene().camera;
    camera.rot = Engine::GetCameraRotationRadians(camera);
    m_debugCamera.SetCameraState(&camera);
    m_debugCamera.SetWindowSize(GetWidth(), GetHeight());
    m_debugCamera.SetMode(RtPbrSurvey::DebugCameraController::Mode::FreeLook);
    UpdateSceneEditorSelectionOverlay();
    if (error != nullptr)
    {
        error->clear();
    }
    return true;
}

void RtPbrSurveyApp::UpdateSceneEditorSelectionOverlay()
{
    ClearSceneEditorSelectionOverlay();
    if (!m_sceneEditorSession.has_value())
    {
        return;
    }

    const RtPbrSurvey::SceneDocument& document = m_sceneEditorSession->Document();
    RtPbrSurvey::SceneGraphEvaluation graph;
    if (!RtPbrSurvey::EvaluateSceneGraph(document, graph, nullptr))
    {
        return;
    }

    constexpr float axisLength = 0.45f;
    const std::array<DirectX::XMFLOAT3, 3> axisDirections = {
        DirectX::XMFLOAT3{axisLength, 0.0f, 0.0f},
        DirectX::XMFLOAT3{0.0f, axisLength, 0.0f},
        DirectX::XMFLOAT3{0.0f, 0.0f, axisLength},
    };
    const std::array<DirectX::XMFLOAT4, 3> axisColors = {
        DirectX::XMFLOAT4{1.0f, 0.2f, 0.2f, 1.0f},
        DirectX::XMFLOAT4{0.2f, 1.0f, 0.2f, 1.0f},
        DirectX::XMFLOAT4{0.2f, 0.5f, 1.0f, 1.0f},
    };
    for (const std::string& nodeId : m_sceneEditorSession->SelectedNodeIds())
    {
        const DirectX::XMFLOAT4X4* world = graph.FindWorld(nodeId, document);
        if (world == nullptr)
        {
            continue;
        }
        const DirectX::XMFLOAT3 origin = {world->_41, world->_42, world->_43};
        for (size_t axis = 0; axis < axisDirections.size(); ++axis)
        {
            const DirectX::XMFLOAT3& direction = axisDirections[axis];
            RtPbrSurvey::DebugLineDesc line = {};
            line.start = origin;
            line.end = {origin.x + direction.x, origin.y + direction.y, origin.z + direction.z};
            line.color = axisColors[axis];
            line.depthMode = RtPbrSurvey::DebugLineDepthMode::Overlay;
            const RtPbrSurvey::DebugLineHandle handle = m_sceneRenderer.AddDebugLine(line);
            if (handle != RtPbrSurvey::kInvalidDebugLineHandle)
            {
                m_sceneEditorSelectionLineHandles.push_back(handle);
            }
        }
    }
}

void RtPbrSurveyApp::ClearSceneEditorSelectionOverlay()
{
    for (const RtPbrSurvey::DebugLineHandle handle : m_sceneEditorSelectionLineHandles)
    {
        m_sceneRenderer.RemoveDebugLine(handle);
    }
    m_sceneEditorSelectionLineHandles.clear();
}

void RtPbrSurveyApp::ApplySceneEditorEnvironmentSettings()
{
    if (!m_sceneEditorSession.has_value())
    {
        return;
    }

    const RtPbrSurvey::SceneEnvironment& environment = m_sceneEditorSession->Document().environment;
    m_environmentSettings.source = Engine::EnvironmentSource::ProceduralStudio;
    m_environmentSettings.skyColor = {environment.skyColor.x, environment.skyColor.y, environment.skyColor.z};
    m_environmentSettings.groundColor = {environment.groundColor.x, environment.groundColor.y, environment.groundColor.z};
    m_environmentSettings.lightColor = {environment.lightColor.x, environment.lightColor.y, environment.lightColor.z};
    m_environmentSettings.lightDirection = {
        environment.lightDirection.x,
        environment.lightDirection.y,
        environment.lightDirection.z,
    };
    m_environmentSettings.backgroundIntensity = environment.backgroundIntensity;
    m_environmentSettings.lightIntensity = environment.lightIntensity;
    m_environmentSettings.lightSize = environment.lightSize;
    m_environmentSettings.fillIntensity = environment.fillIntensity;
    m_environmentSettings.colorPanelIntensity = environment.colorPanelIntensity;
    m_environmentSettings.horizonSharpness = environment.horizonSharpness;
    m_environmentAutoUpdate = true;
    m_iblEnabled = environment.iblEnabled;
    m_sceneRenderer.ReloadEnvironmentResources(m_environmentSettings);
}

void RtPbrSurveyApp::ReturnToTopMenu()
{
    ClearParticleTestLines();
    ClearParticleTestBillboards();
    ClearSceneEditorSelectionOverlay();
    m_sceneEditorObjectPickPending = false;
    m_appMode = AppMode::TopMenu;
    m_sceneEditorStatus.clear();
}

void RtPbrSurveyApp::ApplyFileSceneSettings(bool useCommandLineOverrides)
{
    assert(m_fileScene != nullptr);
    const RtPbrSurvey::SceneDocument& document = m_fileScene->Document();
    std::string error;
    std::filesystem::path presetPath;
    if (!App::ResolveRenderPresetPath(m_fileScene->DocumentPath(),
                                      document.renderPresetPath,
                                      useCommandLineOverrides ? m_commandLineOptions.renderPresetPath : std::filesystem::path{},
                                      presetPath,
                                      &error))
    {
        throw std::runtime_error(error);
    }
    App::LoadedRenderPreset preset;
    if (!App::LoadRenderPresetFile(presetPath, m_sceneRenderer.CaptureSettings(), preset, &error))
    {
        throw std::runtime_error("Could not load Scene renderPreset '" + presetPath.generic_string() + "': " + error);
    }

    const RtPbrSurvey::SceneEnvironment& environment = document.environment;
    m_environmentSettings.source = Engine::EnvironmentSource::ProceduralStudio;
    m_environmentSettings.skyColor = {environment.skyColor.x, environment.skyColor.y, environment.skyColor.z};
    m_environmentSettings.groundColor = {environment.groundColor.x, environment.groundColor.y, environment.groundColor.z};
    m_environmentSettings.lightColor = {environment.lightColor.x, environment.lightColor.y, environment.lightColor.z};
    m_environmentSettings.lightDirection = {
        environment.lightDirection.x,
        environment.lightDirection.y,
        environment.lightDirection.z,
    };
    m_environmentSettings.backgroundIntensity = environment.backgroundIntensity;
    m_environmentSettings.lightIntensity = environment.lightIntensity;
    m_environmentSettings.lightSize = environment.lightSize;
    m_environmentSettings.fillIntensity = environment.fillIntensity;
    m_environmentSettings.colorPanelIntensity = environment.colorPanelIntensity;
    m_environmentSettings.horizonSharpness = environment.horizonSharpness;
    m_environmentAutoUpdate = true;
    m_iblEnabled = environment.iblEnabled;

    m_lightingParams = preset.settings.lighting;
    m_toneMapParams = preset.settings.toneMap;
    m_renderingPath = preset.settings.renderingPath;
    m_renderViewMode = preset.settings.renderViewMode;
    m_lightingPassDebugGradient = preset.settings.lightingPassDebugGradient;
    m_backBufferClearColor = preset.settings.backBufferClearColor;
    m_sceneRenderer.ReloadEnvironmentResources(m_environmentSettings);
    m_sceneRenderer.ApplySettings(preset.settings);
    const RtPbrSurveyEngine::UiFrameContext context = m_sceneRenderer.GetUiFrameContext();
    if (m_logFile != nullptr)
    {
        fprintf(m_logFile,
                "[SceneFile] renderPreset=%s requestedPath=%d effectivePath=%d requestedView=%d effectiveView=%d "
                "temporalUpscaler=%s reason=%s rayReconstruction=%s reason=%s\n",
                preset.path.generic_string().c_str(),
                static_cast<int>(preset.settings.renderingPath),
                static_cast<int>(m_sceneRenderer.GetRenderingPath()),
                static_cast<int>(preset.settings.renderViewMode),
                static_cast<int>(m_sceneRenderer.GetRenderViewMode()),
                context.temporalUpscalerAvailable ? "available" : "unavailable",
                context.temporalUpscalerStatusText != nullptr ? context.temporalUpscalerStatusText : "unknown",
                context.rayReconstructionAvailable ? "available" : "unavailable",
                context.rayReconstructionStatusText != nullptr ? context.rayReconstructionStatusText : "unknown");
        fflush(m_logFile);
    }
}

void RtPbrSurveyApp::OpenCommandLineDebugTexturePreview()
{
    if (m_commandLineOptions.capturePath.extension() == L".ptbuf" &&
        m_commandLineOptions.debugPreviewResourceName == "ReflectionRayEmission")
    {
        return;
    }
    if (!m_commandLineOptions.debugPreviewResourceName.empty())
    {
        const Engine::DebugResourceInspection inspection =
            m_sceneRenderer.GetDebugResourceViewRegistry().Inspect(m_commandLineOptions.debugPreviewResourceName);
        if (!inspection.IsInspectable())
        {
            throw std::runtime_error("Debug Preview resource is unavailable: " +
                                     m_commandLineOptions.debugPreviewResourceName);
        }
        const Engine::DebugResourceViewDescriptor& descriptor = *inspection.descriptor;
        RtPbrSurvey::DebugTextureInspector* inspector =
            m_debugTextureInspectors.OpenPreview(descriptor.resourceName,
                                                 descriptor.resourceName,
                                                 static_cast<RtPbrSurvey::DebugTextureSemantic>(
                                                     static_cast<UINT>(descriptor.semantic)));
        if (inspector == nullptr)
        {
            throw std::runtime_error("Debug Preview slot is unavailable.");
        }
        inspector->sourceViewKind = descriptor.viewKind;
        inspector->bufferImageLayout = descriptor.imageLayout;
    }
}

void RtPbrSurveyApp::OpenFileScene(const std::filesystem::path& savedScenePath)
{
    const bool useCommandLineOverrides = savedScenePath.empty();
    m_evaluationRoi = {};
    LoadFileSceneCpuData(savedScenePath);
    m_sceneRenderer.ReloadSceneResources(LoadedScene().GetScene());
    m_sceneResourcesLoaded = true;
    ApplyFileSceneSettings(useCommandLineOverrides);
    m_sceneRenderer.SetDisplayInstanceCount(LoadedScene().DisplayInstanceCount());
    if (useCommandLineOverrides)
    {
        ApplyRayReconstructionCommandLineOverrides();
        ApplyDlssSrCommandLineOptions();
        ApplyPathTracingCommandLineOptions();
        m_sceneRenderer.SetDebugTexturePreviewEnabled(m_commandLineOptions.enableDebugTexturePreview);
        OpenCommandLineDebugTexturePreview();
    }
    if (useCommandLineOverrides &&
        ((!m_commandLineOptions.capturePath.empty() && m_commandLineOptions.reflectionOrbitFrames > 0) ||
         !m_commandLineOptions.pathTracingCapturePlanPath.empty()))
    {
        m_debugCamera.SetMode(RtPbrSurvey::DebugCameraController::Mode::Arcball);
        m_debugCamera.InitObjectViewerFromCamera();
        m_automationOrbitStartYaw = m_debugCamera.ObjectViewerYaw();
        m_automationOrbitDistance = m_debugCamera.ObjectViewerDistance();
    }
    m_appMode = AppMode::Running;
    m_framePaused = false;
    m_forwardStepRequested = false;
    m_debugUiVisible = true;
}

void RtPbrSurveyApp::OpenSelectedScene()
{
    if (RequestHostAction(RtPbrSurvey::PendingHostAction::OpenSelectedScene))
    {
        m_captureSessionUiState.message = PendingHostActionMessage();
        return;
    }
    ResolvePendingHostAction();
}

void RtPbrSurveyApp::BeginMenuSceneLoad()
{
    if (m_menuSceneLoad.valid())
    {
        return;
    }
    if ((m_sceneResourcesLoaded && m_selectedSceneIndex == m_loadedSceneIndex) ||
        IsAutomatedCaptureBlocking() || IsCaptureWorkPending() ||
        m_captureRequestGate.GetPendingAction() != RtPbrSurvey::PendingHostAction::None)
    {
        OpenSelectedScene();
        return;
    }

    m_menuSceneLoadIndex = m_selectedSceneIndex;
    m_menuSceneLoadProgress = 0;
    m_menuSceneLoadCancelled = false;
    Engine::SampleScene* scene = m_sampleScenes[static_cast<size_t>(m_menuSceneLoadIndex)].get();
    m_menuSceneLoadError.clear();
    try
    {
        m_menuSceneLoad = std::async(std::launch::async, [this, scene]()
        {
            scene->LoadWithProgress([this](int progress)
            {
                if (m_menuSceneLoadCancelled.load(std::memory_order_relaxed))
                {
                    throw std::runtime_error("Scene load cancelled.");
                }
                m_menuSceneLoadProgress.store(progress, std::memory_order_relaxed);
            });
        });
    }
    catch (const std::exception& error)
    {
        m_menuSceneLoadError = error.what();
    }
}

void RtPbrSurveyApp::PollMenuSceneLoad()
{
    if (!m_menuSceneLoad.valid() || m_menuSceneLoad.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
    {
        return;
    }

    const bool actionPending =
        m_captureRequestGate.GetPendingAction() != RtPbrSurvey::PendingHostAction::None;
    const bool discardResult = actionPending || m_menuSceneLoadCancelled;
    if (!discardResult && m_menuSceneLoadProgress < 90)
    {
        // Present the renderer preparation stage before starting the synchronous GPU work.
        m_menuSceneLoadProgress = 90;
        return;
    }
    try
    {
        m_menuSceneLoad.get();
    }
    catch (const std::exception& error)
    {
        if (!discardResult)
        {
            m_menuSceneLoadError = error.what();
        }
        return;
    }

    if (!discardResult)
    {
        m_selectedSceneIndex = m_menuSceneLoadIndex;
        ExecuteOpenSelectedScene(true);
        m_menuSceneLoadProgress = 100;
    }
}

void RtPbrSurveyApp::DrawMenuSceneLoadDialog()
{
    constexpr const char* title = "Load Scene##MenuSceneLoad";
    if ((m_menuSceneLoad.valid() || !m_menuSceneLoadError.empty()) && !ImGui::IsPopupOpen(title))
    {
        ImGui::OpenPopup(title);
    }
    if (ImGui::IsPopupOpen(title))
    {
        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    }
    if (ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        if (m_menuSceneLoad.valid())
        {
            const Engine::SampleScene& scene = *m_sampleScenes[static_cast<size_t>(m_menuSceneLoadIndex)];
            const bool closing =
                m_captureRequestGate.GetPendingAction() == RtPbrSurvey::PendingHostAction::CloseApplication;
            if (closing)
            {
                ImGui::TextUnformatted("Waiting for the scene loader before closing...");
            }
            else if (m_menuSceneLoadCancelled)
            {
                ImGui::TextUnformatted("Cancelling after the current load step...");
            }
            else if (m_menuSceneLoadProgress == 90)
            {
                ImGui::Text("Preparing renderer for %s...", scene.Name());
            }
            else
            {
                ImGui::Text("Loading %s...", scene.Name());
            }
            ImGui::ProgressBar(m_menuSceneLoadProgress / 100.0f, ImVec2(240.0f, 0.0f));
            ImGui::BeginDisabled(closing || m_menuSceneLoadCancelled);
            if (ImGui::Button("Cancel"))
            {
                m_menuSceneLoadCancelled = true;
            }
            ImGui::EndDisabled();
        }
        else if (m_menuSceneLoadProgress == 100)
        {
            ImGui::TextUnformatted("Scene loaded.");
            ImGui::ProgressBar(1.0f, ImVec2(240.0f, 0.0f));
            m_menuSceneLoadProgress = 0;
        }
        else if (!m_menuSceneLoadError.empty())
        {
            ImGui::TextWrapped("Load failed: %s", m_menuSceneLoadError.c_str());
            if (ImGui::Button("Close"))
            {
                m_menuSceneLoadError.clear();
                ImGui::CloseCurrentPopup();
            }
        }
        else
        {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void RtPbrSurveyApp::ExecuteOpenSelectedScene(bool cpuDataLoaded)
{
    m_evaluationRoi = {};
    if (m_selectedSceneIndex != m_loadedSceneIndex || !m_sceneResourcesLoaded)
    {
        LoadSceneCpuData(m_selectedSceneIndex, cpuDataLoaded);
    }

    if (!m_sceneResourcesLoaded)
    {
        m_sceneRenderer.ReloadSceneResources(LoadedScene().GetScene());
        m_sceneResourcesLoaded = true;
    }

    // Apply saved config for the incoming scene
    m_sceneConfig.LoadAndApplyForScene(
        m_selectedSceneIndex, *this, m_sceneRenderer.EngineForDebugTools(), LoadedScene());
#ifdef RTPBRSURVEY_WITH_RTFLUID
    if (&LoadedScene() == m_fluidParticleTestScene && m_commandLineOptions.autoSelectParticleTest &&
        !m_commandLineOptions.capturePath.empty())
    {
        LoadedScene().Reset();
        auto& camera = LoadedScene().GetScene().camera;
        const XMVECTOR direction = XMVector3Normalize(XMLoadFloat3(&camera.gazePoint) -
                                                      XMLoadFloat3(&camera.pos));
        XMFLOAT3 forward{};
        XMStoreFloat3(&forward, direction);
        camera.rot = {std::asin(std::clamp(forward.y, -1.0f, 1.0f)),
                      std::atan2(forward.x, forward.z), 0.0f};
        m_debugCamera.SetMode(RtPbrSurvey::DebugCameraController::Mode::FreeLook);
    }
#endif

    bool particleTest = &LoadedScene() == m_particleTestScene;
#ifdef RTPBRSURVEY_WITH_RTFLUID
    particleTest = particleTest || &LoadedScene() == m_fluidParticleTestScene;
#endif
    if (particleTest)
    {
        m_renderingPath = RtPbrSurveyEngine::RenderingPath::Deferred;
        m_renderViewMode = RtPbrSurveyEngine::RenderViewMode::LightPass;
        m_iblEnabled = false;
        m_lightingParams.skyboxEnabled = false;

        RtPbrSurveyEngine::LightingParams lightingParams = m_lightingParams;
        lightingParams.iblIntensity = 0.0f;
        m_sceneRenderer.SetLightingParams(lightingParams);
        m_sceneRenderer.SetRenderingPath(m_renderingPath);
        m_sceneRenderer.SetRenderViewMode(m_renderViewMode);
    }

    m_displayInstanceCount = LoadedScene().DisplayInstanceCount();
    m_sceneRenderer.SetDisplayInstanceCount(m_displayInstanceCount);
    ApplyRayReconstructionCommandLineOverrides();
    ApplyDlssSrCommandLineOptions();
    ApplyPathTracingCommandLineOptions();
    m_sceneRenderer.SetDebugTexturePreviewEnabled(m_commandLineOptions.enableDebugTexturePreview);
    OpenCommandLineDebugTexturePreview();
    m_appMode = AppMode::Running;
    m_framePaused = false;
    m_forwardStepRequested = false;
    m_debugUiVisible = true;
}

void RtPbrSurveyApp::ApplyEvaluationRoi(RtPbrSurvey::EvaluationRoi roi)
{
    roi.Sanitize();
    m_evaluationRoi = roi;
    auto& capture = m_captureSessionUiState;
    RtPbrSurvey::CaptureSessionUi::CancelRegionSelection(capture);
    const auto frame = m_sceneRenderer.GetUiFrameContext();
    capture.useRegion = roi.enabled && roi.width > 0 && roi.height > 0 &&
                        frame.outputWidth > 0 && frame.outputHeight > 0;
    if (!capture.useRegion)
    {
        return;
    }
    const int width = static_cast<int>(frame.outputWidth);
    const int height = static_cast<int>(frame.outputHeight);
    capture.regionX = std::clamp(static_cast<int>(std::lround(roi.x * width)), 0, width - 1);
    capture.regionY = std::clamp(static_cast<int>(std::lround(roi.y * height)), 0, height - 1);
    const int right = std::clamp(static_cast<int>(std::lround((roi.x + roi.width) * width)),
                                 capture.regionX + 1, width);
    const int bottom = std::clamp(static_cast<int>(std::lround((roi.y + roi.height) * height)),
                                  capture.regionY + 1, height);
    capture.regionWidth = right - capture.regionX;
    capture.regionHeight = bottom - capture.regionY;
}

bool RtPbrSurveyApp::CaptureEvaluationState(RtPbrSurvey::EvaluationState& state, std::string* error)
{
    if (m_loadedScene == nullptr)
    {
        if (error != nullptr)
        {
            *error = "No scene is loaded.";
        }
        return false;
    }

    try
    {
        if (m_sceneEditorPreviewScene != nullptr && m_loadedScene == m_sceneEditorPreviewScene.get() &&
            m_sceneEditorSession.has_value() && !m_sceneEditorDocumentPath.empty())
        {
            state.sceneIndex = -1;
            state.sceneName = m_sceneEditorSession->Document().name;
            state.sceneReference.id = m_sceneEditorSession->Document().sceneId;
            state.sceneReference.path = m_sceneEditorDocumentPath;
        }
        else if (m_fileScene != nullptr && m_loadedScene == m_fileScene.get() &&
                 !m_fileScene->DocumentPath().empty())
        {
            const RtPbrSurvey::SceneDocument& document = m_fileScene->Document();
            state.sceneIndex = -1;
            state.sceneName = document.name;
            state.sceneReference.id = document.sceneId;
            state.sceneReference.path = m_fileScene->DocumentPath().generic_string();
        }
        else if (m_loadedSceneIndex >= 0)
        {
            state.sceneIndex = m_loadedSceneIndex;
            state.sceneName = LoadedScene().Name();
            state.sceneReference.id = dynamic_cast<const Engine::GltfGridBenchmarkScene*>(&LoadedScene()) != nullptr ?
                                          "sample:Grid/" + state.sceneName : "sample:" + state.sceneName;
            state.sceneReference.path.clear();
        }
        else
        {
            if (error != nullptr)
            {
                *error = "The loaded scene cannot be saved as an evaluation case.";
            }
            return false;
        }
        state.sceneConfig = nlohmann::json::parse(m_sceneConfig.CaptureCurrentSceneJson(
            *this, m_sceneRenderer.EngineForDebugTools(), LoadedScene()));
        state.roi = {};
        const auto& capture = m_captureSessionUiState;
        if (capture.useRegion)
        {
            const auto frame = m_sceneRenderer.GetUiFrameContext();
            const int width = static_cast<int>(frame.outputWidth);
            const int height = static_cast<int>(frame.outputHeight);
            if (capture.regionX < 0 || capture.regionY < 0 || capture.regionX >= width || capture.regionY >= height ||
                capture.regionWidth <= 0 || capture.regionHeight <= 0 ||
                capture.regionWidth > width - capture.regionX || capture.regionHeight > height - capture.regionY)
            {
                throw std::runtime_error("Capture Session ROI must be inside the output buffer.");
            }
            state.roi = {true, static_cast<float>(capture.regionX) / width,
                         static_cast<float>(capture.regionY) / height,
                         static_cast<float>(capture.regionWidth) / width,
                         static_cast<float>(capture.regionHeight) / height};
        }
        state.roi.Sanitize();
        if (error != nullptr)
        {
            error->clear();
        }
        return true;
    }
    catch (const std::exception& exception)
    {
        if (error != nullptr)
        {
            *error = exception.what();
        }
        return false;
    }
}

bool RtPbrSurveyApp::RestoreEvaluationState(const RtPbrSurvey::EvaluationState& state, std::string* error)
{
    if (!m_sceneConfig.ValidateCurrentSceneJson(state.sceneConfig.dump(), error))
    {
        return false;
    }

    if (!state.sceneReference.path.empty())
    {
        const std::filesystem::path documentPath = std::filesystem::absolute(state.sceneReference.path);
        Engine::SceneDocumentRuntimeScene candidate(documentPath);
        std::string loadError;
        if (!candidate.LoadFromFile(&loadError))
        {
            if (error != nullptr)
            {
                *error = "Could not load evaluation Scene Document: " + loadError;
            }
            return false;
        }
        if (!state.sceneReference.id.empty() && candidate.Document().sceneId != state.sceneReference.id)
        {
            if (error != nullptr)
            {
                *error = "Evaluation Scene Document ID does not match the saved case.";
            }
            return false;
        }
        if (!LoadSceneEditorDocument(documentPath.generic_string(), &loadError))
        {
            if (error != nullptr)
            {
                *error = "Could not restore evaluation Scene Document: " + loadError;
            }
            return false;
        }
        if (!m_sceneConfig.ApplyCurrentSceneJson(
                state.sceneConfig.dump(), *this, m_sceneRenderer.EngineForDebugTools(), error))
        {
            return false;
        }

        ApplyEvaluationRoi(state.roi);
        m_appMode = AppMode::Running;
        m_framePaused = false;
        m_forwardStepRequested = false;
        m_debugUiVisible = true;
        if (error != nullptr)
        {
            error->clear();
        }
        return true;
    }

    std::vector<RtPbrSurvey::EvaluationSampleScene> sampleScenes;
    sampleScenes.reserve(m_sampleScenes.size());
    for (const auto& scene : m_sampleScenes)
    {
        const std::string prefix = dynamic_cast<const Engine::GltfGridBenchmarkScene*>(scene.get()) != nullptr ?
                                       "sample:Grid/" : "sample:";
        sampleScenes.push_back({prefix + scene->Name(), scene->Name()});
    }
    const int sceneIndex = RtPbrSurvey::ResolveEvaluationSampleScene(state, sampleScenes);

    if (sceneIndex < 0)
    {
        if (error != nullptr)
        {
            *error = "The saved scene is unavailable: " + state.sceneName;
        }
        return false;
    }

    const int previousSceneIndex = m_loadedSceneIndex;
    const int previousSelectionIndex = m_selectedSceneIndex;
    const RtPbrSurvey::EvaluationRoi previousRoi = m_evaluationRoi;
    std::string previousSceneConfig;
    if (previousSceneIndex >= 0 && m_loadedScene != nullptr)
    {
        previousSceneConfig = m_sceneConfig.CaptureCurrentSceneJson(
            *this, m_sceneRenderer.EngineForDebugTools(), LoadedScene());
    }

    try
    {
        m_selectedSceneIndex = sceneIndex;
        OpenSelectedScene();
        if (m_sceneConfig.ApplyCurrentSceneJson(
                state.sceneConfig.dump(), *this, m_sceneRenderer.EngineForDebugTools(), error))
        {
            ApplyEvaluationRoi(state.roi);
            return true;
        }
    }
    catch (const std::exception& exception)
    {
        if (error != nullptr)
        {
            *error = exception.what();
        }
    }

    if (previousSceneIndex >= 0 && !previousSceneConfig.empty())
    {
        try
        {
            m_selectedSceneIndex = previousSceneIndex;
            OpenSelectedScene();
            std::string rollbackError;
            if (!m_sceneConfig.ApplyCurrentSceneJson(
                    previousSceneConfig, *this, m_sceneRenderer.EngineForDebugTools(), &rollbackError) &&
                error != nullptr)
            {
                *error += " Rollback failed: " + rollbackError;
            }
        }
        catch (const std::exception& exception)
        {
            if (error != nullptr)
            {
                *error += " Rollback failed: " + std::string(exception.what());
            }
        }
    }
    else
    {
        m_selectedSceneIndex = previousSelectionIndex;
    }
    m_evaluationRoi = previousRoi;
    return false;
}

void RtPbrSurveyApp::ApplyDlssSrCommandLineOptions()
{
    if (!m_commandLineOptions.enableDlssSr)
    {
        return;
    }

    const RtPbrSurveyEngine::UiFrameContext context = m_sceneRenderer.GetUiFrameContext();
    if (!context.temporalUpscalerAvailable)
    {
        throw std::runtime_error(
            std::string("DLSS SR is unavailable: ") + context.temporalUpscalerStatusText);
    }

    m_renderingPath = RtPbrSurveyEngine::RenderingPath::Deferred;
    m_renderViewMode = RtPbrSurveyEngine::RenderViewMode::LightPass;
    m_sceneRenderer.SetRenderingPath(m_renderingPath);
    m_sceneRenderer.SetRenderViewMode(m_renderViewMode);

    Engine::TemporalUpscalerSettings settings = m_sceneRenderer.GetTemporalUpscalerSettings();
    settings.enabled = true;
    settings.backend = Engine::TemporalUpscalerBackend::Streamline;
    settings.qualityMode = GetDlssSrQualityMode(m_commandLineOptions.dlssSrQualityMode);
    m_sceneRenderer.SetTemporalUpscalerSettings(settings);
}

void RtPbrSurveyApp::ApplyPathTracingCommandLineOptions()
{
    if (m_commandLineOptions.pathTracingPrimaryGlass16Bounces)
    {
        auto settings = m_sceneRenderer.GetPathTracingSettings();
        settings.primaryGlassBounceOverride = true;
        settings.primaryGlassMaxBounces = 16u;
        m_sceneRenderer.SetPathTracingSettings(settings);
    }
#ifdef RTPBRSURVEY_NRD_SDK_DIAGNOSTICS
    m_sceneRenderer.EngineForDebugTools().SetNrdContinuousCameraHistory(
        m_commandLineOptions.nrdContinuousCameraHistory);
#else
    if (m_commandLineOptions.nrdContinuousCameraHistory)
    {
        throw std::runtime_error("-NrdContinuousCameraHistory requires NRD SDK diagnostics in this build.");
    }
#endif
    if (!m_commandLineOptions.enablePathTracing)
    {
        return;
    }

    const RtPbrSurveyEngine::UiFrameContext context = m_sceneRenderer.GetUiFrameContext();
    if (!context.pathTracingExecutionAvailable)
    {
        throw std::runtime_error(std::string("Path Tracing is unavailable: ") + context.pathTracingStatusText);
    }

    m_renderingPath = RtPbrSurveyEngine::RenderingPath::PathTracing;
    m_sceneRenderer.SetRenderingPath(m_renderingPath);

    RtPbrSurveyEngine::PathTracingSettings settings = m_sceneRenderer.GetPathTracingSettings();
    if (m_commandLineOptions.nrdPreview)
    {
        settings.nrdPreview = true;
        settings.reconstructionBackend = Engine::PathTracingReconstructionBackend::Nrd;
    }
    if (!m_commandLineOptions.pathTracingReconstruction.empty())
    {
        const auto& name = m_commandLineOptions.pathTracingReconstruction;
        settings.reconstructionBackend = name == "nrd"    ? Engine::PathTracingReconstructionBackend::Nrd
                                         : name == "rr"   ? Engine::PathTracingReconstructionBackend::Rr
                                         : name == "svgf" ? Engine::PathTracingReconstructionBackend::Svgf
                                                          : Engine::PathTracingReconstructionBackend::Native;
        settings.nrdPreview = name == "nrd";
        if (name == "rr" && (strcmp(LoadedScene().Name(), "Bistro") == 0 || strcmp(LoadedScene().Name(), "Bistro Night") == 0))
        {
            settings.debugOutput = RtPbrSurveyEngine::PathTracingDebugOutput::Radiance;
            settings.denoiserDistanceDiagnostics = true;
            settings.rrThinExperiment = true;
        }
    }
    if (m_commandLineOptions.pathTracingSampleTarget > 0)
    {
        settings.accumulate = true;
        settings.samplesPerFrame = 1;
    }
    if (m_commandLineOptions.pathTracingThroughputThreshold)
    {
        settings.throughputThreshold = *m_commandLineOptions.pathTracingThroughputThreshold;
    }
    if (m_commandLineOptions.hasPathTracingRandomSeed)
    {
        settings.randomSeed = m_commandLineOptions.pathTracingRandomSeed;
    }
    if (m_commandLineOptions.hasPathTracingEnvironmentMode)
    {
        settings.environmentSamplingMode = m_commandLineOptions.pathTracingEnvironmentMode;
    }
    if (m_commandLineOptions.pathTracingRrContinuous)
        settings.rrContinuous = true;
    if (m_commandLineOptions.pathTracingRrThinExperiment)
        settings.rrThinExperiment = true;
    if (m_commandLineOptions.pathTracingRrSmoothVolumeExperiment)
        settings.rrSmoothVolumeExperiment = true;
    if (m_commandLineOptions.pathTracingRrRoughVolumeExperiment)
        settings.rrRoughVolumeExperiment = true;
    settings.rrGlassGuideMode = m_commandLineOptions.pathTracingRrGlassGuideMode;
    settings.rrPlanarReflectionPsr = m_commandLineOptions.pathTracingRrPlanarReflectionPsr;
    if (m_commandLineOptions.pathTracingRrTransmissionMotionExperiment)
        settings.rrTransmissionMotionExperiment = true;
    m_sceneRenderer.SetPathTracingSettings(settings);
    m_sceneRenderer.SetPathTracingAccumulationPaused(false);
    if (m_commandLineOptions.pathTracingSampleTarget > 0)
    {
        m_pathTracingGpuTimeSumMs = 0.0;
        m_pathTracingGpuTimeMinMs = 0.0f;
        m_pathTracingGpuTimeMaxMs = 0.0f;
        m_pathTracingGpuTimingSampleCount = 0;
        m_sceneRenderer.ResetPathTracingAccumulation();
    }
}

void RtPbrSurveyApp::CloseRunningScene()
{
    m_appMode = AppMode::TopMenu;
    m_isPlaying = false;
    m_framePaused = false;
    m_forwardStepRequested = false;
    m_debugCamera.ResetInputState();
    if (m_loadedSceneIndex >= 0)
    {
        m_selectedSceneIndex = m_loadedSceneIndex;
    }
    m_displayInstanceCount = 0;
    m_sceneResourcesLoaded = false;
    m_sceneRenderer.SetDisplayInstanceCount(0);
    m_sceneRenderer.CloseSceneResources();
}

bool RtPbrSurveyApp::IsGltfViewerSceneIndex(int index) const
{
    return index >= 0 && index < m_gltfViewerCount;
}

void RtPbrSurveyApp::InitializeImGui()
{
    D3D12_DESCRIPTOR_HEAP_DESC imguiHeapDesc = {};
    imguiHeapDesc.NumDescriptors = kImGuiDescriptorCount;
    imguiHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    imguiHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    ThrowIfFailed(m_graphicsDevice.Device()->CreateDescriptorHeap(&imguiHeapDesc, IID_PPV_ARGS(&m_imguiHeap)));

    m_imguiSystem.Initialize(Win32Application::GetHwnd(),
                             m_graphicsDevice,
                             m_imguiHeap.Get(),
                             RtPbrSurveyEngine::kSwapChainBufferCount,
                             RtPbrSurveyEngine::kSwapChainFormat);
}

#ifdef RTPBRSURVEY_WITH_RTFLUID
bool RtPbrSurveyApp::ApplyFluidConfiguration(const RtFluid::PicSimulationSettings& settings)
{
    if (m_appMode != AppMode::Running || m_loadedScene != m_fluidParticleTestScene ||
        !settings.IsValid())
        return false;

    m_fluidConfigurationStatus = App::FluidParticleTest::CheckMemoryBudget(
        m_graphicsDevice.Device(), m_graphicsDevice.DxgiFactory(), settings);
    if (!m_fluidConfigurationStatus.empty())
        return false;

    // Allocate before mutating the current scene, so allocation failure leaves it usable.
    RtFluid::PicSimulation simulation;
    const HRESULT result = simulation.Initialize(m_graphicsDevice.Device(), settings);
    if (FAILED(result))
    {
        m_fluidConfigurationStatus = result == E_OUTOFMEMORY ?
            "GPU allocation failed. Reduce grid resolution or particles." : "Failed to initialize GPU simulation.";
        return false;
    }
    const Engine::CameraState camera = LoadedScene().GetScene().camera;
    m_fluidParticleTest.SetConfiguration(settings);
    LoadedScene().Load();
    LoadedScene().GetScene().camera = camera;
    m_debugCamera.SetCameraState(&LoadedScene().GetScene().camera);
    m_displayInstanceCount = LoadedScene().DisplayInstanceCount();
    // ReloadSceneResources waits for outstanding GPU work before releasing old geometry.
    m_sceneRenderer.ReloadSceneResources(LoadedScene().GetScene());
    m_sceneResourcesLoaded = true;
    m_sceneRenderer.SetDisplayInstanceCount(m_displayInstanceCount);
    m_fluidParticleTest.ReplaceSimulation(m_sceneRenderer.EngineForDebugTools(), std::move(simulation));
    m_framePaused = false;
    m_forwardStepRequested = false;
    return true;
}
#endif

void RtPbrSurveyApp::UpdateUiFrame()
{
    PollMenuSceneLoad();
#ifdef RTPBRSURVEY_WITH_RTFLUID
    RtFluid::PicSimulationSettings applyCheckSettings;
    if (m_commandLineOptions.checkFluidApply)
    {
        applyCheckSettings.particleCount = 4097;
        applyCheckSettings.cells = {24, 18, 16};
        applyCheckSettings.cellSpacing = 0.06f;
        applyCheckSettings.gravity = {0.0f, -6.0f, 0.0f};
        applyCheckSettings.timeStep = 1.0f / 180.0f;
        // Exercise a transfer change through the normal Apply path.
        using Transfer = decltype(m_commandLineOptions)::FluidTransferMode;
        if (m_commandLineOptions.fluidTransfer == Transfer::Pic ||
            m_commandLineOptions.fluidTransfer == Transfer::Apic)
            applyCheckSettings.transfer = RtFluid::PicTransfer::Flip;
        else if (m_commandLineOptions.fluidTransfer == Transfer::Flip)
            applyCheckSettings.transfer = RtFluid::PicTransfer::Apic;
        if (m_commandLineOptions.checkFluidDebugCounts || m_commandLineOptions.checkFluidWaterApply)
        {
            applyCheckSettings.particleCount = 12289;
            applyCheckSettings.cells = {40, 30, 24};
        }
        if (m_automationFrameCounter == 6)
        {
            auto& camera = LoadedScene().GetScene().camera;
            camera.pos.x += 0.25f;
            camera.gazePoint.x += 0.25f;
            camera.fov = 45.0f;
            m_pendingFluidConfiguration = applyCheckSettings;
        }
        else if (m_automationFrameCounter == 20)
        {
            m_debugCamera.SetMode(RtPbrSurvey::DebugCameraController::Mode::Arcball);
            m_debugCamera.SetObjectViewerState(0.4f, 0.2f, 4.0f, {0.1f, 0.5f, 0.0f});
            m_pendingFluidConfiguration = RtFluid::PicSimulationSettings{};
        }
    }
    if (m_pendingFluidConfiguration)
    {
        const bool canApply = m_commandLineOptions.checkFluidApply ||
            (!IsCaptureWorkPending() && m_captureRequestGate.GetPendingAction() == RtPbrSurvey::PendingHostAction::None);
        const Engine::CameraState previousCamera = m_loadedScene ? m_loadedScene->GetScene().camera : Engine::CameraState{};
        const auto previousCameraMode = m_debugCamera.GetMode();
        m_fluidConfigurationStatus.clear();
        const bool applied = canApply && ApplyFluidConfiguration(*m_pendingFluidConfiguration);
        if (applied && m_commandLineOptions.checkFluidApply)
        {
            const auto cameraMatches = [&](const Engine::CameraState& camera)
            {
                const auto equal = [](const XMFLOAT3& a, const XMFLOAT3& b)
                {
                    return a.x == b.x && a.y == b.y && a.z == b.z;
                };
                return equal(camera.pos, previousCamera.pos) && equal(camera.rot, previousCamera.rot) &&
                       equal(camera.gazePoint, previousCamera.gazePoint) && equal(camera.up, previousCamera.up) &&
                       camera.projection == previousCamera.projection && camera.fov == previousCamera.fov &&
                       camera.lensShiftX == previousCamera.lensShiftX && camera.lensShiftY == previousCamera.lensShiftY &&
                       camera.orthographicHeight == previousCamera.orthographicHeight &&
                       camera.nearZ == previousCamera.nearZ && camera.farZ == previousCamera.farZ;
            };
            if (!cameraMatches(LoadedScene().GetScene().camera) ||
                !cameraMatches(m_sceneRenderer.GetCamera()) || m_debugCamera.GetMode() != previousCameraMode)
                FailAutomatedCapture("Fluid configuration apply changed the camera.");
        }
        m_pendingFluidConfiguration.reset();
        if (applied)
            m_fluidConfigurationStatus = "Applied. Simulation paused.";
        else if (m_fluidConfigurationStatus.empty())
            m_fluidConfigurationStatus = "Apply unavailable. Current simulation retained.";
        if (!applied && m_commandLineOptions.checkFluidApply)
            FailAutomatedCapture("Fluid configuration apply failed.");
    }
#endif
    const auto thumbnailPlan =
        m_debugTextureThumbnailScheduler.BuildFramePlan(m_debugTextureThumbnailFrameIndex++);
    const bool hasThumbnail = std::any_of(thumbnailPlan.begin(),
                                          thumbnailPlan.end(),
                                          [](const auto& slot) { return slot.active; });
    bool hasOpenInspector = std::any_of(m_debugTextureInspectors.Inspectors().begin(),
                                        m_debugTextureInspectors.Inspectors().end(),
                                        [](const auto& inspector) { return inspector.open; });
    if (m_sceneRenderer.IsDebugTexturePreviewEnabled() && !hasOpenInspector && !hasThumbnail &&
        m_commandLineOptions.enableDebugTexturePreview && !m_startupDebugTexturePreviewOpened)
    {
        m_debugTextureInspectors.OpenPreview("LightPass.RenderTarget",
                                             "LightPass",
                                             RtPbrSurvey::DebugTextureSemantic::Color);
        m_startupDebugTexturePreviewOpened = true;
        hasOpenInspector = true;
    }

    if (hasOpenInspector || hasThumbnail)
    {
        UINT activeSlotMask = SyncDebugTextureInspectorToEngine();
        UINT updateSlotMask = activeSlotMask;
        for (size_t i = 0; i < thumbnailPlan.size(); ++i)
        {
            if (!thumbnailPlan[i].active)
            {
                continue;
            }
            const UINT outputIndex = RtPbrSurveyEngine::kMaxDebugTexturePreviewCount + static_cast<UINT>(i);
            Engine::DebugTexturePreviewSettings settings;
            settings.semantic = thumbnailPlan[i].semantic;
            settings.nearestSampling = true;
            settings.depthVisualization = m_sceneRenderer.GetDefaultDepthVisualizationSettings();
            if (thumbnailPlan[i].viewKind == Engine::DebugResourceViewKind::Texture)
            {
                m_sceneRenderer.ConfigureDebugTexturePreview(
                    outputIndex, thumbnailPlan[i].resourceName, settings);
            }
            else
            {
                const Engine::DebugResourceInspection inspection =
                    m_sceneRenderer.GetDebugResourceViewRegistry().Inspect(thumbnailPlan[i].resourceName);
                if (!inspection.IsInspectable())
                {
                    continue;
                }
                const Engine::DebugBufferImageLayout& layout = inspection.descriptor->imageLayout;
                settings.bufferWidth = layout.width;
                settings.bufferHeight = layout.height;
                settings.bufferRowStrideElements = layout.rowStrideElements;
                settings.bufferElementStride = inspection.descriptor->elementStride;
                settings.bufferComponentOffsetBytes = layout.componentOffsetBytes;
                settings.bufferComponentCount = layout.componentCount;
                settings.bufferComponentType = static_cast<UINT>(layout.componentType);
                m_sceneRenderer.ConfigureDebugBufferPreview(outputIndex, *inspection.descriptor, settings);
            }
            activeSlotMask |= 1u << outputIndex;
            if (thumbnailPlan[i].update)
            {
                updateSlotMask |= 1u << outputIndex;
            }
        }
        m_sceneRenderer.SetDebugTexturePreviewActiveSlots(activeSlotMask);
        m_sceneRenderer.SetDebugTexturePreviewUpdateSlots(updateSlotMask);

        for (UINT i = 0; i < RtPbrSurveyEngine::kMaxDebugTextureOutputCount; ++i)
        {
            if ((activeSlotMask & (1u << i)) != 0)
            {
                m_debugTexturePreviewIds[i] = m_imguiSystem.UpdateTexture(
                    i, m_sceneRenderer.GetDebugTexturePreviewResource(i), DXGI_FORMAT_R16G16B16A16_FLOAT);
            }
            else
            {
                m_imguiSystem.ClearTexture(i);
                m_debugTexturePreviewIds[i] = 0;
            }
        }
    }
    else
    {
        m_sceneRenderer.SetDebugTexturePreviewActiveSlots(0);
        m_sceneRenderer.SetDebugTexturePreviewUpdateSlots(0);
        m_imguiSystem.ClearTextures();
        m_debugTexturePreviewIds.fill(0);
        m_debugTextureInspectors.CloseAll();
        m_debugTextureInspectors.RemoveClosed();
    }
    m_imguiSystem.BeginFrame();
    if (m_appMode != AppMode::Running || m_debugUiVisible)
    {
        DrawDebugUi(m_sceneRenderer.GetUiFrameContext());
        if (m_captureSessionWindowOpen && (m_appMode == AppMode::Running || m_appMode == AppMode::SceneEditorEdit))
        {
            ImGui::SetNextWindowSize(ImVec2(520, 650), ImGuiCond_FirstUseEver);
            if (ImGui::Begin("Capture Session", &m_captureSessionWindowOpen))
            {
                DrawCaptureSessionUi();
            }
            ImGui::End();
        }
    }
    const bool particleTestActive =
        m_appMode == AppMode::Running && m_loadedScene != nullptr && m_loadedScene == m_particleTestScene;
#ifdef RTPBRSURVEY_WITH_RTFLUID
    const bool fluidParticleTestActive = m_appMode == AppMode::Running && m_loadedScene != nullptr &&
                                         m_loadedScene == m_fluidParticleTestScene;
    const bool useGpuBox = fluidParticleTestActive;
    if (fluidParticleTestActive)
    {
        if (!m_fluidParticleTest.Active())
        {
            if (m_commandLineOptions.fluidField >= 0)
                m_fluidParticleTest.SetDisplay(m_commandLineOptions.fluidField);
            else if (m_commandLineOptions.enablePathTracing)
                m_fluidParticleTest.SetDisplay(6);
            if (m_commandLineOptions.fluidWaterMode >= 0)
                m_fluidParticleTest.SetWaterMode(m_commandLineOptions.fluidWaterMode);
            if (m_commandLineOptions.fluidMeshTriangleBudget != 0)
                m_fluidParticleTest.SetWaterMeshBudget(m_commandLineOptions.fluidMeshTriangleBudget);
            if (m_commandLineOptions.fluidDebugMask >= 0)
                m_fluidParticleTest.SetDebugMask(m_commandLineOptions.fluidDebugMask);
            if (m_commandLineOptions.showFluidGrid)
                m_fluidParticleTest.SetPicGridVisible(true);
            if (m_commandLineOptions.showWaterDensityGrid)
                m_fluidParticleTest.SetDensityGridVisible(true);
            for (unsigned int axis = 0; axis < 3; ++axis)
            {
                if (m_commandLineOptions.fluidSliceFirst[axis] >= 0)
                    m_fluidParticleTest.SetSliceRange(axis, m_commandLineOptions.fluidSliceFirst[axis],
                                                      m_commandLineOptions.fluidSliceLast[axis]);
            }
            if (m_commandLineOptions.fluidPlaybackDivisor > 0)
                m_fluidParticleTest.SetPlaybackDivisor(m_commandLineOptions.fluidPlaybackDivisor);
            if (m_commandLineOptions.fluidStride > 0)
                m_fluidParticleTest.SetDisplayStride(m_commandLineOptions.fluidStride);
        }
        if (m_commandLineOptions.checkFluidWaterApply)
        {
            if (m_automationFrameCounter == 8)
                m_fluidParticleTest.SetWaterMode(1);
            else if (m_automationFrameCounter == 12)
                m_fluidParticleTest.SetWaterMode(2);
            const int expected = m_automationFrameCounter >= 8 && m_automationFrameCounter < 12 ? 1 : 2;
            if (m_fluidParticleTest.WaterMode() != expected)
                FailAutomatedCapture("Fluid water mode changed unexpectedly after Apply.");
        }
        const bool waterPathTracing = m_fluidParticleTest.WaterMode() == 2;
        const auto requested = waterPathTracing ? RtPbrSurveyEngine::RenderingPath::PathTracing :
                                                   RtPbrSurveyEngine::RenderingPath::Deferred;
        if (m_renderingPath != requested)
        {
            m_renderingPath = requested;
            m_sceneRenderer.SetRenderingPath(requested);
            m_renderViewMode = RtPbrSurveyEngine::RenderViewMode::LightPass;
            m_sceneRenderer.SetRenderViewMode(m_renderViewMode);
        }
        // Dynamic water has no valid temporal reprojection guides yet.
        if (waterPathTracing)
        {
            auto settings = m_sceneRenderer.GetPathTracingSettings();
            if (settings.reconstructionBackend != Engine::PathTracingReconstructionBackend::Native || settings.nrdPreview)
            {
                settings.reconstructionBackend = Engine::PathTracingReconstructionBackend::Native;
                settings.nrdPreview = false;
                m_sceneRenderer.SetPathTracingSettings(settings);
            }
        }
    }
    if (fluidParticleTestActive)
    {
        ClearParticleTestBillboards();
    }
    const bool scriptedCapture = m_commandLineOptions.autoSelectParticleTest &&
                                 !m_commandLineOptions.capturePath.empty();
    if (fluidParticleTestActive)
    {
        const auto& capture = m_sceneRenderer.GetCaptureSessionStatus();
        m_fluidParticleTest.UpdatePlaybackWait(
            capture.state == RtPbrSurvey::CaptureSessionState::Recording,
            capture.state == RtPbrSurvey::CaptureSessionState::Delaying ||
                capture.state == RtPbrSurvey::CaptureSessionState::Warmup,
            capture.acceptedFrameCount);
    }
    const bool fluidActivated = m_fluidParticleTest.Update(
        m_sceneRenderer.EngineForDebugTools(), m_graphicsDevice.Device(), useGpuBox, !m_framePaused,
        ImGui::GetIO().DeltaTime, scriptedCapture);
    if (m_commandLineOptions.checkFluidApply &&
        !m_fluidParticleTest.CheckConfigurationApply(m_automationFrameCounter, applyCheckSettings))
    {
        FailAutomatedCapture("Fluid configuration apply check: unexpected settings, pause state or steps.");
    }
    if (m_commandLineOptions.checkFluidCaptureWait &&
        !m_fluidParticleTest.CheckCaptureWait(fluidActivated, m_sceneRenderer.GetCaptureSessionStatus().acceptedFrameCount))
    {
        FailAutomatedCapture("Fluid capture wait check: unexpected playback state or step count.");
    }
    if (m_commandLineOptions.checkFluidSimulationControls &&
        !m_fluidParticleTest.CheckControls(m_automationFrameCounter, m_commandLineOptions.fluidField == 6))
    {
        FailAutomatedCapture("Fluid simulation control check: unexpected step count or pause state.");
    }
    if (m_commandLineOptions.checkFluidPlaybackSpeed &&
        !m_fluidParticleTest.CheckPlaybackSpeed(m_automationFrameCounter))
    {
        FailAutomatedCapture("Fluid playback check: unexpected step count.");
    }
    const bool showParticlePanel = particleTestActive || fluidParticleTestActive;
#else
    const bool showParticlePanel = particleTestActive;
#endif
    const bool edited = showParticlePanel && m_debugUiVisible && DrawParticleTestUi();
    Engine::ProceduralGridDesc gridSettings;
    gridSettings.enabled = showParticlePanel && m_particleTestGridEnabled &&
#ifdef RTPBRSURVEY_WITH_RTFLUID
                           !scriptedCapture &&
#endif
                           m_renderingPath != RtPbrSurveyEngine::RenderingPath::PathTracing;
    gridSettings.spacing = m_particleTestGridSpacing;
    gridSettings.halfExtent = static_cast<unsigned int>((std::max)(1, m_particleTestGridHalfExtent));
    gridSettings.lineWidthPixels = m_particleTestGridLineWidth;
    std::copy_n(m_particleTestGridColor, 4, gridSettings.color);
    gridSettings.maxLineCount = static_cast<unsigned int>(m_particleTestGridMaxLines);
#ifdef RTPBRSURVEY_WITH_RTFLUID
    if (fluidParticleTestActive)
    {
        m_fluidParticleTest.ConfigurePicGrid(gridSettings);
    }
#endif
    m_sceneRenderer.SetProceduralGridSettings(gridSettings);
    const bool useBillboards = particleTestActive && m_useParticleTestBillboards &&
                              m_renderingPath != RtPbrSurveyEngine::RenderingPath::PathTracing;
    const bool useCrossMarkers = particleTestActive && !useBillboards;
    m_sceneRenderer.EngineForDebugTools().SetCompositeDebugLinesAfterToneMap(useCrossMarkers);
    if (useBillboards)
    {
        ClearParticleTestLines();
        if (edited || !m_particleTestBillboardsActive)
        {
            m_particleSettingsGeneration = 0;
            UpdateParticleTestBillboards();
        }
    }
    else
    {
        ClearParticleTestBillboards();
        if (useCrossMarkers)
        {
            if (edited || m_particleTestMarkers[0].lines[0] == RtPbrSurvey::kInvalidDebugLineHandle)
            {
                UpdateParticleTestLines();
            }
        }
        else
        {
            ClearParticleTestLines();
        }
    }
    DrawMenuSceneLoadDialog();
    m_sceneRenderer.DrawToolUi();
    if (((m_appMode == AppMode::Running && m_debugUiVisible) || m_appMode == AppMode::SceneEditorEdit) &&
        m_sceneRenderer.IsScreenshotCaptureIdle())
    {
        const auto captureFrame = m_sceneRenderer.GetUiFrameContext();
        RtPbrSurvey::CaptureSessionUi::DrawRegionOverlay(m_sceneRenderer.GetCaptureSessionStatus(), m_captureSessionUiState,
                                                        captureFrame.outputWidth, captureFrame.outputHeight);
    }
    else
    {
        RtPbrSurvey::CaptureSessionUi::CancelRegionSelection(m_captureSessionUiState);
    }
}

UINT RtPbrSurveyApp::SyncDebugTextureInspectorToEngine()
{
    std::vector<RtPbrSurvey::DebugTextureInspector>& inspectors = m_debugTextureInspectors.Inspectors();
    UINT activeSlotMask = 0;
    for (const RtPbrSurvey::DebugTextureInspector& inspector : inspectors)
    {
        if (inspector.slotIndex >= RtPbrSurveyEngine::kMaxDebugTexturePreviewCount)
        {
            continue;
        }

        Engine::DebugTexturePreviewSettings settings;
        settings.semantic = static_cast<Engine::DebugTexturePreviewSemantic>(static_cast<UINT>(inspector.semantic));
        settings.channel = static_cast<Engine::DebugTexturePreviewChannel>(static_cast<UINT>(inspector.channel));
        settings.nearestSampling = inspector.filter == RtPbrSurvey::DebugTextureFilter::Nearest;
        settings.exposure = inspector.exposure;
        settings.scale = inspector.scale;
        settings.offset = inspector.offset;
        settings.depthVisualization = inspector.depthVisualization;
        if (inspector.sourceViewKind == Engine::DebugResourceViewKind::Texture)
        {
            m_sceneRenderer.ConfigureDebugTexturePreview(inspector.slotIndex, inspector.resourceName, settings);
        }
        else
        {
            settings.bufferVisualizationMode = inspector.bufferVisualizationMode;
            settings.bufferWidth = inspector.bufferImageLayout.width;
            settings.bufferHeight = inspector.bufferImageLayout.height;
            settings.bufferRowStrideElements = inspector.bufferImageLayout.rowStrideElements;
            settings.bufferElementStride = 0;
            settings.bufferComponentOffsetBytes = inspector.bufferImageLayout.componentOffsetBytes;
            settings.bufferComponentCount = inspector.bufferImageLayout.componentCount;
            settings.bufferComponentType = static_cast<UINT>(inspector.bufferImageLayout.componentType);
            const Engine::DebugResourceInspection inspection =
                m_sceneRenderer.GetDebugResourceViewRegistry().Inspect(inspector.resourceName);
            if (!inspection.IsInspectable())
            {
                continue;
            }
            settings.bufferElementStride = inspection.descriptor->elementStride;
            m_sceneRenderer.ConfigureDebugBufferPreview(inspector.slotIndex, *inspection.descriptor, settings);
        }
        activeSlotMask |= 1u << inspector.slotIndex;
    }
    return activeSlotMask;
}

Engine::SampleScene& RtPbrSurveyApp::LoadedScene()
{
    assert(m_loadedScene != nullptr);
    return *m_loadedScene;
}

const Engine::SampleScene& RtPbrSurveyApp::LoadedScene() const
{
    assert(m_loadedScene != nullptr);
    return *m_loadedScene;
}

void RtPbrSurveyApp::DrawDebugUi(const RtPbrSurveyEngine::UiFrameContext& context)
{
    App::DrawDebugUi(*this, context);
}
