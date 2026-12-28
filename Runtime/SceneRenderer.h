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

#include "Engine/RtPbrSurveyEngine.h"
#include "Runtime/CaptureSession.h"
#include "Shared/ParticleData.h"
#include "Runtime/DebugLine.h"
#include "Runtime/SceneRendererSettings.h"

#include <functional>

namespace RtPbrSurvey
{
    struct SceneRendererHostDesc
    {
        const wchar_t* applicationName = L"RtPbrSurveyHost";
        const char* streamlineProjectId = nullptr;
        const char* engineVersion = "1.0.0";
    };

    class SceneRenderer
    {
    public:
        using Scene = RtPbrSurveyEngine::Scene;
        using CameraState = RtPbrSurveyEngine::CameraState;
        using UiFrameContext = RtPbrSurveyEngine::UiFrameContext;
        using UiRenderHandler = RtPbrSurveyEngine::UiRenderHandler;
        using ToolUiHandler = std::function<void()>;
        using UpdateHandler = RtPbrSurveyEngine::UpdateHandler;

        static void ConfigureGraphicsDevice(GraphicsDeviceDesc& graphicsDeviceDesc,
                                            const SceneRendererHostDesc& hostDesc = {});

        explicit SceneRenderer(GraphicsDevice& graphicsDevice);

        void Initialize(UINT width, UINT height);
        void Shutdown();
        void RequestResize(UINT width, UINT height);
        void SetSceneViewport(UINT x, UINT y, UINT width, UINT height);
        void RunFrame(const UiRenderHandler& uiRenderHandler, bool advanceFrame = true);

        void SetScene(const Scene& scene);
        void SetParticleSystem(const ParticleSystemSettings& settings);
        void SetProceduralGridSettings(const Engine::ProceduralGridDesc& settings);
        void SetCamera(const CameraState& camera);
        const CameraState& GetCamera() const;
        // Rebuilds GPU resources for the scene and keeps a visible instance count clamped to the scene.
        void ReloadSceneResources(const Scene& scene);
        void CloseSceneResources();

        void SetUpdateHandler(UpdateHandler handler);
        void SetToolUiHandler(ToolUiHandler handler);
        void DrawToolUi();
        UiFrameContext GetUiFrameContext() const;
        float CpuFrameTimeMs() const;
        const RendererCpuTiming& CpuFrameTiming() const;
        Engine::RenderGraphDocument CaptureRenderGraphDocument() const;
        const Engine::DebugResourceViewRegistry& GetDebugResourceViewRegistry() const;
        const std::vector<Engine::RenderGraphBarrierEvent>& GetRenderGraphBarrierEvents() const;
        std::vector<Engine::RenderGraphBarrierDiagnostic> GetRenderGraphBarrierDiagnostics() const;
        bool HasRenderGraphBarrierEvents() const;
        SceneRendererSettings CaptureSettings() const;
        void ApplySettings(const SceneRendererSettings& settings);

        void SetLightingParams(const RtPbrSurveyEngine::LightingParams& params);
        const RtPbrSurveyEngine::LightingParams& GetLightingParams() const;
        void SetShadowSettings(const RtPbrSurveyEngine::ShadowSettings& settings);
        const RtPbrSurveyEngine::ShadowSettings& GetShadowSettings() const;
        // Invalid/nonfinite settings throw std::invalid_argument without replacing the current settings.
        void SetDiffuseEnvironmentVisibilitySettings(const DiffuseEnvironmentVisibilitySettings& settings);
        const DiffuseEnvironmentVisibilitySettings& GetDiffuseEnvironmentVisibilitySettings() const;
        bool IsDiffuseEnvironmentVisibilityActive() const;
        const char* GetDiffuseEnvironmentVisibilityStatus() const;
        void SetTemporalUpscalerSettings(const Engine::TemporalUpscalerSettings& settings);
        const Engine::TemporalUpscalerSettings& GetTemporalUpscalerSettings() const;
        void SetRayReconstructionSettings(const Engine::RayReconstructionSettings& settings);
        const Engine::RayReconstructionSettings& GetRayReconstructionSettings() const;
        void SetHybridReflectionSettings(const RtPbrSurveyEngine::HybridReflectionSettings& settings);
        const RtPbrSurveyEngine::HybridReflectionSettings& GetHybridReflectionSettings() const;
        void SetPathTracingSettings(const RtPbrSurveyEngine::PathTracingSettings& settings);
        const RtPbrSurveyEngine::PathTracingSettings& GetPathTracingSettings() const;
        const RtPbrSurveyEngine::PathTracingRuntimeState& GetPathTracingRuntimeState() const;
        void ResetPathTracingAccumulation();
        void SetPathTracingAccumulationPaused(bool paused);
        void StepPathTracingFrame();
        void ResetHybridReflectionHistoryForDiagnostics();
        void SetMaterialParams(UINT materialIndex, const RtPbrSurveyEngine::MaterialParams& params);
        void SetRenderingPath(RtPbrSurveyEngine::RenderingPath renderingPath);
        RtPbrSurveyEngine::RenderingPath GetRenderingPath() const;
        void SetLightingPassDebugGradient(bool enabled);
        bool GetLightingPassDebugGradient() const;
        void SetBackBufferClearColor(const std::array<float, 4>& color);
        const std::array<float, 4>& GetBackBufferClearColor() const;
        void SetDisplayInstanceCount(int count);
        void SetToneMapParams(const RtPbrSurveyEngine::ToneMapParams& params);
        Engine::MaterialHighlightSettings& MaterialHighlight() { return m_engine.MaterialHighlight(); }
        RtPbrSurveyEngine::ToneMapParams GetToneMapParams() const;
        void SetRenderViewMode(RtPbrSurveyEngine::RenderViewMode mode);
        RtPbrSurveyEngine::RenderViewMode GetRenderViewMode() const;
        void SetDepthVisualizationSettings(const Engine::DepthVisualizationSettings& settings);
        const Engine::DepthVisualizationSettings& GetDepthVisualizationSettings() const;
        Engine::DepthVisualizationSettings GetDefaultDepthVisualizationSettings() const;
        void SetDebugTexturePreviewEnabled(bool enabled);
        bool IsDebugTexturePreviewEnabled() const;
        ID3D12Resource* GetDebugTexturePreviewResource(UINT previewIndex = 0) const;
        void SetDebugTexturePreviewSource(const std::string& source);
        const std::string& GetDebugTexturePreviewSource() const;
        void SetDebugTexturePreviewSettings(const Engine::DebugTexturePreviewSettings& settings);
        const Engine::DebugTexturePreviewSettings& GetDebugTexturePreviewSettings() const;
        void SetDebugTexturePreviewSemantic(Engine::DebugTexturePreviewSemantic semantic);
        void SetDebugTexturePreviewChannel(Engine::DebugTexturePreviewChannel channel);
        void SetDebugTexturePreviewNearestSampling(bool nearestSampling);
        void SetDebugTexturePreviewCount(UINT previewCount);
        void SetDebugTexturePreviewActiveSlots(UINT activeSlotMask);
        void SetDebugTexturePreviewUpdateSlots(UINT updateSlotMask);
        void ConfigureDebugTexturePreview(UINT previewIndex,
                                          const std::string& source,
                                          const Engine::DebugTexturePreviewSettings& settings);
        void ConfigureDebugBufferPreview(UINT previewIndex,
                                         const Engine::DebugResourceViewDescriptor& descriptor,
                                         const Engine::DebugTexturePreviewSettings& settings);
        void SetRequestHdrDump(bool request);
        void RequestReflectionHdrDiagnosticCapture(const Engine::ReflectionHdrDiagnosticRoi& roi);
        std::optional<Engine::ReflectionHdrDiagnosticFrame> ConsumeReflectionHdrDiagnosticFrame();
        void RequestScreenshot(ScreenshotRequest request);
        std::optional<ScreenshotResult> ConsumeScreenshotResult();
        // True when no asynchronous capture request is waiting for its GPU readback and save.
        bool IsScreenshotCaptureIdle() const;
        bool StartCaptureSession(const CaptureSessionConfig& config, std::string& error);
        void StopCaptureSession();
        // False progresses delay/completion timing without submitting a frame from a frozen pose.
        void UpdateCaptureSession(const CaptureSessionTiming& timing, bool allowFrameSubmission = true);
        // Poll results and finalization without scheduling output or advancing capture time.
        void PollCaptureSession();
        bool CanAdvanceCaptureSessionFixedStep() const;
        const CaptureSessionStatus& GetCaptureSessionStatus() const;
        void ReloadEnvironmentResources(const Engine::ProceduralEnvironmentSettings& settings);
        void RequestPixelPick(int screenX, int screenY);
        const RtPbrSurveyEngine::PixelPickResult& GetPixelPickResult() const;
        void SetSpecularDebugLineSettings(const RtPbrSurveyEngine::SpecularDebugLineSettings& settings);
        const RtPbrSurveyEngine::SpecularDebugLineSettings& GetSpecularDebugLineSettings() const;
        DebugLineHandle AddDebugLine(const DebugLineDesc& desc);
        bool UpdateDebugLine(DebugLineHandle handle, const DebugLineDesc& desc);
        void RemoveDebugLine(DebugLineHandle handle);
        void ClearDebugLines();

        RtPbrSurveyEngine& EngineForDebugTools();
        const RtPbrSurveyEngine& EngineForDebugTools() const;

    private:
        void FinalizeCaptureSessionOutput();
        RtPbrSurveyEngine m_engine;
        CaptureSession m_captureSession;
        ToolUiHandler m_toolUiHandler;
    };
} // namespace RtPbrSurvey
