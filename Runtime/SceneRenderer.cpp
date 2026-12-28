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

#include "Runtime/SceneRenderer.h"

#include "Renderer/StreamlineAdapter.h"

namespace RtPbrSurvey
{
    void SceneRenderer::ConfigureGraphicsDevice(GraphicsDeviceDesc& graphicsDeviceDesc,
                                                const SceneRendererHostDesc& hostDesc)
    {
        const Engine::StreamlineAdapterInitDesc streamlineDesc = {
            hostDesc.applicationName,
            hostDesc.streamlineProjectId,
            hostDesc.engineVersion,
        };
        Engine::InitializeStreamlineAdapter(streamlineDesc);

        const auto previousDeviceCreatedHandler = graphicsDeviceDesc.deviceCreatedHandler;
        graphicsDeviceDesc.deviceCreatedHandler = [previousDeviceCreatedHandler](ID3D12Device* device) {
            Engine::SetStreamlineD3DDevice(device);
            if (previousDeviceCreatedHandler)
            {
                previousDeviceCreatedHandler(device);
            }
        };
    }

    SceneRenderer::SceneRenderer(GraphicsDevice& graphicsDevice) : m_engine(graphicsDevice)
    {
    }

    void SceneRenderer::Initialize(UINT width, UINT height)
    {
        m_engine.Initialize(width, height);
    }

    void SceneRenderer::Shutdown()
    {
        m_engine.Shutdown();
    }

    void SceneRenderer::RequestResize(UINT width, UINT height)
    {
        m_engine.RequestResize(width, height);
    }

    void SceneRenderer::SetSceneViewport(UINT x, UINT y, UINT width, UINT height)
    {
        m_engine.SetSceneViewport(x, y, width, height);
    }

    void SceneRenderer::RunFrame(const UiRenderHandler& uiRenderHandler, bool advanceFrame)
    {
        m_engine.RunFrame(uiRenderHandler, advanceFrame);
    }

    void SceneRenderer::SetScene(const Scene& scene)
    {
        m_engine.SetScene(scene);
    }

    void SceneRenderer::SetParticleSystem(const ParticleSystemSettings& settings)
    {
        m_engine.SetParticleSystem(settings);
    }

    void SceneRenderer::SetProceduralGridSettings(const Engine::ProceduralGridDesc& settings)
    {
        m_engine.SetProceduralGridSettings(settings);
    }

    void SceneRenderer::SetCamera(const CameraState& camera)
    {
        m_engine.SetCamera(camera);
    }

    const SceneRenderer::CameraState& SceneRenderer::GetCamera() const
    {
        return m_engine.GetCamera();
    }

    void SceneRenderer::ReloadSceneResources(const Scene& scene)
    {
        m_engine.ReloadSceneResources(scene);
    }

    void SceneRenderer::CloseSceneResources()
    {
        m_engine.CloseSceneResources();
    }

    void SceneRenderer::SetUpdateHandler(UpdateHandler handler)
    {
        m_engine.SetUpdateHandler(std::move(handler));
    }

    void SceneRenderer::SetToolUiHandler(ToolUiHandler handler)
    {
        m_toolUiHandler = std::move(handler);
    }

    void SceneRenderer::DrawToolUi()
    {
        if (m_toolUiHandler)
        {
            m_toolUiHandler();
        }
    }

    auto SceneRenderer::GetUiFrameContext() const -> UiFrameContext
    {
        return m_engine.GetUiFrameContext();
    }

    const RendererCpuTiming& SceneRenderer::CpuFrameTiming() const
    {
        return m_engine.CpuFrameTiming();
    }

    float SceneRenderer::CpuFrameTimeMs() const
    {
        return m_engine.CpuFrameTimeMs();
    }

    Engine::RenderGraphDocument SceneRenderer::CaptureRenderGraphDocument() const
    {
        return m_engine.CaptureRenderGraphDocument();
    }

    const Engine::DebugResourceViewRegistry& SceneRenderer::GetDebugResourceViewRegistry() const
    {
        return m_engine.GetDebugResourceViewRegistry();
    }

    const std::vector<Engine::RenderGraphBarrierEvent>& SceneRenderer::GetRenderGraphBarrierEvents() const
    {
        return m_engine.GetRenderGraphBarrierEvents();
    }

    std::vector<Engine::RenderGraphBarrierDiagnostic> SceneRenderer::GetRenderGraphBarrierDiagnostics() const
    {
        return m_engine.GetRenderGraphBarrierDiagnostics();
    }

    bool SceneRenderer::HasRenderGraphBarrierEvents() const
    {
        return m_engine.HasRenderGraphBarrierEvents();
    }

    SceneRendererSettings SceneRenderer::CaptureSettings() const
    {
        SceneRendererSettings settings;
        settings.lighting = m_engine.GetLightingParams();
        settings.shadow = m_engine.GetShadowSettings();
        settings.diffuseEnvironmentVisibility = m_engine.GetDiffuseEnvironmentVisibilitySettings();
        settings.temporalUpscaler = m_engine.GetTemporalUpscalerSettings();
        settings.rayReconstruction = m_engine.GetRayReconstructionSettings();
        settings.hybridReflection = m_engine.GetHybridReflectionSettings();
        settings.pathTracing = m_engine.GetPathTracingSettings();
        settings.toneMap = m_engine.GetToneMapParams();
        settings.specularDebugLines = m_engine.GetSpecularDebugLineSettings();
        settings.renderingPath = m_engine.GetRenderingPath();
        settings.renderViewMode = m_engine.GetRenderViewMode();
        settings.backBufferClearColor = m_engine.GetBackBufferClearColor();
        settings.lightingPassDebugGradient = m_engine.GetLightingPassDebugGradient();
        return settings;
    }

    void SceneRenderer::ApplySettings(const SceneRendererSettings& settings)
    {
        m_engine.SetLightingParams(settings.lighting);
        m_engine.SetShadowSettings(settings.shadow);
        m_engine.SetDiffuseEnvironmentVisibilitySettings(settings.diffuseEnvironmentVisibility);
        m_engine.SetTemporalUpscalerSettings(settings.temporalUpscaler);
        m_engine.SetRayReconstructionSettings(settings.rayReconstruction);
        m_engine.SetHybridReflectionSettings(settings.hybridReflection);
        m_engine.SetPathTracingSettings(settings.pathTracing);
        m_engine.SetToneMapParams(settings.toneMap);
        m_engine.SetSpecularDebugLineSettings(settings.specularDebugLines);
        m_engine.SetRenderingPath(settings.renderingPath);
        m_engine.SetRenderViewMode(settings.renderViewMode);
        m_engine.SetBackBufferClearColor(settings.backBufferClearColor);
        m_engine.SetLightingPassDebugGradient(settings.lightingPassDebugGradient);
    }

    void SceneRenderer::SetDiffuseEnvironmentVisibilitySettings(const DiffuseEnvironmentVisibilitySettings& settings)
    {
        m_engine.SetDiffuseEnvironmentVisibilitySettings(settings);
    }

    const DiffuseEnvironmentVisibilitySettings& SceneRenderer::GetDiffuseEnvironmentVisibilitySettings() const
    {
        return m_engine.GetDiffuseEnvironmentVisibilitySettings();
    }

    bool SceneRenderer::IsDiffuseEnvironmentVisibilityActive() const
    {
        return m_engine.IsDiffuseEnvironmentVisibilityActive();
    }

    const char* SceneRenderer::GetDiffuseEnvironmentVisibilityStatus() const
    {
        return m_engine.GetDiffuseEnvironmentVisibilityStatus();
    }

    void SceneRenderer::SetLightingParams(const RtPbrSurveyEngine::LightingParams& params)
    {
        m_engine.SetLightingParams(params);
    }

    const RtPbrSurveyEngine::LightingParams& SceneRenderer::GetLightingParams() const
    {
        return m_engine.GetLightingParams();
    }

    void SceneRenderer::SetShadowSettings(const RtPbrSurveyEngine::ShadowSettings& settings)
    {
        m_engine.SetShadowSettings(settings);
    }

    const RtPbrSurveyEngine::ShadowSettings& SceneRenderer::GetShadowSettings() const
    {
        return m_engine.GetShadowSettings();
    }

    void SceneRenderer::SetTemporalUpscalerSettings(const Engine::TemporalUpscalerSettings& settings)
    {
        m_engine.SetTemporalUpscalerSettings(settings);
    }

    const Engine::TemporalUpscalerSettings& SceneRenderer::GetTemporalUpscalerSettings() const
    {
        return m_engine.GetTemporalUpscalerSettings();
    }

    void SceneRenderer::SetRayReconstructionSettings(const Engine::RayReconstructionSettings& settings)
    {
        m_engine.SetRayReconstructionSettings(settings);
    }

    const Engine::RayReconstructionSettings& SceneRenderer::GetRayReconstructionSettings() const
    {
        return m_engine.GetRayReconstructionSettings();
    }

    void SceneRenderer::SetHybridReflectionSettings(const RtPbrSurveyEngine::HybridReflectionSettings& settings)
    {
        m_engine.SetHybridReflectionSettings(settings);
    }

    const RtPbrSurveyEngine::HybridReflectionSettings& SceneRenderer::GetHybridReflectionSettings() const
    {
        return m_engine.GetHybridReflectionSettings();
    }

    void SceneRenderer::SetPathTracingSettings(const RtPbrSurveyEngine::PathTracingSettings& settings)
    {
        m_engine.SetPathTracingSettings(settings);
    }

    const RtPbrSurveyEngine::PathTracingSettings& SceneRenderer::GetPathTracingSettings() const
    {
        return m_engine.GetPathTracingSettings();
    }

    const RtPbrSurveyEngine::PathTracingRuntimeState& SceneRenderer::GetPathTracingRuntimeState() const
    {
        return m_engine.GetPathTracingRuntimeState();
    }

    void SceneRenderer::ResetPathTracingAccumulation()
    {
        m_engine.ResetPathTracingAccumulation();
    }

    void SceneRenderer::SetPathTracingAccumulationPaused(bool paused)
    {
        m_engine.SetPathTracingAccumulationPaused(paused);
    }

    void SceneRenderer::StepPathTracingFrame()
    {
        m_engine.StepPathTracingFrame();
    }

    void SceneRenderer::ResetHybridReflectionHistoryForDiagnostics()
    {
        m_engine.ResetHybridReflectionHistoryForDiagnostics();
    }

    void SceneRenderer::SetMaterialParams(UINT materialIndex, const RtPbrSurveyEngine::MaterialParams& params)
    {
        m_engine.SetMaterialParams(materialIndex, params);
    }

    void SceneRenderer::SetRenderingPath(RtPbrSurveyEngine::RenderingPath renderingPath)
    {
        m_engine.SetRenderingPath(renderingPath);
    }

    RtPbrSurveyEngine::RenderingPath SceneRenderer::GetRenderingPath() const
    {
        return m_engine.GetRenderingPath();
    }

    void SceneRenderer::SetLightingPassDebugGradient(bool enabled)
    {
        m_engine.SetLightingPassDebugGradient(enabled);
    }

    bool SceneRenderer::GetLightingPassDebugGradient() const
    {
        return m_engine.GetLightingPassDebugGradient();
    }

    void SceneRenderer::SetBackBufferClearColor(const std::array<float, 4>& color)
    {
        m_engine.SetBackBufferClearColor(color);
    }

    const std::array<float, 4>& SceneRenderer::GetBackBufferClearColor() const
    {
        return m_engine.GetBackBufferClearColor();
    }

    void SceneRenderer::SetDisplayInstanceCount(int count)
    {
        m_engine.SetDisplayInstanceCount(count);
    }

    void SceneRenderer::SetToneMapParams(const RtPbrSurveyEngine::ToneMapParams& params)
    {
        m_engine.SetToneMapParams(params);
    }

    RtPbrSurveyEngine::ToneMapParams SceneRenderer::GetToneMapParams() const
    {
        return m_engine.GetToneMapParams();
    }

    void SceneRenderer::SetRenderViewMode(RtPbrSurveyEngine::RenderViewMode mode)
    {
        m_engine.SetRenderViewMode(mode);
    }

    RtPbrSurveyEngine::RenderViewMode SceneRenderer::GetRenderViewMode() const
    {
        return m_engine.GetRenderViewMode();
    }

    void SceneRenderer::SetDepthVisualizationSettings(const Engine::DepthVisualizationSettings& settings)
    {
        m_engine.SetDepthVisualizationSettings(settings);
    }

    const Engine::DepthVisualizationSettings& SceneRenderer::GetDepthVisualizationSettings() const
    {
        return m_engine.GetDepthVisualizationSettings();
    }

    Engine::DepthVisualizationSettings SceneRenderer::GetDefaultDepthVisualizationSettings() const
    {
        return m_engine.GetDefaultDepthVisualizationSettings();
    }

    void SceneRenderer::SetDebugTexturePreviewEnabled(bool enabled)
    {
        m_engine.SetDebugTexturePreviewEnabled(enabled);
    }

    bool SceneRenderer::IsDebugTexturePreviewEnabled() const
    {
        return m_engine.IsDebugTexturePreviewEnabled();
    }

    ID3D12Resource* SceneRenderer::GetDebugTexturePreviewResource(UINT previewIndex) const
    {
        return m_engine.GetDebugTexturePreviewResource(previewIndex);
    }

    void SceneRenderer::SetDebugTexturePreviewSource(const std::string& source)
    {
        m_engine.SetDebugTexturePreviewSource(source);
    }

    const std::string& SceneRenderer::GetDebugTexturePreviewSource() const
    {
        return m_engine.GetDebugTexturePreviewSource();
    }

    void SceneRenderer::SetDebugTexturePreviewSettings(const Engine::DebugTexturePreviewSettings& settings)
    {
        m_engine.SetDebugTexturePreviewSettings(settings);
    }

    const Engine::DebugTexturePreviewSettings& SceneRenderer::GetDebugTexturePreviewSettings() const
    {
        return m_engine.GetDebugTexturePreviewSettings();
    }

    void SceneRenderer::SetDebugTexturePreviewSemantic(Engine::DebugTexturePreviewSemantic semantic)
    {
        m_engine.SetDebugTexturePreviewSemantic(semantic);
    }

    void SceneRenderer::SetDebugTexturePreviewChannel(Engine::DebugTexturePreviewChannel channel)
    {
        m_engine.SetDebugTexturePreviewChannel(channel);
    }

    void SceneRenderer::SetDebugTexturePreviewNearestSampling(bool nearestSampling)
    {
        m_engine.SetDebugTexturePreviewNearestSampling(nearestSampling);
    }

    void SceneRenderer::SetDebugTexturePreviewCount(UINT previewCount)
    {
        m_engine.SetDebugTexturePreviewCount(previewCount);
    }

    void SceneRenderer::SetDebugTexturePreviewActiveSlots(UINT activeSlotMask)
    {
        m_engine.SetDebugTexturePreviewActiveSlots(activeSlotMask);
    }

    void SceneRenderer::SetDebugTexturePreviewUpdateSlots(UINT updateSlotMask)
    {
        m_engine.SetDebugTexturePreviewUpdateSlots(updateSlotMask);
    }

    void SceneRenderer::ConfigureDebugTexturePreview(
        UINT previewIndex, const std::string& source, const Engine::DebugTexturePreviewSettings& settings)
    {
        m_engine.ConfigureDebugTexturePreview(previewIndex, source, settings);
    }

    void SceneRenderer::ConfigureDebugBufferPreview(
        UINT previewIndex,
        const Engine::DebugResourceViewDescriptor& descriptor,
        const Engine::DebugTexturePreviewSettings& settings)
    {
        m_engine.ConfigureDebugBufferPreview(previewIndex, descriptor, settings);
    }

    void SceneRenderer::SetRequestHdrDump(bool request)
    {
        m_engine.SetRequestHdrDump(request);
    }

    void SceneRenderer::RequestReflectionHdrDiagnosticCapture(const Engine::ReflectionHdrDiagnosticRoi& roi)
    {
        m_engine.RequestReflectionHdrDiagnosticCapture(roi);
    }

    std::optional<Engine::ReflectionHdrDiagnosticFrame> SceneRenderer::ConsumeReflectionHdrDiagnosticFrame()
    {
        return m_engine.ConsumeReflectionHdrDiagnosticFrame();
    }

    void SceneRenderer::RequestScreenshot(ScreenshotRequest request)
    {
        request.requestId = 0;
        m_engine.RequestScreenshot(std::move(request));
    }

    std::optional<ScreenshotResult> SceneRenderer::ConsumeScreenshotResult()
    {
        return m_engine.ConsumeScreenshotResultExcept(m_captureSession.GetActiveRequestIds());
    }

    bool SceneRenderer::IsScreenshotCaptureIdle() const
    {
        return m_engine.IsScreenshotCaptureIdle();
    }

    bool SceneRenderer::StartCaptureSession(const CaptureSessionConfig& config, std::string& error)
    {
        if (!m_engine.IsScreenshotCaptureIdle())
        {
            error = "Screenshot capture is busy with a non-session request.";
            return false;
        }
        if (!m_captureSession.Start(config, error, config.outputFormat == CaptureSessionOutputFormat::Mp4 ? 2 : 1)) return false;
        if (m_captureSession.UsesMp4() && !m_engine.BeginMp4Session(error, config.region))
        {
            m_captureSession.Stop();
            m_captureSession.FailFinalization(error);
            return false;
        }
        return true;
    }

    void SceneRenderer::StopCaptureSession()
    {
        m_captureSession.Stop();
        FinalizeCaptureSessionOutput();
    }

    void SceneRenderer::UpdateCaptureSession(const CaptureSessionTiming& timing, bool allowFrameSubmission)
    {
        PollCaptureSession();
        m_captureSession.Update(timing, allowFrameSubmission &&
            (!m_captureSession.UsesMp4() || m_engine.CanAcceptMp4Capture()));
        if (allowFrameSubmission)
        {
            if (const std::optional<ScreenshotRequest> request = m_captureSession.AcquireReadyRequest())
            {
                m_engine.RequestScreenshot(*request);
                m_captureSession.MarkRequestAccepted();
            }
        }
        FinalizeCaptureSessionOutput();
    }

    void SceneRenderer::PollCaptureSession()
    {
        const std::vector<std::uint64_t> requestIds = m_captureSession.GetActiveRequestIds();
        for (const std::uint64_t requestId : requestIds)
        {
            if (const std::optional<ScreenshotResult> result = m_engine.ConsumeScreenshotResult(requestId))
            {
                m_captureSession.CompleteRequest(*result);
            }
        }
        FinalizeCaptureSessionOutput();
    }

    void SceneRenderer::FinalizeCaptureSessionOutput()
    {
        if (m_captureSession.UsesMp4())
        {
            const Engine::Mp4WorkerStatus encoder = m_engine.GetMp4WorkerStatus();
            const Engine::ScreenshotReadbackPoolStatus readback = m_engine.GetMp4ReadbackStatus();
            m_captureSession.SetEncoderDiagnostics({encoder.outstandingFrames, encoder.outstandingBytes,
                encoder.lastAppendMilliseconds, encoder.maxAppendMilliseconds, encoder.finalizeMilliseconds,
                readback.pendingFrames, readback.allocatedBytes, readback.allocations, readback.reuses});
        }
        const CaptureSessionStatus& status = m_captureSession.GetStatus();
        if (status.state == CaptureSessionState::Finalizing)
        {
            std::string error;
            bool completed = false;
            if (!m_engine.PollFinalizeMp4(error, completed, m_captureSession.GetVideoEndTimestamp100ns()))
            {
                m_captureSession.FailFinalization("Video finalization failed: " + error);
            }
            else if (completed)
            {
                m_captureSession.CompleteFinalization();
            }
        }
        else if (status.state == CaptureSessionState::Completed && !m_captureSession.UsesMp4())
        {
            std::string error;
            const bool succeeded = m_captureSession.UsesAnimatedGif() ? m_engine.FinalizeAnimatedGif(error) : true;
            if (!succeeded)
            {
                m_captureSession.FailFinalization("Video finalization failed: " + error);
            }
        }
        else if (status.state == CaptureSessionState::Failed ||
                 (status.state == CaptureSessionState::Draining && !status.error.empty()))
        {
            if (m_captureSession.UsesAnimatedGif()) m_engine.AbortAnimatedGif();
            if (m_captureSession.UsesMp4()) m_engine.AbortMp4();
        }
    }

    bool SceneRenderer::CanAdvanceCaptureSessionFixedStep() const
    {
        return m_captureSession.CanAdvanceFixedStep() &&
            (!m_captureSession.UsesMp4() || m_captureSession.GetStatus().state != CaptureSessionState::Recording ||
             m_engine.CanAcceptMp4Capture());
    }

    const CaptureSessionStatus& SceneRenderer::GetCaptureSessionStatus() const
    {
        return m_captureSession.GetStatus();
    }

    void SceneRenderer::ReloadEnvironmentResources(const Engine::ProceduralEnvironmentSettings& settings)
    {
        m_engine.ReloadEnvironmentResources(settings);
    }

    void SceneRenderer::RequestPixelPick(int screenX, int screenY)
    {
        m_engine.RequestPixelPick(screenX, screenY);
    }

    const RtPbrSurveyEngine::PixelPickResult& SceneRenderer::GetPixelPickResult() const
    {
        return m_engine.GetPixelPickResult();
    }

    void SceneRenderer::SetSpecularDebugLineSettings(const RtPbrSurveyEngine::SpecularDebugLineSettings& settings)
    {
        m_engine.SetSpecularDebugLineSettings(settings);
    }

    const RtPbrSurveyEngine::SpecularDebugLineSettings& SceneRenderer::GetSpecularDebugLineSettings() const
    {
        return m_engine.GetSpecularDebugLineSettings();
    }

    DebugLineHandle SceneRenderer::AddDebugLine(const DebugLineDesc& desc)
    {
        return m_engine.AddDebugLine(desc);
    }

    bool SceneRenderer::UpdateDebugLine(DebugLineHandle handle, const DebugLineDesc& desc)
    {
        return m_engine.UpdateDebugLine(handle, desc);
    }

    void SceneRenderer::RemoveDebugLine(DebugLineHandle handle)
    {
        m_engine.RemoveDebugLine(handle);
    }

    void SceneRenderer::ClearDebugLines()
    {
        m_engine.ClearDebugLines();
    }

    RtPbrSurveyEngine& SceneRenderer::EngineForDebugTools()
    {
        return m_engine;
    }

    const RtPbrSurveyEngine& SceneRenderer::EngineForDebugTools() const
    {
        return m_engine;
    }
} // namespace RtPbrSurvey
