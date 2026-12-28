#include "stdafx.h"

#include "App/RtPbrSurveyApp.h"
#include "Platform/Win32Application.h"
#include "Scene/SceneDocumentRuntimeScene.h"

#include <nlohmann/json.hpp>

void RtPbrSurveyApp::RunPathTracingRrInputCapture()
{
    const auto fail = [this](const std::string& reason)
    {
        if (m_logFile)
        {
            fprintf(m_logFile, "[PathTracingRrInputCaptureFailure] %s\n", reason.c_str());
            fflush(m_logFile);
        }
        m_exitCode = 1;
        DestroyWindow(Win32Application::GetHwnd());
    };
    if (!m_logFile || m_appMode != AppMode::Running || m_renderingPath != RtPbrSurveyEngine::RenderingPath::PathTracing)
    {
        fail("Running PT scene and log are required");
        return;
    }
    const auto context = m_sceneRenderer.GetUiFrameContext();
    const auto& rr = context.pathTracingDiagnostics;
    const uint64_t calls = context.rayReconstructionDiagnostics.nativeEvaluateCallCount;
    const bool ready = rr.rrRetainedOutputVerified && rr.rrLivePhase == "retained-output-ready" &&
                       rr.reconstructionPresentation.output == Engine::PathTracingReconstructionBackend::Rr;
    if (m_rrLifecycleStage == 0 && ready)
    {
        // Retry incomplete/unsupported startup packets, then pin the first
        // GPU-verified production. Every source and output capture shares it.
        m_sceneRenderer.SetPathTracingAccumulationPaused(true);
        m_rrLifecyclePublished = rr.rrRetainedFrameId;
        m_rrLifecycleStage = 1;
    }
    if (m_rrLifecycleStage == 1)
    {
        if (!ready || calls != 1 || rr.rrCompletedCount != 1 || rr.rrRetainedFrameId != m_rrLifecyclePublished)
        {
            fail("Input capture lost its first verified production");
            return;
        }
        static constexpr const char* names[] = {"SecondaryRayData",
                                                "SecondarySurfaceDistance",
                                                "RrHitDistance",
                                                "RrColor",
                                                "CurrentFrameRadiance",
                                                "DenoiserPrimaryPosition",
                                                "RrOutput",
                                                "RrMotion"};
        if (!m_rrLifecycleEntered)
        {
            RtPbrSurvey::ScreenshotRequest request;
            request.path = std::filesystem::absolute(m_commandLineOptions.pathTracingRrInputCaptureDirectory /
                                                     (std::string(names[m_rrLifecycleCapture]) + ".ptbuf"));
            request.debugResourceName = std::string("PathTracing.") + names[m_rrLifecycleCapture];
            m_sceneRenderer.RequestScreenshot(request);
            m_rrLifecycleEntered = true;
        }
        else if (const auto result = m_sceneRenderer.ConsumeScreenshotResult())
        {
            if (!result->succeeded)
            {
                fail(result->error);
                return;
            }
            ++m_rrLifecycleCapture;
            m_rrLifecycleEntered = false;
            if (m_rrLifecycleCapture == std::size(names))
            {
                const nlohmann::json record = {{"frameId", rr.rrRetainedFrameId},
                                               {"nativeCalls", calls},
                                               {"inputRejected", rr.rrInputRejectionCount},
                                               {"verified", ready},
                                               {"captures", m_rrLifecycleCapture}};
                fprintf(m_logFile, "[PathTracingRrInputCaptureComplete] %s\n", record.dump().c_str());
                fflush(m_logFile);
                DestroyWindow(Win32Application::GetHwnd());
                return;
            }
        }
    }
    UpdateUiFrame();
    m_sceneRenderer.RunFrame([this](ID3D12GraphicsCommandList* commands) { m_imguiSystem.Render(commands); });
    ++m_rrLifecycleFrames;
    ++m_automationFrameCounter;
    if (m_d3d12InfoQueue)
        FlushD3D12DebugMessages();
    if (m_rrLifecycleFrames > 512)
        fail("Input capture timed out: " + rr.rrLivePhase + " " + rr.rrLiveFailure);
}

void RtPbrSurveyApp::RunPathTracingRrLifecycleValidation()
{
    using Backend = Engine::PathTracingReconstructionBackend;
    const auto fail = [this](const std::string& reason)
    {
        if (m_logFile)
        {
            fprintf(m_logFile, "[PathTracingRrLifecycleFailure] stage=%u %s\n", m_rrLifecycleStage, reason.c_str());
            fflush(m_logFile);
        }
        m_exitCode = 1;
        DestroyWindow(Win32Application::GetHwnd());
    };
    if (!m_logFile || m_appMode != AppMode::Running || m_renderingPath != RtPbrSurveyEngine::RenderingPath::PathTracing)
    {
        fail("Running PT scene and log are required");
        return;
    }
    const auto context = m_sceneRenderer.GetUiFrameContext();
    const auto& rr = context.pathTracingDiagnostics;
    const uint64_t calls = context.rayReconstructionDiagnostics.nativeEvaluateCallCount;
    const bool ready = rr.rrLivePhase == "retained-output-ready" && rr.rrRetainedOutputVerified &&
                       rr.reconstructionPresentation.output == Backend::Rr;
    const auto select = [this](Backend backend)
    {
        auto settings = m_sceneRenderer.GetPathTracingSettings();
        if (backend == Backend::Nrd)
        {
            // Test NRD with its own supported profile, then restore the RR
            // batch/jitter settings. Do not loosen NRD's single-sample gate.
            m_rrLifecycleSamplesPerFrame = settings.samplesPerFrame;
            m_rrLifecyclePixelCenter = settings.pixelCenterPrimary;
            settings.samplesPerFrame = 1;
            settings.pixelCenterPrimary = true;
        }
        else if (backend == Backend::Rr)
        {
            settings.samplesPerFrame = m_rrLifecycleSamplesPerFrame;
            settings.pixelCenterPrimary = m_rrLifecyclePixelCenter;
        }
        settings.reconstructionBackend = backend;
        settings.nrdPreview = backend == Backend::Nrd;
        m_sceneRenderer.SetPathTracingSettings(settings);
    };
    const auto invalidated = [this]()
    {
        const auto current = m_sceneRenderer.GetUiFrameContext().pathTracingDiagnostics;
        return current.reconstructionPresentation.output == Backend::Native && !current.rrRetainedOutputVerified;
    };
    const auto checkpoint = [&](const char* name)
    {
        const nlohmann::json record = {
            {"case", name},
            {"nativeCalls", calls},
            {"completed", rr.rrCompletedCount},
            {"continuous", rr.rrContinuousCount},
            {"resets", rr.rrResetCount},
            {"cancelled", rr.rrCancelledCount},
            {"inputRejected", rr.rrInputRejectionCount},
            {"publishedFrameId", rr.rrRetainedFrameId},
            {"inputFrameId", rr.rrInputFrameId},
            {"lastReset", rr.rrLastReset},
            {"phase", rr.rrLivePhase},
            {"verified", rr.rrRetainedOutputVerified},
            {"output", Engine::PathTracingReconstructionBackendName(rr.reconstructionPresentation.output)},
            {"width", context.renderWidth},
            {"height", context.renderHeight},
            {"samplesPerFrame", m_sceneRenderer.GetPathTracingSettings().samplesPerFrame},
            {"pixelCenterPrimary", m_sceneRenderer.GetPathTracingSettings().pixelCenterPrimary}};
        fprintf(m_logFile, "[PathTracingRrLifecycle] %s\n", record.dump().c_str());
        fflush(m_logFile);
        m_rrLifecycleCalls = calls;
        m_rrLifecycleResets = rr.rrResetCount;
        m_rrLifecyclePublished = rr.rrRetainedFrameId;
        m_rrLifecycleCancelled = rr.rrCancelledCount;
        m_rrLifecycleRejected = rr.rrInputRejectionCount;
        ++m_rrLifecycleStage;
        m_rrLifecycleFrames = 0;
        m_rrLifecycleEntered = false;
    };
    const auto* animatedScene = dynamic_cast<const Engine::SceneDocumentRuntimeScene*>(&LoadedScene());
    if (animatedScene && animatedScene->Document().turntable)
    {
        if (m_rrLifecycleStage == 0 && ready && rr.rrCompletedCount >= 3)
        {
            checkpoint("object-static");
            m_isPlaying = true;
        }
        else if (m_rrLifecycleStage == 1 && ready && calls >= m_rrLifecycleCalls + 8)
        {
            if (rr.rrResetCount != m_rrLifecycleResets || rr.rrCancelledCount != m_rrLifecycleCancelled)
            {
                fail("Object motion reset/cancelled RR");
                return;
            }
            checkpoint("object-moving");
            m_isPlaying = false;
            m_sceneRenderer.SetPathTracingAccumulationPaused(true);
            m_rrLifecycleCapture = 0;
        }
        else if (m_rrLifecycleStage == 2)
        {
            if (!ready || calls != m_rrLifecycleCalls)
            {
                fail("Object capture lost pinned output");
                return;
            }
            if (!m_rrLifecycleEntered)
            {
                RtPbrSurvey::ScreenshotRequest request;
                static constexpr const char* files[] = {"object-motion.ptbuf", "object-position.ptbuf",
                    "object-output.ptbuf", "object-output-alternate.ptbuf"};
                request.path = std::filesystem::absolute(m_commandLineOptions.pathTracingRrLifecycleValidationDirectory /
                    files[m_rrLifecycleCapture]);
                request.debugResourceName = m_rrLifecycleCapture == 0 ? "PathTracing.RrMotion" :
                    m_rrLifecycleCapture == 1 ? "PathTracing.DenoiserPrimaryPosition" :
                    m_rrLifecycleCapture == 2 ? "PathTracing.RrOutput" : "PathTracing.RrOutputAlternate";

                m_sceneRenderer.RequestScreenshot(request);
                m_rrLifecycleEntered = true;
            }
            else if (const auto result = m_sceneRenderer.ConsumeScreenshotResult())
            {
                if (!result->succeeded)
                {
                    fail(result->error);
                    return;
                }
                m_rrLifecycleEntered = false;
                if (++m_rrLifecycleCapture == 4)
                    checkpoint("object-captured");
            }
        }
        else if (m_rrLifecycleStage == 3 && m_rrLifecycleFrames >= 8)
        {
            if (calls != m_rrLifecycleCalls || !ready)
            {
                fail("Paused object RR changed");
                return;
            }
            checkpoint("object-paused");
            m_sceneRenderer.SetPathTracingAccumulationPaused(false);
            m_isPlaying = true;
        }
        else if (m_rrLifecycleStage == 4 && ready && calls >= m_rrLifecycleCalls + 8)
        {
            if (rr.rrResetCount != m_rrLifecycleResets || rr.rrCancelledCount != m_rrLifecycleCancelled)
            {
                fail("Object resume reset/cancelled RR");
                return;
            }
            checkpoint("object-resumed");
            fprintf(m_logFile, "[PathTracingRrObjectComplete] checkpoints=5\n");
            fflush(m_logFile);
            DestroyWindow(Win32Application::GetHwnd());
            return;
        }
        m_sceneDeltaTime = 1.0f / 60.0f;
        UpdateUiFrame();
        m_sceneRenderer.RunFrame([this](ID3D12GraphicsCommandList* commands) { m_imguiSystem.Render(commands); });
        ++m_rrLifecycleFrames;
        if (m_d3d12InfoQueue)
            FlushD3D12DebugMessages();
        if (m_rrLifecycleFrames > 512)
            fail("Object validation timed out");
        return;
    }
    switch (m_rrLifecycleStage)
    {
        case 0:
            if (!m_rrLifecycleEntered)
            {
                m_rrLifecycleCamera = m_sceneRenderer.GetCamera();
                m_rrLifecycleEntered = true;
            }
            if (ready && rr.rrCompletedCount >= 3 && rr.rrContinuousCount >= 2)
            {
                if (rr.rrResetCount > 1 + rr.rrInputRejectionCount)
                {
                    fail("Continuous static frames unexpectedly reset");
                    return;
                }
                checkpoint("continuous");
                m_sceneRenderer.SetPathTracingAccumulationPaused(true);
            }
            break;
        case 1:
            if (!rr.rrRetainedOutputVerified || calls != m_rrLifecycleCalls ||
                rr.rrRetainedFrameId != m_rrLifecyclePublished)
            {
                fail("Paused RR output changed or SDK re-evaluated");
                return;
            }
            if (m_rrLifecycleFrames >= 8)
            {
                checkpoint("paused");
                m_sceneRenderer.SetPathTracingAccumulationPaused(false);
            }
            break;
        case 2:
            if (ready && calls >= m_rrLifecycleCalls + 2 && !rr.rrLastReset)
            {
                if (rr.rrResetCount > m_rrLifecycleResets + rr.rrInputRejectionCount - m_rrLifecycleRejected ||
                    rr.rrCancelledCount != m_rrLifecycleCancelled || rr.rrRetainedFrameId <= m_rrLifecyclePublished)
                {
                    fail("Resume reset history without input rejection or reused stale output");
                    return;
                }
                checkpoint("resumed");
                select(Backend::Native);
                if (!invalidated())
                {
                    fail("Native switch retained RR presentation");
                    return;
                }
            }
            break;
        case 3:
            if (rr.reconstructionPresentation.output != Backend::Native || calls != m_rrLifecycleCalls)
            {
                fail("Native selection executed/presented RR");
                return;
            }
            if (m_rrLifecycleFrames >= 3)
            {
                checkpoint("native");
                select(Backend::Nrd);
            }
            break;
        case 4:
            if (!rr.nrdPreviewBuilt)
            {
                fail("Lifecycle validation requires both NRD and RR SDK builds");
                return;
            }
            if (calls != m_rrLifecycleCalls)
            {
                fail("NRD selection executed RR");
                return;
            }
            if (m_rrLifecycleFrames >= 3 && rr.nrdPresentationStatus == Engine::NrdRelaxPresentationStatus::Relax)
            {
                checkpoint("nrd");
                select(Backend::Rr);
                if (!invalidated())
                {
                    fail("RR switch reused pre-switch output");
                    return;
                }
            }
            break;
        case 5:
            if (ready && rr.rrResetCount > m_rrLifecycleResets)
                checkpoint("rr-restored");
            break;
        case 6:
            if (!m_rrLifecycleEntered && rr.rrLivePhase == "input-gpu-pending")
            {
                m_rrLifecycleCalls = calls;
                m_rrLifecycleResets = rr.rrResetCount;
                m_rrLifecycleCancelled = rr.rrCancelledCount;
                m_sceneRenderer.ResetPathTracingAccumulation();
                m_rrLifecycleEntered = true;
                if (!invalidated())
                {
                    fail("Pending reset presented stale output");
                    return;
                }
            }
            else if (m_rrLifecycleEntered && ready && rr.rrCancelledCount > m_rrLifecycleCancelled)
            {
                if (calls != m_rrLifecycleCalls + 1 || rr.rrResetCount <= m_rrLifecycleResets)
                {
                    fail("Cancelled input reached SDK or replacement did not reset");
                    return;
                }
                checkpoint("pending-reset");
            }
            break;
        case 7:
        case 9:
            if (rr.rrResetCount > m_rrLifecycleResets + rr.rrInputRejectionCount - m_rrLifecycleRejected ||
                rr.rrCancelledCount != m_rrLifecycleCancelled)
            {
                fail("Camera pose change reset or cancelled continuous RR");
                return;
            }
            if (ready && calls >= m_rrLifecycleCalls + 3 && !rr.rrLastReset)
            {
                checkpoint(m_rrLifecycleStage == 7 ? "camera-translation" : "camera-rotation");
                m_sceneRenderer.SetPathTracingAccumulationPaused(true);
                m_rrLifecycleCapture = 0;
            }
            else
            {
                auto camera = m_rrLifecycleCamera;
                if (m_rrLifecycleStage == 7)
                {
                    camera.pos.x += .0015f * float(m_rrLifecycleFrames + 1);
                    camera.gazePoint.x += .0015f * float(m_rrLifecycleFrames + 1);
                }
                else
                    camera.gazePoint.x += .001f * float(m_rrLifecycleFrames + 1);
                LoadedScene().GetScene().camera = camera;
                m_sceneRenderer.SetCamera(camera);
            }
            break;
        case 8:
        case 10:
        {
            // Pausing at Ready pins one production for all correlated raw
            // captures. The camera may have advanced during its GPU latency;
            // rrRetainedInput records the actual immutable camera transforms.
            static constexpr const char* resources[] = {"PathTracing.RrMotion",
                                                        "PathTracing.DenoiserPrimaryPosition",
                                                        "PathTracing.CurrentFrameRadiance",
                                                        "PathTracing.RrColor",
                                                        "PathTracing.RrOutputAlternate",
                                                        "PathTracing.RrOutput",
                                                        "PathTracing.SceneColor"};
            if (!ready || calls != m_rrLifecycleCalls || rr.rrRetainedFrameId != m_rrLifecyclePublished)
            {
                fail("Motion capture did not retain one verified production");
                return;
            }
            if (!m_rrLifecycleEntered)
            {
                const std::string prefix = m_rrLifecycleStage == 8 ? "translation-" : "rotation-";
                RtPbrSurvey::ScreenshotRequest request;
                request.path =
                    std::filesystem::absolute(m_commandLineOptions.pathTracingRrLifecycleValidationDirectory /
                                              (prefix + std::to_string(m_rrLifecycleCapture) + ".ptbuf"));
                request.debugResourceName = resources[m_rrLifecycleCapture];
                // Capture both slots; raw metadata identifies the published one.
                m_sceneRenderer.RequestScreenshot(request);
                m_rrLifecycleEntered = true;
            }
            else if (const auto result = m_sceneRenderer.ConsumeScreenshotResult())
            {
                if (!result->succeeded)
                {
                    fail(result->error);
                    return;
                }
                ++m_rrLifecycleCapture;
                m_rrLifecycleEntered = false;
                if (m_rrLifecycleCapture == std::size(resources))
                {
                    ++m_rrLifecycleStage;
                    m_rrLifecycleFrames = 0;
                    m_rrLifecycleEntered = false;
                    m_rrLifecycleCamera = m_sceneRenderer.GetCamera();
                    m_sceneRenderer.SetPathTracingAccumulationPaused(false);
                }
            }
            break;
        }
        case 11:
            if (ready && calls >= m_rrLifecycleCalls + 2 && !rr.rrLastReset)
            {
                if (rr.rrResetCount > m_rrLifecycleResets + rr.rrInputRejectionCount - m_rrLifecycleRejected ||
                    rr.rrCancelledCount != m_rrLifecycleCancelled)
                {
                    fail("Stopping camera lost continuous RR history");
                    return;
                }
                checkpoint("camera-stopped");
            }
            break;
        case 12:
            if (!m_rrLifecycleEntered)
            {
                m_rrLifecycleCamera = m_sceneRenderer.GetCamera();
                auto camera = m_rrLifecycleCamera;
                // Move outside the fixture and turn away. Background directions
                // now lie behind the retained camera: reject undefined motion,
                // rather than relying on the formerly unsupported rough wall.
                camera.pos.z -= 10;
                camera.gazePoint = {camera.pos.x, camera.pos.y, camera.pos.z - 1};
                LoadedScene().GetScene().camera = camera;
                m_sceneRenderer.SetCamera(camera);
                m_rrLifecycleEntered = true;
            }
            else if (rr.rrInputRejectionCount > m_rrLifecycleRejected &&
                     rr.reconstructionPresentation.output == Backend::Native && !rr.rrRetainedOutputVerified)
                checkpoint("input-rejected");
            break;
        case 13:
            if (!m_rrLifecycleEntered)
            {
                LoadedScene().GetScene().camera = m_rrLifecycleCamera;
                m_sceneRenderer.SetCamera(m_rrLifecycleCamera);
                m_rrLifecycleEntered = true;
            }
            else if (ready && calls >= m_rrLifecycleCalls + 2 && !rr.rrLastReset)
            {
                if (rr.rrResetCount <= m_rrLifecycleResets)
                {
                    fail("Input rejection did not reset SDK history before recovery");
                    return;
                }
                checkpoint("input-recovered");
            }
            break;
        case 14:
            if (!m_rrLifecycleEntered)
            {
                auto camera = m_sceneRenderer.GetCamera();
                camera.fov += 2;
                LoadedScene().GetScene().camera = camera;
                m_sceneRenderer.SetCamera(camera);
                m_rrLifecycleEntered = true;
                if (!invalidated())
                {
                    fail("Projection change exposed stale RR output");
                    return;
                }
            }
            else if (ready && rr.rrResetCount > m_rrLifecycleResets)
                checkpoint("projection-changed");
            break;
        case 15:
        case 16:
        case 17:
        case 18:
            if (!m_rrLifecycleEntered)
            {
                auto settings = m_sceneRenderer.GetPathTracingSettings();
                if (m_rrLifecycleStage == 15)
                    settings.samplesPerFrame = m_rrLifecycleSamplesPerFrame == 16 ? 4 : 16;
                else if (m_rrLifecycleStage == 16)
                    settings.samplesPerFrame = m_rrLifecycleSamplesPerFrame;
                else
                    settings.pixelCenterPrimary = m_rrLifecycleStage == 17 ? !m_rrLifecyclePixelCenter :
                                                                            m_rrLifecyclePixelCenter;
                m_sceneRenderer.SetPathTracingSettings(settings);
                m_rrLifecycleEntered = true;
                if (!invalidated())
                {
                    fail("Sampling change exposed stale RR output");
                    return;
                }
            }
            else if (ready && rr.rrResetCount > m_rrLifecycleResets)
            {
                static constexpr const char* names[] = {"sample-batch-changed", "sample-batch-restored",
                                                        "primary-sampling-changed", "primary-sampling-restored"};
                checkpoint(names[m_rrLifecycleStage - 15]);
            }
            break;
        case 19:
        case 20:
        {
            const UINT width = m_rrLifecycleStage == 19 ? 320 : 256;
            const UINT height = m_rrLifecycleStage == 19 ? 180 : 144;
            if (!m_rrLifecycleEntered)
            {
                m_sceneRenderer.RequestResize(width, height);
                m_rrLifecycleEntered = true;
            }
            else if (ready && context.renderWidth == width && context.renderHeight == height &&
                     rr.rrResetCount > m_rrLifecycleResets)
                checkpoint(m_rrLifecycleStage == 19 ? "resized" : "resize-restored");
            break;
        }
        case 21:
            if (!m_rrLifecycleEntered)
            {
                m_sceneRenderer.SetPathTracingAccumulationPaused(true);
                const auto path = std::filesystem::absolute(
                    m_commandLineOptions.pathTracingRrLifecycleValidationDirectory / "viewport.png");
                m_sceneRenderer.RequestScreenshot(RtPbrSurvey::ScreenshotRequest{path});
                m_rrLifecycleEntered = true;
            }
            else if (const auto result = m_sceneRenderer.ConsumeScreenshotResult())
            {
                if (!result->succeeded)
                {
                    fail(result->error);
                    return;
                }
                fprintf(m_logFile, "[PathTracingRrLifecycleComplete] checkpoints=19\n");
                fflush(m_logFile);
                DestroyWindow(Win32Application::GetHwnd());
                return;
            }
            break;
    }
    UpdateUiFrame();
    m_sceneRenderer.RunFrame([this](ID3D12GraphicsCommandList* commands) { m_imguiSystem.Render(commands); });
    ++m_rrLifecycleFrames;
    ++m_automationFrameCounter;
    if (m_d3d12InfoQueue)
        FlushD3D12DebugMessages();
    if (m_rrLifecycleFrames > 512)
        fail("Lifecycle checkpoint timed out: phase=" + rr.rrLivePhase + " failure=" + rr.rrLiveFailure +
             " calls=" + std::to_string(calls) + " completed=" + std::to_string(rr.rrCompletedCount));
}

void RtPbrSurveyApp::RunPathTracingHistoryValidation()
{
    if (m_logFile == nullptr)
    {
        OutputDebugStringA("[PathTracingHistoryFailure] -LogToFile could not be opened.\n");
        m_exitCode = 1;
        DestroyWindow(Win32Application::GetHwnd());
        return;
    }
    static constexpr const char* names[] = {
        "baseline-16",
        "paused-16",
        "resumed-32",
        "reset-paused-0",
        "reset-repeat-16",
        "batch-4-32",
        "non-accumulated-index-12",
        "non-accumulated-repeat-12",
        "fresh-32",
        "camera-changed-16",
        "camera-fresh-16",
        "light-changed-16",
        "light-fresh-16",
        "material-changed-16",
        "material-fresh-16",
        "geometry-changed-16",
        "geometry-fresh-16",
        "resize-changed-16",
        "resize-fresh-16",
    };
    static constexpr uint64_t expectedCounts[] = {
        16, 16, 32, 0, 16, 32, 3, 3, 32, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16,
    };
    static constexpr UINT expectedIndices[] = {
        16, 16, 32, 0, 16, 32, 12, 12, 32, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16,
    };
    static constexpr const char* changedReasons[] = {"Camera", "Lighting", "Material", "Scene", "Render Size"};
    static constexpr UINT stageCount = static_cast<UINT>(std::size(names));
    const auto fail = [this](const std::string& message)
    {
        m_exitCode = 1;
        fprintf(m_logFile, "[PathTracingHistoryFailure] %s\n", message.c_str());
        fflush(m_logFile);
        DestroyWindow(Win32Application::GetHwnd());
    };

    if (m_appMode != AppMode::Running || m_renderingPath != RtPbrSurveyEngine::RenderingPath::PathTracing)
    {
        fail("A running file scene with Path Tracing is required.");
        return;
    }
    if (m_pathTracingHistoryValidationCapturePending)
    {
        if (const auto result = m_sceneRenderer.ConsumeScreenshotResult())
        {
            if (!result->succeeded)
            {
                fail(result->error);
                return;
            }
            fprintf(m_logFile, "[PathTracingHistoryCapture] %s\n", names[m_pathTracingHistoryValidationStage]);
            fflush(m_logFile);
            m_pathTracingHistoryValidationCapturePending = false;
            m_pathTracingHistoryValidationEntered = false;
            ++m_pathTracingHistoryValidationStage;
            if (m_pathTracingHistoryValidationStage == stageCount)
            {
                fprintf(m_logFile, "[PathTracingHistoryComplete] captures=%u\n", stageCount);
                fflush(m_logFile);
                DestroyWindow(Win32Application::GetHwnd());
                return;
            }
        }
    }

    const UINT stage = m_pathTracingHistoryValidationStage;
    if (!m_pathTracingHistoryValidationEntered)
    {
        auto settings = m_sceneRenderer.GetPathTracingSettings();
        m_pathTracingHistoryValidationFrames = 0;
        switch (stage)
        {
            case 0:
                settings.accumulate = true;
                settings.samplesPerFrame = 1;
                settings.randomSeed = 11;
                settings.directLightingEnabled = true;
                m_sceneRenderer.SetPathTracingSettings(settings);
                m_sceneRenderer.ResetPathTracingAccumulation();
                m_sceneRenderer.SetPathTracingAccumulationPaused(false);
                break;
            case 1:
                if (settings.nrdPreview)
                {
                    const auto expectedPreview =
                        m_sceneRenderer.GetUiFrameContext().pathTracingDiagnostics.nrdFailureReason.empty()
                            ? Engine::NrdRelaxPresentationStatus::Relax
                            : Engine::NrdRelaxPresentationStatus::BackendUnavailable;
                    const auto before = m_sceneRenderer.GetPathTracingRuntimeState();
                    settings.nrdPreview = false;
                    m_sceneRenderer.SetPathTracingSettings(settings);
                    const bool native =
                        m_sceneRenderer.GetUiFrameContext().pathTracingDiagnostics.nrdPresentationStatus ==
                        Engine::NrdRelaxPresentationStatus::Native;
                    settings.nrdPreview = true;
                    m_sceneRenderer.SetPathTracingSettings(settings);
                    const auto after = m_sceneRenderer.GetPathTracingRuntimeState();
                    const bool previewMatches =
                        m_sceneRenderer.GetUiFrameContext().pathTracingDiagnostics.nrdPresentationStatus ==
                        expectedPreview;
                    if (!native || !previewMatches || before.accumulatedSampleCount != after.accumulatedSampleCount ||
                        before.frameSampleIndex != after.frameSampleIndex || before.historyValid != after.historyValid)
                    {
                        fail("Presentation-only switch changed PT history or discarded current NRD output.");
                        return;
                    }
                }
                break;
            case 2:
                m_sceneRenderer.SetPathTracingAccumulationPaused(false);
                break;
            case 3:
                m_sceneRenderer.ResetPathTracingAccumulation();
                break;
            case 4:
                m_sceneRenderer.StepPathTracingFrame();
                break;
            case 5:
                settings.samplesPerFrame = 4;
                m_sceneRenderer.SetPathTracingSettings(settings);
                if (m_sceneRenderer.GetPathTracingRuntimeState().accumulatedSampleCount != 16)
                {
                    fail("Changing sample batch size cleared history.");
                    return;
                }
                m_sceneRenderer.SetPathTracingAccumulationPaused(false);
                break;
            case 6:
                settings.accumulate = false;
                settings.samplesPerFrame = 3;
                m_sceneRenderer.SetPathTracingSettings(settings);
                m_sceneRenderer.SetPathTracingAccumulationPaused(false);
                break;
            case 7:
                m_sceneRenderer.ResetPathTracingAccumulation();
                m_sceneRenderer.SetPathTracingAccumulationPaused(false);
                break;
            case 8:
                settings.accumulate = true;
                settings.samplesPerFrame = 1;
                m_sceneRenderer.SetPathTracingSettings(settings);
                m_sceneRenderer.ResetPathTracingAccumulation();
                m_sceneRenderer.SetPathTracingAccumulationPaused(false);
                break;
            case 9:
            {
                auto& camera = LoadedScene().GetScene().camera;
                const float originalLensShift = camera.lensShiftX;
                if (Engine::EffectivePathTracingBackend(settings.reconstructionBackend, settings.nrdPreview) ==
                    Engine::PathTracingReconstructionBackend::Native)
                {
                    settings.resetSamplingSequenceOnCameraMotion = false;
                    m_sceneRenderer.SetPathTracingSettings(settings);
                    camera.lensShiftX = originalLensShift + 0.06f;
                    m_sceneRenderer.SetCamera(camera);
                    const auto& reset = m_sceneRenderer.GetPathTracingRuntimeState();
                    if (reset.accumulatedSampleCount != 0 || reset.frameSampleIndex != expectedIndices[8] ||
                        reset.historyValid)
                    {
                        fail("Camera change did not clear accumulation while preserving the sample sequence.");
                        return;
                    }

                    // The captured checkpoint compares against a manual reset using the same sequence.
                    settings.resetSamplingSequenceOnCameraMotion = true;
                    m_sceneRenderer.SetPathTracingSettings(settings);
                }
                camera.lensShiftX = originalLensShift + 0.12f;
                m_sceneRenderer.SetCamera(camera);
                m_sceneRenderer.SetPathTracingAccumulationPaused(false);
                break;
            }
            case 11:
            {
                m_lightingParams = m_sceneRenderer.GetLightingParams();
                RtPbrSurvey::DirectLight light;
                light.id = 31;
                light.direction = {0.0f, -1.0f, 0.0f};
                light.color = {0.2f, 0.5f, 1.0f};
                light.intensity = 0.7f;
                m_lightingParams.lights.push_back(light);
                m_lightingParams.primaryShadowLightId = light.id;
                m_sceneRenderer.SetLightingParams(m_lightingParams);
                m_sceneRenderer.SetPathTracingAccumulationPaused(false);
                break;
            }
            case 13:
            {
                auto& materials = LoadedScene().GetMesh().materials;
                if (materials.empty())
                {
                    fail("Material mutation requires a receiver material.");
                    return;
                }
                auto& material = materials[0];
                material.roughnessFactor = 0.25f;
                material.metallicFactor = 0.5f;
                RtPbrSurveyEngine::MaterialParams params;
                params.roughnessFactor = material.roughnessFactor;
                params.metallicFactor = material.metallicFactor;
                params.ambientOcclusionFactor = material.ambientOcclusionFactor;
                params.emissiveScale = material.emissiveScale;
                m_sceneRenderer.SetMaterialParams(0, params);
                m_sceneRenderer.SetPathTracingAccumulationPaused(false);
                break;
            }
            case 15:
            {
                auto& scene = LoadedScene().GetScene();
                if (scene.instances.empty())
                {
                    fail("Geometry mutation requires a receiver instance.");
                    return;
                }
                scene.instances[0].world._14 += 0.75f;
                scene.instances[0].prevWorld = scene.instances[0].world;
                m_sceneRenderer.SetScene(scene);
                m_sceneRenderer.SetPathTracingAccumulationPaused(false);
                break;
            }
            case 17:
                m_sceneRenderer.RequestResize(1280, 720);
                m_sceneRenderer.SetPathTracingAccumulationPaused(false);
                break;
            case 10:
            case 12:
            case 14:
            case 16:
            case 18:
                m_sceneRenderer.ResetPathTracingAccumulation();
                m_sceneRenderer.SetPathTracingAccumulationPaused(false);
                break;
        }
        if (stage >= 9 && stage != 17)
        {
            const auto& reset = m_sceneRenderer.GetPathTracingRuntimeState();
            if (reset.accumulatedSampleCount != 0 || reset.frameSampleIndex != 0 || reset.historyValid)
            {
                fail("Changed state did not invalidate CPU history.");
                return;
            }
            const char* expectedReason = stage % 2 == 1 ? changedReasons[(stage - 9) / 2] : "Manual";
            if (std::string(reset.ResetReasonText()) != expectedReason)
            {
                fail("Mutation did not report the expected immediate reset reason.");
                return;
            }
        }
        m_pathTracingHistoryValidationEntryResetReason =
            stage == 17 ? "Pending Resize" : m_sceneRenderer.GetPathTracingRuntimeState().ResetReasonText();
        m_pathTracingHistoryValidationEntered = true;
    }

    if (!m_pathTracingHistoryValidationCapturePending)
    {
        const auto& state = m_sceneRenderer.GetPathTracingRuntimeState();
        if (stage == 4 && m_pathTracingHistoryValidationFrames >= 1 && m_pathTracingHistoryValidationFrames <= 4)
        {
            const UINT expected = m_pathTracingHistoryValidationFrames <= 2 ? 1u : 2u;
            if (!state.accumulationPaused || state.stepPending ||
                state.accumulatedSampleCount != expected || state.frameSampleIndex != expected)
            {
                fail("A paused step must commit exactly one frame and remain paused.");
                return;
            }
            if (m_pathTracingHistoryValidationFrames == 2)
            {
                m_sceneRenderer.StepPathTracingFrame();
            }
            if (m_pathTracingHistoryValidationFrames == 4)
            {
                m_sceneRenderer.SetPathTracingAccumulationPaused(false);
            }
        }
        const bool nonAccumulated = stage == 6 || stage == 7;
        const bool holdPaused = stage == 1 || stage == 3;
        bool ready = false;
        if (holdPaused)
        {
            if (!state.accumulationPaused || state.accumulatedSampleCount != expectedCounts[stage] ||
                state.frameSampleIndex != expectedIndices[stage])
            {
                fail("Paused count or sample index changed.");
                return;
            }
            ready = m_pathTracingHistoryValidationFrames >= 3;
        }
        else if (nonAccumulated)
        {
            ready = m_pathTracingHistoryValidationFrames == 4;
        }
        else
        {
            if (state.accumulatedSampleCount > expectedCounts[stage])
            {
                fail("Accumulated count exceeded checkpoint target.");
                return;
            }
            ready = state.accumulatedSampleCount == expectedCounts[stage] &&
                    (stage < 9 || m_pathTracingHistoryValidationFrames > 0);
        }
        if (ready)
        {
            if (state.accumulatedSampleCount != expectedCounts[stage] ||
                state.frameSampleIndex != expectedIndices[stage] ||
                state.historyValid != (!nonAccumulated && stage != 3))
            {
                fail("Checkpoint count/index/validity differs from expected state.");
                return;
            }
            m_sceneRenderer.SetPathTracingAccumulationPaused(true);
            const auto context = m_sceneRenderer.GetUiFrameContext();
            if (stage >= 9)
            {
                const char* expectedReason = stage % 2 == 1 ? changedReasons[(stage - 9) / 2] : "Manual";
                const bool materialTableRefresh =
                    stage == 13 && state.lastResetReason == RtPbrSurveyEngine::PathTracingResetReason::Scene;
                if ((!materialTableRefresh && std::string(state.ResetReasonText()) != expectedReason) ||
                    (stage >= 17 && (context.renderWidth != 1280 || context.renderHeight != 720)))
                {
                    fail("Changed-state reset reason or resized resource dimensions differ from request.");
                    return;
                }
            }
            const auto path = std::filesystem::absolute(m_commandLineOptions.pathTracingHistoryValidationDirectory /
                                                        (std::string(names[stage]) + ".ptbuf"));
            const nlohmann::json record = {
                {"case", names[stage]},
                {"path", path.string()},
                {"resource",
                 m_commandLineOptions.debugPreviewResourceName.empty() ? "PathTracing.Accumulation"
                                                                       : m_commandLineOptions.debugPreviewResourceName},
                {"accumulatedSamples", state.accumulatedSampleCount},
                {"frameSampleIndex", state.frameSampleIndex},
                {"historyValid", state.historyValid},
                {"paused", state.accumulationPaused},
                {"resetReason", state.ResetReasonText()},
                {"entryResetReason", m_pathTracingHistoryValidationEntryResetReason},
                {"renderWidth", context.renderWidth},
                {"renderHeight", context.renderHeight},
                {"randomSeed", m_sceneRenderer.GetPathTracingSettings().randomSeed},
                {"samplesPerFrame", m_sceneRenderer.GetPathTracingSettings().samplesPerFrame},
            };
            fprintf(m_logFile, "[PathTracingHistory] %s\n", record.dump().c_str());
            fflush(m_logFile);
            RtPbrSurvey::ScreenshotRequest request = {path};
            request.debugResourceName = m_commandLineOptions.debugPreviewResourceName.empty()
                                            ? "PathTracing.Accumulation"
                                            : m_commandLineOptions.debugPreviewResourceName;
            m_sceneRenderer.RequestScreenshot(std::move(request));
            m_pathTracingHistoryValidationCapturePending = true;
        }
    }

    UpdateUiFrame();
    m_sceneRenderer.RunFrame([this](ID3D12GraphicsCommandList* commandList) { m_imguiSystem.Render(commandList); });
    ++m_pathTracingHistoryValidationFrames;
    ++m_automationFrameCounter;
    if (m_d3d12InfoQueue)
    {
        FlushD3D12DebugMessages();
    }
    if (m_pathTracingHistoryValidationFrames > 256)
    {
        fail("Checkpoint did not complete within 256 frames.");
    }
}

void RtPbrSurveyApp::RunPathTracingRrRecoveryValidation()
{
    using Backend = Engine::PathTracingReconstructionBackend;
    using Fault = Engine::RrRecoveryFault;
    static constexpr Fault faults[] = {Fault::InputOne,
                                       Fault::InputAll,
                                       Fault::OutputNonfinite,
                                       Fault::OutputIncomplete,
                                       Fault::StaleInput,
                                       Fault::StaleOutput,
                                       Fault::SdkPostRecordFailure};
    static constexpr const char* names[] = {"input-one",
                                            "input-all",
                                            "output-nonfinite",
                                            "output-incomplete",
                                            "stale-input",
                                            "stale-output",
                                            "sdk-post-record"};
    const auto fail = [this](const std::string& reason)
    {
        if (m_logFile)
        {
            fprintf(m_logFile, "[RrRecoveryFailure] stage=%u %s\n", m_rrLifecycleStage, reason.c_str());
            fflush(m_logFile);
        }
        m_exitCode = 1;
        DestroyWindow(Win32Application::GetHwnd());
    };
    if (!m_logFile || m_appMode != AppMode::Running || m_renderingPath != RtPbrSurveyEngine::RenderingPath::PathTracing)
    {
        fail("Running PT scene and log are required");
        return;
    }
    const auto context = m_sceneRenderer.GetUiFrameContext();
    const auto rr = context.pathTracingDiagnostics;
    const auto base = m_rrRecoveryBaseline;
    const uint64_t calls = context.rayReconstructionDiagnostics.nativeEvaluateCallCount;
    const bool pinned =
        rr.rrRetainedOutputVerified && rr.rrLivePhase == "retained-output-ready" && rr.rrFinalFence == 0;
    auto& engine = m_sceneRenderer.EngineForDebugTools();
    const auto pause = [&](bool enabled) { m_sceneRenderer.SetPathTracingAccumulationPaused(enabled); };
    const auto advance = [&](UINT stage)
    {
        m_rrLifecycleStage = stage;
        m_rrLifecycleFrames = 0;
        m_rrLifecycleEntered = false;
    };
    bool diagnosticStop = false;
    const auto record = [&](const std::string& name)
    {
        const nlohmann::json row = {
            {"case", name},
            {"completed", rr.rrCompletedCount},
            {"calls", calls},
            {"inputRejected", rr.rrInputRejectionCount},
            {"outputRejected", rr.rrOutputRejected},
            {"sdkFailures", rr.rrSdkFailures},
            {"cancelled", rr.rrCancelledCount},
            {"resets", rr.rrResetCount},
            {"published", rr.rrRetainedFrameId},
            {"serial", rr.rrProductionSerial},
            {"writingSlot", rr.rrWritingSlot},
            {"publishedSlot", rr.rrPublishedSlot},
            {"fence", rr.rrFinalFence},
            {"dirty", rr.rrHistoryDirty},
            {"lastReset", rr.rrLastReset},
            {"verified", rr.rrRetainedOutputVerified},
            {"retainedAgeMs", rr.rrRetainedAgeMs},
            {"phase", rr.rrLivePhase},
            {"failure", rr.rrLiveFailure},
            {"output", Engine::PathTracingReconstructionBackendName(rr.reconstructionPresentation.output)},
            {"width", context.renderWidth},
            {"height", context.renderHeight}};
        fprintf(m_logFile, "[RrRecovery] %s\n", row.dump().c_str());
        fflush(m_logFile);
        ++m_rrRecoveryCheckpointCount;
        diagnosticStop = m_commandLineOptions.pathTracingRrRecoveryMaxCheckpoints != 0 &&
                         m_rrRecoveryCheckpointCount >= m_commandLineOptions.pathTracingRrRecoveryMaxCheckpoints;
        m_rrRecoveryBaseline = rr;
        m_rrLifecycleCalls = calls;
    };
    const auto capture = [&](const char* suffix)
    {
        if (!m_rrLifecycleEntered)
        {
            RtPbrSurvey::ScreenshotRequest request;
            request.path = std::filesystem::absolute(m_commandLineOptions.pathTracingRrRecoveryValidationDirectory /
                                                     (std::string(names[m_rrLifecycleCapture]) + suffix + ".ptbuf"));
            request.debugResourceName =
                rr.rrPublishedSlot == 0 ? "PathTracing.RrOutput" : "PathTracing.RrOutputAlternate";
            m_sceneRenderer.RequestScreenshot(request);
            m_rrLifecycleEntered = true;
        }
        else if (const auto result = m_sceneRenderer.ConsumeScreenshotResult())
        {
            if (!result->succeeded)
                throw std::runtime_error("Recovery capture failed: " + result->error);
            return true;
        }
        return false;
    };
    const auto select = [&](Backend backend)
    {
        auto settings = m_sceneRenderer.GetPathTracingSettings();
        settings.reconstructionBackend = backend;
        settings.nrdPreview = backend == Backend::Nrd;
        m_sceneRenderer.SetPathTracingSettings(settings);
    };
    switch (m_rrLifecycleStage)
    {
        case 0:
            if (rr.rrCompletedCount >= 3)
            {
                pause(true);
                advance(1);
            }
            break;
        case 1:
            if (pinned)
            {
                record("baseline");
                advance(2);
            }
            break;
        case 2:
            if (!pinned || calls != m_rrLifecycleCalls || rr.rrRetainedFrameId != base.rrRetainedFrameId)
            {
                fail("Paused production changed");
                return;
            }
            if (m_rrLifecycleFrames >= 3 && capture("-before"))
            {
                record(std::string("armed-") + names[m_rrLifecycleCapture]);
                engine.SetRrRecoveryFault(faults[m_rrLifecycleCapture]);
                pause(false);
                advance(3);
            }
            break;
        case 3:
        case 5:
        case 10:
        case 17:
        case 22:
        case 27:
            if (rr.rrFinalFence != 0)
            {
                if (rr.rrWritingSlot == rr.rrPublishedSlot && rr.rrRetainedOutputVerified)
                {
                    fail("In-flight SDK targets its published allocation");
                    return;
                }
                pause(true);
                advance(m_rrLifecycleStage + 1);
            }
            break;
        case 4:
            if (rr.rrFinalFence == 0 && rr.rrLivePhase == "retained-output-rejected")
            {
                const unsigned int fault = static_cast<unsigned int>(faults[m_rrLifecycleCapture]);
                const bool input = fault == 1 || fault == 2 || fault == 5;
                const bool output = fault == 3 || fault == 4 || fault == 6;
                if (rr.rrCompletedCount != base.rrCompletedCount || rr.rrRetainedFrameId != base.rrRetainedFrameId ||
                    !rr.rrRetainedOutputVerified || !rr.rrHistoryDirty || rr.rrLiveFailure.empty() ||
                    rr.rrInputRejectionCount != base.rrInputRejectionCount + (input ? 1 : 0) ||
                    rr.rrOutputRejected != base.rrOutputRejected + (output ? 1 : 0) ||
                    rr.rrSdkFailures != base.rrSdkFailures + (fault == 7 ? 1 : 0) || calls != m_rrLifecycleCalls + 1 ||
                    rr.rrProductionSerial != base.rrProductionSerial + 1 ||
                    rr.rrPublishedSlot != base.rrPublishedSlot || rr.rrRetainedAgeMs < base.rrRetainedAgeMs)
                {
                    fail("Rejected packet published, lost its retained output, or changed unexpected counters");
                    return;
                }
                if (capture("-after"))
                {
                    record(std::string("rejected-") + names[m_rrLifecycleCapture]);
                    engine.SetRrRecoveryFault(Fault::None);
                    pause(false);
                    advance(5);
                }
            }
            break;
        case 6:
            if (pinned)
            {
                if (rr.rrCompletedCount != base.rrCompletedCount + 1 || !rr.rrLastReset || rr.rrHistoryDirty ||
                    rr.rrResetCount != base.rrResetCount + 1 || calls != m_rrLifecycleCalls + 1)
                {
                    fail("Rejected SDK history did not recover with exactly one reset publication");
                    return;
                }
                record(std::string("recovered-") + names[m_rrLifecycleCapture]);
                if (++m_rrLifecycleCapture < std::size(faults))
                    advance(2);
                else
                {
                    pause(false);
                    advance(8);
                }
            }
            break;
        case 8:
            if (rr.rrFinalFence != 0)
            {
                m_sceneRenderer.ResetPathTracingAccumulation();
                pause(true);
                advance(9);
            }
            break;
        case 9:
            if (rr.rrFinalFence == 0 && !rr.rrRetainedOutputVerified)
            {
                if (rr.rrCancelledCount != base.rrCancelledCount + 1 || rr.rrCompletedCount != base.rrCompletedCount ||
                    !rr.rrHistoryDirty || calls != m_rrLifecycleCalls + 1)
                {
                    fail("Epoch cancellation committed old output or recycled in-flight work");
                    return;
                }
                record("epoch-cancelled");
                pause(false);
                advance(10);
            }
            break;
        case 11:
        case 18:
        case 23:
        case 28:
            if (pinned)
            {
                if (!rr.rrLastReset || rr.rrHistoryDirty || rr.rrCompletedCount != base.rrCompletedCount + 1)
                {
                    fail("Discontinuity reused stale SDK history");
                    return;
                }
                if (m_rrLifecycleStage == 11)
                {
                    record("epoch-recovered");
                    select(Backend::Native);
                    advance(14);
                }
                else if (m_rrLifecycleStage == 18)
                {
                    record("rr-restored");
                    pause(false);
                    advance(19);
                }
                else if (m_rrLifecycleStage == 23)
                {
                    record("resized-recovered");
                    m_sceneRenderer.RequestResize(256, 144);
                    advance(26);
                }
                else
                {
                    record("resize-restored");
                    fprintf(m_logFile, "[RrRecoveryComplete] passed=true\n");
                    fflush(m_logFile);
                    DestroyWindow(Win32Application::GetHwnd());
                    return;
                }
            }
            break;
        case 14:
        case 15:
            if (calls != m_rrLifecycleCalls || rr.reconstructionPresentation.output == Backend::Rr ||
                rr.rrRetainedOutputVerified)
            {
                fail("Backend switch retained or executed RR");
                return;
            }
            if (m_rrLifecycleFrames >= 3)
            {
                record(m_rrLifecycleStage == 14 ? "native" : "nrd-selected");
                if (m_rrLifecycleStage == 14)
                {
                    select(Backend::Nrd);
                    advance(15);
                }
                else
                {
                    select(Backend::Rr);
                    pause(false);
                    advance(17);
                }
            }
            break;
        case 19:
            if (rr.rrFinalFence != 0)
            {
                // Invalidate while pending, before a paused frame can publish the packet.
                m_sceneRenderer.RequestResize(320, 180);
                pause(true);
                advance(21);
            }
            break;
        case 21:
            if (context.renderWidth == 320 && context.renderHeight == 180 && rr.rrFinalFence == 0 &&
                !rr.rrRetainedOutputVerified)
            {
                if (rr.rrCancelledCount != base.rrCancelledCount + 1 || rr.rrCompletedCount != base.rrCompletedCount)
                {
                    fail("In-flight resize published old packet");
                    return;
                }
                record("resize-cancelled");
                pause(false);
                advance(22);
            }
            break;
        case 26:
            if (context.renderWidth == 256 && context.renderHeight == 144 && !rr.rrRetainedOutputVerified)
            {
                if (calls != m_rrLifecycleCalls)
                {
                    fail("Paused resize unexpectedly evaluated RR");
                    return;
                }
                record("resize-invalidated");
                pause(false);
                advance(27);
            }
            break;
    }
    if (diagnosticStop)
    {
        fprintf(m_logFile,
                "[RrRecoveryComplete] passed=true diagnosticOnly=true checkpoints=%u\n",
                m_rrRecoveryCheckpointCount);
        fflush(m_logFile);
        DestroyWindow(Win32Application::GetHwnd());
        return;
    }
    UpdateUiFrame();
    m_sceneRenderer.RunFrame([this](ID3D12GraphicsCommandList* commands) { m_imguiSystem.Render(commands); });
    ++m_rrLifecycleFrames;
    if (m_d3d12InfoQueue)
        FlushD3D12DebugMessages();
    if (m_rrLifecycleFrames > 256)
        fail("Recovery checkpoint timed out: " + rr.rrLivePhase + " " + rr.rrLiveFailure);
}

void RtPbrSurveyApp::RunPathTracingRrRegressionValidation()
{
    using Backend = Engine::PathTracingReconstructionBackend;
    using Fault = Engine::RrRecoveryFault;
    enum class Action
    {
        Steady,
        CameraTranslation,
        CameraRotation,
        ObjectTranslation,
        ObjectRotation,
        Projection,
        SamplesFour,
        SamplesOne,
        Jitter,
        Center,
        Reload,
        Infinity,
        Huge,
        Native,
        Nrd,
        RrReturn
    };
    struct Step
    {
        const char* name;
        Action action;
        bool reset = false;
    };
    static constexpr Step steps[] = {{"baseline", Action::Steady},
                                     {"camera-translation", Action::CameraTranslation},
                                     {"camera-stop", Action::Steady},
                                     {"camera-rotation", Action::CameraRotation},
                                     {"camera-rotation-stop", Action::Steady},
                                     {"object-translation", Action::ObjectTranslation},
                                     {"object-stop", Action::Steady},
                                     {"object-rotation", Action::ObjectRotation},
                                     {"object-rotation-stop", Action::Steady},
                                     {"projection", Action::Projection, true},
                                     {"sample-four", Action::SamplesFour, true},
                                     {"sample-one", Action::SamplesOne, true},
                                     {"jitter-primary", Action::Jitter, true},
                                     {"center-primary", Action::Center, true},
                                     {"scene-reload", Action::Reload, true},
                                     {"input-infinity", Action::Infinity},
                                     {"recover-infinity", Action::Steady, true},
                                     {"input-huge", Action::Huge},
                                     {"recover-huge", Action::Steady, true},
                                     {"native", Action::Native},
                                     {"nrd", Action::Nrd},
                                     {"rr-return", Action::RrReturn, true}};
    const auto fail = [this](const std::string& reason)
    {
        if (m_logFile)
        {
            fprintf(m_logFile,
                    "[RrRegressionFailure] step=%u phase=%u %s\n",
                    m_rrRegressionStep,
                    m_rrRegressionPhase,
                    reason.c_str());
            fflush(m_logFile);
        }
        m_exitCode = 1;
        DestroyWindow(Win32Application::GetHwnd());
    };
    if (!m_logFile || m_appMode != AppMode::Running || LoadedScene().GetScene().instances.size() != 1)
    {
        fail("Requires a running single-instance scene and log");
        return;
    }
    const auto context = m_sceneRenderer.GetUiFrameContext();
    const auto rr = context.pathTracingDiagnostics;
    const auto base = m_rrRecoveryBaseline;
    const uint64_t calls = context.rayReconstructionDiagnostics.nativeEvaluateCallCount;
    auto& engine = m_sceneRenderer.EngineForDebugTools();
    const auto pause = [&](bool enabled) { m_sceneRenderer.SetPathTracingAccumulationPaused(enabled); };
    const Step& step = steps[m_rrRegressionStep];
    const bool fault = step.action == Action::Infinity || step.action == Action::Huge;
    const bool otherBackend = step.action == Action::Native || step.action == Action::Nrd;
    const bool pinned =
        rr.rrRetainedOutputVerified && rr.rrFinalFence == 0 && rr.rrLivePhase == "retained-output-ready";
    if (m_rrRegressionPhase == 0)
    {
        if (m_rrRegressionStep == 0 && !pinned)
        {
            if (rr.rrCompletedCount >= 3)
                pause(true);
        }
        else
        {
            if (!rr.nrdPreviewBuilt)
            {
                fail("Regression requires an NRD+RR SDK build");
                return;
            }
            m_rrRecoveryBaseline = rr;
            m_rrLifecycleCalls = calls;
            m_rrLifecycleFrames = 0;
            m_rrLifecycleCapture = 0;
            m_rrLifecycleEntered = false;
            auto settings = m_sceneRenderer.GetPathTracingSettings();
            engine.SetRrRecoveryFault(Fault::None);
            if (step.action == Action::Projection)
            {
                auto camera = m_sceneRenderer.GetCamera();
                camera.fov += 2;
                LoadedScene().GetScene().camera = camera;
                m_sceneRenderer.SetCamera(camera);
            }
            else if (step.action == Action::SamplesFour || step.action == Action::SamplesOne)
                settings.samplesPerFrame = step.action == Action::SamplesFour ? 4 : 1;
            else if (step.action == Action::Jitter || step.action == Action::Center)
                settings.pixelCenterPrimary = step.action == Action::Center;
            else if (step.action == Action::Reload)
            {
                auto* scene = dynamic_cast<Engine::SceneDocumentRuntimeScene*>(&LoadedScene());
                std::string error;
                if (!scene || !scene->LoadFromFile(&error))
                {
                    fail("Scene reload failed: " + error);
                    return;
                }
                m_sceneRenderer.ReloadSceneResources(scene->GetScene());
                m_sceneRenderer.SetCamera(scene->GetScene().camera);
            }
            else if (step.action == Action::Infinity || step.action == Action::Huge)
                engine.SetRrRecoveryFault(step.action == Action::Infinity ? Fault::InputInfinity : Fault::InputHuge);
            else if (otherBackend || step.action == Action::RrReturn)
            {
                settings.reconstructionBackend = step.action == Action::Nrd      ? Backend::Nrd
                                                 : step.action == Action::Native ? Backend::Native
                                                                                 : Backend::Rr;
                settings.nrdPreview = step.action == Action::Nrd;
                settings.samplesPerFrame = 1;
                settings.pixelCenterPrimary = true;
            }
            m_sceneRenderer.SetPathTracingSettings(settings);
            pause(false);
            m_rrRegressionPhase = 1;
        }
    }
    else if (m_rrRegressionPhase == 1)
    {
        bool finish = false;
        if (otherBackend)
        {
            if (calls != m_rrLifecycleCalls || rr.reconstructionPresentation.output == Backend::Rr)
            {
                fail("Non-RR backend executed or selected RR");
                return;
            }
            finish =
                m_rrLifecycleFrames >= 8 && (step.action == Action::Native ||
                                             (rr.nrdEvaluationRecorded && rr.nrdRecordedDispatches > 0 &&
                                              rr.nrdPresentationStatus == Engine::NrdRelaxPresentationStatus::Relax));
        }
        else if (fault || step.reset)
            finish = rr.rrFinalFence != 0 && calls > m_rrLifecycleCalls;
        else
            finish = rr.rrCompletedCount >= base.rrCompletedCount + 4;
        if (finish)
        {
            pause(true);
            m_rrRegressionPhase = 2;
        }
    }
    else if (m_rrRegressionPhase == 2)
    {
        const bool settled =
            otherBackend || (fault ? rr.rrFinalFence == 0 && rr.rrLivePhase == "retained-output-rejected" : pinned);
        if (settled)
        {
            if (!otherBackend)
            {
                if (rr.rrCancelledCount != base.rrCancelledCount || rr.rrOutputRejected != base.rrOutputRejected ||
                    rr.rrSdkFailures != base.rrSdkFailures ||
                    rr.rrInputRejectionCount != base.rrInputRejectionCount + (fault ? 1 : 0))
                {
                    fail("Unexpected rejection/cancellation in valid regression production");
                    return;
                }
                if (fault)
                {
                    if (rr.rrCompletedCount != base.rrCompletedCount ||
                        rr.rrRetainedFrameId != base.rrRetainedFrameId || !rr.rrHistoryDirty)
                    {
                        fail("Nonfinite/huge input was published");
                        return;
                    }
                }
                else if (rr.rrHistoryDirty || (step.reset ? !rr.rrLastReset || rr.rrResetCount != base.rrResetCount + 1
                                                          : rr.rrResetCount != base.rrResetCount))
                {
                    fail("Motion reset history or discontinuity failed to reset");
                    return;
                }
            }
            m_rrRegressionPhase = 3;
            m_rrLifecycleCapture = 0;
            m_rrLifecycleEntered = false;
        }
    }
    else if (m_rrRegressionPhase == 3)
    {
        static constexpr const char* resources[] = {"PathTracing.RrMotion",
                                                    "PathTracing.DenoiserPrimaryPosition",
                                                    "PathTracing.RrColor",
                                                    "PathTracing.CurrentFrameRadiance"};
        if (!m_rrLifecycleEntered)
        {
            RtPbrSurvey::ScreenshotRequest request;
            request.path = std::filesystem::absolute(
                m_commandLineOptions.pathTracingRrRegressionValidationDirectory /
                (std::string(step.name) + "-" + std::to_string(m_rrLifecycleCapture) + ".ptbuf"));
            if (m_rrLifecycleCapture < 4)
                request.debugResourceName = resources[m_rrLifecycleCapture];
            else
                request.debugResourceName = step.action == Action::Nrd      ? "PathTracing.NrdSceneColor"
                                            : step.action == Action::Native ? "PathTracing.SceneColor"
                                            : rr.rrPublishedSlot == 0       ? "PathTracing.RrOutput"
                                                                            : "PathTracing.RrOutputAlternate";
            m_sceneRenderer.RequestScreenshot(request);
            m_rrLifecycleEntered = true;
        }
        else if (const auto result = m_sceneRenderer.ConsumeScreenshotResult())
        {
            if (!result->succeeded)
            {
                fail("Regression capture failed: " + result->error);
                return;
            }
            m_rrLifecycleEntered = false;
            if (++m_rrLifecycleCapture == 5)
            {
                const nlohmann::json row = {
                    {"case", step.name},
                    {"calls", calls},
                    {"completed", rr.rrCompletedCount},
                    {"resets", rr.rrResetCount},
                    {"lastReset", rr.rrLastReset},
                    {"cancelled", rr.rrCancelledCount},
                    {"inputRejected", rr.rrInputRejectionCount},
                    {"outputRejected", rr.rrOutputRejected},
                    {"sdkFailures", rr.rrSdkFailures},
                    {"dirty", rr.rrHistoryDirty},
                    {"published", rr.rrRetainedFrameId},
                    {"nrdRecorded", rr.nrdEvaluationRecorded},
                    {"nrdDispatches", rr.nrdRecordedDispatches},
                    {"output", Engine::PathTracingReconstructionBackendName(rr.reconstructionPresentation.output)},
                    {"samples", m_sceneRenderer.GetPathTracingSettings().samplesPerFrame},
                    {"pixelCenter", m_sceneRenderer.GetPathTracingSettings().pixelCenterPrimary}};
                fprintf(m_logFile, "[RrRegression] %s\n", row.dump().c_str());
                fflush(m_logFile);
                if (++m_rrRegressionStep == std::size(steps))
                {
                    fprintf(m_logFile, "[RrRegressionComplete] passed=true\n");
                    fflush(m_logFile);
                    DestroyWindow(Win32Application::GetHwnd());
                    return;
                }
                m_rrRegressionPhase = 0;
                m_rrLifecycleFrames = 0;
            }
        }
    }
    if (m_rrRegressionPhase == 1)
    {
        if (step.action == Action::CameraTranslation || step.action == Action::CameraRotation)
        {
            auto camera = m_sceneRenderer.GetCamera();
            if (step.action == Action::CameraTranslation)
            {
                camera.pos.x += .004f;
                camera.gazePoint.x += .004f;
            }
            else
                camera.gazePoint.x += .006f;
            LoadedScene().GetScene().camera = camera;
            m_sceneRenderer.SetCamera(camera);
        }
        else if (step.action == Action::ObjectTranslation || step.action == Action::ObjectRotation)
        {
            auto& instance = LoadedScene().GetScene().instances.front();
            instance.prevWorld = instance.world;
            const auto world = DirectX::XMMatrixTranspose(DirectX::XMLoadFloat4x4(&instance.world));
            DirectX::XMMATRIX moved;
            if (step.action == Action::ObjectTranslation)
                moved = world * DirectX::XMMatrixTranslation(.004f, 0, 0);
            else
            {
                DirectX::XMFLOAT4X4 rowWorld;
                DirectX::XMStoreFloat4x4(&rowWorld, world);
                moved = world * DirectX::XMMatrixTranslation(-rowWorld._41, -rowWorld._42, -rowWorld._43) *
                        DirectX::XMMatrixRotationY(.008f) *
                        DirectX::XMMatrixTranslation(rowWorld._41, rowWorld._42, rowWorld._43);
            }
            DirectX::XMStoreFloat4x4(&instance.world, DirectX::XMMatrixTranspose(moved));
        }
    }
    UpdateUiFrame();
    m_sceneRenderer.RunFrame([this](ID3D12GraphicsCommandList* commands) { m_imguiSystem.Render(commands); });
    ++m_rrLifecycleFrames;
    if (m_d3d12InfoQueue)
        FlushD3D12DebugMessages();
    if (m_rrLifecycleFrames > 512)
        fail(std::string("Regression timed out: ") + step.name + " phase=" + rr.rrLivePhase +
             " issue=" + rr.rrLiveFailure);
}

void RtPbrSurveyApp::RunPathTracingRrComparisonCapture()
{
    const auto context = m_sceneRenderer.GetUiFrameContext();
    const auto& rr = context.pathTracingDiagnostics;
    const auto fail = [this](const char* reason)
    {
        if (m_logFile)
        {
            fprintf(m_logFile, "[RrComparisonFailure] %s\n", reason);
            fflush(m_logFile);
        }
        m_exitCode = 1;
        DestroyWindow(Win32Application::GetHwnd());
    };
    if (!m_logFile || rr.rrInputRejectionCount || rr.rrOutputRejected || rr.rrSdkFailures || rr.rrCancelledCount)
    {
        fail("Comparison requires successful verified packets");
        return;
    }
    if (m_rrLifecycleStage == 0)
    {
        m_sceneRenderer.SetPathTracingAccumulationPaused(false);
        m_rrLifecycleStage = 1;
    }
    else if (m_rrLifecycleStage == 1 && rr.rrFinalFence != 0)
    {
        // Serial mode may still be admitting input; its retained evaluate drains while paused.
        m_sceneRenderer.SetPathTracingAccumulationPaused(true);
        m_rrLifecycleStage = 2;
    }
    else if (m_rrLifecycleStage == 2 && rr.rrRetainedOutputVerified && rr.rrLivePhase == "retained-output-ready" &&
             rr.rrFinalFence == 0)
    {
        if (++m_rrComparisonProduction != rr.rrCompletedCount || rr.rrResetCount != 1)
        {
            fail("Comparison mixed production counts or reset history");
            return;
        }
        if (m_rrComparisonProduction == 16)
            m_rrLifecycleStage = 3;
        else
        {
            if (m_commandLineOptions.pathTracingRrComparisonCamera)
            {
                auto camera = m_sceneRenderer.GetCamera();
                camera.pos.x += .02f;
                LoadedScene().GetScene().camera = camera;
                m_sceneRenderer.SetCamera(camera);
            }
            m_sceneRenderer.SetPathTracingAccumulationPaused(false);
            m_rrLifecycleStage = 1;
        }
    }
    else if (m_rrLifecycleStage == 3)
    {
        static constexpr const char* inputs[] = {"PathTracing.RrColor",
                                                 "PathTracing.RrDiffuseAlbedo",
                                                 "PathTracing.RrSpecularAlbedo",
                                                 "PathTracing.RrNormal",
                                                 "PathTracing.RrRoughness",
                                                 "PathTracing.RrLinearDepth",
                                                 "PathTracing.RrMotion",
                                                 "PathTracing.RrHitDistance"};
        if (!m_rrLifecycleEntered)
        {
            RtPbrSurvey::ScreenshotRequest request;
            request.path = std::filesystem::absolute(m_commandLineOptions.pathTracingRrComparisonCaptureDirectory /
                                                     ("signal-" + std::to_string(m_rrLifecycleCapture) + ".ptbuf"));
            request.debugResourceName = m_rrLifecycleCapture < 8  ? inputs[m_rrLifecycleCapture]
                                        : rr.rrPublishedSlot == 0 ? "PathTracing.RrOutput"
                                                                  : "PathTracing.RrOutputAlternate";
            m_sceneRenderer.RequestScreenshot(request);
            m_rrLifecycleEntered = true;
        }
        else if (const auto result = m_sceneRenderer.ConsumeScreenshotResult())
        {
            if (!result->succeeded)
            {
                fail(result->error.c_str());
                return;
            }
            m_rrLifecycleEntered = false;
            if (++m_rrLifecycleCapture == 9)
            {
                fprintf(m_logFile,
                        "[RrComparisonComplete] outputs=%llu calls=%llu reset=%llu\n",
                        static_cast<unsigned long long>(rr.rrCompletedCount),
                        static_cast<unsigned long long>(context.rayReconstructionDiagnostics.nativeEvaluateCallCount),
                        static_cast<unsigned long long>(rr.rrResetCount));
                fflush(m_logFile);
                DestroyWindow(Win32Application::GetHwnd());
                return;
            }
        }
    }
    UpdateUiFrame();
    m_sceneRenderer.RunFrame([this](ID3D12GraphicsCommandList* commands) { m_imguiSystem.Render(commands); });
    if (m_d3d12InfoQueue)
        FlushD3D12DebugMessages();
    if (++m_rrLifecycleFrames > 1024)
        fail("Comparison capture timed out");
}
