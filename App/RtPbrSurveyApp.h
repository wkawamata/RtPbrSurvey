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

#ifdef RTPBRSURVEY_WITH_RTFLUID
#include "App/fluid/FluidParticleTest.h"
#endif

#include "App/DebugUi.h"
#include "App/EvaluationCaseUi.h"
#include "App/SceneConfig.h"
#include "App/SceneEditorSession.h"
#include "App/SceneSelectUi.h"
#include "App/SceneEditorUi.h"
#include "Camera/DebugCameraController.h"
#include "Camera/CaptureOrbitTrack.h"
#include "../Engine/RtPbrSurveyEngine.h"
#include "Platform/CommandLineOptions.h"
#include "Platform/IApplication.h"
#include "Platform/WindowInfo.h"
#include "Runtime/SceneRenderer.h"
#include "Runtime/CaptureSessionUi.h"
#include "Runtime/CaptureRequestGate.h"
#include "Runtime/CaptureFrameClock.h"
#include "Runtime/DebugTextureInspector.h"
#include "Runtime/DebugTextureThumbnailScheduler.h"
#include "Runtime/EvaluationState.h"
#include "Scene/SceneDocumentRuntimeScene.h"
#include "Scene/SampleScene.h"
#include "Ui/ImGuiSystem.h"

#include <d3d12sdklayers.h>

#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class RtPbrSurveyApp : public Platform::IApplication
{
public:
    RtPbrSurveyApp(UINT width, UINT height, std::wstring name);

    // IApplication overrides.
    void OnInit() override;
    void OnDestroy() override;
    void OnKeyDown(UINT8 key) override;
    void OnKeyUp(UINT8 key) override;
    void OnMouseDown(UINT8 button, int x, int y) override;
    void OnMouseUp(UINT8 button, int x, int y) override;
    void OnMouseMove(int x, int y) override;
    void OnMouseWheel(int wheelDelta) override;
    void OnWindowSizeChanged(UINT width, UINT height) override;
    void OnIdle() override;
    bool OnCloseRequested() override;

    void ParseCommandLineArgs(_In_reads_(argc) WCHAR* argv[], int argc) override;

    UINT GetWidth() const override
    {
        return m_windowInfo.width;
    }
    UINT GetHeight() const override
    {
        return m_windowInfo.height;
    }
    const WCHAR* GetTitle() const override
    {
        return m_windowInfo.title.c_str();
    }

    int GetExitCode() const override
    {
        return m_exitCode;
    }

    void UpdateSampleState();

private:
    void UpdateSceneInteraction(float deltaTime);
    void UpdateSceneSimulation(float deltaTime);
    bool IsCaptureOrbitActive() const;
    void ApplyCaptureOrbitCamera();
    friend void App::DrawDebugUi(RtPbrSurveyApp& app, const RtPbrSurveyEngine::UiFrameContext& context);
    friend void App::DrawEvaluationCasesWindow(RtPbrSurveyApp& app, App::EvaluationCaseScope scope);
    friend void App::DrawSceneSelectUi(RtPbrSurveyApp& app, bool& evaluationCasesWindowOpen);
    friend void App::DrawSceneEditorStartUi(RtPbrSurveyApp& app);
    friend void App::DrawSceneEditorEditUi(RtPbrSurveyApp& app);
    friend void App::DrawSceneEditorTransformUi(RtPbrSurveyApp& app);
    friend class App::SceneConfigManager;

    enum class AppMode
    {
        TopMenu,
        SceneEditorStart,
        SceneEditorEdit,
        Running,
    };

    static constexpr int kDefaultSceneIndex = 0;

    void CreateSampleScenes();
    void LoadSceneCpuData(int sceneIndex, bool cpuDataLoaded = false);
    void BeginMenuSceneLoad();
    void PollMenuSceneLoad();
    void DrawMenuSceneLoadDialog();
    void LoadFileSceneCpuData(const std::filesystem::path& path = {});
    void OpenSelectedScene();
    void ExecuteOpenSelectedScene(bool cpuDataLoaded = false);
    void OpenFileScene(const std::filesystem::path& savedScenePath = {});
    void OpenCommandLineDebugTexturePreview();
    void ApplyFileSceneSettings(bool useCommandLineOverrides = true);
    void CreateNewSceneEditorDocument();
    bool LoadSceneEditorDocument(const std::string& path, std::string* error = nullptr);
    void RequestNewSceneEditorDocument();
    void RequestLoadSceneEditorDocument(const std::string& path);
    void RequestReturnToTopMenu();
    bool SaveSceneEditorDocument(bool saveAs, std::string* error = nullptr);
    void ResolveSceneEditorPendingAction(bool saveChanges, bool discardChanges);
    void ExecutePendingSceneEditorRebuild();
    bool SaveSceneEditorRenderPreset(std::string* error = nullptr);
    bool ReloadSceneEditorRenderPreset(std::string* error = nullptr);
    bool AddSceneEditorGltfNode(const std::string& relativePath, std::string* error = nullptr);
    bool RebuildSceneEditorPreview(std::string* error = nullptr, bool preserveCamera = true);
    void ApplySceneEditorEnvironmentSettings();
    void UpdateSceneEditorSelectionOverlay();
    void ClearSceneEditorSelectionOverlay();
    void ReturnToTopMenu();
    void ApplyDlssSrCommandLineOptions();
    void ApplyPathTracingCommandLineOptions();
    void CloseRunningScene();
    void InitializeImGui();
    void UpdateUiFrame();
    UINT SyncDebugTextureInspectorToEngine();
    void UpdateAutomatedCaptureCamera();
    // Future reservation or in-flight output only; a completed or failed automation is released.
    bool IsAutomatedCaptureBlocking() const;
    void DrawCaptureSessionUi();
    bool DrawParticleTestUi();
#ifdef RTPBRSURVEY_WITH_RTFLUID
    bool ApplyFluidConfiguration(const RtFluid::PicSimulationSettings& settings);
#endif
    void UpdateParticleTestLines();
    void ClearParticleTestLines();
    void UpdateParticleTestBillboards();
    void ClearParticleTestBillboards();
    void UpdateCaptureRequestGate();
    // Returns true when the application is closing and the frame loop must stop.
    bool ResolvePendingHostAction();
    void RequestCloseApplication();
    void RequestCloseRunningScene();
    // Records a host action when a confirmation decision or capture output must be processed first.
    // Returns true when the action has to wait.
    bool RequestHostAction(RtPbrSurvey::PendingHostAction action, const std::string& loadPath = {});
    bool ExecutePendingHostAction(RtPbrSurvey::PendingHostAction action);
    std::string PendingHostActionMessage();
    const char* GetPendingHostActionName() const;
    void StopCaptureForPendingAction();
    bool NeedsSceneEditorDecision() const;
    bool CanEditSceneEditorDocument(std::string& reason);
    bool IsCaptureWorkPending();
    bool CanStartCaptureSession(std::string& reason);
    bool ValidateCaptureOrbitSettings(std::string& reason) const;
    void InitializeCaptureSessionClock(const RtPbrSurvey::CaptureSessionConfig& config,
                                       std::optional<double> orbitDegreesPerSecond = std::nullopt);
    void UpdateCaptureSessionTiming();
    void ApplyCaptureSessionUiAction(RtPbrSurvey::CaptureSessionUiAction action);
    void FailAutomatedCapture(const std::string& error);
    void UpdateReflectionHdrDiagnostics();
    void WriteReflectionHdrDiagnosticsReport();
    void ApplyRayReconstructionCommandLineOverrides();
    void LogRayReconstructionDiagnostics();
    void AccumulatePathTracingCaptureDiagnostics();
    void LogPathTracingCaptureDiagnostics(const RtPbrSurveyEngine::UiFrameContext& context);
    void RunPathTracingHistoryValidation();
    void RunPathTracingRrLifecycleValidation();
    void RunPathTracingRrRecoveryValidation();
    void RunPathTracingRrRegressionValidation();
    void RunPathTracingRrComparisonCapture();
    void RunPathTracingRrInputCapture();
    void FlushD3D12DebugMessages();
    void LogFpsToFile(float cpuFrameTimeMs);
    bool CaptureEvaluationState(RtPbrSurvey::EvaluationState& state, std::string* error = nullptr);
    void ApplyEvaluationRoi(RtPbrSurvey::EvaluationRoi roi);
    bool RestoreEvaluationState(const RtPbrSurvey::EvaluationState& state, std::string* error = nullptr);
    Engine::SampleScene& LoadedScene();
    const Engine::SampleScene& LoadedScene() const;
    void DrawDebugUi(const RtPbrSurveyEngine::UiFrameContext& context);
    RtPbrSurvey::DebugCameraController& DebugCamera() { return m_debugCamera; }
    const RtPbrSurvey::DebugCameraController& DebugCamera() const { return m_debugCamera; }

    static constexpr UINT kMaxInstanceCount = RtPbrSurveyEngine::kMaxInstanceCount;
    static constexpr UINT kImGuiDescriptorCount = 100;

    std::vector<std::unique_ptr<Engine::SampleScene>> m_sampleScenes;
    int m_menuSceneLoadIndex = 0;
    std::atomic<int> m_menuSceneLoadProgress{0};
    std::atomic<bool> m_menuSceneLoadCancelled{false};
    std::future<void> m_menuSceneLoad;
    std::string m_menuSceneLoadError;
    std::unique_ptr<Engine::SceneDocumentRuntimeScene> m_fileScene;
    std::unique_ptr<Engine::SceneDocumentRuntimeScene> m_sceneEditorPreviewScene;
    int m_gltfViewerCount = 0;
    int m_gltfSceneCount = 0;
    Engine::SampleScene* m_loadedScene = nullptr;
    int m_loadedSceneIndex = -1;
    uint64_t m_particleSettingsGeneration = 0;
    int m_selectedSceneIndex = kDefaultSceneIndex;
    AppMode m_appMode = AppMode::TopMenu;
    bool m_sceneResourcesLoaded = false;

    std::optional<App::SceneEditorSession> m_sceneEditorSession;
    std::string m_sceneEditorDocumentPath;
    std::string m_sceneEditorNewName = "New Test Scene";
    std::string m_sceneEditorLoadPath = "Assets/Scenes/TestSceneEditorSmoke/scene.json";
    std::string m_sceneEditorSavePath = "Assets/Scenes/NewTestScene/scene.json";
    std::string m_sceneEditorStatus;
    bool m_sceneEditorPresetDirty = false;
    float m_sceneEditorTranslationStep = 0.25f;
    float m_sceneEditorRotationStepDegrees = 15.0f;
    float m_sceneEditorScaleStep = 0.1f;
    int m_sceneEditorTransformTool = 0;
    bool m_sceneEditorShowTransformWindow = true;
    bool m_sceneEditorTransformGizmoEnabled = true;
    bool m_sceneEditorTransformEditPending = false;
    bool m_sceneEditorGizmoUsing = false;
    bool m_sceneEditorGizmoCapturesMouse = false;
    bool m_sceneEditorObjectPickPending = false;
    std::string m_sceneEditorPendingLoadPath;
    int m_pendingSelectedSceneIndex = kDefaultSceneIndex;
    bool m_sceneEditorPendingDecisionApplied = false;
    // A rebuild request that could not run while capture output was being processed.
    bool m_sceneEditorPreviewRebuildPending = false;
    struct ParticleTestMarker
    {
        DirectX::XMFLOAT3 position;
        float diameter;
        DirectX::XMFLOAT4 color;
        RtPbrSurvey::DebugLineHandle lines[3] = {};
    };
    ParticleTestMarker m_particleTestMarkers[3] = {
        {{-1.15f, 0.1f, 1.1f}, 0.45f, {1.0f, 0.24f, 0.12f, 1.0f}},
        {{0.0f, 0.15f, -0.75f}, 0.45f, {0.2f, 1.0f, 0.35f, 1.0f}},
        {{1.15f, 0.1f, -1.75f}, 0.45f, {0.3f, 0.65f, 1.0f, 0.7f}},
    };
    Engine::SampleScene* m_particleTestScene = nullptr;
#ifdef RTPBRSURVEY_WITH_RTFLUID
    Engine::SampleScene* m_fluidParticleTestScene = nullptr;
#endif
    int m_selectedParticleTestMarker = 0;
    bool m_particleTestDepth = true;
    bool m_useParticleTestBillboards = false;
    bool m_particleTestBillboardsActive = false;
    bool m_particleTestAdditive = false;
    bool m_particleTestGridEnabled = true;
    float m_particleTestGridSpacing = 1.0f;
    float m_particleTestGridLineWidth = 1.5f;
    float m_particleTestGridColor[4] = {0.35f, 0.4f, 0.48f, 0.8f};
    float m_fluidGridLineWidth = 1.0f;
    float m_fluidGridColor[4] = {0.35f, 0.4f, 0.48f, 0.09f};
    int m_particleTestGridHalfExtent = 10;
    int m_particleTestGridMaxLines = 10000;

    std::vector<RtPbrSurvey::DebugLineHandle> m_sceneEditorSelectionLineHandles;

    RtPbrSurveyEngine::LightingParams m_lightingParams;
    Engine::ProceduralEnvironmentSettings m_environmentSettings;
    bool m_environmentAutoUpdate = Engine::kUseGpuProceduralEnvMap;
    bool m_environmentReloadPending = false;
    struct PathTracingBeforeRr
    {
        RtPbrSurveyEngine::PathTracingSettings settings;
        bool nonblockingFrameAcquisition = false;
    };
    std::optional<PathTracingBeforeRr> m_pathTracingBeforeRr;
    RtPbrSurveyEngine::RenderingPath m_renderingPath = RtPbrSurveyEngine::RenderingPath::Deferred;
    bool m_iblEnabled = true;
    bool m_lightingPassDebugGradient = false;
    bool m_debugUiVisible = false;
    int m_selectedMaterialIndex = 0;
    std::array<float, 4> m_backBufferClearColor = {0.0f, 0.2f, 0.4f, 1.0f};
    RtPbrSurveyEngine::ToneMapParams m_toneMapParams;
    RtPbrSurveyEngine::RenderViewMode m_renderViewMode = RtPbrSurveyEngine::RenderViewMode::LightPass;
    bool m_requestHdrDump = false;
    std::string m_screenshotStatus;
    std::filesystem::path m_screenshotLocation;

    int m_displayInstanceCount = static_cast<int>(kMaxInstanceCount);
    float m_meshScale = 0.5f;
    bool m_isPlaying = false;
    bool m_framePaused = false;
    bool m_forwardStepRequested = false;

    XMFLOAT4 m_dragRotation = {0.0f, 0.0f, 0.0f, 1.0f};

    bool IsGltfViewerSceneIndex(int index) const;

    std::chrono::steady_clock::time_point m_prevTime;
    void UpdateWindowFpsTitle(std::chrono::steady_clock::time_point now);
    std::chrono::steady_clock::time_point m_titleFpsSampleStart{};
    UINT m_titleFpsFrameCount = 0;
    uint64_t m_titleFpsRrStartCount = 0;
    double m_rrImageFps = 0.0;
    bool m_titleFpsRrSelected = false;
    std::wstring m_lastFpsTitle;

    Platform::WindowInfo m_windowInfo;
    Platform::CommandLineOptions m_commandLineOptions;

    GraphicsDevice m_graphicsDevice;
#ifdef RTPBRSURVEY_WITH_RTFLUID
    App::FluidParticleTest m_fluidParticleTest;
    std::optional<RtFluid::PicSimulationSettings> m_pendingFluidConfiguration;
    std::string m_fluidConfigurationStatus;
#endif
    ComPtr<ID3D12DescriptorHeap> m_imguiHeap;
    Engine::ImGuiSystem m_imguiSystem;
    RtPbrSurvey::DebugTextureInspectorManager m_debugTextureInspectors;
    bool m_startupDebugTexturePreviewOpened = false;
    RtPbrSurvey::DebugTextureThumbnailScheduler m_debugTextureThumbnailScheduler;
    std::array<uint64_t, RtPbrSurveyEngine::kMaxDebugTextureOutputCount> m_debugTexturePreviewIds = {};
    uint64_t m_debugTextureThumbnailFrameIndex = 0;

    RtPbrSurvey::SceneRenderer m_sceneRenderer;
    RtPbrSurvey::DebugCameraController m_debugCamera;
    App::SceneConfigManager m_sceneConfig;
    RtPbrSurvey::EvaluationStateStore m_evaluationStates;
    std::optional<RtPbrSurvey::EvaluationState> m_pendingEvaluationRestore;
    RtPbrSurvey::EvaluationRoi m_evaluationRoi;
    int m_selectedEvaluationStateIndex = -1;
    uint64_t m_evaluationDeleteCandidateId = 0;
    std::string m_evaluationStatus;

    // Debug logging to file (-LogToFile / -LogFPS).
    ComPtr<ID3D12InfoQueue> m_d3d12InfoQueue;
    FILE* m_logFile = nullptr;
    UINT64 m_fpsLogFrameCounter = 0;
    UINT64 m_automationFrameCounter = 0;
    void UpdateAutomatedBenchmark();
    UINT64 m_benchmarkFrameCounter = 0;
    double m_benchmarkPsSum = 0.0;
    UINT m_benchmarkPsSamples = 0;
    nlohmann::json m_benchmarkMetrics = nlohmann::json::object();
    bool m_automationScreenshotRequested = false;
    bool m_captureSessionActive = false;
    RtPbrSurvey::CaptureRequestGate m_captureRequestGate;
    int m_exitCode = 0;
    // Set when the single automated capture produced its result, so a later start is allowed.
    bool m_automatedCaptureCompleted = false;
    std::chrono::steady_clock::time_point m_captureSessionStartTime;
    RtPbrSurvey::CaptureSessionUiState m_captureSessionUiState;
    bool m_captureSessionWindowOpen = false;
    bool m_captureSessionOrbitEnabled = false;
    double m_captureSessionOrbitDegreesPerSecond = 90.0;
    RtPbrSurvey::CaptureFrameClock m_captureFrameClock;
    std::optional<RtPbrSurvey::CaptureOrbitTrack> m_captureOrbitTrack;
    RtPbrSurvey::CaptureOrbitPose m_captureOrbitPose;
    RtPbrSurvey::CaptureFrameUpdateMode m_frameUpdateMode = RtPbrSurvey::CaptureFrameUpdateMode::LiveScene;
    float m_sceneDeltaTime = 0.0f;
    double m_pathTracingGpuTimeSumMs = 0.0;
    float m_pathTracingGpuTimeMinMs = 0.0f;
    float m_pathTracingGpuTimeMaxMs = 0.0f;
    UINT64 m_pathTracingGpuTimingSampleCount = 0;
    RtPbrSurveyEngine::PathTracingDiagnostics m_rrRecoveryBaseline;
    UINT m_rrRecoveryCheckpointCount = 0;
    UINT m_rrComparisonProduction = 0;
    UINT m_rrRegressionStep = 0;
    UINT m_rrRegressionPhase = 0;
    UINT m_rrLifecycleStage = 0;
    UINT m_rrLifecycleFrames = 0;
    uint64_t m_rrLifecycleCalls = 0;
    uint64_t m_rrLifecycleResets = 0;
    uint64_t m_rrLifecyclePublished = 0;
    uint64_t m_rrLifecycleCancelled = 0;
    uint64_t m_rrLifecycleRejected = 0;
    bool m_rrLifecycleEntered = false;
    UINT m_rrLifecycleCapture = 0;
    UINT m_rrLifecycleSamplesPerFrame = 1;
    bool m_rrLifecyclePixelCenter = true;
    RtPbrSurveyEngine::CameraState m_rrLifecycleCamera;
    UINT m_pathTracingHistoryValidationStage = 0;
    UINT m_pathTracingHistoryValidationFrames = 0;
    bool m_pathTracingHistoryValidationEntered = false;
    bool m_pathTracingHistoryValidationCapturePending = false;
    std::string m_pathTracingHistoryValidationEntryResetReason;
    float m_automationOrbitStartYaw = 0.0f;
    float m_automationOrbitDistance = 5.0f;
    Platform::ReflectionCapturePlan m_reflectionCapturePlan;
    size_t m_nextReflectionCaptureIndex = 0;
    size_t m_completedReflectionCaptureCount = 0;
    bool m_reflectionCaptureInFlight = false;
    bool m_reflectionCapturePlanFailed = false;
    bool m_reflectionHdrDiagnosticInFlight = false;
    UINT64 m_reflectionHdrDiagnosticCaptureAutomationFrame = 0;
    bool m_reflectionHdrDiagnosticsComplete = false;
    bool m_reflectionConfidenceStableEvidenceApplied = false;
    bool m_reflectionHistoryDiagnosticResetApplied = false;
    bool m_lastLoggedRayReconstructionAvailable = false;
    bool m_lastLoggedRayReconstructionInputReadinessAvailable = false;
    bool m_lastLoggedRayReconstructionInputReady = false;
    bool m_lastLoggedRayReconstructionEvaluateAvailable = false;
    bool m_lastLoggedRayReconstructionEvaluateOutputAvailable = false;
    Engine::RayReconstructionSupportStatus m_lastLoggedRayReconstructionStatus =
        Engine::RayReconstructionSupportStatus::NotIntegrated;
    Engine::RayReconstructionReadinessReason m_lastLoggedRayReconstructionReadinessReason =
        Engine::RayReconstructionReadinessReason::NativeEvaluationDisabled;
    Engine::RayReconstructionSupportStatus m_lastLoggedRayReconstructionEvaluateStatus =
        Engine::RayReconstructionSupportStatus::NotIntegrated;
    const char* m_lastLoggedRayReconstructionSupportQueryResultName = "Unavailable";
    const char* m_lastLoggedRayReconstructionEvaluateResultName = "Unavailable";
    std::vector<Engine::ReflectionHdrDiagnosticFrame> m_reflectionHdrDiagnosticFrames;
};
