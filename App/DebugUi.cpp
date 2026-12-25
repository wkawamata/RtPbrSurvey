#include "stdafx.h"
#include "DebugUi.h"
#include "EvaluationCaseUi.h"
#include "SceneSelectUi.h"
#include "RtPbrSurveyApp.h"
#include "../ImGuiWidgets.h"
#include "../Runtime/SceneRendererDebugUi.h"
#include "../Ui/DebugUiPreferences.h"
#include "Ui/DirectLightUi.h"
#include "Runtime/CaptureSessionUi.h"

#include <imgui.h>
#include <imgui_stdlib.h>

#include <cmath>
#include <ctime>
#include <iomanip>
#include <commdlg.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <limits>
#include "Scene/SceneDocumentRuntimeScene.h"

#pragma comment(lib, "Comdlg32.lib")

void RunStagedAllocatorTests(ID3D12Device* device);

namespace
{

struct CameraSpeedPreset
{
    const char* label;
    float multiplier;
};

struct ShadowPreset
{
    const char* label;
    float normalBias;
    float rayTMin;
    bool softShadowEnabled;
    int sampleCount;
    float lightAngularRadius;
    float jitterStrength;
};

const char* EnvironmentSourceLabel(Engine::EnvironmentSource source)
{
    switch (source)
    {
        case Engine::EnvironmentSource::AssetHdr:
            return "Asset HDR";
        case Engine::EnvironmentSource::ProceduralStudio:
            return "Procedural Studio";
        case Engine::EnvironmentSource::ProceduralSun:
            return "Procedural Sun";
        case Engine::EnvironmentSource::ProceduralColorPanels:
            return "Procedural Color Panels";
        case Engine::EnvironmentSource::ProceduralHorizon:
            return "Procedural Horizon";
        default:
            return "Unknown";
    }
}

const char* RenderViewDescription(RtPbrSurveyEngine::RenderViewMode mode)
{
    using RenderViewMode = RtPbrSurveyEngine::RenderViewMode;

    switch (mode)
    {
        case RenderViewMode::LightPass:
            return "Final lit scene after deferred lighting and enabled reflection composite.";
        case RenderViewMode::GBufferAlbedo:
            return "GBuffer albedo: base surface color written by the material pass.";
        case RenderViewMode::GBufferNormal:
            return "GBuffer normal: encoded visible-surface normal decoded for inspection.";
        case RenderViewMode::GBufferMaterial:
            return "GBuffer material id / material data debug view.";
        case RenderViewMode::GBufferMotionVector:
            return "GBuffer motion vector: screen-space motion data for temporal effects.";
        case RenderViewMode::GBufferPBRParams:
            return "GBuffer PBR params: metallic, roughness, ambient occlusion, and related material terms.";
        case RenderViewMode::GBufferEmissive:
            return "GBuffer emissive: material emission before lighting composite.";
        case RenderViewMode::Depth:
            return "Depth buffer debug view.";
        case RenderViewMode::ReflectionDirection:
            return "Visible-surface reflection direction used for specular IBL and ray setup.";
        case RenderViewMode::ViewDirection:
            return "View direction from visible surface toward the camera.";
        case RenderViewMode::WorldPosition:
            return "Reconstructed visible-surface world position.";
        case RenderViewMode::NdotV:
            return "NdotV: cosine between visible normal and view direction.";
        case RenderViewMode::IblEnvironment:
            return "Environment cubemap sample used by IBL debug inspection.";
        case RenderViewMode::IblDiffuseIrradiance:
            return "Diffuse irradiance cubemap used for ambient diffuse IBL.";
        case RenderViewMode::IblSpecularPrefilter:
            return "Specular prefilter cubemap. Use Prefilter Mip to inspect roughness levels.";
        case RenderViewMode::IblBrdfLut:
            return "BRDF integration LUT used by split-sum specular IBL.";
        case RenderViewMode::ReflectionRayHit:
            return "Reflection ray hit mask. White means the ray hit scene geometry.";
        case RenderViewMode::ReflectionRayDistance:
            return "Reflection hit distance, normalized for debug display.";
        case RenderViewMode::ReflectionRayNormal:
            return "Normal at the reflection hit point, reconstructed from ray query hit data.";
        case RenderViewMode::ReflectionRayColor:
            return "ReflectionRayColor payload: hit albedo. This is not reflected radiance.";
        case RenderViewMode::ReflectionRayEmission:
            return "ReflectionRayEmission payload: hit emissive color before ReflectionEvaluatePass shading.";
        case RenderViewMode::ReflectionRayDistanceFade:
            return "Distance fade applied to the provisional reflection contribution.";
        case RenderViewMode::ReflectionContributionStrength:
            return "Scalar reflection contribution strength using distance fade and visible-surface roughness.";
        case RenderViewMode::ShadowMask:
            return "Ray query shadow mask. Darker pixels receive less direct light.";
        case RenderViewMode::TlasDebug:
            return "TLAS ray query debug view for acceleration-structure hit inspection.";
        case RenderViewMode::DiffuseEnvironmentVisibility:
            return "Opaque-only cosine hemisphere visibility. Black=blocked, white=visible, magenta=unsupported.\n"
                   "16 fixed rays, trace distance 10000 world units. Diagnostic only; lighting is unchanged.";
        case RenderViewMode::ReflectionRayMaterial:
            return "ReflectionRayMaterial payload: R=metallic, G=roughness, B=unlit flag at the hit point.";
        case RenderViewMode::ReflectionEvaluatedRadiance:
            return "ReflectionEvaluatedRadiance is unweighted one-bounce radiance before temporal processing and LightPass.\n"
                   "It excludes distance fade, visible-surface roughness weight, contribution intensity, and Fresnel.\n"
                   "LightPass applies those weights before adding the final reflection contribution.";
        case RenderViewMode::ReflectionSpecularEstimate:
            return "ReflectionSpecularEstimate is the experimental current-frame Cook-Torrance estimate.\n"
                   "It includes BRDF, cosine, and directional-PDF compensation, but excludes temporal processing, "
                   "user intensity, distance fade, final composite, exposure, and tone mapping.";
        case RenderViewMode::ReflectionResolvedSpecularEstimate:
            return "ReflectionResolvedSpecularEstimate is the weighted Cook-Torrance estimate after temporal resolve.\n"
                   "It is diagnostic-only and is not consumed by LightPass.";
        case RenderViewMode::ReflectionSpecularVariance:
            return "ReflectionSpecularVariance visualizes max(M2 - M1^2, 0) from the weighted estimator moments.\n"
                   "White indicates higher variance after temporal resolve; this is diagnostic-only.";
        case RenderViewMode::ReflectionSpecularConfidence:
            return "ReflectionSpecularConfidence visualizes persistent variance confidence.\n"
                   "White indicates sustained high-variance evidence; rejected or reset history is black.";
        case RenderViewMode::ReflectionSpatialPolicyInputs:
            return "Spatial policy inputs: R=persistent variance confidence, G=mapped temporal variance, "
                   "B=edge-safe non-center neighbor fraction.\n"
                   "This diagnostic does not mean that spatial filtering was applied.";
        case RenderViewMode::ReflectionResolvedRadiance:
            return "ReflectionResolvedRadiance is unweighted radiance after the experimental temporal blend.\n"
                   "Compare it with Evaluated Radiance to observe static stabilization and unreprojected motion trails.";
        case RenderViewMode::ReflectionTemporalValidity:
            return "Temporal history classification: black=no history, blue=outside history, red=depth reject, "
                   "yellow=normal reject, green=accepted. RGB history remains unchanged.";
        case RenderViewMode::ReflectionEvaluatedRadianceDirect:
            return "Reflection radiance direct-light component recomputed from the hit payload.";
        case RenderViewMode::ReflectionEvaluatedRadianceIblDiffuse:
            return "Reflection radiance diffuse IBL component recomputed from hit albedo and hit normal.";
        case RenderViewMode::ReflectionEvaluatedRadianceIblSpecular:
            return "Reflection radiance specular IBL component approximated from hit material and environment prefilter.";
        case RenderViewMode::ReflectionEvaluatedRadianceEmissive:
            return "Reflection radiance emissive component from the hit emissive payload.";
        case RenderViewMode::RayReconstructionSpecularAlbedo:
            return "DLSS RR specular albedo input generated from visible-surface albedo and metallic.";
        case RenderViewMode::RayReconstructionRoughness:
            return "DLSS RR visible-surface roughness input.";
        case RenderViewMode::RayReconstructionSpecularHitDistance:
            return "DLSS RR specular hit distance input, mapped as distance / (1 + distance).";
        case RenderViewMode::DlssInputColor:
            return "DLSS scaling input color before temporal upscaling and tone mapping.";
        default:
            return nullptr;
    }
}

RtPbrSurvey::DebugTextureSemantic ToDebugTextureSemantic(Engine::DebugTexturePreviewSemantic semantic)
{
    switch (semantic)
    {
        case Engine::DebugTexturePreviewSemantic::Color:
            return RtPbrSurvey::DebugTextureSemantic::Color;
        case Engine::DebugTexturePreviewSemantic::Normal:
            return RtPbrSurvey::DebugTextureSemantic::Normal;
        case Engine::DebugTexturePreviewSemantic::Depth:
            return RtPbrSurvey::DebugTextureSemantic::Depth;
        case Engine::DebugTexturePreviewSemantic::MotionVector:
            return RtPbrSurvey::DebugTextureSemantic::MotionVector;
        case Engine::DebugTexturePreviewSemantic::Scalar:
            return RtPbrSurvey::DebugTextureSemantic::Scalar;
        default:
            return RtPbrSurvey::DebugTextureSemantic::Color;
    }
}

bool DrawDepthVisualizationControls(Engine::DepthVisualizationSettings& settings,
                                    const Engine::DepthVisualizationSettings& defaults,
                                    const char* id)
{
    bool changed = false;
    ImGui::PushID(id);
    int mode = static_cast<int>(settings.mode);
    if (ImGui::Combo("Depth Mapping", &mode, "Raw Device\0Linear View\0Log View\0"))
    {
        settings.mode = static_cast<Engine::DepthVisualizationMode>(mode);
        changed = true;
    }
    changed |= ImGui::DragFloat("Display Near", &settings.displayNear, 0.01f, 0.0001f, 1000000.0f, "%.4f");
    changed |= ImGui::DragFloat("Display Far", &settings.displayFar, 0.1f, 0.0002f, 1000000.0f, "%.3f");
    changed |= ImGui::DragFloat("Gamma", &settings.gamma, 0.01f, 0.05f, 8.0f, "%.2f");
    changed |= ImGui::Checkbox("Invert", &settings.invert);
    ImGui::SameLine();
    if (ImGui::SmallButton("Reset"))
    {
        settings = defaults;
        changed = true;
    }
    ImGui::PopID();
    return changed;
}

RtPbrSurvey::RenderGraphGpuTimingSnapshot
BuildRenderGraphGpuTimingSnapshot(const std::vector<MyDx12Util::GpuWorkMeter::CheckPoint>& checkPoints)
{
    RtPbrSurvey::RenderGraphGpuTimingSnapshot snapshot;
    if (checkPoints.size() < 2)
    {
        return snapshot;
    }

    snapshot.totalGpuTimeMs = checkPoints.back().timeStamp;
    snapshot.frameId = checkPoints.front().frameId;
    for (size_t checkPointIndex = 1; checkPointIndex + 1 < checkPoints.size(); ++checkPointIndex)
    {
        const auto& checkPoint = checkPoints[checkPointIndex];
        const float durationMs = checkPoint.timeStamp - checkPoints[checkPointIndex - 1].timeStamp;
        if (checkPoint.passIndex >= 0)
        {
            snapshot.samples.push_back({checkPoint.passIndex, durationMs, checkPoint.name, checkPoint.passNodeId});
        }
    }
    return snapshot;
}

void DrawRenderViewDescription(RtPbrSurveyEngine::RenderViewMode mode)
{
    const char* description = RenderViewDescription(mode);
    if (description == nullptr || description[0] == '\0')
    {
        return;
    }

    ImGui::Separator();
    ImGui::TextWrapped("%s", description);
}

void ApplyEnvironmentPreset(Engine::ProceduralEnvironmentSettings& settings, Engine::EnvironmentSource source)
{
    settings = {};
    settings.source = source;

    switch (source)
    {
        case Engine::EnvironmentSource::ProceduralStudio:
            settings.skyColor = {0.50f, 0.52f, 0.54f};
            settings.groundColor = {0.16f, 0.16f, 0.15f};
            settings.lightColor = {1.0f, 0.98f, 0.92f};
            settings.lightDirection = {0.25f, 0.85f, 0.35f};
            settings.backgroundIntensity = 0.35f;
            settings.lightIntensity = 4.0f;
            settings.lightSize = 0.22f;
            settings.fillIntensity = 0.08f;
            break;
        case Engine::EnvironmentSource::ProceduralSun:
            settings.skyColor = {0.25f, 0.43f, 0.75f};
            settings.groundColor = {0.09f, 0.075f, 0.055f};
            settings.lightColor = {1.0f, 0.82f, 0.52f};
            settings.lightDirection = {0.22f, 0.72f, 0.66f};
            settings.backgroundIntensity = 0.20f;
            settings.lightIntensity = 32.0f;
            settings.lightSize = 0.035f;
            settings.fillIntensity = 0.03f;
            break;
        case Engine::EnvironmentSource::ProceduralColorPanels:
            settings.skyColor = {0.02f, 0.02f, 0.025f};
            settings.groundColor = {0.015f, 0.015f, 0.015f};
            settings.lightColor = {1.0f, 1.0f, 1.0f};
            settings.lightDirection = {0.35f, 0.75f, 0.25f};
            settings.backgroundIntensity = 0.05f;
            settings.lightIntensity = 0.0f;
            settings.lightSize = 0.12f;
            settings.fillIntensity = 0.02f;
            settings.colorPanelIntensity = 3.5f;
            break;
        case Engine::EnvironmentSource::ProceduralHorizon:
            settings.skyColor = {0.34f, 0.50f, 0.86f};
            settings.groundColor = {0.18f, 0.15f, 0.10f};
            settings.lightColor = {1.0f, 0.86f, 0.62f};
            settings.lightDirection = {0.1f, 0.08f, 0.99f};
            settings.backgroundIntensity = 0.45f;
            settings.lightIntensity = 5.0f;
            settings.lightSize = 0.12f;
            settings.fillIntensity = 0.03f;
            settings.horizonSharpness = 0.035f;
            break;
        case Engine::EnvironmentSource::AssetHdr:
        default:
            break;
    }
}

void DrawInformationWindow(bool& visible,
                           const RtPbrSurveyEngine::UiFrameContext& context,
                           const RtPbrSurvey::DebugTextureInspector* activeInspector,
                           size_t openPreviewCount,
                           const Engine::TemporalUpscalerSettings& temporalUpscalerSettings,
                           const Engine::RayReconstructionSettings& rayReconstructionSettings)
{
    if (!visible)
    {
        return;
    }

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    constexpr float margin = 12.0f;
    ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + margin,
                                  viewport->WorkPos.y + viewport->WorkSize.y - margin),
                            ImGuiCond_FirstUseEver,
                            ImVec2(0.0f, 1.0f));
    ImGui::SetNextWindowSize(ImVec2(350.0f, 0.0f), ImGuiCond_FirstUseEver);
    bool open = visible;
    if (ImGui::Begin("Information", &open, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::TextDisabled("Diagnostic Resource");
        if (activeInspector != nullptr)
        {
            ImGui::TextWrapped("%s", activeInspector->resourceName.c_str());
            ImGui::TextDisabled("%s | %zu Preview%s open",
                                activeInspector->sourceViewKind == Engine::DebugResourceViewKind::Texture ?
                                    "Texture" :
                                    "Buffer",
                                openPreviewCount,
                                openPreviewCount == 1 ? "" : "s");
        }
        else
        {
            ImGui::TextUnformatted("None");
        }

        ImGui::Separator();
        ImGui::Text("Render: %u x %u -> %u x %u",
                    context.renderWidth,
                    context.renderHeight,
                    context.outputWidth,
                    context.outputHeight);
        ImGui::Text("DLSS SR: %s | %s",
                    temporalUpscalerSettings.enabled ? "On" : "Off",
                    context.temporalUpscalerStatusText);
        const char* rayReconstructionMode = !rayReconstructionSettings.enabled ?
            "Off" :
            (rayReconstructionSettings.experimentalNativeEvaluationEnabled ? "Native" : "Fallback");
        ImGui::Text("DLSS RR: %s | %s", rayReconstructionMode, context.rayReconstructionStatusText);
    }
    ImGui::End();

    if (open != visible)
    {
        visible = open;
        RtPbrSurvey::MarkDebugUiPreferencesDirty();
    }
}

} // namespace

namespace App
{

namespace
{
void DrawWireframeInstance(const RtPbrSurveyEngine& engine,
                           const Engine::SceneMesh& mesh,
                           const Engine::InstanceData& instance,
                           const Engine::SceneMesh::Range& range)
{
    using namespace DirectX;
    const XMMATRIX world = XMMatrixTranspose(XMLoadFloat4x4(&instance.world));
    const XMFLOAT4X4 viewProjection = engine.GetDebugWireframeViewProjection();
    const XMMATRIX transform = world * XMLoadFloat4x4(&viewProjection);
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImDrawList* draw = ImGui::GetBackgroundDrawList();
    const auto project = [&](uint32_t index, ImVec2& point)
    {
        if (index >= mesh.vertices.size())
            return false;
        XMFLOAT4 clip;
        XMStoreFloat4(&clip, XMVector3Transform(XMLoadFloat3(&mesh.vertices[index].position), transform));
        if (!std::isfinite(clip.w) || clip.w <= 0.0f || clip.z < 0.0f || clip.z > clip.w)
            return false;
        const float x = clip.x / clip.w;
        const float y = clip.y / clip.w;
        if (!std::isfinite(x) || !std::isfinite(y))
            return false;
        point = ImVec2(viewport->Pos.x + (0.5f + 0.5f * x) * viewport->Size.x,
                       viewport->Pos.y + (0.5f - 0.5f * y) * viewport->Size.y);
        return true;
    };

    // Draw every triangle, but submit an indexed edge only once. In particular,
    // dense glass meshes must not silently show only their first few rings.
    std::vector<uint64_t> edges;
    edges.reserve(range.indexCount);
    for (size_t offset = 0; offset + 2 < range.indexCount; offset += 3)
    {
        const size_t index = static_cast<size_t>(range.firstIndex) + offset;
        for (size_t edge = 0; edge < 3; ++edge)
        {
            uint32_t a = mesh.indices[index + edge];
            uint32_t b = mesh.indices[index + (edge + 1) % 3];
            if (a == b || a >= mesh.vertices.size() || b >= mesh.vertices.size())
                continue;
            if (a > b)
                std::swap(a, b);
            edges.push_back((static_cast<uint64_t>(a) << 32) | b);
        }
    }
    std::sort(edges.begin(), edges.end());
    edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
    for (uint64_t edge : edges)
    {
        ImVec2 a, b;
        if (project(static_cast<uint32_t>(edge >> 32), a) && project(static_cast<uint32_t>(edge), b))
            draw->AddLine(a, b, IM_COL32(42, 255, 182, 200));
    }
}

struct WireframeSelection
{
    bool enabled = false;
};
} // namespace

void DrawWireframeOverlay(const RtPbrSurveyEngine& engine, bool showControls)
{
    static int instanceIndex = 0;
    static bool showCurrent = false;
    static const Engine::SceneMesh* selectedMesh = nullptr;
    static std::vector<WireframeSelection> selections;

    const auto& scene = engine.GetDebugWireframeScene();
    if (selectedMesh != scene.mesh)
    {
        selections.clear();
        instanceIndex = 0;
        selectedMesh = scene.mesh;
    }
    selections.resize(scene.instances.size());
    const int count = static_cast<int>((std::min)(
        scene.instances.size(), static_cast<size_t>(engine.GetDebugWireframeInstanceCount())));
    if (scene.mesh == nullptr || count == 0)
        return;

    const auto& mesh = *scene.mesh;
    instanceIndex = std::clamp(instanceIndex, 0, count - 1);
    if (showControls)
    {
        if (ImGui::TreeNode("Wireframe"))
        {
            ImGuiWidgets::SliderIntWithControls("Wireframe Instance Id", &instanceIndex, 0, count - 1, 1, 0);
            auto& selection = selections[instanceIndex];
            ImGui::Checkbox("Wireframe Enable", &selection.enabled);
            ImGui::SameLine();
            if (ImGui::Button("All Clear##Wireframe"))
                std::fill(selections.begin(), selections.end(), WireframeSelection{});

            const auto& instance = scene.instances[instanceIndex];
            ImGui::Checkbox("Show Current Id Wireframe", &showCurrent);
            if ((selection.enabled || showCurrent) && instance.meshId < mesh.ranges.size())
            {
                ImGui::Text("Wireframe: all %u triangles", mesh.ranges[instance.meshId].indexCount / 3);
            }
            ImGui::TreePop();
        }
        return;
    }

    for (int index = 0; index < count; ++index)
    {
        if (!selections[index].enabled && !(showCurrent && index == instanceIndex))
            continue;
        const auto& instance = engine.GetDebugWireframeInstances()[index];
        if (!Engine::HasRenderableTransform(instance) || instance.meshId >= mesh.ranges.size())
            continue;
        const auto& range = mesh.ranges[instance.meshId];
        if (range.firstIndex > mesh.indices.size() || range.indexCount > mesh.indices.size() - range.firstIndex)
            continue;
        DrawWireframeInstance(engine, mesh, instance, range);
    }
}

void DrawDebugUi(RtPbrSurveyApp& app, const RtPbrSurveyEngine::UiFrameContext& context)
{
    RtPbrSurvey::DebugUiPreferences& debugUiPreferences = RtPbrSurvey::GetDebugUiPreferences();
    using RenderingPath = RtPbrSurveyEngine::RenderingPath;
    using RenderViewMode = RtPbrSurveyEngine::RenderViewMode;
    using CameraMode = RtPbrSurvey::DebugCameraController::Mode;
    static bool renderGraphWindowOpen = false;
    static bool workMeterWindowOpen = false;
    static bool evaluationCasesWindowOpen = false;
    static bool arrangeDebugTexturePreviewsRequested = false;
    static uint64_t activeDiagnosticInspectorId = 0;

    // The app owns results while an automated request is pending. Completed automation must
    // not consume later GUI screenshots or change the completed capture-plan counters.
    if (!app.IsAutomatedCaptureBlocking())
    {
        if (const std::optional<RtPbrSurvey::ScreenshotResult> result = app.m_sceneRenderer.ConsumeScreenshotResult())
        {
            app.m_screenshotLocation = result->succeeded ? result->path.parent_path() : std::filesystem::path{};
            app.m_screenshotStatus = result->succeeded ?
                "Saved: " + result->path.string() :
                "Capture failed: " + result->error;
        }
    }

    if (app.m_appMode == RtPbrSurveyApp::AppMode::TopMenu)
    {
        App::DrawSceneSelectUi(app, evaluationCasesWindowOpen);
        if (evaluationCasesWindowOpen)
        {
            App::DrawEvaluationCasesWindow(app, App::EvaluationCaseScope::AllScenes);
        }
        return;
    }

    if (app.m_appMode == RtPbrSurveyApp::AppMode::SceneEditorStart)
    {
        App::DrawSceneEditorStartUi(app);
        return;
    }

    if (app.m_appMode == RtPbrSurveyApp::AppMode::SceneEditorEdit)
    {
        App::DrawSceneEditorEditUi(app);
        App::DrawSceneEditorTransformUi(app);
        return;
    }

    ImGui::SetNextWindowSize(ImVec2(400, 140), ImGuiCond_FirstUseEver);
    ImGui::Begin("Debug", nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    Engine::SampleScene& loadedScene = app.LoadedScene();
    Engine::SceneMesh& sceneMesh = loadedScene.GetMesh();

    bool collapseAllRequested = false;
    if (ImGui::CollapsingHeader("Scene", ImGuiTreeNodeFlags_DefaultOpen))
    {
        const char* sceneName = loadedScene.Name();
        const char* sceneNameBreak = strchr(sceneName, ':');
        const bool splitSceneName = sceneNameBreak != nullptr && sceneNameBreak[1] == ' ';
        if (splitSceneName)
        {
            ImGui::TextColored(ImVec4(0.65f, 0.78f, 0.95f, 1.0f), "%.*s",
                               static_cast<int>(sceneNameBreak - sceneName),
                               sceneName);
            ImGui::Indent();
        }
        ImGui::TextColored(ImVec4(0.95f, 0.82f, 0.35f, 1.0f), "%s",
                           splitSceneName ? sceneNameBreak + 2 : sceneName);

        constexpr const char* closeSceneLabel = "Close Scene";
        constexpr const char* collapseAllLabel = "Collapse All";
        const ImGuiStyle& style = ImGui::GetStyle();
        const float buttonsWidth = ImGui::CalcTextSize(closeSceneLabel).x + ImGui::CalcTextSize(collapseAllLabel).x +
                                   style.FramePadding.x * 4.0f + style.ItemSpacing.x;
        const float rightEdge = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        if (ImGui::GetItemRectMax().x + 12.0f + buttonsWidth <= rightEdge)
        {
            ImGui::SameLine(0.0f, 12.0f);
        }
        const bool closeSceneRequested = ImGui::Button(closeSceneLabel);
        ImGui::SameLine();
        collapseAllRequested = ImGui::Button(collapseAllLabel);
        if (splitSceneName)
        {
            ImGui::Unindent();
        }
        if (closeSceneRequested)
        {
            app.RequestCloseRunningScene();
            ImGui::End();
            return;
        }
        ImGui::Separator();
        ImGui::Text("CPU Frame: %.2f ms (%.1f FPS)", context.cpuFrameTime,
                    context.cpuFrameTime > 0.0f ? 1000.0f / context.cpuFrameTime : 0.0f);
        ImGui::Text("GPU Total: %.6f ms",
                    context.gpuCheckPoints.size() >= 2 ? context.gpuCheckPoints.back().timeStamp : 0.0f);
        ImGui::Text("Rendering Buffers (GBuffer): %u x %u", context.renderWidth, context.renderHeight);
        ImGui::Text("Output Buffer: %u x %u", context.outputWidth, context.outputHeight);
        ImGui::Text("Ray Tracing: %s (Tier %ls, raw=%d)",
                    context.rayTracingSupported ? "Supported" : "Not supported",
                    context.rayTracingTierName,
                    context.rayTracingTierRaw);
    }

    if (ImGui::CollapsingHeader("SubWindow", ImGuiTreeNodeFlags_DefaultOpen))
    {
        const auto sameLineIfFits = [](const char* label)
        {
            const ImGuiStyle& style = ImGui::GetStyle();
            const float rightEdge = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
            const float width = ImGui::GetFrameHeight() + style.ItemInnerSpacing.x + ImGui::CalcTextSize(label).x;
            if (ImGui::GetItemRectMax().x + style.ItemSpacing.x + width <= rightEdge)
            {
                ImGui::SameLine();
            }
        };
        ImGui::Checkbox("RenderGraph", &renderGraphWindowOpen);
        sameLineIfFits("WorkMeter");
        ImGui::Checkbox("WorkMeter", &workMeterWindowOpen);
        sameLineIfFits("Evaluation Cases");
        ImGui::Checkbox("Evaluation Cases", &evaluationCasesWindowOpen);
        ImGui::Checkbox("Capture Session", &app.m_captureSessionWindowOpen);
        sameLineIfFits("Information");
        if (ImGui::Checkbox("Information", &debugUiPreferences.informationWindowVisible))
        {
            RtPbrSurvey::MarkDebugUiPreferencesDirty();
        }
    }

    ImGui::Separator();
    ImGui::BeginChild("DebugControls");
    if (collapseAllRequested)
    {
        // Use the section IDs directly so conditional sections close even while hidden.
        constexpr const char* headers[] = {
            "Basic Settings###Scene", "Camera", "Direct Lighting###PBR Lighting",
            "Image Based Lighting (IBL)", "Rendering", "Path Tracing Ray Settings##RenderingPtRaySettings", "Hybrid Reflection",
            "Material Controls", "RayQuery Shadow", "DLSS", "DLSS Input Debug", "Tone Mapping",
            "Pixel Pick (Ctrl+Click)", "Specular Debug Lines", "Scene Config",
        };
        ImGuiStorage* storage = ImGui::GetStateStorage();
        for (const char* header : headers)
        {
            storage->SetInt(ImGui::GetID(header), 0);
        }
    }

    struct WorkMeterHistory
    {
        enum { Capacity = 4096 };
        enum class RrImage { None, New, Repeated };
        std::array<double, Capacity> sampleTimes{};
        std::array<RrImage, Capacity> rrImages{};
        uint64_t lastRrImageCount = 0;
        float historySeconds = 2.0f;
        std::array<float, Capacity> cpu{}, renderGraphDocument{}, gpu{}, fps{}, frameFps{}, rrSdk{}, rrConversion{};
        int count = 0;
        int next = 0;
        int lastFrame = -1;
        bool frozen = false;
        bool showRr = true;
        float timeRange = 50.0f;
        float fpsRange = 120.0f;
        uint64_t lastGpuPacket = 0;
        bool newGpuPacket = false;
        int missingMode = 0; // gaps, held observations, or explicit zero cadence.
    };
    static WorkMeterHistory workMeterHistory;
    struct WorkMeterAverage
    {
        struct Value
        {
            std::string name;
            double sum = 0.0;
            int samples = 0;
        };

        int frameCount = 120;
        int targetFrames = 0;
        int collectedFrames = 0;
        int lastFrame = -1;
        bool collecting = false;
        std::string description;
        std::vector<Value> values;
        std::filesystem::path outputPath;
        std::string status;

        void Add(const std::string& name, double value)
        {
            if (!std::isfinite(value) || value < 0.0)
            {
                return;
            }
            auto entry = std::find_if(values.begin(), values.end(), [&name](const Value& candidate)
                                      { return candidate.name == name; });
            if (entry == values.end())
            {
                values.push_back({name});
                entry = values.end() - 1;
            }
            entry->sum += value;
            ++entry->samples;
        }
    };
    static WorkMeterAverage workMeterAverage;
    const int workMeterFrame = ImGui::GetFrameCount();
    constexpr const char* renderGraphCpuLabel = "CPU Render Graph Document (ms)";
    auto& average = workMeterAverage;
    if (average.collecting && average.lastFrame != workMeterFrame)
    {
        average.lastFrame = workMeterFrame;
        average.Add("CPU Frame (ms)", context.cpuFrameTime);
        average.Add(renderGraphCpuLabel, context.renderGraphDocumentCpuMs);
        const auto& cpuTiming = app.m_sceneRenderer.CpuFrameTiming();
        if (cpuTiming.available)
        {
            for (size_t i = 0; i < RtPbrSurvey::kRendererCpuPhaseCount; ++i)
            {
                average.Add(std::string("CPU ") + RtPbrSurvey::kRendererCpuPhaseNames[i] + " (ms)", cpuTiming.ms[i]);
            }
        }
        const double frameSeconds = ImGui::GetIO().DeltaTime;
        average.Add("Wall Frame (ms)", frameSeconds * 1000.0);
        if (context.cpuFrameTime > 0.0f)
        {
            average.Add("CPU FPS", 1000.0 / context.cpuFrameTime);
        }
        if (frameSeconds > 0.0)
        {
            average.Add("Wall FPS", 1.0 / frameSeconds);
        }
        const auto& checkPoints = context.gpuCheckPoints;
        if (checkPoints.size() >= 2)
        {
            average.Add("GPU Total (ms)", checkPoints.back().timeStamp);
            for (size_t i = 1; i + 1 < checkPoints.size(); ++i)
            {
                average.Add("GPU[" + std::to_string(i) + "] " + checkPoints[i].name + " (ms)",
                            checkPoints[i].timeStamp - checkPoints[i - 1].timeStamp);
            }
        }
        const auto& timing = context.pathTracingDiagnostics.reconstructionTimings;
        if (timing.rrSdk.available)
        {
            average.Add("RR SDK (ms)", timing.rrSdk.milliseconds);
        }
        if (timing.rrConversion.available)
        {
            average.Add("RR Input Conversion (ms)", timing.rrConversion.milliseconds);
        }
        if (++average.collectedFrames >= average.targetFrames)
        {
            average.collecting = false;
            std::ostringstream output;
            output << "[WorkMeter Average] " << average.description << "\n"
                   << "FrameCount: " << average.collectedFrames << "\n"
                   << "GPU: latest completed frame per UI frame (delayed readback).\n"
                   << "FPS: arithmetic mean of per-frame FPS.\n" << std::fixed << std::setprecision(6);
            for (const auto& value : average.values)
            {
                output << value.name << ": " << value.sum / value.samples
                       << " (samples=" << value.samples << ")\n";
            }
            output << "[WorkMeter Average End]\n";
            const std::string result = output.str();
            if (average.outputPath.empty())
            {
                OutputDebugStringA(result.c_str());
                average.status = "Sent to debugger";
            }
            else
            {
                std::ofstream file(average.outputPath, std::ios::binary);
                file << result;
                file.close();
                average.status = file ? "Saved to text file" : "Could not save the text file";
            }
        }
    }
    if (!workMeterHistory.frozen && workMeterHistory.lastFrame != workMeterFrame)
    {
        auto& history = workMeterHistory;
        if (history.lastFrame >= 0 && workMeterFrame != history.lastFrame + 1)
            history.count = history.next = 0;
        const int index = history.next;
        history.cpu[index] = std::isfinite(context.cpuFrameTime) ? (std::max)(context.cpuFrameTime, 0.0f) : 0.0f;
        history.renderGraphDocument[index] = context.renderGraphDocumentCpuMs;
        history.fps[index] = history.cpu[index] > 0.0f ? 1000.0f / history.cpu[index] : 0.0f;
        // Win32 NewFrame measures wall-clock time, including frame waits.
        // This is independent of scene simulation time and CPU work duration.
        const float frameSeconds = ImGui::GetIO().DeltaTime;
        const auto& engine = app.m_sceneRenderer.EngineForDebugTools();
        const uint64_t rrImageCount = engine.RrImagesPresented();
        const double now = ImGui::GetTime();
        history.sampleTimes[index] = now;
        history.rrImages[index] = WorkMeterHistory::RrImage::None;
        if (history.count != 0 && engine.LastPresentUsedRr())
        {
            history.rrImages[index] = rrImageCount != history.lastRrImageCount
                ? WorkMeterHistory::RrImage::New : WorkMeterHistory::RrImage::Repeated;
        }
        history.lastRrImageCount = rrImageCount;
        history.frameFps[index] = std::isfinite(frameSeconds) && frameSeconds > 0.0f ? 1.0f / frameSeconds : 0.0f;
        const float missing = std::numeric_limits<float>::quiet_NaN();
        const uint64_t packet = context.gpuCheckPoints.size() >= 2 ? context.gpuCheckPoints.front().frameId : 0;
        history.newGpuPacket = packet != 0 && packet != history.lastGpuPacket;
        history.gpu[index] = history.newGpuPacket ? context.gpuCheckPoints.back().timeStamp : missing;
        const auto& timing = context.pathTracingDiagnostics.reconstructionTimings;
        history.rrSdk[index] = history.newGpuPacket && timing.rrSdk.available ? timing.rrSdk.milliseconds : missing;
        history.rrConversion[index] = history.newGpuPacket && timing.rrConversion.available ? timing.rrConversion.milliseconds : missing;
        if (history.newGpuPacket)
            history.lastGpuPacket = packet;
        history.next = (index + 1) % WorkMeterHistory::Capacity;
        history.count = (std::min)(history.count + 1, static_cast<int>(WorkMeterHistory::Capacity));
        history.lastFrame = workMeterFrame;
    }
    const auto drawWorkMeter = [&context, &app, renderGraphCpuLabel]()
    {
        auto& history = workMeterHistory;
        const ImVec4 renderGraphCpuColor(1.0f, 0.68f, 0.25f, 1.0f);
        if (app.m_titleFpsRrSelected)
        {
            ImGui::Text("New RR images presented: %.1f FPS", app.m_rrImageFps);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Distinct RR images in successful Present calls per elapsed second.");
        }
        if (ImGui::TreeNode("Graphs##WorkMeter"))
        {
            if (ImGui::Checkbox("Freeze graphs", &history.frozen) && !history.frozen)
                history.count = history.next = 0;
            ImGui::SameLine();
            if (ImGui::Button("Clear##WorkMeter"))
                history.count = history.next = 0;
            ImGui::Checkbox("RR stage graphs", &history.showRr);
            ImGui::Combo("GPU/RR missing samples", &history.missingMode,
                         "Gaps\0Hold last (stale)\0Zero (execution cadence)\0");
            ImGui::SliderFloat("Time range (ms)", &history.timeRange, 1.0f, 200.0f, "%.1f");
            ImGui::SliderFloat("FPS range", &history.fpsRange, 10.0f, 500.0f, "%.0f");
            ImGui::SliderFloat("History span (s)", &history.historySeconds, 0.25f, 10.0f, "%.2f");
            ImGui::Text("X: -%.2f to 0 s, Y: ms / FPS", history.historySeconds);
            ImGui::TextWrapped("No smoothing. GPU/RR samples use completed GPU packet IDs. Gaps mean no new "
                               "readback or a stage absent from that packet. Hold last shows stale data; Zero shows cadence.");
            ImGui::Text("Latest GPU packet: %llu (%s)", static_cast<unsigned long long>(history.lastGpuPacket),
                        history.frozen ? "frozen" : history.newGpuPacket ? "new readback" : "no new readback");
            const auto plot = [&history](const char* label, const auto& values, float maximum,
                                         bool gpuSignal = false, const ImVec4* color = nullptr, bool markRrImages = false)
            {
                if (color)
                    ImGui::TextColored(*color, "%s", label);
                else
                    ImGui::TextUnformatted(label);
                if (history.count == 0)
                    return;
                const int offset = history.count == WorkMeterHistory::Capacity ? history.next : 0;
                const int newest = (offset + history.count - 1) % WorkMeterHistory::Capacity;
                const double endTime = history.sampleTimes[newest];
                const double startTime = endTime - history.historySeconds;
                const ImVec2 start = ImGui::GetCursorScreenPos();
                const ImVec2 size((std::max)(ImGui::GetContentRegionAvail().x, 1.0f), 72.0f);
                ImGui::PushID(label);
                ImGui::InvisibleButton("##Frames", size);
                ImDrawList* draw = ImGui::GetWindowDrawList();
                const ImU32 lineColor = color ? ImGui::GetColorU32(*color) : ImGui::GetColorU32(ImGuiCol_PlotLines);
                draw->AddRectFilled(start, ImVec2(start.x + size.x, start.y + size.y), ImGui::GetColorU32(ImGuiCol_FrameBg));
                float held = std::numeric_limits<float>::quiet_NaN();
                float previous = held;
                int latestMeasured = -1;
                for (int i = 0; i < history.count; ++i)
                {
                    const int sample = (offset + i) % WorkMeterHistory::Capacity;
                    if (history.sampleTimes[sample] < startTime)
                        continue;
                    const float raw = values[sample];
                    float value = raw;
                    if (std::isfinite(raw))
                    {
                        held = raw;
                        latestMeasured = i;
                    }
                    else if (gpuSignal && history.missingMode == 1)
                        value = held;
                    else if (gpuSignal && history.missingMode == 2)
                        value = 0;
                    const auto point = [&](int x, float y)
                    {
                        const double elapsed = history.sampleTimes[(offset + x) % WorkMeterHistory::Capacity] - startTime;
                        return ImVec2(start.x + size.x * static_cast<float>(elapsed / history.historySeconds),
                                      start.y + size.y * (1.0f - std::clamp(y / maximum, 0.0f, 1.0f)));
                    };
                    if (std::isfinite(value))
                    {
                        ImU32 sampleColor = lineColor;
                        if (markRrImages && history.rrImages[sample] == WorkMeterHistory::RrImage::Repeated)
                            sampleColor = IM_COL32(145, 150, 158, 255);
                        else if (markRrImages && history.rrImages[sample] == WorkMeterHistory::RrImage::New)
                            sampleColor = IM_COL32(85, 181, 255, 255);
                        const ImVec2 p = point(i, value);
                        if (i > 0 && std::isfinite(previous))
                            draw->AddLine(point(i - 1, previous), p, sampleColor);
                        else
                            draw->AddCircleFilled(p, 1.5f, sampleColor);
                    }
                    previous = value;
                }
                char overlay[96];
                if (latestMeasured >= 0)
                    snprintf(overlay, sizeof(overlay), "Last measured: %.2f (%d UI frames ago)", held,
                             history.count - 1 - latestMeasured);
                else
                    snprintf(overlay, sizeof(overlay), "No measurement in this window");
                draw->AddText(ImVec2(start.x + 5, start.y + 3), ImGui::GetColorU32(ImGuiCol_Text), overlay);
                ImGui::PopID();
            };
            plot("FPS (wall-clock frame interval)", history.frameFps, history.fpsRange, false, nullptr, true);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("1 / elapsed time between UI frames, including waits. This is not the RR output update rate.");
            if (context.pathTracingDiagnostics.reconstructionPresentation.requested ==
                Engine::PathTracingReconstructionBackend::Rr)
                ImGui::TextUnformatted("Blue: new RR image   Gray: repeated RR image");
            plot("CPU Frame Time (ms)", history.cpu, history.timeRange);
            plot(renderGraphCpuLabel, history.renderGraphDocument, history.timeRange, false, &renderGraphCpuColor);
            plot("GPU Total Time (ms)", history.gpu, history.timeRange, true);
            plot("CPU FPS (1000 / CPU Frame Time)", history.fps, history.fpsRange);
            if (history.showRr)
            {
                const auto& stages = context.pathTracingDiagnostics.reconstructionTimings;
                ImGui::Text("RR SDK: %s; conversion: %s",
                    history.frozen ? "frozen" : !history.newGpuPacket ? "no new readback" : stages.rrSdk.available ? "measured" : "not in packet",
                    history.frozen ? "frozen" : !history.newGpuPacket ? "no new readback" : stages.rrConversion.available ? "measured" : "not in packet");
                plot("RR SDK (ms)", history.rrSdk, history.timeRange, true);
                plot("RR Input Conversion (ms)", history.rrConversion, history.timeRange, true);
            }

            ImGui::TreePop();
        }
        const auto& presentation = app.m_sceneRenderer.EngineForDebugTools();
        ImGui::Text("Present: interval=%u flags=0x%X, tearing=%s", presentation.LastPresentInterval(),
                    presentation.LastPresentFlags(), presentation.TearingSupported() ? "supported" : "unavailable");
        if (ImGui::TreeNode("Average##WorkMeter"))
        {
            auto& average = workMeterAverage;
            ImGui::BeginDisabled(average.collecting);
            ImGuiWidgets::SliderIntWithControls("FrameCount", &average.frameCount, 1, 1000000, 1, 120);
            average.frameCount = (std::clamp)(average.frameCount, 1, 1000000);
            bool startCollection = ImGui::Button("OutputAverage");
            if (startCollection)
            {
                average.outputPath.clear();
            }
            ImGui::SameLine();
            if (ImGui::Button("Save Average to File"))
            {
                wchar_t fileName[32768] = L"workmeter-average.txt";
                OPENFILENAMEW dialog{};
                dialog.lStructSize = sizeof(dialog);
                dialog.hwndOwner = GetActiveWindow();
                dialog.lpstrFilter = L"Text files (*.txt)\0*.txt\0All files (*.*)\0*.*\0";
                dialog.lpstrFile = fileName;
                dialog.nMaxFile = static_cast<DWORD>(std::size(fileName));
                dialog.lpstrDefExt = L"txt";
                dialog.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
                if (GetSaveFileNameW(&dialog))
                {
                    average.outputPath = fileName;
                    startCollection = true;
                }
                else if (CommDlgExtendedError() != 0)
                {
                    average.status = "Could not open the save dialog";
                }
            }
            if (startCollection)
            {
                average.status.clear();
                average.targetFrames = average.frameCount;
                average.collectedFrames = 0;
                average.lastFrame = ImGui::GetFrameCount();
                average.values.clear();
                std::ostringstream description;
                description << "VSync=" << (app.m_sceneRenderer.EngineForDebugTools().VSyncEnabled() ? "On" : "Off") << ", Scene=" << app.LoadedScene().Name()
                            << ", instances=" << app.m_displayInstanceCount
                            << ", render=" << context.renderWidth << "x" << context.renderHeight
                            << ", output=" << context.outputWidth << "x" << context.outputHeight;
                description << ", presentInterval=" << presentation.LastPresentInterval()
                            << ", instancing=" << (presentation.GeometryInstancingEnabled() ? "On" : "Off")
                            << ", presentFlags=" << presentation.LastPresentFlags()
                            << ", tearingSupported=" << presentation.TearingSupported();
                if (app.m_renderingPath == RenderingPath::PathTracing)
                {
                    description << ", throughputThreshold=" << app.m_sceneRenderer.GetPathTracingSettings().throughputThreshold;
                }
                average.description = description.str();
                average.collecting = true;
            }
            ImGui::EndDisabled();
            if (average.collecting)
            {
                ImGui::Text("Collecting: %d / %d", average.collectedFrames, average.targetFrames);
            }
            else if (!average.status.empty())
            {
                ImGui::TextUnformatted(average.status.c_str());
            }
            ImGui::TextWrapped("Collects the next UI frames, independent of Freeze graphs. "
                               "Keep the scene and settings unchanged.");
            ImGui::TreePop();
        }
        ImGui::Separator();
        ImGui::Text("CPU Frame: %.2f ms (%.1f FPS)", context.cpuFrameTime,
                    context.cpuFrameTime > 0.0f ? 1000.0f / context.cpuFrameTime : 0.0f);
        ImGui::TextColored(renderGraphCpuColor, "CPU Render Graph Document: %.3f ms", context.renderGraphDocumentCpuMs);
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("CPU time to build debug graph information. Split RR adds production and presentation.");
        }

        struct GpuTimingRow
        {
            std::string name;
            float milliseconds = 0.0f;
            bool available = false;
        };
        static std::vector<GpuTimingRow> gpuRows;
        for (auto& row : gpuRows)
        {
            row.available = false;
            row.milliseconds = 0.0f;
        }
        const auto& gpuCheckPoints = context.gpuCheckPoints;
        for (size_t i = 1; i + 1 < gpuCheckPoints.size(); ++i)
        {
            const auto& checkPoint = gpuCheckPoints[i];
            // Match each occurrence separately when a pass name is repeated.
            auto row = std::find_if(gpuRows.begin(), gpuRows.end(), [&checkPoint](const GpuTimingRow& candidate)
            {
                return !candidate.available && candidate.name == checkPoint.name;
            });
            if (row == gpuRows.end())
            {
                gpuRows.push_back({checkPoint.name});
                row = gpuRows.end() - 1;
            }
            row->milliseconds = checkPoint.timeStamp - gpuCheckPoints[i - 1].timeStamp;
            row->available = true;
        }
        if (ImGui::TreeNode("Meter##WorkMeter"))
        {
            const bool gpuBarVSync = app.m_sceneRenderer.EngineForDebugTools().VSyncEnabled();
            const float gpuBarFrameMs = gpuBarVSync ? 33.3f :
                (std::isfinite(context.cpuFrameTime) ? (std::max)(context.cpuFrameTime, 0.0f) : 0.0f);
            const float gpuBarMaxMs = (std::max)(gpuBarFrameMs, 0.000001f);
            const ImVec2 gpuBarSize((std::max)(ImGui::GetContentRegionAvail().x, 1.0f), ImGui::GetFrameHeight());
            const float cpuBarMs = std::isfinite(context.cpuFrameTime) ?
                                       (std::max)(context.cpuFrameTime, 0.0f) : 0.0f;
            ImGui::Text("CPU Frame: %.3f ms", cpuBarMs);
            const ImVec2 cpuBarStart = ImGui::GetCursorScreenPos();
            ImGui::InvisibleButton("CPU Frame Bar##WorkMeter", gpuBarSize);
            ImDrawList* cpuDrawList = ImGui::GetWindowDrawList();
            cpuDrawList->AddRectFilled(cpuBarStart,
                                      ImVec2(cpuBarStart.x + gpuBarSize.x, cpuBarStart.y + gpuBarSize.y),
                                      ImGui::GetColorU32(ImGuiCol_FrameBg));
            const float cpuBarFraction = (std::min)(cpuBarMs / gpuBarMaxMs, 1.0f);
            cpuDrawList->AddRectFilled(cpuBarStart,
                                      ImVec2(cpuBarStart.x + cpuBarFraction * gpuBarSize.x,
                                             cpuBarStart.y + gpuBarSize.y),
                                      ImGui::GetColorU32(ImGuiCol_PlotHistogram));
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("CPU Frame: %.3f / %.3f ms (%.1f%%)%s", cpuBarMs, gpuBarFrameMs,
                                  cpuBarMs / gpuBarMaxMs * 100.0f,
                                  cpuBarMs > gpuBarMaxMs ? " (overflow)" : "");
            }
            ImGui::TextUnformatted("GPU passes");
            const ImVec2 gpuBarStart = ImGui::GetCursorScreenPos();
            ImGui::InvisibleButton("GPU Pass Distribution##WorkMeter", gpuBarSize);
            ImDrawList* drawList = ImGui::GetWindowDrawList();
            drawList->AddRectFilled(gpuBarStart,
                                   ImVec2(gpuBarStart.x + gpuBarSize.x, gpuBarStart.y + gpuBarSize.y),
                                   ImGui::GetColorU32(ImGuiCol_FrameBg));
            float cumulativeMs = 0.0f;
            for (size_t i = 0; i < gpuRows.size(); ++i)
            {
                const auto& row = gpuRows[i];
                const float durationMs = row.available && std::isfinite(row.milliseconds) ?
                                             (std::max)(row.milliseconds, 0.0f) : 0.0f;
                const float startFraction = (std::min)(cumulativeMs / gpuBarMaxMs, 1.0f);
                cumulativeMs += durationMs;
                const float endFraction = (std::min)(cumulativeMs / gpuBarMaxMs, 1.0f);
                if (endFraction <= startFraction)
                {
                    continue;
                }
                const ImVec2 segmentStart(gpuBarStart.x + startFraction * gpuBarSize.x, gpuBarStart.y);
                const ImVec2 segmentEnd(gpuBarStart.x + endFraction * gpuBarSize.x,
                                        gpuBarStart.y + gpuBarSize.y);
                const ImVec4 color = ImColor::HSV(static_cast<float>(i) * 0.618034f, 0.65f, 0.9f).Value;
                drawList->AddRectFilled(segmentStart, segmentEnd, ImGui::GetColorU32(color));
                if (ImGui::IsItemHovered() && ImGui::IsMouseHoveringRect(segmentStart, segmentEnd))
                {
                    ImGui::SetTooltip("GPU[%d] %s: %.3f ms (%.1f%% of %.3f ms)",
                                      static_cast<int>(i + 1), row.name.c_str(), durationMs,
                                      durationMs / gpuBarMaxMs * 100.0f, gpuBarFrameMs);
                }
            }
            ImGui::Text("GPU passes: %.3f / %.3f ms (%s)%s", cumulativeMs, gpuBarFrameMs,
                        gpuBarVSync ? "30 Hz" : "CPU Frame",
                        cumulativeMs > gpuBarMaxMs ? " (overflow)" : "");
            ImGui::TreePop();
        }
        for (size_t i = 0; i < gpuRows.size(); ++i)
        {
            const auto& row = gpuRows[i];
            const ImVec4 color = ImColor::HSV(static_cast<float>(i) * 0.618034f, 0.65f, 0.9f).Value;
            ImGui::TextColored(color, "GPU[%d] %s: %.6f ms", static_cast<int>(i + 1), row.name.c_str(), row.milliseconds);
        }
        if (gpuCheckPoints.size() >= 2)
            ImGui::Text("GPU Total: %.6f ms", gpuCheckPoints.back().timeStamp);
        else
            ImGui::TextUnformatted("GPU Total: 0.000000 ms");
    };

    if (ImGui::CollapsingHeader("Basic Settings###Scene"))
    {
        bool vsync = app.m_sceneRenderer.EngineForDebugTools().VSyncEnabled();
        if (ImGui::Checkbox("VSync##BasicSettings", &vsync))
        {
            app.m_sceneRenderer.EngineForDebugTools().SetVSyncEnabled(vsync);
        }

        if (dynamic_cast<const Engine::GltfGridBenchmarkScene*>(&loadedScene) != nullptr)
        {
            bool instancing = app.m_sceneRenderer.EngineForDebugTools().GeometryInstancingEnabled();
            if (ImGui::Checkbox("Instancing##BasicSettings", &instancing))
            {
                app.m_sceneRenderer.EngineForDebugTools().SetGeometryInstancing(instancing);
            }
        }

        ImGuiWidgets::SliderIntWithControls("Display Instance Count", &app.m_displayInstanceCount, 0,
                                             loadedScene.MaxDisplayInstanceCount(), 1, 0);
        loadedScene.SetDisplayInstanceCount(app.m_displayInstanceCount);
        ImGuiWidgets::SliderFloatWithControls("Mesh Scale", &app.m_meshScale, 0.1f, 2.0f, 0.05f, 0.5f);
        ImGui::ColorEdit4("Background Color", app.m_backBufferClearColor.data());
    }
    if (ImGui::CollapsingHeader("Camera"))
    {
        ImGui::BeginDisabled(app.IsCaptureOrbitActive());
        int cameraMode = static_cast<int>(app.DebugCamera().GetMode());
        if (ImGui::Combo("Mode", &cameraMode, "FreeLook\0Arcball\0"))
        {
            app.DebugCamera().SetMode(static_cast<CameraMode>(cameraMode));
        }

        {
            static constexpr CameraSpeedPreset presets[] = {
                {"1/10", 0.1f},
                {"1/5",  0.2f},
                {"1/3",  0.333f},
                {"1/2",  0.5f},
                {"x1",   1.0f},
                {"x2",   2.0f},
                {"x3",   3.0f},
                {"x5",   5.0f},
                {"x10", 10.0f},
            };
            for (const auto& p : presets)
            {
                const bool isActive = (app.DebugCamera().SpeedMultiplier() == p.multiplier);
                if (isActive)
                    ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
                if (ImGui::SmallButton(p.label))
                    app.DebugCamera().SetSpeedMultiplier(p.multiplier);
                if (isActive)
                    ImGui::PopStyleColor();
                ImGui::SameLine();
            }
            ImGui::NewLine();
            static constexpr float defaultUp[] = {0.0f, 1.0f, 0.0f};
            ImGuiWidgets::SliderFloat3WithControls(
                "Up", &loadedScene.GetScene().camera.up.x, -1.0f, 1.0f, 0.05f, defaultUp);
            const char* projectionLabels[] = {"Perspective", "Orthographic"};
            int projection = loadedScene.GetScene().camera.projection == Engine::CameraProjection::Orthographic ? 1 : 0;
            if (ImGui::Combo("Projection", &projection, projectionLabels, IM_ARRAYSIZE(projectionLabels)))
            {
                loadedScene.GetScene().camera.projection =
                    projection == 1 ? Engine::CameraProjection::Orthographic : Engine::CameraProjection::Perspective;
            }
            if (loadedScene.GetScene().camera.projection == Engine::CameraProjection::Perspective)
            {
                ImGuiWidgets::SliderFloatWithControls(
                    "FOV Y", &loadedScene.GetScene().camera.fov, 20.0f, 150.0f, 5.0f, 60.0f);
            }
            else
            {
                ImGuiWidgets::SliderFloatWithControls(
                    "Ortho Height", &loadedScene.GetScene().camera.orthographicHeight, 0.1f, 1000.0f, 0.5f, 10.0f);
            }
            ImGuiWidgets::SliderFloatWithControls("NearZ", &loadedScene.GetScene().camera.nearZ, 0.01f, 10.0f, 0.01f, 0.1f);
            ImGuiWidgets::SliderFloatWithControls("FarZ", &loadedScene.GetScene().camera.farZ, 10.0f, 100000.0f, 100.0f, 10000.0f);
        }
        ImGui::EndDisabled();
    }
    if (ImGui::CollapsingHeader("Direct Lighting###PBR Lighting"))
    {
        RtPbrSurvey::DrawDirectLightControls(app.m_lightingParams,
            app.m_renderingPath != RtPbrSurveyEngine::RenderingPath::PathTracing);
        ImGui::Checkbox("Emissive", &app.m_lightingParams.emissiveEnabled);
        ImGuiWidgets::SliderFloatWithControls(
            "Emissive Multiplier", &app.m_lightingParams.emissiveMultiplier, 0.0f, 20.0f, 0.1f, 1.0f,
            "%.3f", ImGuiSliderFlags_AlwaysClamp, true);
    }
    if (ImGui::CollapsingHeader("Image Based Lighting (IBL)"))
    {
        RtPbrSurvey::EnvironmentMappingUiState environmentUi;
        environmentUi.settings = app.m_environmentSettings;
        environmentUi.lighting = app.m_lightingParams;
        environmentUi.iblEnabled = app.m_iblEnabled;
        environmentUi.autoUpdate = app.m_environmentAutoUpdate;
        environmentUi.reloadPending = app.m_environmentReloadPending;
        RtPbrSurvey::SceneRendererDebugUi::DrawEnvironmentMapping(app.m_sceneRenderer, environmentUi);
        app.m_environmentSettings = environmentUi.settings;
        app.m_lightingParams = environmentUi.lighting;
        app.m_iblEnabled = environmentUi.iblEnabled;
        app.m_environmentAutoUpdate = environmentUi.autoUpdate;
        app.m_environmentReloadPending = environmentUi.reloadPending;
    }
    const auto showReconstructionTimings = [&context](bool rrStages)
    {
        const auto& reconstructionTiming = context.pathTracingDiagnostics.reconstructionTimings;
        ImGui::Text("Completed GPU frame: %s%s",
                    Engine::PathTracingReconstructionBackendName(
                        context.pathTracingDiagnostics.completedReconstructionPlan.backend),
                    context.pathTracingDiagnostics.completedReconstructionPlan.diagnosticWork ? " (diagnostic work)"
                                                                                              : "");
        const auto showStage = [](const char* name, const Engine::PathTracingStageTiming& timing)
        {
            if (timing.available)
                ImGui::Text("%s: %.3f ms", name, timing.milliseconds);
            else
                ImGui::Text("%s: -- (not executed)", name);
        };
        for (const auto& stage : Engine::kPathTracingReconstructionStages)
        {
            if (std::string_view(stage.key).starts_with("rr") == rrStages)
                showStage(stage.label, reconstructionTiming.*(stage.timing));
        }
    };

    if (ImGui::CollapsingHeader("Rendering"))
    {
        DrawWireframeOverlay(app.m_sceneRenderer.EngineForDebugTools(), true);
        using ReconstructionBackend = Engine::PathTracingReconstructionBackend;
        const auto enableDlssForPathTracingRr = [&app]()
        {
            auto rrSettings = app.m_sceneRenderer.GetRayReconstructionSettings();
            rrSettings.enabled = true;
            rrSettings.experimentalNativeEvaluationEnabled = true;
            rrSettings.backend = Engine::RayReconstructionBackend::Streamline;
            app.m_sceneRenderer.SetRayReconstructionSettings(rrSettings);

            auto srSettings = app.m_sceneRenderer.GetTemporalUpscalerSettings();
            srSettings.enabled = true;
            srSettings.backend = Engine::TemporalUpscalerBackend::Streamline;
            app.m_sceneRenderer.SetTemporalUpscalerSettings(srSettings);
        };

        RtPbrSurveyEngine::PathTracingSettings pathTracingSettings = app.m_sceneRenderer.GetPathTracingSettings();
        const auto selectedBackend = [&pathTracingSettings]()
        {
            return Engine::EffectivePathTracingBackend(pathTracingSettings.reconstructionBackend,
                                                       pathTracingSettings.nrdPreview);
        };
        const bool rrSelected = selectedBackend() == ReconstructionBackend::Rr;
        const bool ptSelected = app.m_renderingPath == RenderingPath::PathTracing;
        bool pathTracingSettingsChanged = false;
        const auto leaveRr = [&]()
        {
            if (app.m_pathTracingBeforeRr)
            {
                pathTracingSettings = app.m_pathTracingBeforeRr->settings;
                const bool nonblocking = app.m_pathTracingBeforeRr->nonblockingFrameAcquisition;
                app.m_commandLineOptions.nonblockingFrameAcquisition = nonblocking;
                app.m_sceneRenderer.EngineForDebugTools().SetNonblockingFrameAcquisition(nonblocking);
                app.m_pathTracingBeforeRr.reset();
            }
            else
            {
                pathTracingSettings.reconstructionBackend = ReconstructionBackend::Native;
                pathTracingSettings.nrdPreview = false;
            }
            pathTracingSettingsChanged = true;
        };
        const auto enterRr = [&]()
        {
            if (selectedBackend() != ReconstructionBackend::Rr)
            {
                app.m_pathTracingBeforeRr = RtPbrSurveyApp::PathTracingBeforeRr{
                    pathTracingSettings, app.m_commandLineOptions.nonblockingFrameAcquisition};
            }
            pathTracingSettings.reconstructionBackend = ReconstructionBackend::Rr;
            pathTracingSettings.nrdPreview = false;
            pathTracingSettings.rrContinuous = true;
            pathTracingSettings.debugOutput = RtPbrSurveyEngine::PathTracingDebugOutput::Radiance;
            pathTracingSettings.denoiserDistanceDiagnostics = true;
            if (strcmp(app.LoadedScene().Name(), "Bistro") == 0 || strcmp(app.LoadedScene().Name(), "Bistro Night") == 0)
            {
                pathTracingSettings.rrThinExperiment = true;
                pathTracingSettings.rrTransmissionMotionExperiment = true;
            }
            pathTracingSettingsChanged = true;
            enableDlssForPathTracingRr();
            app.m_commandLineOptions.nonblockingFrameAcquisition = true;
            app.m_sceneRenderer.EngineForDebugTools().SetNonblockingFrameAcquisition(true);
        };
        int renderingPath = static_cast<int>(app.m_renderingPath);
        ImGui::RadioButton("Forward", &renderingPath, static_cast<int>(RenderingPath::Forward));
        ImGui::SameLine();
        ImGui::RadioButton("Deferred", &renderingPath, static_cast<int>(RenderingPath::Deferred));
        ImGui::SameLine();
        if (ImGui::RadioButton("Path Tracing", ptSelected && !rrSelected))
        {
            renderingPath = static_cast<int>(RenderingPath::PathTracing);
            if (rrSelected)
            {
                leaveRr();
            }
        }
        ImGui::SameLine();
        if (ImGui::RadioButton("PT + RR", ptSelected && rrSelected))
        {
            renderingPath = static_cast<int>(RenderingPath::PathTracing);
            enterRr();
        }
        app.m_renderingPath = static_cast<RenderingPath>(renderingPath);

        if (app.m_renderingPath == RenderingPath::PathTracing)
        {
            ImGui::Text("Path Tracing Support: %s", context.pathTracingSupported ? "Available" : "Unavailable");
            if (ImGui::TreeNode("Details"))
            {
                ImGui::Text("Runtime Status: %s", context.pathTracingStatusText);
                ImGui::Text("Render Resolution: %u x %u", context.renderWidth, context.renderHeight);
                ImGui::Text("Accumulated Samples: %llu",
                            static_cast<unsigned long long>(context.pathTracingRuntimeState.accumulatedSampleCount));
                ImGui::Text("Next Sample Index: %u", context.pathTracingRuntimeState.frameSampleIndex);
                ImGui::Text("Last Reset: %s", context.pathTracingRuntimeState.ResetReasonText());
                if (context.pathTracingDiagnostics.gpuTimingAvailable)
                {
                    ImGui::Text("Path Tracing GPU: %.3f ms", context.pathTracingDiagnostics.gpuTimeMs);
                    ImGui::Text("Primary Samples / Second: %.3f M",
                                context.pathTracingDiagnostics.primarySamplesPerSecond / 1000000.0);
                }
                else
                {
                    ImGui::TextDisabled("Path Tracing GPU: N/A");
                    ImGui::TextDisabled("Primary Samples / Second: N/A");
                }
                ImGui::Text("Primary Samples / Frame: %llu",
                            static_cast<unsigned long long>(context.pathTracingDiagnostics.primarySamplesPerFrame));
                ImGui::Text("Max Path Segments / Frame: %llu",
                            static_cast<unsigned long long>(context.pathTracingDiagnostics.maxPathSegmentsPerFrame));
                ImGui::Text("Max Ray Queries / Frame: %llu",
                            static_cast<unsigned long long>(context.pathTracingDiagnostics.maxRayQueriesPerFrame));
                ImGui::TextDisabled("Progressive metallic-roughness path tracing is active.");
                ImGui::TextDisabled("DLSS SR is inactive; reconstruction uses current-frame PT inputs.");
                ImGui::TreePop();
            }

            static constexpr const char* kPathTracingDebugOutputs[] = {
                "Albedo + Emissive", "World Normal", "Emissive", "Radiance", "Volume Boundaries", "Volume Status",
                "Volume Outgoing Direction", "Volume Exit Position", "Volume Transmittance", "Thin Shadow Status",
                "Thin Primary Reflection", "Thin Primary Transmission", "Other Primary Paths"};
            int debugOutput = static_cast<int>(pathTracingSettings.debugOutput);
            if (ImGui::Combo("Path Tracing Output",
                             &debugOutput,
                             kPathTracingDebugOutputs,
                             _countof(kPathTracingDebugOutputs)))
            {
                pathTracingSettings.debugOutput =
                    static_cast<RtPbrSurveyEngine::PathTracingDebugOutput>(debugOutput);
                pathTracingSettingsChanged = true;
            }
            enum DenoiserChoice
            {
                None,
                Accumulation,
                NrdRelax,
                Svgf,
                DlssRr
            };
            const auto currentBackend = selectedBackend();
            int denoiser = currentBackend == ReconstructionBackend::Nrd ? NrdRelax
                           : currentBackend == ReconstructionBackend::Svgf ? Svgf
                           : currentBackend == ReconstructionBackend::Rr ? DlssRr
                           : pathTracingSettings.accumulate ? Accumulation
                                                            : None;
            constexpr const char* denoisers[] = {
                "None (Native PT)", "Accumulation", "NRD RELAX", "SVGF (built-in)", "DLSS Ray Reconstruction"};
            if (ImGui::Combo("Denoiser", &denoiser, denoisers, IM_ARRAYSIZE(denoisers)))
            {
                if (denoiser == DlssRr)
                {
                    enterRr();
                }
                else
                {
                    if (currentBackend == ReconstructionBackend::Rr)
                    {
                        leaveRr();
                    }
                    pathTracingSettings.reconstructionBackend = denoiser == NrdRelax ? ReconstructionBackend::Nrd
                                                                : denoiser == Svgf ? ReconstructionBackend::Svgf
                                                                                   : ReconstructionBackend::Native;
                    pathTracingSettings.nrdPreview = denoiser == NrdRelax;
                    if (denoiser == None || denoiser == Accumulation)
                    {
                        pathTracingSettings.accumulate = denoiser == Accumulation;
                    }
                    else
                    {
                        pathTracingSettings.debugOutput = RtPbrSurveyEngine::PathTracingDebugOutput::Radiance;
                    }
                    if (denoiser == NrdRelax)
                    {
                        pathTracingSettings.samplesPerFrame = 1;
                        pathTracingSettings.pixelCenterPrimary = true;
                        pathTracingSettings.denoiserDistanceDiagnostics = true;
                    }
                    pathTracingSettingsChanged = true;
                }
            }
            const ReconstructionBackend effectiveBackend = selectedBackend();
            const bool accumulationPaused = context.pathTracingRuntimeState.accumulationPaused;
            if (ImGui::Button(accumulationPaused ? "Resume###PtHistoryPause" : "Pause###PtHistoryPause"))
            {
                app.m_sceneRenderer.SetPathTracingAccumulationPaused(!accumulationPaused);
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Pause new path-traced samples and denoiser updates. In-flight RR work can finish.");
            }
            ImGui::SameLine();
            ImGui::BeginDisabled(!accumulationPaused || context.pathTracingRuntimeState.stepPending);
            if (ImGui::Button(">##PtHistoryStep"))
            {
                app.m_sceneRenderer.StepPathTracingFrame();
            }
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            {
                ImGui::SetTooltip("Render and denoise one frame while paused.");
            }
            ImGui::SameLine();
            const bool resetHistory = ImGui::Button("Reset##PtHistory");
            if (resetHistory)
            {
                app.m_sceneRenderer.ResetPathTracingAccumulation();
                if (accumulationPaused)
                {
                    app.m_sceneRenderer.StepPathTracingFrame();
                }
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Reset path tracing and denoiser histories. While paused, render one fresh frame and stay paused.");
            }
            const auto& reconstruction = context.pathTracingDiagnostics;
            const char* countLabel = nullptr;
            uint64_t count = 0;
            switch (effectiveBackend)
            {
                case ReconstructionBackend::Native:
                    if (pathTracingSettings.accumulate)
                    {
                        countLabel = "PT Accumulated Samples";
                        count = context.pathTracingRuntimeState.accumulatedSampleCount;
                    }
                    break;
                case ReconstructionBackend::Nrd:
                    countLabel = "NRD History Frames";
                    count = reconstruction.nrdHistoryFrameCount;
                    break;
                case ReconstructionBackend::Svgf:
                    countLabel = "SVGF History Frames";
                    count = reconstruction.svgfHistoryFrameCount;
                    break;
                case ReconstructionBackend::Rr:
                    countLabel = "RR History Outputs";
                    count = reconstruction.rrHistoryOutputCount;
                    break;
                case ReconstructionBackend::Legacy:
                    break;
            }
            if (countLabel != nullptr)
            {
                ImGui::SameLine();
                ImGui::Text("%s: %llu", countLabel,
                            static_cast<unsigned long long>(resetHistory || pathTracingSettingsChanged ? 0 : count));
            }
            const auto& presentation = reconstruction.reconstructionPresentation;
            ImGui::Text("Reconstruction output: %s (%s)",
                        Engine::PathTracingReconstructionBackendName(presentation.output),
                        Engine::PathTracingReconstructionStatusName(presentation.status));
            if (effectiveBackend != ReconstructionBackend::Rr && ImGui::TreeNode("Reconstruction Details"))
            {
                if (effectiveBackend == ReconstructionBackend::Svgf)
                {
                    int historyCap = static_cast<int>(pathTracingSettings.svgfHistoryCap);
                    if (ImGui::SliderInt("SVGF History Cap", &historyCap, 1, 64))
                    {
                        pathTracingSettings.svgfHistoryCap = static_cast<UINT>(historyCap);
                        pathTracingSettingsChanged = true;
                    }
                    int iterations = static_cast<int>(pathTracingSettings.svgfIterations);
                    if (ImGui::SliderInt("SVGF A-Trous Iterations", &iterations, 1, 5))
                    {
                        pathTracingSettings.svgfIterations = static_cast<UINT>(iterations);
                        pathTracingSettingsChanged = true;
                    }
                    pathTracingSettingsChanged |= ImGui::SliderFloat(
                        "SVGF Luminance Sigma", &pathTracingSettings.svgfSigmaLuminance, 0.5f, 16.0f, "%.2f");
                }
                if (effectiveBackend == ReconstructionBackend::Nrd)
                    ImGui::TextWrapped(
                        "NRD Presentation: %s",
                        Engine::NrdRelaxPresentationStatusText(context.pathTracingDiagnostics.nrdPresentationStatus));
                showReconstructionTimings(false);
                if (!context.pathTracingDiagnostics.nrdFailureReason.empty())
                {
                    ImGui::TextWrapped("NRD Failure: %s", context.pathTracingDiagnostics.nrdFailureReason.c_str());
                }
                ImGui::TreePop();
            }
            pathTracingSettingsChanged |=
                ImGui::Checkbox("Pixel Center Primary", &pathTracingSettings.pixelCenterPrimary);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("OFF: Native uses per-pixel random primary; RR uses frame-wide projection jitter.");
            pathTracingSettingsChanged |= ImGui::Checkbox("Reset Sampling Sequence on Camera Motion",
                                                          &pathTracingSettings.resetSamplingSequenceOnCameraMotion);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Restart the random sequence for each camera change in Native PT or NRD with continuous camera history.");
            pathTracingSettingsChanged |=
                ImGui::Checkbox("Denoiser Distance Diagnostics", &pathTracingSettings.denoiserDistanceDiagnostics);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Controls optional denoiser probes. PT + RR generates its required guides automatically.");
            const RtPbrSurveyEngine::PathTracingSettings defaults;
            int samplesPerFrame = static_cast<int>(pathTracingSettings.samplesPerFrame);
            if (ImGuiWidgets::SliderIntWithControls("Samples / Frame", &samplesPerFrame, 1, 16, 1,
                    static_cast<int>(defaults.samplesPerFrame)))
            {
                pathTracingSettings.samplesPerFrame = static_cast<UINT>(samplesPerFrame);
                pathTracingSettingsChanged = true;
            }
            int maxBounces = static_cast<int>(pathTracingSettings.maxBounces);
            if (ImGuiWidgets::SliderIntWithControls("Max Bounces", &maxBounces, 1, 16, 1,
                    static_cast<int>(defaults.maxBounces)))
            {
                pathTracingSettings.maxBounces = static_cast<UINT>(maxBounces);
                pathTracingSettingsChanged = true;
            }
            pathTracingSettingsChanged |= ImGui::Checkbox("Primary Glass Bounce Override",
                                                          &pathTracingSettings.primaryGlassBounceOverride);
            if (pathTracingSettings.primaryGlassBounceOverride)
            {
                int glassBounces = static_cast<int>(pathTracingSettings.primaryGlassMaxBounces);
                if (ImGuiWidgets::SliderIntWithControls("Primary Glass Max Bounces", &glassBounces, 1, 16, 1,
                                                        static_cast<int>(defaults.primaryGlassMaxBounces)))
                {
                    pathTracingSettings.primaryGlassMaxBounces = static_cast<UINT>(glassBounces);
                    pathTracingSettingsChanged = true;
                }
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Uses the higher of this value and Max Bounces for primary glass hits.");
            }
            pathTracingSettingsChanged |=
                ImGuiWidgets::SliderUintWithControls("Random Seed", &pathTracingSettings.randomSeed, 0,
                    (std::numeric_limits<UINT>::max)(), defaults.randomSeed);
            pathTracingSettingsChanged |=
                ImGui::Checkbox("Direct Lighting", &pathTracingSettings.directLightingEnabled);
            ImGui::SameLine();
            pathTracingSettingsChanged |= ImGui::Checkbox("Environment", &pathTracingSettings.environmentEnabled);
            ImGui::SameLine();
            pathTracingSettingsChanged |= ImGui::Checkbox("Emissive", &pathTracingSettings.emissiveEnabled);
            int environmentSamplingMode = static_cast<int>(pathTracingSettings.environmentSamplingMode);
            int emissiveSamplingMode = static_cast<int>(pathTracingSettings.emissiveSamplingMode);
            if (ImGui::Combo("Emissive Sampling", &emissiveSamplingMode, "BSDF-only\0NEE-only\0MIS (BSDF + NEE)\0"))
            {
                pathTracingSettings.emissiveSamplingMode = static_cast<UINT>(emissiveSamplingMode);
                pathTracingSettingsChanged = true;
            }
            if (ImGui::Combo("Environment Sampling", &environmentSamplingMode,
                "Environment Map / BSDF\0Constant White / BSDF\0Constant White / NEE\0Environment Map / Uniform NEE\0Environment Map / Importance NEE\0Constant White / MIS\0Environment Map / Uniform MIS\0Environment Map / Importance MIS\0"))
            {
                pathTracingSettings.environmentSamplingMode = static_cast<UINT>(environmentSamplingMode);
                pathTracingSettingsChanged = true;
            }
            pathTracingSettingsChanged |= ImGuiWidgets::SliderFloatWithControls(
                "Throughput Threshold", &pathTracingSettings.throughputThreshold, 0.0f, 1.0f, 0.001f,
                defaults.throughputThreshold, "%.4f", ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp);
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Stops BSDF paths below this luminance. Zero disables the threshold.");
            }
            int rouletteMode = pathTracingSettings.russianRouletteEnabled
                ? (pathTracingSettings.russianRouletteLuminanceEarly ? 3 :
                   pathTracingSettings.russianRouletteRtxgi ? 2 : 1)
                : 0;
            constexpr const char* rouletteModes[] = {"Off", "Max RGB", "RTXGI (Luminance)", "Luminance (Early)"};
            if (ImGui::Combo("Russian Roulette", &rouletteMode, rouletteModes, IM_ARRAYSIZE(rouletteModes)))
            {
                pathTracingSettings.russianRouletteEnabled = rouletteMode != 0;
                pathTracingSettings.russianRouletteRtxgi = rouletteMode == 2;
                pathTracingSettings.russianRouletteLuminanceEarly = rouletteMode == 3;
                pathTracingSettingsChanged = true;
            }
            if (pathTracingSettingsChanged)
            {
                app.m_sceneRenderer.SetPathTracingSettings(pathTracingSettings);
            }

            if (ImGui::TreeNode("Path Tracing Ray Settings##RenderingPtRaySettings"))
            {
                RtPbrSurvey::SceneRendererDebugUi::DrawPathTracingRaySettings(app.m_sceneRenderer);
                ImGui::TreePop();
            }
        }

        if (app.m_renderingPath != RenderingPath::PathTracing)
        {
            const bool deferredRendering = app.m_renderingPath == RenderingPath::Deferred;
            int renderViewMode = static_cast<int>(app.m_renderViewMode);
            ImGui::BeginDisabled(!deferredRendering);
            ImGui::RadioButton("Lit##RenderDebug", &renderViewMode, static_cast<int>(RenderViewMode::LightPass));
            ImGui::RadioButton("Albedo##RenderDebug", &renderViewMode, static_cast<int>(RenderViewMode::GBufferAlbedo));
            ImGui::SameLine();
            ImGui::RadioButton("Normal##RenderDebug", &renderViewMode, static_cast<int>(RenderViewMode::GBufferNormal));
            ImGui::SameLine();
            ImGui::RadioButton("Material##RenderDebug", &renderViewMode, static_cast<int>(RenderViewMode::GBufferMaterial));
            ImGui::RadioButton("MotionVector##RenderDebug", &renderViewMode, static_cast<int>(RenderViewMode::GBufferMotionVector));
            ImGui::SameLine();
            ImGui::RadioButton("PBR Params##RenderDebug", &renderViewMode, static_cast<int>(RenderViewMode::GBufferPBRParams));
            ImGui::SameLine();
            ImGui::RadioButton("Emissive##RenderDebug", &renderViewMode, static_cast<int>(RenderViewMode::GBufferEmissive));
            ImGui::SameLine();
            ImGui::RadioButton("Depth##RenderDebug", &renderViewMode, static_cast<int>(RenderViewMode::Depth));
            ImGui::SameLine();
            ImGui::RadioButton("ReflectionDir##RenderDebug", &renderViewMode, static_cast<int>(RenderViewMode::ReflectionDirection));
            ImGui::RadioButton("ViewDir##RenderDebug", &renderViewMode, static_cast<int>(RenderViewMode::ViewDirection));
            ImGui::SameLine();
            ImGui::RadioButton("WorldPos##RenderDebug", &renderViewMode, static_cast<int>(RenderViewMode::WorldPosition));
            ImGui::SameLine();
            ImGui::RadioButton("NdotV##RenderDebug", &renderViewMode, static_cast<int>(RenderViewMode::NdotV));
            ImGui::RadioButton("IBL Env##RenderDebug", &renderViewMode, static_cast<int>(RenderViewMode::IblEnvironment));
            ImGui::SameLine();
            ImGui::RadioButton("IBL Irradiance##RenderDebug", &renderViewMode, static_cast<int>(RenderViewMode::IblDiffuseIrradiance));
            ImGui::SameLine();
            ImGui::RadioButton("IBL Prefilter##RenderDebug", &renderViewMode, static_cast<int>(RenderViewMode::IblSpecularPrefilter));
            ImGui::SameLine();
            ImGui::RadioButton("IBL BRDF LUT##RenderDebug", &renderViewMode, static_cast<int>(RenderViewMode::IblBrdfLut));
            ImGui::BeginDisabled(!context.rayTracingSupported);
            ImGui::RadioButton("Shadow Mask##RenderDebug", &renderViewMode, static_cast<int>(RenderViewMode::ShadowMask));
            ImGui::SameLine();
            ImGui::RadioButton("TLAS Debug##RenderDebug", &renderViewMode, static_cast<int>(RenderViewMode::TlasDebug));
            ImGui::RadioButton("Diffuse Environment Visibility##RenderDebug", &renderViewMode,
                static_cast<int>(RenderViewMode::DiffuseEnvironmentVisibility));
            if (renderViewMode == static_cast<int>(RenderViewMode::DiffuseEnvironmentVisibility))
            {
                ImGui::TextUnformatted(app.m_sceneRenderer.EngineForDebugTools().GetDiffuseEnvironmentVisibilityStatus());
            }
            const bool reflectionDebugEnabled = app.m_sceneRenderer.GetHybridReflectionSettings().enabled;
            ImGui::BeginDisabled(!reflectionDebugEnabled);
            ImGui::TextUnformatted("Reflection Debug:");
            ImGui::RadioButton("Hit##ReflectionDebug", &renderViewMode, static_cast<int>(RenderViewMode::ReflectionRayHit));
            ImGui::SameLine();
            ImGui::RadioButton("Distance##ReflectionDebug", &renderViewMode, static_cast<int>(RenderViewMode::ReflectionRayDistance));
            ImGui::SameLine();
            ImGui::RadioButton("Normal##ReflectionDebug", &renderViewMode, static_cast<int>(RenderViewMode::ReflectionRayNormal));
            ImGui::SameLine();
            ImGui::RadioButton("Albedo##ReflectionDebug", &renderViewMode, static_cast<int>(RenderViewMode::ReflectionRayColor));
            ImGui::RadioButton("Material##ReflectionDebug", &renderViewMode, static_cast<int>(RenderViewMode::ReflectionRayMaterial));
            ImGui::SameLine();
            ImGui::RadioButton("Emission##ReflectionDebug", &renderViewMode, static_cast<int>(RenderViewMode::ReflectionRayEmission));
            ImGui::SameLine();
            ImGui::RadioButton("Evaluated Radiance##ReflectionDebug", &renderViewMode, static_cast<int>(RenderViewMode::ReflectionEvaluatedRadiance));
            ImGui::SameLine();
            ImGui::RadioButton("Specular Estimate##ReflectionDebug", &renderViewMode, static_cast<int>(RenderViewMode::ReflectionSpecularEstimate));
            ImGui::RadioButton("Resolved Specular##ReflectionDebug", &renderViewMode, static_cast<int>(RenderViewMode::ReflectionResolvedSpecularEstimate));
            ImGui::SameLine();
            ImGui::RadioButton("Specular Variance##ReflectionDebug", &renderViewMode, static_cast<int>(RenderViewMode::ReflectionSpecularVariance));
            ImGui::SameLine();
            ImGui::RadioButton("Specular Confidence##ReflectionDebug", &renderViewMode, static_cast<int>(RenderViewMode::ReflectionSpecularConfidence));
            ImGui::RadioButton("Spatial Policy Inputs##ReflectionDebug", &renderViewMode, static_cast<int>(RenderViewMode::ReflectionSpatialPolicyInputs));
            ImGui::RadioButton("Resolved Radiance##ReflectionDebug", &renderViewMode, static_cast<int>(RenderViewMode::ReflectionResolvedRadiance));
            ImGui::SameLine();
            ImGui::RadioButton("Temporal Validity##ReflectionDebug", &renderViewMode, static_cast<int>(RenderViewMode::ReflectionTemporalValidity));
            ImGui::SameLine();
            ImGui::RadioButton("Fade##ReflectionDebug", &renderViewMode, static_cast<int>(RenderViewMode::ReflectionRayDistanceFade));
            ImGui::SameLine();
            ImGui::RadioButton("Strength##ReflectionDebug", &renderViewMode, static_cast<int>(RenderViewMode::ReflectionContributionStrength));
            ImGui::RadioButton("Direct##ReflectionEvaluatedRadianceDebug", &renderViewMode, static_cast<int>(RenderViewMode::ReflectionEvaluatedRadianceDirect));
            ImGui::SameLine();
            ImGui::RadioButton("IBL Diffuse##ReflectionEvaluatedRadianceDebug", &renderViewMode, static_cast<int>(RenderViewMode::ReflectionEvaluatedRadianceIblDiffuse));
            ImGui::SameLine();
            ImGui::RadioButton("IBL Specular##ReflectionEvaluatedRadianceDebug", &renderViewMode, static_cast<int>(RenderViewMode::ReflectionEvaluatedRadianceIblSpecular));
            ImGui::SameLine();
            ImGui::RadioButton("Emissive##ReflectionEvaluatedRadianceDebug", &renderViewMode, static_cast<int>(RenderViewMode::ReflectionEvaluatedRadianceEmissive));
            ImGui::EndDisabled();
            ImGui::EndDisabled();
            app.m_renderViewMode = static_cast<RenderViewMode>(renderViewMode);
            if (!deferredRendering)
            {
                app.m_renderViewMode = RenderViewMode::LightPass;
            }
            if (!context.rayTracingSupported &&
                (app.m_renderViewMode == RenderViewMode::ShadowMask || app.m_renderViewMode == RenderViewMode::TlasDebug ||
                 app.m_renderViewMode == RenderViewMode::DiffuseEnvironmentVisibility ||
                 app.m_renderViewMode == RenderViewMode::ReflectionRayHit ||
                 app.m_renderViewMode == RenderViewMode::ReflectionRayDistance ||
                 app.m_renderViewMode == RenderViewMode::ReflectionRayNormal ||
                 app.m_renderViewMode == RenderViewMode::ReflectionRayColor ||
                 app.m_renderViewMode == RenderViewMode::ReflectionRayMaterial ||
                 app.m_renderViewMode == RenderViewMode::ReflectionRayEmission ||
                 app.m_renderViewMode == RenderViewMode::ReflectionEvaluatedRadiance ||
                 app.m_renderViewMode == RenderViewMode::ReflectionSpecularEstimate ||
                 app.m_renderViewMode == RenderViewMode::ReflectionResolvedSpecularEstimate ||
                 app.m_renderViewMode == RenderViewMode::ReflectionSpecularVariance ||
                 app.m_renderViewMode == RenderViewMode::ReflectionSpecularConfidence ||
                 app.m_renderViewMode == RenderViewMode::ReflectionSpatialPolicyInputs ||
                 app.m_renderViewMode == RenderViewMode::ReflectionResolvedRadiance ||
                 app.m_renderViewMode == RenderViewMode::ReflectionTemporalValidity ||
                 app.m_renderViewMode == RenderViewMode::ReflectionEvaluatedRadianceDirect ||
                 app.m_renderViewMode == RenderViewMode::ReflectionEvaluatedRadianceIblDiffuse ||
                 app.m_renderViewMode == RenderViewMode::ReflectionEvaluatedRadianceIblSpecular ||
                 app.m_renderViewMode == RenderViewMode::ReflectionEvaluatedRadianceEmissive ||
                 app.m_renderViewMode == RenderViewMode::ReflectionRayDistanceFade ||
                 app.m_renderViewMode == RenderViewMode::ReflectionContributionStrength))
            {
                app.m_renderViewMode = RenderViewMode::LightPass;
            }
            if (!reflectionDebugEnabled &&
                (app.m_renderViewMode == RenderViewMode::ReflectionRayHit ||
                 app.m_renderViewMode == RenderViewMode::ReflectionRayDistance ||
                 app.m_renderViewMode == RenderViewMode::ReflectionRayNormal ||
                 app.m_renderViewMode == RenderViewMode::ReflectionRayColor ||
                 app.m_renderViewMode == RenderViewMode::ReflectionRayMaterial ||
                 app.m_renderViewMode == RenderViewMode::ReflectionRayEmission ||
                 app.m_renderViewMode == RenderViewMode::ReflectionEvaluatedRadiance ||
                 app.m_renderViewMode == RenderViewMode::ReflectionSpecularEstimate ||
                 app.m_renderViewMode == RenderViewMode::ReflectionResolvedSpecularEstimate ||
                 app.m_renderViewMode == RenderViewMode::ReflectionSpecularVariance ||
                 app.m_renderViewMode == RenderViewMode::ReflectionSpecularConfidence ||
                 app.m_renderViewMode == RenderViewMode::ReflectionSpatialPolicyInputs ||
                 app.m_renderViewMode == RenderViewMode::ReflectionResolvedRadiance ||
                 app.m_renderViewMode == RenderViewMode::ReflectionTemporalValidity ||
                 app.m_renderViewMode == RenderViewMode::ReflectionEvaluatedRadianceDirect ||
                 app.m_renderViewMode == RenderViewMode::ReflectionEvaluatedRadianceIblDiffuse ||
                 app.m_renderViewMode == RenderViewMode::ReflectionEvaluatedRadianceIblSpecular ||
                 app.m_renderViewMode == RenderViewMode::ReflectionEvaluatedRadianceEmissive ||
                 app.m_renderViewMode == RenderViewMode::ReflectionRayDistanceFade ||
                 app.m_renderViewMode == RenderViewMode::ReflectionContributionStrength))
            {
                app.m_renderViewMode = RenderViewMode::LightPass;
            }
            DrawRenderViewDescription(app.m_renderViewMode);
            if (app.m_renderViewMode == RenderViewMode::Depth)
            {
                Engine::DepthVisualizationSettings depthSettings =
                    app.m_sceneRenderer.GetDepthVisualizationSettings();
                if (DrawDepthVisualizationControls(depthSettings,
                                                   app.m_sceneRenderer.GetDefaultDepthVisualizationSettings(),
                                                   "FullScreenDepth"))
                {
                    app.m_sceneRenderer.SetDepthVisualizationSettings(depthSettings);
                }
            }
            const bool iblDebugView = app.m_renderViewMode == RenderViewMode::IblEnvironment ||
                app.m_renderViewMode == RenderViewMode::IblDiffuseIrradiance ||
                app.m_renderViewMode == RenderViewMode::IblSpecularPrefilter;
            ImGui::BeginDisabled(!iblDebugView);
            ImGuiWidgets::SliderFloatWithControls(
                "IBL Cube Exposure", &app.m_lightingParams.iblDebugExposure, 0.01f, 2.0f, 0.05f, 0.25f);
            ImGui::EndDisabled();
            ImGui::BeginDisabled(app.m_renderViewMode != RenderViewMode::IblSpecularPrefilter);
            ImGuiWidgets::SliderFloatWithControls("Prefilter Mip",
                                                  &app.m_lightingParams.iblDebugMip,
                                                  0.0f,
                                                  static_cast<float>(RtPbrSurveyEngine::kSpecularPrefilterMipCount - 1),
                                                  1.0f,
                                                  0.0f);
            ImGui::EndDisabled();
            ImGui::EndDisabled();

            if (!deferredRendering)
            {
                app.m_renderViewMode = RenderViewMode::LightPass;
            }

            const bool lightPassView = deferredRendering && app.m_renderViewMode == RenderViewMode::LightPass;
            ImGui::BeginDisabled(!lightPassView);
            ImGui::Checkbox("Debug LightPass Gradient", &app.m_lightingPassDebugGradient);
            ImGui::EndDisabled();

            if (lightPassView && app.m_lightingPassDebugGradient)
            {
                if (ImGui::Button("Validate HDR Gradient"))
                {
                    app.m_requestHdrDump = true;
                }
            }
        }

        ImGui::Separator();
        if (ImGui::Button("Run Descriptor Allocator Tests"))
        {
            RunStagedAllocatorTests(app.m_graphicsDevice.Device());
        }
    }

    if (app.m_renderingPath != RenderingPath::PathTracing)
    {
        RtPbrSurvey::SceneRendererDebugUi::DrawDiffuseEnvironmentVisibility(app.m_sceneRenderer);
    }

    const auto drawHybridReflectionUi = [&]()
    {
        if (ImGui::CollapsingHeader("Hybrid Reflection"))
        {
            auto reflectionSettings = app.m_sceneRenderer.GetHybridReflectionSettings();
            bool changed = RtPbrSurvey::SceneRendererDebugUi::DrawSpecularIblOcclusion(reflectionSettings);

            if (ImGuiWidgets::SimpleDetailMode(
                    "HybridReflectionMode", &debugUiPreferences.hybridReflectionDetailed))
            {
                RtPbrSurvey::MarkDebugUiPreferencesDirty();
            }

            if (!debugUiPreferences.hybridReflectionDetailed)
            {
                changed |= ImGui::Checkbox("Hybrid Reflection Enabled", &reflectionSettings.enabled);
                ImGui::BeginDisabled(!reflectionSettings.enabled);
                changed |= ImGui::Checkbox("Reflection Contribution", &reflectionSettings.contributionEnabled);
                changed |=
                    ImGui::Checkbox("Stochastic Rough Sampling", &reflectionSettings.stochasticSamplingEnabled);
                ImGui::EndDisabled();
            }
            else
            {

        changed |= ImGui::Checkbox("Enabled", &reflectionSettings.enabled);

        ImGui::BeginDisabled(!reflectionSettings.enabled);
        changed |= ImGui::Checkbox("Hit Overlay", &reflectionSettings.hitOverlayEnabled);

        ImGui::BeginDisabled(!reflectionSettings.hitOverlayEnabled);
        changed |= ImGui::RadioButton("Overlay Cyan", &reflectionSettings.hitOverlayMode, 0);
        ImGui::SameLine();
        changed |= ImGui::RadioButton("Hit Position", &reflectionSettings.hitOverlayMode, 1);
        ImGui::SameLine();
        changed |= ImGui::RadioButton("Environment", &reflectionSettings.hitOverlayMode, 2);
        ImGui::SameLine();
        changed |= ImGui::RadioButton("Hit Attribute", &reflectionSettings.hitOverlayMode, 3);

        ImGui::SameLine();
        changed |= ImGui::RadioButton("Hit Albedo", &reflectionSettings.hitOverlayMode, 4);

        changed |= ImGuiWidgets::SliderFloatWithControls(
            "Hit Overlay Intensity", &reflectionSettings.hitOverlayIntensity, 0.0f, 1.0f, 0.05f, 0.2f);
        ImGui::EndDisabled();

        ImGui::BeginDisabled(reflectionSettings.hitOverlayMode != 3);
        changed |= ImGui::RadioButton("Attr Vertex Normal", &reflectionSettings.hitNormalSource, 0);
        ImGui::SameLine();
        changed |= ImGui::RadioButton("Attr Geometric Normal", &reflectionSettings.hitNormalSource, 1);
        ImGui::SameLine();
        changed |= ImGui::RadioButton("Attr MaterialId", &reflectionSettings.hitNormalSource, 2);
        changed |= ImGui::RadioButton("Attr Material Params", &reflectionSettings.hitNormalSource, 3);
        ImGui::SameLine();
        changed |= ImGui::RadioButton("Attr UV", &reflectionSettings.hitNormalSource, 4);
        ImGui::SameLine();
        changed |= ImGui::RadioButton("Attr Albedo Texture", &reflectionSettings.hitNormalSource, 5);
        ImGui::EndDisabled();

        changed |= ImGui::Checkbox("Reflection Contribution", &reflectionSettings.contributionEnabled);

        ImGui::BeginDisabled(!reflectionSettings.contributionEnabled);
        changed |= ImGuiWidgets::SliderFloatWithControls(
            "Contribution Intensity", &reflectionSettings.contributionIntensity, 0.0f, 2.0f, 0.05f, 0.25f);
        changed |= ImGuiWidgets::SliderFloatWithControls(
            "Contribution Max Distance", &reflectionSettings.contributionMaxDistance, 0.1f, 100.0f, 0.5f, 20.0f);
        ImGui::EndDisabled();
        changed |= ImGui::Checkbox("Stochastic Rough Sampling", &reflectionSettings.stochasticSamplingEnabled);
        ImGui::TextWrapped("Experimental default-off visible-surface rough reflection sampling.");
        changed |= ImGuiWidgets::SliderFloatWithControls(
            "Temporal History Weight", &reflectionSettings.temporalHistoryWeight, 0.0f, 0.98f, 0.05f, 0.0f);
        changed |= ImGuiWidgets::SliderFloatWithControls(
            "Temporal Debug Noise", &reflectionSettings.temporalNoiseStrength, 0.0f, 1.0f, 0.05f, 0.0f);
        changed |= ImGui::Checkbox("Rejected Pixel Neighborhood", &reflectionSettings.rejectedPixelNeighborhoodEnabled);
        ImGui::TextWrapped("Experimental default-off 3x3 cross-bilateral current-frame fallback for depth/normal rejected pixels.");
        changed |= ImGui::Checkbox("Edge-Aware Spatial Filter", &reflectionSettings.surfaceVarianceFilterEnabled);
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Default-off stateless 3x3 filter after temporal resolve.\n"
                              "Uses visible depth/normal/roughness and reflection hit distance/normal gates.");
        }
        ImGui::TextWrapped("Experimental default-off post-temporal filter. It does not feed reflection history.");
        ImGui::BeginDisabled(!reflectionSettings.surfaceVarianceFilterEnabled);
        changed |= ImGui::Checkbox("Spatiotemporal Spatial Policy", &reflectionSettings.spatiotemporalSpatialPolicyEnabled);
        ImGui::TextWrapped("Default-off bounded strength policy using temporal variance confidence and moments. "
                           "Disabled preserves the fixed spatial-filter comparison path.");
        ImGui::EndDisabled();
        changed |= ImGui::Checkbox("Variance-Guided Temporal", &reflectionSettings.varianceGuidedTemporalEnabled);
        ImGui::TextWrapped("Experimental default-off weighted-estimator history adjustment. Roughness >= 0.75 and prior relative variance >= 0.5 select a bounded 0.94 history weight.");
        ImGui::TextWrapped("Experimental motion-reprojected blend with depth/normal rejection. Debug noise is injected before history accumulation and is disabled at zero.");

        changed |= ImGui::Checkbox("Material Gate", &reflectionSettings.materialGateEnabled);
        ImGui::TextWrapped("Limits which visible surfaces cast reflection rays by roughness and metallic.");

        ImGui::BeginDisabled(!reflectionSettings.enabled || !reflectionSettings.materialGateEnabled);
        changed |= ImGuiWidgets::SliderFloatWithControls(
            "Max Roughness", &reflectionSettings.maxRoughness, 0.0f, 1.0f, 0.05f, 0.35f);

        changed |= ImGuiWidgets::SliderFloatWithControls(
            "Min Metallic", &reflectionSettings.minMetallic, 0.0f, 1.0f, 0.05f, 0.0f);
        ImGui::EndDisabled();
        ImGui::EndDisabled();
            }

            if (changed)
            {
                app.m_sceneRenderer.SetHybridReflectionSettings(reflectionSettings);
            }
        }
    };

    if (app.m_renderingPath != RenderingPath::PathTracing)
    {
        drawHybridReflectionUi();
    }

    if (false && ImGui::CollapsingHeader("Legacy Environment Map", ImGuiTreeNodeFlags_DefaultOpen))
    {
        bool environmentApplyRequested = false;
        int environmentSource = static_cast<int>(app.m_environmentSettings.source);
        if (ImGui::Combo("Source",
                         &environmentSource,
                         "Asset HDR\0Procedural Studio\0Procedural Sun\0Procedural Color Panels\0Procedural Horizon\0"))
        {
            ApplyEnvironmentPreset(app.m_environmentSettings, static_cast<Engine::EnvironmentSource>(environmentSource));
            environmentApplyRequested = true;
        }
        ImGui::SameLine();
        ImGui::Text("%s", EnvironmentSourceLabel(app.m_environmentSettings.source));
        if (app.m_environmentSettings.source != Engine::EnvironmentSource::AssetHdr)
        {
            ImGui::SameLine();
            ImGui::Checkbox("Auto Update", &app.m_environmentAutoUpdate);
            environmentApplyRequested |= ImGui::ColorEdit3("Sky Color", &app.m_environmentSettings.skyColor.x);
            environmentApplyRequested |= ImGui::ColorEdit3("Ground Color", &app.m_environmentSettings.groundColor.x);
            const bool colorPanels = app.m_environmentSettings.source == Engine::EnvironmentSource::ProceduralColorPanels;
            if (!colorPanels)
            {
                environmentApplyRequested |= ImGui::ColorEdit3("Env Light Color", &app.m_environmentSettings.lightColor.x);
                static constexpr float defaultEnvLightDir[] = {0.35f, 0.75f, 0.25f};
                if (ImGuiWidgets::SliderFloat3WithControls("Env Light Direction", &app.m_environmentSettings.lightDirection.x,
                                                        -1.0f, 1.0f, 0.05f, defaultEnvLightDir))
                {
                    environmentApplyRequested = true;
                }
            }
            if (ImGuiWidgets::SliderFloatWithControls("Env Background",
                                                      &app.m_environmentSettings.backgroundIntensity,
                                                      0.0f,
                                                      4.0f,
                                                      0.05f,
                                                      0.6f))
            {
                environmentApplyRequested = true;
            }
            if (!colorPanels)
            {
                if (ImGuiWidgets::SliderFloatWithControls("Env Light Intensity",
                                                          &app.m_environmentSettings.lightIntensity,
                                                          0.0f,
                                                          40.0f,
                                                          0.5f,
                                                          6.0f))
                {
                    environmentApplyRequested = true;
                }
                if (ImGuiWidgets::SliderFloatWithControls("Env Light Size",
                                                          &app.m_environmentSettings.lightSize,
                                                          0.01f,
                                                          0.8f,
                                                          0.01f,
                                                          0.12f))
                {
                    environmentApplyRequested = true;
                }
            }
            if (ImGuiWidgets::SliderFloatWithControls(
                "Env Fill", &app.m_environmentSettings.fillIntensity, 0.0f, 2.0f, 0.05f, 0.12f))
            {
                environmentApplyRequested = true;
            }
            if (colorPanels)
            {
                if (ImGuiWidgets::SliderFloatWithControls("Color Panel Intensity",
                                                          &app.m_environmentSettings.colorPanelIntensity,
                                                          0.0f,
                                                          8.0f,
                                                          0.1f,
                                                          1.5f))
                {
                    environmentApplyRequested = true;
                }
            }
            if (app.m_environmentSettings.source == Engine::EnvironmentSource::ProceduralHorizon)
            {
                if (ImGuiWidgets::SliderFloatWithControls("Horizon Width",
                                                          &app.m_environmentSettings.horizonSharpness,
                                                          0.01f,
                                                          0.5f,
                                                          0.01f,
                                                          0.08f))
                {
                    environmentApplyRequested = true;
                }
            }
        }
        ImGui::Checkbox("Show Skybox", &app.m_lightingParams.skyboxEnabled);
        ImGui::Checkbox("Skybox Preview", &app.m_lightingParams.skyboxPreview);
        ImGui::BeginDisabled(!app.m_lightingParams.skyboxPreview);
        ImGuiWidgets::SliderFloatWithControls("Skybox Preview Exposure", &app.m_lightingParams.skyboxPreviewExposure, 0.0f,
                                              2.0f, 0.05f, 1.0f);
        ImGui::EndDisabled();
        if (environmentApplyRequested)
        {
            app.m_environmentReloadPending = true;
        }
        if (app.m_environmentReloadPending && app.m_environmentAutoUpdate && !ImGui::IsAnyItemActive())
        {
            app.m_sceneRenderer.ReloadEnvironmentResources(app.m_environmentSettings);
            app.m_environmentReloadPending = false;
        }
    }

    if (!sceneMesh.materials.empty())
    {
        if (ImGui::CollapsingHeader("Material Controls"))
        {
            const auto* savedScene = dynamic_cast<const Engine::SceneDocumentRuntimeScene*>(&app.LoadedScene());
            if (savedScene != nullptr && savedScene->Document().turntable)
            {
                if (ImGui::Button(app.m_isPlaying ? "Pause Animation" : "Play Animation"))
                {
                    app.m_isPlaying = !app.m_isPlaying;
                }
            }
            const int materialCount = static_cast<int>(sceneMesh.materials.size());
            if (app.m_selectedMaterialIndex >= materialCount)
            {
                app.m_selectedMaterialIndex = materialCount - 1;
            }
            ImGuiWidgets::SliderIntWithControls("Material", &app.m_selectedMaterialIndex, 0, materialCount - 1, 1, 0);

            Engine::MaterialHighlightSettings& highlight = app.m_sceneRenderer.MaterialHighlight();
            highlight.materialId = static_cast<UINT>(app.m_selectedMaterialIndex);
            ImGui::Checkbox("Highlight Selected Material", &highlight.enabled);
            if (highlight.enabled)
            {
                if (ImGui::Checkbox("Complementary Color", &highlight.complementary) && highlight.complementary)
                {
                    highlight.opacity = 1.0f;
                }
                if (!highlight.complementary)
                {
                    ImGui::ColorEdit3("Highlight RGB", highlight.color);
                }
                ImGui::SliderFloat("Highlight Opacity", &highlight.opacity, 0.0f, 1.0f);
                ImGui::TextWrapped("Highlights the front visible surface; reflected and transmitted surfaces are excluded.");
            }

            Engine::SceneMaterial& material = sceneMesh.materials[app.m_selectedMaterialIndex];
            bool materialChanged = false;
            materialChanged |= ImGuiWidgets::SliderFloatWithControls("Roughness", &material.roughnessFactor,
                material.volumeTransmission ? 0.0f : 0.04f, 1.0f, 0.02f, 0.5f);
            ImGui::BeginDisabled(material.volumeTransmission);
            materialChanged |= ImGuiWidgets::SliderFloatWithControls("Metallic", &material.metallicFactor, 0.0f, 1.0f,
                                                                       0.05f, 0.0f);
            ImGui::EndDisabled();
            materialChanged |= ImGuiWidgets::SliderFloatWithControls("Indirect Occlusion",
                                                                       &material.ambientOcclusionFactor, 0.0f, 1.0f,
                                                                       0.05f, 1.0f);
            materialChanged |= ImGuiWidgets::SliderFloatWithControls("Emissive Luminance", &material.emissiveScale, 0.0f,
                                                                       4.0f, 0.1f, 1.0f);

            if (material.volumeTransmission)
            {
                materialChanged |= ImGuiWidgets::SliderFloatWithControls("Volume IOR", &material.transmissionIor,
                    1.0f, 4.0f, 0.01f, 1.5f);
                materialChanged |= ImGui::ColorEdit3("Absorption Color", material.volumeAbsorption.attenuationColor);
                bool infiniteDistance = std::isinf(material.volumeAbsorption.attenuationDistance);
                if (ImGui::Checkbox("Infinite Absorption Distance", &infiniteDistance))
                {
                    material.volumeAbsorption.attenuationDistance = infiniteDistance ?
                        std::numeric_limits<float>::infinity() : 1.0f;
                    materialChanged = true;
                }
                if (!infiniteDistance)
                {
                    materialChanged |= ImGuiWidgets::SliderFloatWithControls("Absorption Distance",
                        &material.volumeAbsorption.attenuationDistance, 0.001f, 1000.0f, 0.1f, 1.0f);
                }
            }

            const float iorRatio = (material.transmissionIor - 1.0f) / (material.transmissionIor + 1.0f);
            const float dielectricF0 = material.volumeTransmission ? iorRatio * iorRatio : 0.04f;
            const float f0 = dielectricF0 * (1.0f - material.metallicFactor) + material.metallicFactor;
            ImGui::Text("Specular F0: %.2f", f0);

            if (materialChanged)
            {
                RtPbrSurveyEngine::MaterialParams params = {};
                params.roughnessFactor = material.roughnessFactor;
                params.metallicFactor = material.metallicFactor;
                params.ambientOcclusionFactor = material.ambientOcclusionFactor;
                params.emissiveScale = material.emissiveScale;
                params.updateVolume = material.volumeTransmission;
                params.transmissionIor = material.transmissionIor;
                params.volumeAbsorption = material.volumeAbsorption;
                app.m_sceneRenderer.SetMaterialParams(static_cast<UINT>(app.m_selectedMaterialIndex), params);
            }
        }
    }

    if (app.m_renderingPath != RenderingPath::PathTracing &&
        ImGui::CollapsingHeader("RayQuery Shadow"))
    {
        auto shadowSettings = app.m_sceneRenderer.GetShadowSettings();
        bool changed = false;

        changed |= ImGui::Checkbox("Shadow Enable", &shadowSettings.enabled);

        static constexpr ShadowPreset shadowPresets[] = {
            {"Hard Ref",    0.01f,  0.001f, false, 1, 0.0f,   0.0f},
            {"Low Bias",    0.002f, 0.001f, false, 1, 0.0f,   0.0f},
            {"Soft Compare", 0.01f,  0.001f, true,  8, 0.025f, 1.0f},
            {"Wide Soft",   0.01f,  0.001f, true, 16, 0.075f, 2.0f},
        };
        for (const auto& preset : shadowPresets)
        {
            if (ImGui::SmallButton(preset.label))
            {
                shadowSettings.normalBias = preset.normalBias;
                shadowSettings.rayTMin = preset.rayTMin;
                shadowSettings.softShadowEnabled = preset.softShadowEnabled;
                shadowSettings.sampleCount = preset.sampleCount;
                shadowSettings.lightAngularRadius = preset.lightAngularRadius;
                shadowSettings.jitterStrength = preset.jitterStrength;
                changed = true;
            }
            ImGui::SameLine();
        }
        ImGui::NewLine();
        ImGui::TextWrapped(
            "Use Shadow Test scenes for bias, light-size, contact, occluder, and moving-object/TLAS rebuild checks.");

        changed |= ImGuiWidgets::SliderFloatWithControls(
            "Normal Bias", &shadowSettings.normalBias, 0.0f, 0.1f, 0.001f, 0.01f);

        changed |= ImGuiWidgets::SliderFloatWithControls(
            "Ray TMin", &shadowSettings.rayTMin, 0.0f, 0.1f, 0.001f, 0.001f);

        changed |= ImGuiWidgets::SliderFloatWithControls(
            "Ray TMax", &shadowSettings.rayTMax, 1.0f, 10000.0f, 100.0f, 10000.0f);

        ImGui::Separator();
        changed |= ImGui::Checkbox("Soft Shadow Enable", &shadowSettings.softShadowEnabled);

        changed |= ImGuiWidgets::SliderIntWithControls(
            "Sample Count", &shadowSettings.sampleCount, 1, 16, 1, 8);

        changed |= ImGuiWidgets::SliderFloatWithControls(
            "Light Angular Radius", &shadowSettings.lightAngularRadius, 0.0f, 0.1f, 0.001f, 0.1f, "%.4f");

        changed |= ImGuiWidgets::SliderFloatWithControls(
            "Jitter Strength", &shadowSettings.jitterStrength, 0.0f, 2.0f, 0.1f, 2.0f);

        if (changed)
        {
            app.m_sceneRenderer.SetShadowSettings(shadowSettings);
        }
    }

    if (ImGui::CollapsingHeader("DLSS"))
    {
        ImGui::Text("Temporal Upscaler: %s (Backend: %s, Status: %s)",
                    context.temporalUpscalerAvailable ? "Available" : "Unavailable",
                    context.temporalUpscalerBackendName,
                    context.temporalUpscalerStatusText);
        ImGui::Text("DLSS Ray Reconstruction: %s (Backend: %s, Status: %s)",
                    context.rayReconstructionAvailable ? "Available" : "Unavailable",
                    context.rayReconstructionBackendName,
                    context.rayReconstructionStatusText);

        auto temporalUpscalerSettings = app.m_sceneRenderer.GetTemporalUpscalerSettings();
        auto rayReconstructionSettings = app.m_sceneRenderer.GetRayReconstructionSettings();
        auto pathTracingSettings = app.m_sceneRenderer.GetPathTracingSettings();
        const bool deferredDlss = app.m_renderingPath == RenderingPath::Deferred;
        const bool ptRrSelected = app.m_renderingPath == RenderingPath::PathTracing &&
            Engine::EffectivePathTracingBackend(pathTracingSettings.reconstructionBackend, pathTracingSettings.nrdPreview) ==
                Engine::PathTracingReconstructionBackend::Rr;
        const bool deferredDlssAvailable =
            deferredDlss && (context.temporalUpscalerAvailable || context.rayReconstructionAvailable);
        const bool rrSettingsAvailable =
            (ptRrSelected || deferredDlss) && context.rayReconstructionAvailable;
        ImGui::Separator();
        if (deferredDlss)
            ImGui::TextUnformatted("DLSS SR / Hybrid Shared Settings");
        const char* inactiveSrLabel = ptRrSelected ? "DLSS SR (inactive in PT + RR)##InactiveSr" :
                                                    "DLSS SR (inactive in this rendering path)##InactiveSr";
        if (deferredDlss || ImGui::TreeNode(inactiveSrLabel))
        {
            if (ImGuiWidgets::SimpleDetailMode("DlssSrDebugMode", &debugUiPreferences.dlssSrDetailed))
            {
                RtPbrSurvey::MarkDebugUiPreferencesDirty();
            }

            if (!debugUiPreferences.dlssSrDetailed)
            {
                bool temporalUpscalerSettingsChanged = false;
                ImGui::BeginDisabled(!deferredDlssAvailable);
                ImGui::BeginDisabled(!context.temporalUpscalerAvailable);
                temporalUpscalerSettingsChanged |=
                    ImGui::Checkbox("DLSS SR Enabled##Simple", &temporalUpscalerSettings.enabled);
                ImGui::EndDisabled();
                int temporalUpscalerQualityMode = static_cast<int>(temporalUpscalerSettings.qualityMode);
                if (ImGui::Combo("Quality##SharedSimple",
                                 &temporalUpscalerQualityMode,
                                 "Native (DLAA)\0Quality\0Balanced\0Performance\0Ultra Performance\0"))
                {
                    temporalUpscalerSettings.qualityMode =
                        static_cast<Engine::TemporalUpscalerQualityMode>(temporalUpscalerQualityMode);
                    temporalUpscalerSettingsChanged = true;
                }
                ImGui::EndDisabled();
                if (temporalUpscalerSettingsChanged)
                {
                    temporalUpscalerSettings.backend = Engine::TemporalUpscalerBackend::Streamline;
                    app.m_sceneRenderer.SetTemporalUpscalerSettings(temporalUpscalerSettings);
                }

            }
            else
            {
            const Engine::StreamlineDlssDiagnostics& diagnostics = context.dlssDiagnostics;
            ImGui::Text("Streamline SDK: %u.%u.%u", diagnostics.sdkMajor, diagnostics.sdkMinor, diagnostics.sdkPatch);
            if (diagnostics.featureVersionAvailable)
            {
                ImGui::Text("DLSS Plugin SL: %u.%u.%u",
                            diagnostics.pluginMajor,
                            diagnostics.pluginMinor,
                            diagnostics.pluginPatch);
                ImGui::Text("NGX Runtime: %u.%u.%u", diagnostics.ngxMajor, diagnostics.ngxMinor, diagnostics.ngxPatch);
            }
            else
            {
                ImGui::TextUnformatted("DLSS Plugin SL: Unavailable");
                ImGui::TextUnformatted("NGX Runtime: Unavailable");
            }
            ImGui::Text("Requested Preset: %s", Engine::TemporalUpscalerPresetName(temporalUpscalerSettings.preset));
            ImGui::TextUnformatted("Resolved Preset: Unavailable");
            if (diagnostics.optimalSettingsAvailable)
            {
                ImGui::Text("Optimal Render Size: %u x %u",
                            diagnostics.optimalRenderWidth,
                            diagnostics.optimalRenderHeight);
                ImGui::Text("Render Size Range: %u x %u - %u x %u",
                            diagnostics.minRenderWidth,
                            diagnostics.minRenderHeight,
                            diagnostics.maxRenderWidth,
                            diagnostics.maxRenderHeight);
            }
            else
            {
                ImGui::TextUnformatted("Optimal Render Size: Unavailable");
            }
            if (diagnostics.stateAvailable)
            {
                const double estimatedVramMiB =
                    static_cast<double>(diagnostics.estimatedVramUsageInBytes) / (1024.0 * 1024.0);
                ImGui::Text("Estimated DLSS VRAM: %.1f MiB", estimatedVramMiB);
            }
            else
            {
                ImGui::TextUnformatted("Estimated DLSS VRAM: Unavailable until DLSS context creation");
            }

            bool temporalUpscalerSettingsChanged = false;
            ImGui::BeginDisabled(!deferredDlssAvailable);
            ImGui::BeginDisabled(!context.temporalUpscalerAvailable);
            temporalUpscalerSettingsChanged |= ImGui::Checkbox("DLSS SR Enabled", &temporalUpscalerSettings.enabled);
            ImGui::EndDisabled();
            int temporalUpscalerQualityMode = static_cast<int>(temporalUpscalerSettings.qualityMode);
            if (ImGui::Combo("Quality##SharedDetail",
                             &temporalUpscalerQualityMode,
                             "Native (DLAA)\0Quality\0Balanced\0Performance\0Ultra Performance\0"))
            {
                temporalUpscalerSettings.qualityMode =
                    static_cast<Engine::TemporalUpscalerQualityMode>(temporalUpscalerQualityMode);
                temporalUpscalerSettingsChanged = true;
            }
            int temporalUpscalerPreset = static_cast<int>(temporalUpscalerSettings.preset);
            if (ImGui::Combo("Preset##SharedDetail", &temporalUpscalerPreset, "Default\0J\0K\0L\0M\0"))
            {
                temporalUpscalerSettings.preset =
                    static_cast<Engine::TemporalUpscalerPreset>(temporalUpscalerPreset);
                temporalUpscalerSettingsChanged = true;
            }
            temporalUpscalerSettingsChanged |= ImGui::SliderFloat2(
                "Jitter Scale", temporalUpscalerSettings.jitterScale.data(), -2.0f, 2.0f, "%.2f");
            temporalUpscalerSettingsChanged |= ImGui::SliderFloat2(
                "Motion Vector Scale", temporalUpscalerSettings.motionVectorScale.data(), -2.0f, 2.0f, "%.3f");
            temporalUpscalerSettingsChanged |= ImGui::SliderFloat2(
                "Motion Vector Value Offset (NDC)",
                temporalUpscalerSettings.motionVectorValueOffset.data(),
                -0.02f,
                0.02f,
                "%.5f");
            if (deferredDlss)
            {
                ImGui::Text("Jitter Sample: %u / 32", context.temporalJitterSampleIndex);
                ImGui::Text("Halton (3,2): %.4f, %.4f",
                            context.temporalJitterHalton.x,
                            context.temporalJitterHalton.y);
                ImGui::Text("Jitter Pixels: %.4f, %.4f",
                            context.temporalJitterOffsetPixels.x,
                            context.temporalJitterOffsetPixels.y);
            }
            ImGui::EndDisabled();
            if (temporalUpscalerSettingsChanged)
            {
                temporalUpscalerSettings.backend = Engine::TemporalUpscalerBackend::Streamline;
                app.m_sceneRenderer.SetTemporalUpscalerSettings(temporalUpscalerSettings);
            }

            }

            if (!deferredDlss)
                ImGui::TreePop();
        }

        ImGui::Separator();
        const char* rrNodeLabel = ptRrSelected ? "DLSS RR (Path Tracing)###DlssRr" : "DLSS RR###DlssRr";
        if (ImGui::TreeNodeEx(rrNodeLabel, ImGuiTreeNodeFlags_DefaultOpen))
        {
            if (ImGuiWidgets::SimpleDetailMode("DlssRrDebugMode", &debugUiPreferences.dlssRrDetailed))
            {
                RtPbrSurvey::MarkDebugUiPreferencesDirty();
            }

            if (!debugUiPreferences.dlssRrDetailed)
            {
                bool nativeRayReconstructionEnabled =
                    rayReconstructionSettings.enabled && rayReconstructionSettings.experimentalNativeEvaluationEnabled;
                ImGui::BeginDisabled(!rrSettingsAvailable);
                const bool rayReconstructionSettingsChanged =
                    ImGui::Checkbox("DLSS RR##Simple", &nativeRayReconstructionEnabled);
                ImGui::EndDisabled();
                if (rayReconstructionSettingsChanged)
                {
                    rayReconstructionSettings.enabled = nativeRayReconstructionEnabled;
                    rayReconstructionSettings.experimentalNativeEvaluationEnabled = nativeRayReconstructionEnabled;
                    rayReconstructionSettings.backend = Engine::RayReconstructionBackend::Streamline;
                    app.m_sceneRenderer.SetRayReconstructionSettings(rayReconstructionSettings);
                }
            }

            if (ptRrSelected)
            {
                bool pathTracingSettingsChanged = false;
                int rrQuality = static_cast<int>(pathTracingSettings.rrQualityMode);
                if (ImGui::Combo("RR Quality",
                                 &rrQuality,
                                 "Native (DLAA)\0Quality\0Balanced\0Performance\0Ultra Performance\0"))
                {
                    pathTracingSettings.rrQualityMode = static_cast<Engine::TemporalUpscalerQualityMode>(rrQuality);
                    pathTracingSettingsChanged = true;
                }
                ImGui::Text("Render %u x %u -> Output %u x %u",
                            context.renderWidth, context.renderHeight, context.outputWidth, context.outputHeight);
                if (rrQuality != static_cast<int>(Engine::TemporalUpscalerQualityMode::Native) &&
                    context.renderWidth == context.outputWidth && context.renderHeight == context.outputHeight)
                {
                    ImGui::TextDisabled("RR upscaling inactive");
                }
                if (debugUiPreferences.dlssRrDetailed)
                {
                    ImGui::Text("RR Schedule: %s",
                                context.pathTracingDiagnostics.rrChainedPacket ? "chained" : "safe-serial");
                    if (ImGui::TreeNode("RR Settings"))
                    {
                        pathTracingSettingsChanged |=
                            ImGui::Checkbox("Continuous RR (camera motion)", &pathTracingSettings.rrContinuous);
                        if (ImGui::Checkbox("Nonblocking frame acquisition (experimental)",
                                            &app.m_commandLineOptions.nonblockingFrameAcquisition))
                        {
                            app.m_sceneRenderer.EngineForDebugTools().SetNonblockingFrameAcquisition(
                                app.m_commandLineOptions.nonblockingFrameAcquisition);
                        }
                        if (ImGui::IsItemHovered())
                            ImGui::SetTooltip("Return to Windows input processing while frame resources are busy. "
                                              "Process-local; not saved in Evaluation Cases.");
                        if (!pathTracingSettings.rrTransmissionMotionExperiment)
                            ImGui::TextWrapped("Glass camera/object motion resets RR history: transmission motion experiment is OFF.");
                        if (ImGui::TreeNode("RR Transmission Experiments"))
                        {
                            pathTracingSettingsChanged |=
                                ImGui::Checkbox("Thin glass RR", &pathTracingSettings.rrThinExperiment);
                            pathTracingSettingsChanged |=
                                ImGui::Checkbox("Smooth volume glass RR", &pathTracingSettings.rrSmoothVolumeExperiment);
                            pathTracingSettingsChanged |=
                                ImGui::Checkbox("Rough volume glass RR", &pathTracingSettings.rrRoughVolumeExperiment);
                            pathTracingSettingsChanged |=
                                ImGui::Checkbox("Preserve RR during transmission motion", &pathTracingSettings.rrTransmissionMotionExperiment);
                            ImGui::TextWrapped("Experimental. Warm Glass Table needs thin glass, smooth volume glass, "
                                               "and transmission motion enabled. Continuous RR must also be ON.");
                            ImGui::TreePop();
                        }
                        ImGui::TreePop();
                    }
                    if (ImGui::TreeNode("Reconstruction Details"))
                    {
                        ImGui::TextWrapped("RR coherent primary: 1-16 spp; first-sample guides; "
                                           "native opt-in required.");
                        ImGui::TextUnformatted("Jitter scale: 1, 1 (when frame jitter is enabled)");
                        ImGui::TextUnformatted("Motion vector scale: 1, 1");
                        ImGui::Text("Jitter Sample: %u / 32", context.temporalJitterSampleIndex);
                        ImGui::Text("Halton (3,2): %.4f, %.4f",
                                    context.temporalJitterHalton.x,
                                    context.temporalJitterHalton.y);
                        ImGui::Text("Jitter Pixels: %.4f, %.4f",
                                    context.temporalJitterOffsetPixels.x,
                                    context.temporalJitterOffsetPixels.y);
                        ImGui::Text("RR: %s", context.pathTracingDiagnostics.rrLivePhase.c_str());
                        ImGui::Text("RR completed: %llu, continuous: %llu, resets: %llu",
                                    static_cast<unsigned long long>(context.pathTracingDiagnostics.rrCompletedCount),
                                    static_cast<unsigned long long>(context.pathTracingDiagnostics.rrContinuousCount),
                                    static_cast<unsigned long long>(context.pathTracingDiagnostics.rrResetCount));
                        ImGui::Text("RR cancelled: %llu, input rejected: %llu",
                                    static_cast<unsigned long long>(context.pathTracingDiagnostics.rrCancelledCount),
                                    static_cast<unsigned long long>(context.pathTracingDiagnostics.rrInputRejectionCount));
                        if (context.pathTracingDiagnostics.rrChainedPacket)
                        {
                            const auto& rr = context.pathTracingDiagnostics;
                            ImGui::Text("RR output rejected: %llu; SDK failures: %llu",
                                        static_cast<unsigned long long>(rr.rrOutputRejected),
                                        static_cast<unsigned long long>(rr.rrSdkFailures));
                            ImGui::Text("RR retained: %s, %.0f ms; history: %s",
                                        !rr.rrRetainedOutputVerified ? "none"
                                        : rr.rrLiveFailure.empty()   ? "verified"
                                                                     : "rejected packet",
                                        rr.rrRetainedAgeMs,
                                        rr.rrHistoryDirty ? "reset required" : "valid");
                            ImGui::Text("RR packet issue: %s",
                                        rr.rrLiveFailure.empty() ? "none" : rr.rrLiveFailure.c_str());
                        }
                        else if (!context.pathTracingDiagnostics.rrLiveFailure.empty())
                            ImGui::TextWrapped("RR fallback: %s", context.pathTracingDiagnostics.rrLiveFailure.c_str());
                        showReconstructionTimings(true);
                        ImGui::TreePop();
                    }
                }
                if (pathTracingSettingsChanged)
                    app.m_sceneRenderer.SetPathTracingSettings(pathTracingSettings);
            }
            else if (deferredDlss)
                ImGui::TextDisabled("Hybrid reflections use the shared Quality and Preset above.");

            if (debugUiPreferences.dlssRrDetailed)
            {
                const Engine::RayReconstructionDiagnostics& rayReconstructionDiagnostics =
                    context.rayReconstructionDiagnostics;
                ImGui::Separator();
                ImGui::Text("DLSS Ray Reconstruction: %s (Status: %s)",
                            context.rayReconstructionAvailable ? "Available" : "Unavailable",
                            rayReconstructionDiagnostics.StatusText());
                ImGui::Text("RR Support Query: %s", rayReconstructionDiagnostics.supportQueryResultName);
                if (rayReconstructionDiagnostics.featureVersionAvailable)
                {
                    ImGui::Text("RR Plugin SL: %u.%u.%u",
                                rayReconstructionDiagnostics.pluginMajor,
                                rayReconstructionDiagnostics.pluginMinor,
                                rayReconstructionDiagnostics.pluginPatch);
                    ImGui::Text("RR NGX Runtime: %u.%u.%u",
                                rayReconstructionDiagnostics.ngxMajor,
                                rayReconstructionDiagnostics.ngxMinor,
                                rayReconstructionDiagnostics.ngxPatch);
                }
                else
                {
                    ImGui::TextUnformatted("RR Plugin SL: Unavailable");
                    ImGui::TextUnformatted("RR NGX Runtime: Unavailable");
                }
                if (rayReconstructionDiagnostics.inputReadinessAvailable)
                {
                    ImGui::Text("RR Input Readiness: %s (%s)",
                                rayReconstructionDiagnostics.inputReady ? "Ready" : "Not Ready",
                                rayReconstructionDiagnostics.InputReadinessText());
                }
                if (rayReconstructionDiagnostics.lastEvaluateAvailable)
                {
                    ImGui::Text("RR Last Evaluate: %s (%s)",
                                rayReconstructionDiagnostics.lastEvaluateOutputAvailable ? "Native Output" : "Copy Fallback",
                                rayReconstructionDiagnostics.LastEvaluateStatusText());
                    ImGui::Text("RR Last Result: %s", rayReconstructionDiagnostics.lastEvaluateResultName);
                }
                bool rayReconstructionSettingsChanged = false;
                ImGui::BeginDisabled(!rrSettingsAvailable);
                rayReconstructionSettingsChanged |= ImGui::Checkbox("RR Enabled", &rayReconstructionSettings.enabled);
                ImGui::EndDisabled();
                ImGui::BeginDisabled(!rrSettingsAvailable || !rayReconstructionSettings.enabled);
                rayReconstructionSettingsChanged |= ImGui::Checkbox(
                    "Experimental Native Evaluate", &rayReconstructionSettings.experimentalNativeEvaluationEnabled);
                ImGui::EndDisabled();
                if (deferredDlss)
                {
                    ImGui::TextWrapped(
                        "Native RR is experimental and opt-in. If readiness or SDK evaluation fails, the pass copies "
                        "ReflectionEvaluatedRadiance into ReflectionResolvedRadiance for the same frame.");
                }
                if (rayReconstructionSettingsChanged)
                {
                    rayReconstructionSettings.backend = Engine::RayReconstructionBackend::Streamline;
                    app.m_sceneRenderer.SetRayReconstructionSettings(rayReconstructionSettings);
                }
            }
            ImGui::TreePop();
        }

        if (ImGui::CollapsingHeader("DLSS Input Debug"))
        {
        int renderViewMode = static_cast<int>(app.m_renderViewMode);
        const bool deferredRendering = app.m_renderingPath == RenderingPath::Deferred;
        ImGui::TextDisabled("Preview windows: %zu / %zu",
                            app.m_debugTextureInspectors.Inspectors().size(),
                            RtPbrSurvey::DebugTextureInspectorManager::kMaxInspectorCount);
        if (!app.m_debugTextureInspectors.Inspectors().empty())
        {
            ImGui::SameLine();
            if (ImGui::SmallButton("Arrange##DebugTexturePreviews"))
            {
                arrangeDebugTexturePreviewsRequested = true;
            }
        }
        const auto openPreview = [&app](const char* resourceName,
                                        const char* displayName,
                                        RtPbrSurvey::DebugTextureSemantic semantic)
        {
            RtPbrSurvey::DebugTextureInspector* inspector =
                app.m_debugTextureInspectors.OpenPreview(resourceName, displayName, semantic);
            if (inspector != nullptr)
            {
                if (semantic == RtPbrSurvey::DebugTextureSemantic::Depth &&
                    !inspector->depthVisualizationInitialized)
                {
                    inspector->depthVisualization = app.m_sceneRenderer.GetDefaultDepthVisualizationSettings();
                    inspector->depthVisualizationInitialized = true;
                }
                app.m_sceneRenderer.SetDebugTexturePreviewEnabled(true);
                if (app.m_debugTextureInspectors.Inspectors().size() == 1)
                {
                    app.m_sceneRenderer.SetDebugTexturePreviewSource(resourceName);
                }
            }
        };
        ImGui::BeginDisabled(!deferredRendering);
        ImGui::TextUnformatted("Shared / SR Buffers:");
        ImGui::RadioButton("Output##DlssInputDebug", &renderViewMode, static_cast<int>(RenderViewMode::LightPass));
        ImGui::SameLine();
        if (ImGui::SmallButton("Preview##DlssOutput"))
        {
            openPreview("LightPass.RenderTarget",
                        "LightPass",
                        RtPbrSurvey::DebugTextureSemantic::Color);
        }
        ImGui::SameLine();
        ImGui::RadioButton(
            "Scene Color##DlssInputDebug", &renderViewMode, static_cast<int>(RenderViewMode::DlssInputColor));
        ImGui::SameLine();
        if (ImGui::SmallButton("Preview##DlssSceneColor"))
        {
            openPreview("TemporalUpscaler.SceneColor",
                        "TemporalUpscaler SceneColor",
                        RtPbrSurvey::DebugTextureSemantic::Color);
        }
        ImGui::SameLine();
        ImGui::RadioButton("Depth##DlssInputDebug", &renderViewMode, static_cast<int>(RenderViewMode::Depth));
        ImGui::SameLine();
        if (ImGui::SmallButton("Preview##DlssDepth"))
        {
            openPreview("DepthStencil", "Depth", RtPbrSurvey::DebugTextureSemantic::Depth);
        }
        ImGui::RadioButton(
            "Motion Vectors##DlssInputDebug", &renderViewMode, static_cast<int>(RenderViewMode::GBufferMotionVector));
        ImGui::SameLine();
        if (ImGui::SmallButton("Preview##DlssMotion"))
        {
            openPreview("GBuffer.MotionVector",
                        "Motion Vectors",
                        RtPbrSurvey::DebugTextureSemantic::MotionVector);
        }
        ImGui::SameLine();
        ImGui::RadioButton("Normal##DlssInputDebug", &renderViewMode, static_cast<int>(RenderViewMode::GBufferNormal));
        ImGui::SameLine();
        if (ImGui::SmallButton("Preview##DlssNormal"))
        {
            openPreview("GBuffer.Normal", "Normal", RtPbrSurvey::DebugTextureSemantic::Normal);
        }
        ImGui::SameLine();
        ImGui::RadioButton("Albedo##DlssInputDebug", &renderViewMode, static_cast<int>(RenderViewMode::GBufferAlbedo));
        ImGui::SameLine();
        if (ImGui::SmallButton("Preview##DlssAlbedo"))
        {
            openPreview("GBuffer.Albedo", "Albedo", RtPbrSurvey::DebugTextureSemantic::Color);
        }
        ImGui::TextUnformatted("RR Additional Buffers:");
        const bool rayReconstructionInputDebugAvailable =
            context.rayReconstructionAvailable && rayReconstructionSettings.enabled;
        ImGui::BeginDisabled(!rayReconstructionInputDebugAvailable);
        ImGui::RadioButton("Noisy Radiance##DlssInputDebug",
                           &renderViewMode,
                           static_cast<int>(RenderViewMode::ReflectionEvaluatedRadiance));
        ImGui::SameLine();
        if (ImGui::SmallButton("Preview##RrNoisyRadiance"))
        {
            openPreview("ReflectionEvaluatedRadiance",
                        "Noisy Radiance",
                        RtPbrSurvey::DebugTextureSemantic::Color);
        }
        ImGui::SameLine();
        ImGui::RadioButton("Specular Albedo##DlssInputDebug",
                           &renderViewMode,
                           static_cast<int>(RenderViewMode::RayReconstructionSpecularAlbedo));
        ImGui::SameLine();
        if (ImGui::SmallButton("Preview##RrSpecularAlbedo"))
        {
            openPreview("ReflectionSpecularAlbedo",
                        "RR Specular Albedo",
                        RtPbrSurvey::DebugTextureSemantic::Color);
        }
        ImGui::SameLine();
        ImGui::RadioButton("Roughness##DlssInputDebug",
                           &renderViewMode,
                           static_cast<int>(RenderViewMode::RayReconstructionRoughness));
        ImGui::SameLine();
        if (ImGui::SmallButton("Preview##RrRoughness"))
        {
            openPreview("ReflectionRoughness", "RR Roughness", RtPbrSurvey::DebugTextureSemantic::Scalar);
        }
        ImGui::RadioButton("Specular Hit Distance##DlssInputDebug",
                           &renderViewMode,
                           static_cast<int>(RenderViewMode::RayReconstructionSpecularHitDistance));
        ImGui::SameLine();
        if (ImGui::SmallButton("Preview##RrSpecularHitDistance"))
        {
            openPreview("ReflectionSpecularHitDistance",
                        "RR Specular Hit Distance",
                        RtPbrSurvey::DebugTextureSemantic::Scalar);
        }
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        app.m_renderViewMode = static_cast<RenderViewMode>(renderViewMode);
        }
    }

    if (ImGui::CollapsingHeader("Tone Mapping"))
    {
        const bool hdr10Output = app.m_sceneRenderer.EngineForDebugTools().IsHdr10OutputActive();
        ImGui::TextUnformatted(hdr10Output ? "Output: HDR10 (PQ / Rec.2020)" : "Output: SDR (Rec.709)");
        ImGui::RadioButton("None", &app.m_toneMapParams.operatorIndex, 0);
        ImGui::SameLine();
        ImGui::RadioButton("Reinhard", &app.m_toneMapParams.operatorIndex, 1);
        ImGui::SameLine();
        ImGui::RadioButton("ACES", &app.m_toneMapParams.operatorIndex, 2);
        ImGui::SameLine();
        ImGui::RadioButton("ACES RRT/ODT", &app.m_toneMapParams.operatorIndex, 3);
        ImGuiWidgets::SliderFloatWithControls("Exposure", &app.m_toneMapParams.exposure, 0.0f, 1000.0f, 0.1f, 1.0f);
        ImGuiWidgets::ExposureEvSlider(&app.m_toneMapParams.exposure);
        ImGuiWidgets::SliderFloatWithControls("Paper White", &app.m_toneMapParams.paperWhiteNits, 80.0f, 500.0f, 10.f,
                                              300.0f, "%.0f nits");
        ImGuiWidgets::SliderFloatWithControls("Display Max", &app.m_toneMapParams.maxDisplayNits, 100.0f, 4000.0f, 50.f,
                                              1000.0f, "%.0f nits");
        ImGui::BeginDisabled(!hdr10Output);
        if (ImGuiWidgets::SliderIntWithControls("ImGui White", &debugUiPreferences.hdrImGuiWhiteNits,
                                               RtPbrSurvey::kHdrImGuiWhiteMinNits, RtPbrSurvey::kHdrImGuiWhiteMaxNits,
                                               10, RtPbrSurvey::kHdrImGuiWhiteDefaultNits, "%d nits"))
        {
            RtPbrSurvey::MarkDebugUiPreferencesDirty();
        }
        ImGui::EndDisabled();
    }

    if (app.m_renderingPath == RenderingPath::Deferred &&
        ImGui::CollapsingHeader("Pixel Pick (Ctrl+Click)"))
    {
        const auto& pick = app.m_sceneRenderer.GetPixelPickResult();
        if (pick.valid)
        {
            ImGui::Text("Screen / Depth / Material");
            ImGui::Text("  Screen: (%d, %d)  Mat ID: %u  Object ID: %u", pick.screenX, pick.screenY, pick.materialId,
                        pick.objectId);
            ImGui::Text("  Depth (NDC): %.4f", pick.depthNdc);
            ImGui::Separator();
            ImGui::Text("World Vectors");
            ImGui::Text("  World Pos:   (%.3f, %.3f, %.3f)", pick.worldPos.x, pick.worldPos.y, pick.worldPos.z);
            ImGui::Text("  Normal:      (%.3f, %.3f, %.3f)", pick.normal.x, pick.normal.y, pick.normal.z);
            ImGui::Text("  View Dir:    (%.3f, %.3f, %.3f)", pick.viewDir.x, pick.viewDir.y, pick.viewDir.z);
            ImGui::Text("  Reflect Dir: (%.3f, %.3f, %.3f)", pick.reflectionDir.x, pick.reflectionDir.y,
                         pick.reflectionDir.z);
            ImGui::Separator();
            ImGui::Text("GBuffer Material");
            ImGui::Text("  Albedo:      (%.3f, %.3f, %.3f, %.3f)", pick.albedo.x, pick.albedo.y, pick.albedo.z,
                         pick.albedo.w);
            ImGui::Text("  Metallic:    %.3f", pick.metallic);
            ImGui::Text("  Roughness:   %.3f", pick.roughness);
            ImGui::Text("  AO:          %.3f", pick.ambientOcclusion);
            ImGui::Text("  Emissive:    (%.3f, %.3f, %.3f)", pick.emissive.x, pick.emissive.y, pick.emissive.z);
            ImGui::Separator();
            ImGui::Text("Shadow Mask:   %.3f", pick.shadowMask);
            ImGui::Separator();
            if (ImGui::TreeNodeEx("Specular Reflection", ImGuiTreeNodeFlags_DefaultOpen))
            {
                ImGui::Text("Status: %s", pick.reflectionHit ? "Hit" : "Miss");
                if (pick.reflectionHit)
                {
                    ImGui::Text("Dist: %.3f", pick.reflectionHitResult);
                    ImGui::Text("Pos:  (%.3f, %.3f, %.3f)",
                                pick.reflectionHitWorldPos.x,
                                pick.reflectionHitWorldPos.y,
                                pick.reflectionHitWorldPos.z);
                }
                ImGui::TreePop();
            }

        }
        else
        {
            ImGui::Text("Ctrl+Click on viewport to pick a pixel.");
        }
    }

    if (app.m_renderingPath != RenderingPath::PathTracing &&
        ImGui::CollapsingHeader("Specular Debug Lines"))
    {
        auto debugLines = app.m_sceneRenderer.GetSpecularDebugLineSettings();

        ImGui::Checkbox("Enable Debug Lines", &debugLines.enabled);
        ImGui::SliderFloat("Line Length", &debugLines.lineLength, 0.1f, 5.0f, "%.1f");

        ImGui::Checkbox("View Ray (yellow)", &debugLines.showViewRay);
        ImGui::Checkbox("Normal (blue)", &debugLines.showNormal);
        ImGui::Checkbox("Reflection (hit magenta / miss gray)", &debugLines.showReflection);

        ImGui::Separator();
        ImGui::TextColored(ImVec4(1.0f, 1.0f, 0.0f, 1.0f), "---");
        ImGui::SameLine();
        ImGui::Text("View Ray");
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(0.0f, 0.0f, 1.0f, 1.0f), "---");
        ImGui::SameLine();
        ImGui::Text("Normal");
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(1.0f, 0.0f, 1.0f, 1.0f), "---");
        ImGui::SameLine();
        ImGui::Text("Reflection");

        app.m_sceneRenderer.SetSpecularDebugLineSettings(debugLines);
    }

    if (ImGui::CollapsingHeader("Scene Config"))
    {
        // Status message (auto-clears after ~2 seconds)
        static int statusFrames = 0;
        static const char* statusMsg = "";

        // Source indicator
        const auto source = app.m_sceneConfig.ActiveSourceForScene(app.LoadedScene(), app.m_loadedSceneIndex);
        const char* sourceLabels[] = { "Code defaults", "Default config", "User config" };
        ImGui::Text("Source: %s", sourceLabels[static_cast<int>(source)]);

        // User config path (compact)
        ImGui::Text("Path: %s", app.m_sceneConfig.UserConfigPath().c_str());

        // Row 1: Save / Load
        if (ImGui::Button("Save Current"))
        {
            app.m_sceneConfig.SaveCurrentScene(
                app.m_loadedSceneIndex, app, app.m_sceneRenderer.EngineForDebugTools(), app.LoadedScene());
            statusMsg = "Saved.";
            statusFrames = 120;
        }
        ImGui::SameLine();
        if (ImGui::Button("Load Defaults"))
        {
            app.m_sceneConfig.LoadDefaultsForScene(
                app.m_loadedSceneIndex, app, app.m_sceneRenderer.EngineForDebugTools(), app.LoadedScene());
            statusMsg = "Loaded defaults.";
            statusFrames = 120;
        }

        // Collapsible section for Reset / Save as Default
        if (ImGui::TreeNode("Reset / Save as Default"))
        {
            ImGui::TextWrapped("Defaults: %s", app.m_sceneConfig.DefaultsPath().c_str());
            if (ImGui::Button("Save as Default"))
            {
                const bool saved = app.m_sceneConfig.SaveAsDefault(
                    app.m_loadedSceneIndex, app, app.m_sceneRenderer.EngineForDebugTools(), app.LoadedScene());
                statusMsg = saved ? "Saved as default." : "Could not write the defaults file.";
                statusFrames = 120;
            }

            if (ImGui::Button("Reset Current Scene"))
            {
                ImGui::OpenPopup("Reset Current##confirm");
            }
            ImGui::SameLine();
            if (ImGui::Button("Reset All Scenes"))
            {
                ImGui::OpenPopup("Reset All##confirm");
            }

            // Confirmation: Reset Current Scene
            if (ImGui::BeginPopupModal("Reset Current##confirm", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
            {
                ImGui::Text("Reset current scene configuration to defaults?\n\nThis cannot be undone.\n\n");
                if (ImGui::Button("OK", ImVec2(120, 0)))
                {
                    app.m_sceneConfig.ResetCurrentScene(
                        app.m_loadedSceneIndex, app, app.m_sceneRenderer.EngineForDebugTools(), app.LoadedScene());
                    statusMsg = "Reset current scene.";
                    statusFrames = 120;
                    ImGui::CloseCurrentPopup();
                }
                ImGui::SameLine();
                if (ImGui::Button("Cancel", ImVec2(120, 0)))
                {
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }

            // Confirmation: Reset All Scenes
            if (ImGui::BeginPopupModal("Reset All##confirm", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
            {
                ImGui::Text("Reset all scene configurations to defaults?\n\nThis cannot be undone.\n\n");
                if (ImGui::Button("OK", ImVec2(120, 0)))
                {
                    app.m_sceneConfig.ResetAllScenes(app, app.m_sceneRenderer.EngineForDebugTools(), app.LoadedScene());
                    statusMsg = "Reset all scenes.";
                    statusFrames = 120;
                    ImGui::CloseCurrentPopup();
                }
                ImGui::SameLine();
                if (ImGui::Button("Cancel", ImVec2(120, 0)))
                {
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }

            ImGui::TreePop();
        }

        // Status text (auto-clears)
        if (statusFrames > 0)
        {
            --statusFrames;
            ImGui::Text(">> %s", statusMsg);
        }
    }

    ImGui::EndChild();
    ImGui::End();
    if (workMeterWindowOpen)
    {
        ImGui::SetNextWindowSize(ImVec2(600, 360), ImGuiCond_FirstUseEver);
        if (ImGui::Begin("WorkMeter", &workMeterWindowOpen))
        {
            drawWorkMeter();
        }
        ImGui::End();
    }
    if (evaluationCasesWindowOpen)
    {
        App::DrawEvaluationCasesWindow(app, App::EvaluationCaseScope::CurrentScene);
    }
    const RtPbrSurvey::RenderGraphGpuTimingSnapshot renderGraphTiming =
        BuildRenderGraphGpuTimingSnapshot(context.gpuCheckPoints);
    RtPbrSurvey::RenderGraphResourceActions renderGraphResourceActions;
    renderGraphResourceActions.activePreviewCount = static_cast<size_t>(std::count_if(
        app.m_debugTextureInspectors.Inspectors().begin(),
        app.m_debugTextureInspectors.Inspectors().end(),
        [](const RtPbrSurvey::DebugTextureInspector& inspector) { return inspector.open; }));
    renderGraphResourceActions.pinnedPreviewCount = static_cast<size_t>(std::count_if(
        app.m_debugTextureInspectors.Inspectors().begin(),
        app.m_debugTextureInspectors.Inspectors().end(),
        [](const RtPbrSurvey::DebugTextureInspector& inspector) { return inspector.open && inspector.pinned; }));
    renderGraphResourceActions.maxPreviewCount = RtPbrSurvey::DebugTextureInspectorManager::kMaxInspectorCount;
    renderGraphResourceActions.openPreview =
        [&app](const Engine::DebugResourceViewDescriptor& descriptor, bool pinned)
    {
        const bool bufferSource = descriptor.viewKind != Engine::DebugResourceViewKind::Texture;
        if (bufferSource &&
            (!descriptor.imageLayout.IsValid(descriptor.elementCount, descriptor.elementStride) ||
             descriptor.sourceDescriptorName.empty()))
        {
            return false;
        }
        const RtPbrSurvey::DebugTextureSemantic semantic = ToDebugTextureSemantic(descriptor.semantic);
        RtPbrSurvey::DebugTextureInspector* inspector = pinned
            ? app.m_debugTextureInspectors.PinPreview(descriptor.resourceName, descriptor.resourceName, semantic)
            : app.m_debugTextureInspectors.OpenPreview(descriptor.resourceName, descriptor.resourceName, semantic);
        if (inspector == nullptr)
        {
            return false;
        }
        inspector->sourceViewKind = descriptor.viewKind;
        inspector->bufferImageLayout = descriptor.imageLayout;
        if (semantic == RtPbrSurvey::DebugTextureSemantic::Depth &&
            !inspector->depthVisualizationInitialized)
        {
            inspector->depthVisualization = app.m_sceneRenderer.GetDefaultDepthVisualizationSettings();
            inspector->depthVisualizationInitialized = true;
        }
        app.m_sceneRenderer.SetDebugTexturePreviewEnabled(true);
        return true;
    };
    renderGraphResourceActions.isPreviewOpen = [&app](const std::string& resourceName)
    {
        const auto& inspectors = app.m_debugTextureInspectors.Inspectors();
        return std::any_of(inspectors.begin(),
                           inspectors.end(),
                           [&resourceName](const auto& inspector)
                           { return inspector.open && inspector.resourceName == resourceName; });
    };
    renderGraphResourceActions.thumbnailTextureId = [&app](const std::string& resourceName)
    {
        const auto& inspectors = app.m_debugTextureInspectors.Inspectors();
        const auto inspector = std::find_if(inspectors.begin(),
                                            inspectors.end(),
                                            [&resourceName](const auto& candidate)
                                            { return candidate.open && candidate.resourceName == resourceName; });
        if (inspector != inspectors.end() && inspector->slotIndex < app.m_debugTexturePreviewIds.size())
        {
            return app.m_debugTexturePreviewIds[inspector->slotIndex];
        }
        const std::optional<size_t> thumbnailSlot =
            app.m_debugTextureThumbnailScheduler.FindReadySlot(resourceName);
        if (!thumbnailSlot.has_value())
        {
            return uint64_t{0};
        }
        const size_t outputIndex = RtPbrSurveyEngine::kMaxDebugTexturePreviewCount + *thumbnailSlot;
        return outputIndex < app.m_debugTexturePreviewIds.size()
            ? app.m_debugTexturePreviewIds[outputIndex]
            : uint64_t{0};
    };
    renderGraphResourceActions.requestThumbnail =
        [&app](const Engine::DebugResourceViewDescriptor& descriptor, bool selected)
    { app.m_debugTextureThumbnailScheduler.Request(descriptor, selected); };
    renderGraphResourceActions.closePreview = [&app](const std::string& resourceName)
    {
        for (const RtPbrSurvey::DebugTextureInspector& inspector : app.m_debugTextureInspectors.Inspectors())
        {
            if (inspector.open && inspector.resourceName == resourceName)
            {
                app.m_debugTextureInspectors.Close(inspector.id);
                break;
            }
        }
    };
    renderGraphResourceActions.closeAllPreviews = [&app]() { app.m_debugTextureInspectors.CloseAll(); };
    RtPbrSurvey::SceneRendererDebugUi::DrawRenderGraphWindow(
        app.m_sceneRenderer, &renderGraphWindowOpen, &renderGraphTiming, &renderGraphResourceActions);

    bool closeAllDebugTexturePreviews = false;
    std::vector<RtPbrSurvey::DebugTextureInspector>& inspectors = app.m_debugTextureInspectors.Inspectors();
    const ImGuiViewport* mainViewport = ImGui::GetMainViewport();
    const ImVec2 previewWindowSize(520.0f, 360.0f);
    constexpr float previewWindowMargin = 12.0f;
    constexpr float previewWindowGap = 12.0f;
    const float rightColumnX = (std::max)(mainViewport->WorkPos.x + previewWindowMargin,
                                          mainViewport->WorkPos.x + mainViewport->WorkSize.x -
                                              previewWindowSize.x - previewWindowMargin);
    const float leftColumnX = (std::max)(mainViewport->WorkPos.x + previewWindowMargin,
                                         rightColumnX - previewWindowSize.x - previewWindowGap);
    const float lastRowY = (std::max)(mainViewport->WorkPos.y + previewWindowMargin,
                                      mainViewport->WorkPos.y + mainViewport->WorkSize.y -
                                          previewWindowSize.y - previewWindowMargin);
    for (size_t inspectorIndex = 0; inspectorIndex < inspectors.size(); ++inspectorIndex)
    {
        RtPbrSurvey::DebugTextureInspector& inspector = inspectors[inspectorIndex];
        const bool bufferSource = inspector.sourceViewKind != Engine::DebugResourceViewKind::Texture;
        std::string windowTitle = std::string(bufferSource ? "Debug Buffer: " : "Debug Texture: ") +
            inspector.displayName + "###DebugTexture" + inspector.resourceName;
        bool open = inspector.open;
        const size_t rowIndex = inspectorIndex / 2;
        const bool rightColumn = inspectorIndex % 2 == 0;
        const float windowX = rightColumn ? rightColumnX : leftColumnX;
        const float requestedWindowY = mainViewport->WorkPos.y + previewWindowMargin +
            static_cast<float>(rowIndex) * (previewWindowSize.y + previewWindowGap);
        const float windowY = (std::min)(requestedWindowY, lastRowY);
        const ImGuiCond placementCondition =
            arrangeDebugTexturePreviewsRequested ? ImGuiCond_Always : ImGuiCond_FirstUseEver;
        ImGui::SetNextWindowSize(previewWindowSize, ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowPos(ImVec2(windowX, windowY), placementCondition);
        if (inspector.focusRequested)
        {
            ImGui::SetNextWindowFocus();
            inspector.focusRequested = false;
        }
        if (ImGui::Begin(windowTitle.c_str(), &open))
        {
            if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows))
            {
                activeDiagnosticInspectorId = inspector.id;
            }
            ImGui::TextUnformatted(inspector.resourceName.c_str());
            ImGui::SameLine();
            ImGui::Checkbox(("Pinned##DebugTexture" + std::to_string(inspector.id)).c_str(), &inspector.pinned);
            ImGui::SameLine();
            if (ImGui::SmallButton(("Close All##DebugTexture" + std::to_string(inspector.id)).c_str()))
            {
                closeAllDebugTexturePreviews = true;
            }

            if (bufferSource)
            {
                int visualizationMode = static_cast<int>(inspector.bufferVisualizationMode);
                ImGui::SetNextItemWidth(110.0f);
                if (ImGui::Combo(("Mode##DebugTexture" + std::to_string(inspector.id)).c_str(),
                                 &visualizationMode,
                                 "Image\0Heatmap\0"))
                {
                    inspector.bufferVisualizationMode =
                        static_cast<Engine::DebugBufferVisualizationMode>(visualizationMode);
                }
            }
            else
            {
                int semantic = static_cast<int>(inspector.semantic);
                ImGui::SetNextItemWidth(110.0f);
                if (ImGui::Combo(("Semantic##DebugTexture" + std::to_string(inspector.id)).c_str(),
                                 &semantic,
                                 "Color\0Normal\0Depth\0Motion Vector\0Scalar\0"))
                {
                    RtPbrSurvey::SetDebugTexturePreviewSemantic(
                        inspector, static_cast<RtPbrSurvey::DebugTextureSemantic>(semantic));
                }
            }
            ImGui::SameLine();
            int channel = static_cast<int>(inspector.channel);
            ImGui::SetNextItemWidth(85.0f);
            if (ImGui::Combo(("Channel##DebugTexture" + std::to_string(inspector.id)).c_str(),
                             &channel,
                             "RGBA\0R\0G\0B\0A\0"))
            {
                inspector.channel = static_cast<RtPbrSurvey::DebugTextureChannel>(channel);
            }
            ImGui::SameLine();
            int filter = static_cast<int>(inspector.filter);
            ImGui::SetNextItemWidth(85.0f);
            if (ImGui::Combo(("Filter##DebugTexture" + std::to_string(inspector.id)).c_str(),
                             &filter,
                             "Nearest\0Linear\0"))
            {
                inspector.filter = static_cast<RtPbrSurvey::DebugTextureFilter>(filter);
            }

            ImGui::SetNextItemWidth(110.0f);
            ImGui::DragFloat(("Exposure##DebugTexture" + std::to_string(inspector.id)).c_str(),
                             &inspector.exposure,
                             0.05f,
                             -16.0f,
                             16.0f,
                             "%.2f");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(110.0f);
            if (inspector.semantic == RtPbrSurvey::DebugTextureSemantic::MotionVector)
            {
                float motionScale = inspector.scale;
                if (ImGui::DragFloat(("Motion Scale##DebugTexture" + std::to_string(inspector.id)).c_str(),
                                     &motionScale,
                                     0.25f,
                                     1.0f,
                                     100.0f,
                                     "%.2f"))
                {
                    RtPbrSurvey::SetMotionVectorPreviewScale(inspector, motionScale);
                }
            }
            else
            {
                ImGui::DragFloat(("Scale##DebugTexture" + std::to_string(inspector.id)).c_str(),
                                 &inspector.scale,
                                 0.01f,
                                 -100.0f,
                                 100.0f,
                                 "%.3f");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(110.0f);
                ImGui::DragFloat(("Offset##DebugTexture" + std::to_string(inspector.id)).c_str(),
                                 &inspector.offset,
                                 0.01f,
                                 -100.0f,
                                 100.0f,
                                 "%.3f");
            }

            if (inspector.semantic == RtPbrSurvey::DebugTextureSemantic::Depth)
            {
                if (!inspector.depthVisualizationInitialized)
                {
                    inspector.depthVisualization = app.m_sceneRenderer.GetDefaultDepthVisualizationSettings();
                    inspector.depthVisualizationInitialized = true;
                }
                DrawDepthVisualizationControls(inspector.depthVisualization,
                                               app.m_sceneRenderer.GetDefaultDepthVisualizationSettings(),
                                               ("PreviewDepth" + std::to_string(inspector.id)).c_str());
            }

            const uint64_t previewId = inspector.slotIndex < app.m_debugTexturePreviewIds.size() ?
                app.m_debugTexturePreviewIds[inspector.slotIndex] :
                0;
            ID3D12Resource* resource = inspector.slotIndex < RtPbrSurveyEngine::kMaxDebugTexturePreviewCount ?
                app.m_sceneRenderer.GetDebugTexturePreviewResource(inspector.slotIndex) :
                nullptr;
            if (previewId != 0 && resource != nullptr)
            {
                const D3D12_RESOURCE_DESC desc = resource->GetDesc();
                const ImVec2 available = ImGui::GetContentRegionAvail();
                const float aspect = bufferSource && inspector.bufferImageLayout.height > 0
                    ? static_cast<float>(inspector.bufferImageLayout.width) / inspector.bufferImageLayout.height
                    : (desc.Height > 0 ? static_cast<float>(desc.Width) / desc.Height : 1.0f);
                float imageWidth = (std::min)(available.x, available.y * aspect);
                float imageHeight = imageWidth / aspect;
                if (bufferSource && inspector.bufferImageLayout.width > 0 && inspector.bufferImageLayout.height > 0)
                {
                    const float cellWidth = std::floor(imageWidth / inspector.bufferImageLayout.width);
                    const float cellHeight = std::floor(imageHeight / inspector.bufferImageLayout.height);
                    const float cellSize = (std::max)(1.0f, (std::min)(cellWidth, cellHeight));
                    imageWidth = cellSize * inspector.bufferImageLayout.width;
                    imageHeight = cellSize * inspector.bufferImageLayout.height;
                }
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 0.5f * (available.x - imageWidth));
                ImGui::Image(ImTextureRef(previewId), ImVec2(imageWidth, imageHeight));
            }
            else
            {
                ImGui::TextDisabled("Waiting for preview texture...");
            }
        }
        ImGui::End();
        if (!open)
        {
            app.m_debugTextureInspectors.Close(inspector.id);
        }
    }
    if (closeAllDebugTexturePreviews)
    {
        app.m_debugTextureInspectors.CloseAll();
    }
    arrangeDebugTexturePreviewsRequested = false;
    app.m_debugTextureInspectors.RemoveClosed();

    const auto activeInspector = std::find_if(
        inspectors.begin(),
        inspectors.end(),
        [](const RtPbrSurvey::DebugTextureInspector& inspector)
        { return inspector.open && inspector.id == activeDiagnosticInspectorId; });
    if (activeInspector == inspectors.end() && !inspectors.empty())
    {
        activeDiagnosticInspectorId = inspectors.front().id;
    }
    const RtPbrSurvey::DebugTextureInspector* informationInspector = inspectors.empty() ?
        nullptr :
        (activeInspector != inspectors.end() ? &*activeInspector : &inspectors.front());
    DrawInformationWindow(debugUiPreferences.informationWindowVisible,
                          context,
                          informationInspector,
                          inspectors.size(),
                          app.m_sceneRenderer.GetTemporalUpscalerSettings(),
                          app.m_sceneRenderer.GetRayReconstructionSettings());

    RtPbrSurveyEngine::LightingParams lightingParams = app.m_lightingParams;
    if (!app.m_iblEnabled)
    {
        lightingParams.iblIntensity = 0.0f;
    }
    app.m_sceneRenderer.SetLightingParams(lightingParams);
    app.m_sceneRenderer.SetRenderingPath(app.m_renderingPath);
    app.m_sceneRenderer.SetLightingPassDebugGradient(app.m_lightingPassDebugGradient);
    app.m_sceneRenderer.SetBackBufferClearColor(app.m_backBufferClearColor);
    app.m_sceneRenderer.SetDisplayInstanceCount(loadedScene.DisplayInstanceCount());
    app.m_sceneRenderer.SetToneMapParams(app.m_toneMapParams);
    app.m_sceneRenderer.SetRenderViewMode(app.m_renderViewMode);
    app.m_sceneRenderer.SetRequestHdrDump(app.m_requestHdrDump);
    app.m_requestHdrDump = false;
}

} // namespace App
