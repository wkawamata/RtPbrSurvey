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

#include "Runtime/SceneRendererDebugUi.h"

#include "ImGuiWidgets.h"
#include "Runtime/RenderGraphNodeEditorView.h"
#include "Ui/DebugUiPreferences.h"
#include "Ui/DirectLightUi.h"

#include <imgui.h>
#include <cstring>

namespace
{
    RtPbrSurvey::RenderGraphNodeEditorView& GetRenderGraphNodeEditorView()
    {
        static RtPbrSurvey::RenderGraphNodeEditorView nodeEditorView;
        return nodeEditorView;
    }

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

    struct RenderViewItem
    {
        const char* label;
        RtPbrSurveyEngine::RenderViewMode mode;
        bool requiresRayTracing;
        bool requiresReflection;
    };

    const RenderViewItem kRenderViewItems[] = {
        {"Lit",            RtPbrSurveyEngine::RenderViewMode::LightPass,                       false, false},
        {"Albedo",         RtPbrSurveyEngine::RenderViewMode::GBufferAlbedo,                   false, false},
        {"Normal",         RtPbrSurveyEngine::RenderViewMode::GBufferNormal,                   false, false},
        {"Material",       RtPbrSurveyEngine::RenderViewMode::GBufferMaterial,                 false, false},
        {"Motion Vector",  RtPbrSurveyEngine::RenderViewMode::GBufferMotionVector,             false, false},
        {"PBR Params",     RtPbrSurveyEngine::RenderViewMode::GBufferPBRParams,                false, false},
        {"Emissive",       RtPbrSurveyEngine::RenderViewMode::GBufferEmissive,                 false, false},
        {"Depth",          RtPbrSurveyEngine::RenderViewMode::Depth,                           false, false},
        {"Reflection Dir", RtPbrSurveyEngine::RenderViewMode::ReflectionDirection,             false, false},
        {"View Dir",       RtPbrSurveyEngine::RenderViewMode::ViewDirection,                   false, false},
        {"World Pos",      RtPbrSurveyEngine::RenderViewMode::WorldPosition,                   false, false},
        {"NdotV",          RtPbrSurveyEngine::RenderViewMode::NdotV,                           false, false},
        {"IBL Env",        RtPbrSurveyEngine::RenderViewMode::IblEnvironment,                  false, false},
        {"IBL Irradiance", RtPbrSurveyEngine::RenderViewMode::IblDiffuseIrradiance,            false, false},
        {"IBL Prefilter",  RtPbrSurveyEngine::RenderViewMode::IblSpecularPrefilter,            false, false},
        {"IBL BRDF LUT",   RtPbrSurveyEngine::RenderViewMode::IblBrdfLut,                      false, false},
        {"Shadow Mask",    RtPbrSurveyEngine::RenderViewMode::ShadowMask,                      true,  false},
        {"TLAS Debug",     RtPbrSurveyEngine::RenderViewMode::TlasDebug,                       true,  false},
        {"Diffuse Environment Visibility", RtPbrSurveyEngine::RenderViewMode::DiffuseEnvironmentVisibility, true, false},
        {"Ray Hit",        RtPbrSurveyEngine::RenderViewMode::ReflectionRayHit,                true,  true},
        {"Ray Distance",   RtPbrSurveyEngine::RenderViewMode::ReflectionRayDistance,           true,  true},
        {"Ray Normal",     RtPbrSurveyEngine::RenderViewMode::ReflectionRayNormal,             true,  true},
        {"Ray Albedo",     RtPbrSurveyEngine::RenderViewMode::ReflectionRayColor,              true,  true},
        {"Ray Material",   RtPbrSurveyEngine::RenderViewMode::ReflectionRayMaterial,           true,  true},
        {"Ray Emission",   RtPbrSurveyEngine::RenderViewMode::ReflectionRayEmission,           true,  true},
        {"Evaluated Radiance", RtPbrSurveyEngine::RenderViewMode::ReflectionEvaluatedRadiance,          true,  true},
        {"Resolved Radiance",  RtPbrSurveyEngine::RenderViewMode::ReflectionResolvedRadiance,           true,  true},
        {"Ray Fade",       RtPbrSurveyEngine::RenderViewMode::ReflectionRayDistanceFade,       true,  true},
        {"Strength",       RtPbrSurveyEngine::RenderViewMode::ReflectionContributionStrength,  true,  true},
        {"Direct",         RtPbrSurveyEngine::RenderViewMode::ReflectionEvaluatedRadianceDirect,        true,  true},
        {"IBL Diffuse",    RtPbrSurveyEngine::RenderViewMode::ReflectionEvaluatedRadianceIblDiffuse,    true,  true},
        {"IBL Specular",   RtPbrSurveyEngine::RenderViewMode::ReflectionEvaluatedRadianceIblSpecular,   true,  true},
        {"Emissive Light", RtPbrSurveyEngine::RenderViewMode::ReflectionEvaluatedRadianceEmissive,      true,  true},
    };

    const char* RenderViewLabel(RtPbrSurveyEngine::RenderViewMode mode)
    {
        for (const RenderViewItem& item : kRenderViewItems)
        {
            if (item.mode == mode)
            {
                return item.label;
            }
        }

        return "Unknown";
    }

    bool IsRenderViewAvailable(const RenderViewItem& item, bool rayTracingSupported, bool reflectionEnabled)
    {
        return (!item.requiresRayTracing || rayTracingSupported) && (!item.requiresReflection || reflectionEnabled);
    }

    bool IsRenderViewModeAvailable(RtPbrSurveyEngine::RenderViewMode mode, bool rayTracingSupported, bool reflectionEnabled)
    {
        for (const RenderViewItem& item : kRenderViewItems)
        {
            if (item.mode == mode)
            {
                return IsRenderViewAvailable(item, rayTracingSupported, reflectionEnabled);
            }
        }

        return false;
    }

    bool DrawDepthVisualizationControls(Engine::DepthVisualizationSettings& settings,
                                        const Engine::DepthVisualizationSettings& defaults)
    {
        bool changed = false;
        int mode = static_cast<int>(settings.mode);
        if (ImGui::Combo("Depth Mapping", &mode, "Raw Device\0Linear View\0Log View\0"))
        {
            settings.mode = static_cast<Engine::DepthVisualizationMode>(mode);
            changed = true;
        }
        changed |=
            ImGui::DragFloat("Display Near", &settings.displayNear, 0.01f, 0.0001f, 1000000.0f, "%.4f");
        changed |= ImGui::DragFloat("Display Far", &settings.displayFar, 0.1f, 0.0002f, 1000000.0f, "%.3f");
        changed |= ImGui::DragFloat("Gamma", &settings.gamma, 0.01f, 0.05f, 8.0f, "%.2f");
        changed |= ImGui::Checkbox("Invert", &settings.invert);
        ImGui::SameLine();
        if (ImGui::SmallButton("Reset"))
        {
            settings = defaults;
            changed = true;
        }
        return changed;
    }

    bool g_renderGraphWindowOpen = false;

    void DrawStandaloneFrameSummary(RtPbrSurvey::SceneRenderer& renderer)
    {
        const RtPbrSurvey::SceneRenderer::UiFrameContext context = renderer.GetUiFrameContext();
        ImGui::Text("FrameIndex: %d", context.frameIndex);
        if (context.cpuFrameTime > 0.0f)
        {
            ImGui::Text("CPU Frame: %.2f ms (%.1f FPS)", context.cpuFrameTime, 1000.0f / context.cpuFrameTime);
        }
        else
        {
            ImGui::TextUnformatted("CPU Frame: unavailable");
        }
    }

    void DrawRayTracingDiagnostics(RtPbrSurvey::SceneRenderer& renderer)
    {
        const RtPbrSurvey::SceneRenderer::UiFrameContext context = renderer.GetUiFrameContext();
        ImGui::Text("Ray Tracing: %s (Tier %ls, raw=%d)",
                    context.rayTracingSupported ? "Supported" : "Not supported",
                    context.rayTracingTierName,
                    context.rayTracingTierRaw);
    }

    void DrawTemporalUpscalerControls(RtPbrSurvey::SceneRenderer& renderer)
    {
        const RtPbrSurvey::SceneRenderer::UiFrameContext context = renderer.GetUiFrameContext();
        auto temporalUpscalerSettings = renderer.GetTemporalUpscalerSettings();
        auto rayReconstructionSettings = renderer.GetRayReconstructionSettings();
        bool changed = false;
        bool rayReconstructionChanged = false;

        RtPbrSurvey::DebugUiPreferences& preferences = RtPbrSurvey::GetDebugUiPreferences();
        ImGui::TextUnformatted("DLSS SR");
        ImGui::Text("Availability: %s", context.temporalUpscalerAvailable ? "Available" : "Unavailable");
        ImGui::Text("Backend: %s", context.temporalUpscalerBackendName);
        ImGui::Text("Status: %s", context.temporalUpscalerStatusText);
        if (ImGuiWidgets::SimpleDetailMode("DlssSrDebugMode", &preferences.dlssSrDetailed))
        {
            RtPbrSurvey::MarkDebugUiPreferencesDirty();
        }

        if (preferences.dlssSrDetailed)
        {
            const Engine::StreamlineDlssDiagnostics& diagnostics = context.dlssDiagnostics;
            ImGui::Text("Streamline SDK: %u.%u.%u", diagnostics.sdkMajor, diagnostics.sdkMinor, diagnostics.sdkPatch);
            if (diagnostics.featureVersionAvailable)
            {
                ImGui::Text("DLSS Plugin SL: %u.%u.%u",
                            diagnostics.pluginMajor,
                            diagnostics.pluginMinor,
                            diagnostics.pluginPatch);
                ImGui::Text(
                    "NGX Runtime: %u.%u.%u", diagnostics.ngxMajor, diagnostics.ngxMinor, diagnostics.ngxPatch);
            }
            else
            {
                ImGui::TextUnformatted("DLSS Plugin SL: Unavailable");
                ImGui::TextUnformatted("NGX Runtime: Unavailable");
            }
        }

        bool simpleTemporalUpscalerEnabled =
            context.temporalUpscalerAvailable && temporalUpscalerSettings.enabled;
        bool* temporalUpscalerEnabled =
            preferences.dlssSrDetailed ? &temporalUpscalerSettings.enabled : &simpleTemporalUpscalerEnabled;
        ImGui::BeginDisabled(!context.temporalUpscalerAvailable);
        const bool temporalUpscalerEnabledChanged =
            ImGui::Checkbox(preferences.dlssSrDetailed ? "DLSS Enabled" : "DLSS##Simple", temporalUpscalerEnabled);
        if (temporalUpscalerEnabledChanged && !preferences.dlssSrDetailed)
        {
            temporalUpscalerSettings.enabled = simpleTemporalUpscalerEnabled;
        }
        changed |= temporalUpscalerEnabledChanged;
        int temporalUpscalerQualityMode = static_cast<int>(temporalUpscalerSettings.qualityMode);
        if (ImGui::Combo(preferences.dlssSrDetailed ? "DLSS Quality" : "DLSS SR Mode##Simple",
                         &temporalUpscalerQualityMode,
                         "Native (DLAA)\0Quality\0Balanced\0Performance\0Ultra Performance\0"))
        {
            temporalUpscalerSettings.qualityMode =
                static_cast<Engine::TemporalUpscalerQualityMode>(temporalUpscalerQualityMode);
            changed = true;
        }
        ImGui::EndDisabled();

        ImGui::Separator();
        ImGui::TextUnformatted("DLSS RR");
        ImGui::Text("Availability: %s", context.rayReconstructionAvailable ? "Available" : "Unavailable");
        ImGui::Text("Backend: %s", context.rayReconstructionBackendName);
        ImGui::Text("Status: %s", context.rayReconstructionStatusText);
        if (ImGuiWidgets::SimpleDetailMode("DlssRrDebugMode", &preferences.dlssRrDetailed))
        {
            RtPbrSurvey::MarkDebugUiPreferencesDirty();
        }

        if (!preferences.dlssRrDetailed)
        {
            bool nativeRayReconstructionEnabled = context.rayReconstructionAvailable &&
                rayReconstructionSettings.enabled && rayReconstructionSettings.experimentalNativeEvaluationEnabled;
            ImGui::BeginDisabled(!context.rayReconstructionAvailable);
            if (ImGui::Checkbox("DLSS RR##Simple", &nativeRayReconstructionEnabled))
            {
                rayReconstructionSettings.enabled = nativeRayReconstructionEnabled;
                rayReconstructionSettings.experimentalNativeEvaluationEnabled = nativeRayReconstructionEnabled;
                rayReconstructionChanged = true;
            }
            ImGui::EndDisabled();
        }
        else
        {
            const Engine::RayReconstructionDiagnostics& rayReconstructionDiagnostics =
                context.rayReconstructionDiagnostics;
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
                ImGui::Text(
                    "RR Last Evaluate: %s (%s)",
                    rayReconstructionDiagnostics.lastEvaluateOutputAvailable ? "Native Output" : "Copy Fallback",
                    rayReconstructionDiagnostics.LastEvaluateStatusText());
                ImGui::Text("RR Last Result: %s", rayReconstructionDiagnostics.lastEvaluateResultName);
            }
            ImGui::BeginDisabled(!context.rayReconstructionAvailable);
            rayReconstructionChanged |= ImGui::Checkbox("RR Enabled", &rayReconstructionSettings.enabled);
            ImGui::EndDisabled();
            ImGui::BeginDisabled(!context.rayReconstructionAvailable || !rayReconstructionSettings.enabled);
            rayReconstructionChanged |= ImGui::Checkbox(
                "Experimental Native Evaluate", &rayReconstructionSettings.experimentalNativeEvaluationEnabled);
            ImGui::EndDisabled();
            ImGui::TextWrapped(
                "Native RR is experimental and opt-in. If readiness or SDK evaluation fails, the pass copies "
                "ReflectionEvaluatedRadiance into ReflectionResolvedRadiance for the same frame.");
        }

        if (changed)
        {
            temporalUpscalerSettings.backend = Engine::TemporalUpscalerBackend::Streamline;
            renderer.SetTemporalUpscalerSettings(temporalUpscalerSettings);
        }
        if (rayReconstructionChanged)
        {
            rayReconstructionSettings.backend = Engine::RayReconstructionBackend::Streamline;
            renderer.SetRayReconstructionSettings(rayReconstructionSettings);
        }
    }

    void DrawBackBufferControls(RtPbrSurvey::SceneRenderer& renderer)
    {
        std::array<float, 4> backBufferClearColor = renderer.GetBackBufferClearColor();
        if (ImGui::ColorEdit4("Background Color", backBufferClearColor.data()))
        {
            renderer.SetBackBufferClearColor(backBufferClearColor);
        }
    }

    void DrawLightingControls(RtPbrSurvey::SceneRenderer& renderer)
    {
        auto lightingParams = renderer.GetLightingParams();
        const bool changed = RtPbrSurvey::DrawDirectLightControls(
            lightingParams, renderer.GetRenderingPath() != RtPbrSurveyEngine::RenderingPath::PathTracing);

        if (changed)
        {
            renderer.SetLightingParams(lightingParams);
        }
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
                settings.backgroundIntensity = 0.05f;
                settings.lightIntensity = 0.0f;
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
                settings.fillIntensity = 0.03f;
                settings.horizonSharpness = 0.035f;
                break;
            case Engine::EnvironmentSource::AssetHdr:
            default:
                break;
        }
    }

    void DrawToneMapControls(RtPbrSurvey::SceneRenderer& renderer)
    {
        RtPbrSurveyEngine::ToneMapParams toneMapParams = renderer.GetToneMapParams();
        bool changed = false;

        changed |= ImGui::RadioButton("None", &toneMapParams.operatorIndex, 0);
        ImGui::SameLine();
        changed |= ImGui::RadioButton("Reinhard", &toneMapParams.operatorIndex, 1);
        ImGui::SameLine();
        changed |= ImGui::RadioButton("ACES", &toneMapParams.operatorIndex, 2);
        ImGui::SameLine();
        changed |= ImGui::RadioButton("ACES RRT/ODT", &toneMapParams.operatorIndex, 3);
        changed |= ImGuiWidgets::SliderFloatWithControls("Exposure", &toneMapParams.exposure, 0.0f, 1000.0f, 0.1f, 1.0f);
        changed |= ImGuiWidgets::ExposureEvSlider(&toneMapParams.exposure);
        changed |= ImGuiWidgets::SliderFloatWithControls("Paper White",
                                                         &toneMapParams.paperWhiteNits,
                                                         80.0f,
                                                         500.0f,
                                                         10.f,
                                                         300.0f,
                                                         "%.0f nits");
        changed |= ImGuiWidgets::SliderFloatWithControls("Display Max",
                                                         &toneMapParams.maxDisplayNits,
                                                         100.0f,
                                                         4000.0f,
                                                         50.f,
                                                         1000.0f,
                                                         "%.0f nits");

        if (changed)
        {
            renderer.SetToneMapParams(toneMapParams);
        }
    }

    void DrawShadowControls(RtPbrSurvey::SceneRenderer& renderer)
    {
        auto shadowSettings = renderer.GetShadowSettings();
        bool changed = false;

        changed |= ImGui::Checkbox("Shadow Enable", &shadowSettings.enabled);

        static constexpr ShadowPreset shadowPresets[] = {
            {"Hard Ref",     0.01f,  0.001f, false, 1,  0.0f,   0.0f},
            {"Low Bias",     0.002f, 0.001f, false, 1,  0.0f,   0.0f},
            {"Soft Compare", 0.01f,  0.001f, true,  8,  0.025f, 1.0f},
            {"Wide Soft",    0.01f,  0.001f, true,  16, 0.075f, 2.0f},
        };

        for (const ShadowPreset& preset : shadowPresets)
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

        changed |= ImGuiWidgets::SliderFloatWithControls(
            "Normal Bias", &shadowSettings.normalBias, 0.0f, 0.1f, 0.001f, 0.01f);
        changed |= ImGuiWidgets::SliderFloatWithControls(
            "Ray TMin", &shadowSettings.rayTMin, 0.0f, 0.1f, 0.001f, 0.001f);
        changed |= ImGuiWidgets::SliderFloatWithControls(
            "Ray TMax", &shadowSettings.rayTMax, 1.0f, 10000.0f, 100.0f, 10000.0f);

        ImGui::Separator();
        changed |= ImGui::Checkbox("Soft Shadow Enable", &shadowSettings.softShadowEnabled);
        changed |= ImGuiWidgets::SliderIntWithControls("Sample Count", &shadowSettings.sampleCount, 1, 16, 1, 8);
        changed |= ImGuiWidgets::SliderFloatWithControls(
            "Light Angular Radius", &shadowSettings.lightAngularRadius, 0.0f, 0.1f, 0.001f, 0.1f, "%.4f");
        changed |= ImGuiWidgets::SliderFloatWithControls(
            "Jitter Strength", &shadowSettings.jitterStrength, 0.0f, 2.0f, 0.1f, 2.0f);

        if (changed)
        {
            renderer.SetShadowSettings(shadowSettings);
        }
    }

    void DrawHybridReflectionControls(RtPbrSurvey::SceneRenderer& renderer)
    {
        auto reflectionSettings = renderer.GetHybridReflectionSettings();
        bool changed = RtPbrSurvey::SceneRendererDebugUi::DrawSpecularIblOcclusion(reflectionSettings);

        RtPbrSurvey::DebugUiPreferences& preferences = RtPbrSurvey::GetDebugUiPreferences();
        if (ImGuiWidgets::SimpleDetailMode("HybridReflectionMode", &preferences.hybridReflectionDetailed))
        {
            RtPbrSurvey::MarkDebugUiPreferencesDirty();
        }

        if (!preferences.hybridReflectionDetailed)
        {
            changed |= ImGui::Checkbox("Hybrid Reflection Enabled", &reflectionSettings.enabled);
            ImGui::BeginDisabled(!reflectionSettings.enabled);
            changed |= ImGui::Checkbox("Reflection Contribution", &reflectionSettings.contributionEnabled);
            changed |= ImGui::Checkbox("Stochastic Rough Sampling", &reflectionSettings.stochasticSamplingEnabled);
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
        changed |= ImGuiWidgets::SliderFloatWithControls(
            "Temporal History Weight", &reflectionSettings.temporalHistoryWeight, 0.0f, 0.98f, 0.05f, 0.0f);
        changed |= ImGuiWidgets::SliderFloatWithControls(
            "Temporal Debug Noise", &reflectionSettings.temporalNoiseStrength, 0.0f, 1.0f, 0.05f, 0.0f);
        changed |= ImGui::Checkbox("Rejected Pixel Neighborhood", &reflectionSettings.rejectedPixelNeighborhoodEnabled);
        ImGui::TextWrapped("Experimental default-off 3x3 cross-bilateral current-frame fallback for depth/normal rejected pixels.");
        changed |= ImGui::Checkbox("Surface Variance Filter", &reflectionSettings.surfaceVarianceFilterEnabled);
        ImGui::TextWrapped("Experimental default-off 3x3 current-radiance filter gated by visible depth, normal, roughness, and metallic.");
        ImGui::TextWrapped("Experimental motion-reprojected blend with depth/normal rejection. Debug noise is injected before history accumulation and is disabled at zero.");

        changed |= ImGui::Checkbox("Material Gate", &reflectionSettings.materialGateEnabled);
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
            renderer.SetHybridReflectionSettings(reflectionSettings);
        }
    }

    void DrawRenderViewControls(RtPbrSurvey::SceneRenderer& renderer)
    {
        const RtPbrSurvey::SceneRenderer::UiFrameContext context = renderer.GetUiFrameContext();
        const bool rayTracingSupported = context.rayTracingSupported;
        const bool reflectionEnabled = renderer.GetHybridReflectionSettings().enabled;
        RtPbrSurveyEngine::RenderingPath renderingPath = renderer.GetRenderingPath();
        RtPbrSurveyEngine::RenderViewMode renderViewMode = renderer.GetRenderViewMode();

        int renderingPathValue = static_cast<int>(renderingPath);
        bool pathChanged = false;
        pathChanged |= ImGui::RadioButton("Forward", &renderingPathValue, static_cast<int>(RtPbrSurveyEngine::RenderingPath::Forward));
        ImGui::SameLine();
        pathChanged |= ImGui::RadioButton("Deferred", &renderingPathValue, static_cast<int>(RtPbrSurveyEngine::RenderingPath::Deferred));
        ImGui::SameLine();
        pathChanged |= ImGui::RadioButton(
            "Path Tracing", &renderingPathValue, static_cast<int>(RtPbrSurveyEngine::RenderingPath::PathTracing));
        if (pathChanged)
        {
            renderingPath = static_cast<RtPbrSurveyEngine::RenderingPath>(renderingPathValue);
            renderer.SetRenderingPath(renderingPath);
        }

        if (renderingPath == RtPbrSurveyEngine::RenderingPath::PathTracing)
        {
            ImGui::Text("Path Tracing Support: %s", context.pathTracingSupported ? "Available" : "Unavailable");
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
            }
            ImGui::Text("Primary Samples / Frame: %llu",
                        static_cast<unsigned long long>(context.pathTracingDiagnostics.primarySamplesPerFrame));
            ImGui::Text("Max Path Segments / Frame: %llu",
                        static_cast<unsigned long long>(context.pathTracingDiagnostics.maxPathSegmentsPerFrame));
            ImGui::Text("Max Ray Queries / Frame: %llu",
                        static_cast<unsigned long long>(context.pathTracingDiagnostics.maxRayQueriesPerFrame));
            ImGui::TextDisabled("Progressive metallic-roughness path tracing is active.");
            ImGui::TextDisabled("DLSS SR and RR settings are retained but inactive in this mode.");

            bool accumulationPaused = context.pathTracingRuntimeState.accumulationPaused;
            if (ImGui::Checkbox("Pause Accumulation", &accumulationPaused))
            {
                renderer.SetPathTracingAccumulationPaused(accumulationPaused);
            }
            ImGui::SameLine();
            if (ImGui::Button("Reset Accumulation"))
            {
                renderer.ResetPathTracingAccumulation();
            }

            RtPbrSurveyEngine::PathTracingSettings pathTracingSettings = renderer.GetPathTracingSettings();
            bool settingsChanged = false;
            static constexpr const char* kPathTracingDebugOutputs[] = {
                "Albedo + Emissive", "World Normal", "Emissive", "Radiance", "Volume Boundaries", "Volume Status",
                "Volume Outgoing Direction", "Volume Exit Position", "Volume Transmittance", "Thin Shadow Status",
                "Thin Primary Reflection", "Thin Primary Transmission", "Other Primary Paths"};
            int debugOutput = static_cast<int>(pathTracingSettings.debugOutput);
            if (ImGui::Combo("Primary Hit Output",
                             &debugOutput,
                             kPathTracingDebugOutputs,
                             _countof(kPathTracingDebugOutputs)))
            {
                pathTracingSettings.debugOutput =
                    static_cast<RtPbrSurveyEngine::PathTracingDebugOutput>(debugOutput);
                settingsChanged = true;
            }
            settingsChanged |= ImGui::Checkbox("Accumulate", &pathTracingSettings.accumulate);
            ImGui::BeginDisabled(!context.pathTracingDiagnostics.nrdPreviewBuilt);
            settingsChanged |= ImGui::Checkbox("NRD RELAX Preview (Diagnostic)", &pathTracingSettings.nrdPreview);
            ImGui::EndDisabled();
            ImGui::TextWrapped(
                "PT Presentation: %s",
                Engine::NrdRelaxPresentationStatusText(context.pathTracingDiagnostics.nrdPresentationStatus));
            if (context.pathTracingDiagnostics.thinTransmissionActive)
            {
                ImGui::TextWrapped("Smooth thin glass: RGB direct-light shadows. Rough/Volume shadows, environment and emissive visibility remain opaque.");
            }
            if (!context.pathTracingDiagnostics.nrdFailureReason.empty())
            {
                ImGui::TextWrapped("NRD Failure: %s", context.pathTracingDiagnostics.nrdFailureReason.c_str());
            }
            settingsChanged |= ImGui::Checkbox("Pixel Center Primary", &pathTracingSettings.pixelCenterPrimary);
            settingsChanged |= ImGui::Checkbox("Reset Sampling Sequence on Camera Motion",
                                               &pathTracingSettings.resetSamplingSequenceOnCameraMotion);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Native PT only. Restart the random sequence for each camera change.");
            settingsChanged |=
                ImGui::Checkbox("Denoiser Distance Diagnostics", &pathTracingSettings.denoiserDistanceDiagnostics);
            int samplesPerFrame = static_cast<int>(pathTracingSettings.samplesPerFrame);
            if (ImGui::SliderInt("Samples / Frame", &samplesPerFrame, 1, 16))
            {
                pathTracingSettings.samplesPerFrame = static_cast<UINT>(samplesPerFrame);
                settingsChanged = true;
            }
            int maxBounces = static_cast<int>(pathTracingSettings.maxBounces);
            if (ImGui::SliderInt("Max Bounces", &maxBounces, 1, 16))
            {
                pathTracingSettings.maxBounces = static_cast<UINT>(maxBounces);
                settingsChanged = true;
            }
            settingsChanged |= ImGui::InputScalar(
                "Random Seed", ImGuiDataType_U32, &pathTracingSettings.randomSeed);
            settingsChanged |= ImGui::Checkbox("Direct Lighting", &pathTracingSettings.directLightingEnabled);
            ImGui::SameLine();
            settingsChanged |= ImGui::Checkbox("Environment", &pathTracingSettings.environmentEnabled);
            ImGui::SameLine();
            settingsChanged |= ImGui::Checkbox("Emissive", &pathTracingSettings.emissiveEnabled);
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
                settingsChanged = true;
            }
            if (settingsChanged)
            {
                renderer.SetPathTracingSettings(pathTracingSettings);
            }
            return;
        }

        const bool deferredRendering = renderingPath == RtPbrSurveyEngine::RenderingPath::Deferred;
        ImGui::BeginDisabled(!deferredRendering);

        if (ImGui::BeginCombo("View Mode", RenderViewLabel(renderViewMode)))
        {
            for (const RenderViewItem& item : kRenderViewItems)
            {
                const bool available = IsRenderViewAvailable(item, rayTracingSupported, reflectionEnabled);
                const bool selected = renderViewMode == item.mode;
                ImGui::BeginDisabled(!available);
                if (ImGui::Selectable(item.label, selected))
                {
                    renderViewMode = item.mode;
                    renderer.SetRenderViewMode(renderViewMode);
                }
                ImGui::EndDisabled();
                if (selected)
                {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }

        if (!deferredRendering || !IsRenderViewModeAvailable(renderViewMode, rayTracingSupported, reflectionEnabled))
        {
            renderViewMode = RtPbrSurveyEngine::RenderViewMode::LightPass;
            renderer.SetRenderViewMode(renderViewMode);
        }

        ImGui::EndDisabled();

        if (deferredRendering && renderViewMode == RtPbrSurveyEngine::RenderViewMode::Depth)
        {
            Engine::DepthVisualizationSettings depthSettings = renderer.GetDepthVisualizationSettings();
            if (DrawDepthVisualizationControls(depthSettings, renderer.GetDefaultDepthVisualizationSettings()))
            {
                renderer.SetDepthVisualizationSettings(depthSettings);
            }
        }

        if (renderViewMode == RtPbrSurveyEngine::RenderViewMode::DiffuseEnvironmentVisibility)
        {
            ImGui::TextUnformatted(renderer.EngineForDebugTools().GetDiffuseEnvironmentVisibilityStatus());
        }

        const bool lightPassView = deferredRendering && renderViewMode == RtPbrSurveyEngine::RenderViewMode::LightPass;
        bool lightingPassDebugGradient = renderer.GetLightingPassDebugGradient();
        ImGui::BeginDisabled(!lightPassView);
        if (ImGui::Checkbox("Debug LightPass Gradient", &lightingPassDebugGradient))
        {
            renderer.SetLightingPassDebugGradient(lightingPassDebugGradient);
        }
        ImGui::EndDisabled();
    }
}

namespace RtPbrSurvey
{
    bool SceneRendererDebugUi::DrawSpecularIblOcclusion(RtPbrSurveyEngine::HybridReflectionSettings& settings)
    {
        bool changed = ImGui::Checkbox("Mirror IBL Occlusion (diagnostic)", &settings.mirrorEnvironmentOcclusionEnabled);
        if (settings.mirrorEnvironmentOcclusionEnabled)
        {
            ImGui::TextWrapped("Roughness <= 0.1. On opaque scenes, requires stochastic sampling OFF. On MASK scenes, requires Rough IBL Occlusion and Force ON (MASK).");
        }
        changed |= ImGui::Checkbox("Rough IBL Occlusion (diagnostic)", &settings.roughEnvironmentOcclusionEnabled);
        if (ImGui::Checkbox("Force ON (MASK)##RoughIblOcclusion", &settings.roughEnvironmentOcclusionForceMask))
        {
            if (settings.roughEnvironmentOcclusionForceMask)
            {
                settings.roughEnvironmentOcclusionEnabled = true;
            }
            changed = true;
        }
        if (settings.roughEnvironmentOcclusionEnabled)
        {
            changed |= ImGui::Checkbox("Integrate Visible Environment RGB", &settings.roughEnvironmentIntegrateRgb);
            if (settings.roughEnvironmentIntegrateRgb)
            {
                changed |= ImGui::Checkbox("RGB Spatial Filter", &settings.roughEnvironmentSpatialFilter);
            }
            ImGui::BeginDisabled(settings.roughEnvironmentIntegrateRgb);
            changed |= ImGui::Checkbox("Weight by Environment Radiance", &settings.roughEnvironmentRadianceWeighted);
            ImGui::EndDisabled();
        }
        if (settings.roughEnvironmentOcclusionForceMask)
        {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.82f, 0.2f, 1.0f));
            ImGui::TextWrapped("IBL occlusion rays treat MASK transparency as opaque. Transmission and volumes remain unsupported.");
            ImGui::PopStyleColor();
        }
        return changed;
    }

    void SceneRendererDebugUi::DrawEnvironmentMapping(SceneRenderer& renderer, EnvironmentMappingUiState& state)
    {
        bool environmentChanged = false;
        bool lightingChanged = false;

        lightingChanged |= ImGui::Checkbox("IBL Enabled", &state.iblEnabled);
        ImGui::BeginDisabled(!state.iblEnabled);
        lightingChanged |= ImGuiWidgets::SliderFloatWithControls(
            "IBL Intensity", &state.lighting.iblIntensity, 0.0f, 2.0f, 0.05f, 0.1f);
        if (renderer.GetRenderingPath() != RtPbrSurveyEngine::RenderingPath::PathTracing)
        {
            lightingChanged |= ImGui::Checkbox("Diffuse IBL", &state.lighting.diffuseIblEnabled);
            ImGui::SameLine();
            lightingChanged |= ImGui::Checkbox("Specular IBL", &state.lighting.specularIblEnabled);
        }
        ImGui::EndDisabled();
        lightingChanged |= ImGui::Checkbox("Show Skybox", &state.lighting.skyboxEnabled);
        if (renderer.GetRenderingPath() != RtPbrSurveyEngine::RenderingPath::PathTracing)
        {
            lightingChanged |= ImGui::Checkbox("Skybox Preview", &state.lighting.skyboxPreview);
            ImGui::BeginDisabled(!state.lighting.skyboxPreview);
            lightingChanged |= ImGuiWidgets::SliderFloatWithControls(
                "Preview Exposure", &state.lighting.skyboxPreviewExposure, 0.0f, 2.0f, 0.05f, 1.0f);
            ImGui::EndDisabled();
        }

        int source = static_cast<int>(state.settings.source);
        if (ImGui::Combo("Environment Source",
                         &source,
                         "Asset HDR\0Procedural Studio\0Procedural Sun\0Procedural Color Panels\0Procedural Horizon\0"))
        {
            ApplyEnvironmentPreset(state.settings, static_cast<Engine::EnvironmentSource>(source));
            environmentChanged = true;
        }

        if (state.settings.source == Engine::EnvironmentSource::AssetHdr)
        {
            ImGui::TextUnformatted("Assets/Environment/default_environment.hdr");
        }
        else
        {
            ImGui::Checkbox("Auto Update", &state.autoUpdate);
            environmentChanged |= ImGui::ColorEdit3("Sky Color", &state.settings.skyColor.x);
            environmentChanged |= ImGui::ColorEdit3("Ground Color", &state.settings.groundColor.x);
            const bool colorPanels = state.settings.source == Engine::EnvironmentSource::ProceduralColorPanels;
            if (!colorPanels)
            {
                environmentChanged |= ImGui::ColorEdit3("Environment Light Color", &state.settings.lightColor.x);
                static constexpr float defaultDirection[] = {0.35f, 0.75f, 0.25f};
                environmentChanged |= ImGuiWidgets::SliderFloat3WithControls(
                    "Environment Light Direction",
                    &state.settings.lightDirection.x,
                    -1.0f,
                    1.0f,
                    0.05f,
                    defaultDirection);
            }
            environmentChanged |= ImGuiWidgets::SliderFloatWithControls(
                "Background", &state.settings.backgroundIntensity, 0.0f, 4.0f, 0.05f, 0.6f);
            if (!colorPanels)
            {
                environmentChanged |= ImGuiWidgets::SliderFloatWithControls(
                    "Environment Light Intensity", &state.settings.lightIntensity, 0.0f, 40.0f, 0.5f, 6.0f);
                environmentChanged |= ImGuiWidgets::SliderFloatWithControls(
                    "Environment Light Size", &state.settings.lightSize, 0.01f, 0.8f, 0.01f, 0.12f);
            }
            environmentChanged |= ImGuiWidgets::SliderFloatWithControls(
                "Environment Fill", &state.settings.fillIntensity, 0.0f, 2.0f, 0.05f, 0.12f);
            if (colorPanels)
            {
                environmentChanged |= ImGuiWidgets::SliderFloatWithControls(
                    "Color Panel Intensity", &state.settings.colorPanelIntensity, 0.0f, 8.0f, 0.1f, 1.5f);
            }
            if (state.settings.source == Engine::EnvironmentSource::ProceduralHorizon)
            {
                environmentChanged |= ImGuiWidgets::SliderFloatWithControls(
                    "Horizon Width", &state.settings.horizonSharpness, 0.01f, 0.5f, 0.01f, 0.08f);
            }
        }

        if (lightingChanged)
        {
            RtPbrSurveyEngine::LightingParams applied = state.lighting;
            if (!state.iblEnabled)
            {
                applied.iblIntensity = 0.0f;
            }
            renderer.SetLightingParams(applied);
        }
        state.reloadPending |= environmentChanged;
        if (state.reloadPending && state.autoUpdate && !ImGui::IsAnyItemActive())
        {
            renderer.ReloadEnvironmentResources(state.settings);
            state.reloadPending = false;
        }
        if (!state.autoUpdate && ImGui::Button("Apply Environment"))
        {
            renderer.ReloadEnvironmentResources(state.settings);
            state.reloadPending = false;
        }
    }

    void SceneRendererDebugUi::DrawRenderGraphDiagnostics(SceneRenderer& renderer,
                                                          const RenderGraphGpuTimingSnapshot* timing,
                                                          const RenderGraphResourceActions* resourceActions)
    {
        auto& engine = renderer.EngineForDebugTools();
        engine.RequestRenderGraphBarrierDiagnostics();
        const auto* snapshot = engine.LatestRenderGraphBarrierDocument();
        if (snapshot == nullptr)
        {
            ImGui::TextDisabled("Waiting for a recorded render graph.");
            return;
        }
        const auto& document = *snapshot;
        const SceneRenderer::UiFrameContext uiContext = renderer.GetUiFrameContext();
        RenderGraphTechnologyMetadata technologyMetadata;
        if (uiContext.dlssDiagnostics.featureVersionAvailable)
        {
            technologyMetadata.dlssSrVersionText =
                "Streamline " + std::to_string(uiContext.dlssDiagnostics.pluginMajor) + "." +
                std::to_string(uiContext.dlssDiagnostics.pluginMinor) + "." +
                std::to_string(uiContext.dlssDiagnostics.pluginPatch) + ", NGX " +
                std::to_string(uiContext.dlssDiagnostics.ngxMajor) + "." +
                std::to_string(uiContext.dlssDiagnostics.ngxMinor) + "." +
                std::to_string(uiContext.dlssDiagnostics.ngxPatch);
        }
        if (uiContext.rayReconstructionDiagnostics.featureVersionAvailable)
        {
            technologyMetadata.dlssRayReconstructionVersionText =
                "Streamline " + std::to_string(uiContext.rayReconstructionDiagnostics.pluginMajor) + "." +
                std::to_string(uiContext.rayReconstructionDiagnostics.pluginMinor) + "." +
                std::to_string(uiContext.rayReconstructionDiagnostics.pluginPatch) + ", NGX " +
                std::to_string(uiContext.rayReconstructionDiagnostics.ngxMajor) + "." +
                std::to_string(uiContext.rayReconstructionDiagnostics.ngxMinor) + "." +
                std::to_string(uiContext.rayReconstructionDiagnostics.ngxPatch);
        }
        const std::string textDump = Engine::DumpRenderGraphDocumentText(document);
        const std::string dotDump = Engine::DumpRenderGraphDocumentDot(document);
        static int dumpFormat = 2;

        size_t passCount = 0;
        size_t resourceCount = 0;
        for (const Engine::RenderGraphDocumentNode& node : document.nodes)
        {
            if (node.kind == Engine::RenderGraphNodeKind::Pass)
            {
                ++passCount;
            }
            else
            {
                ++resourceCount;
            }
        }

        ImGui::Text("Scheduled: %zu passes  %zu resources  %zu links", passCount, resourceCount, document.links.size());
        ImGui::RadioButton("Text", &dumpFormat, 0);
        ImGui::SameLine();
        ImGui::RadioButton("DOT", &dumpFormat, 1);
        ImGui::SameLine();
        ImGui::RadioButton("Nodes", &dumpFormat, 2);
        ImGui::SameLine();
        if (ImGui::Button("Copy Text"))
        {
            ImGui::SetClipboardText(textDump.c_str());
        }
        ImGui::SameLine();
        if (ImGui::Button("Copy DOT"))
        {
            ImGui::SetClipboardText(dotDump.c_str());
        }

        if (dumpFormat == 2)
        {
            RenderGraphNodeEditorView& nodeEditorView = GetRenderGraphNodeEditorView();
            const std::vector<Engine::RenderGraphBarrierDiagnostic> barrierDiagnostics =
                renderer.GetRenderGraphBarrierDiagnostics();
            nodeEditorView.Draw(document,
                                timing,
                                renderer.HasRenderGraphBarrierEvents() ? &barrierDiagnostics : nullptr,
                                &renderer.GetDebugResourceViewRegistry(),
                                resourceActions,
                                &technologyMetadata);
        }
        else
        {
            const std::string& visibleDump = dumpFormat == 0 ? textDump : dotDump;
            if (ImGui::BeginChild("RenderGraphDump", ImVec2(0.0f, 0.0f), true, ImGuiWindowFlags_HorizontalScrollbar))
            {
                ImGui::TextUnformatted(visibleDump.c_str());
            }
            ImGui::EndChild();
        }
    }

    void SceneRendererDebugUi::DrawRenderGraphWindow(SceneRenderer& renderer,
                                                     bool* open,
                                                     const RenderGraphGpuTimingSnapshot* timing,
                                                     const RenderGraphResourceActions* resourceActions)
    {
        if (open == nullptr || !*open)
        {
            return;
        }

        static bool maximized = false;
        static bool restorePending = false;
        static ImVec2 restorePosition(80.0f, 80.0f);
        static ImVec2 restoreSize(900.0f, 600.0f);

        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        if (maximized)
        {
            ImGui::SetNextWindowPos(viewport->WorkPos, ImGuiCond_Always);
            ImGui::SetNextWindowSize(viewport->WorkSize, ImGuiCond_Always);
        }
        else if (restorePending)
        {
            ImGui::SetNextWindowPos(restorePosition, ImGuiCond_Always);
            ImGui::SetNextWindowSize(restoreSize, ImGuiCond_Always);
            restorePending = false;
        }
        else
        {
            ImGui::SetNextWindowSize(ImVec2(900.0f, 600.0f), ImGuiCond_FirstUseEver);
        }

        const ImGuiWindowFlags flags = maximized ? ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize : 0;
        if (ImGui::Begin("RenderGraph", open, flags))
        {
            if (ImGui::Button(maximized ? "Restore" : "Maximize"))
            {
                if (maximized)
                {
                    maximized = false;
                    restorePending = true;
                }
                else
                {
                    restorePosition = ImGui::GetWindowPos();
                    restoreSize = ImGui::GetWindowSize();
                    maximized = true;
                }
            }
            ImGui::SameLine();
            RenderGraphNodeEditorView& nodeEditorView = GetRenderGraphNodeEditorView();
            if (ImGui::SmallButton(nodeEditorView.IsDetailsPaneOpen() ? "[-] Details" : "[+] Details"))
            {
                nodeEditorView.ToggleDetailsPane();
            }
            ImGui::SameLine();
            ImGui::TextDisabled("Read-only diagnostics");
            ImGui::Separator();
            DrawRenderGraphDiagnostics(renderer, timing, resourceActions);
        }
        ImGui::End();
    }

    void SceneRendererDebugUi::Draw(SceneRenderer& renderer,
                                    bool* open,
                                    const char* windowName,
                                    EnvironmentMappingUiState* environment)
    {
        ImGui::SetNextWindowSize(ImVec2(420, 520), ImGuiCond_FirstUseEver);
        const bool debugWindowVisible = ImGui::Begin(windowName, open);
        if (debugWindowVisible)
        {
            DrawStandaloneFrameSummary(renderer);
            DrawContents(renderer, environment);
        }

        ImGui::End();
        DrawAuxiliaryWindows(renderer);
    }

    void SceneRendererDebugUi::DrawPathTracingRaySettings(SceneRenderer& renderer)
    {
        auto settings = renderer.GetShadowSettings();
        bool changed = ImGui::Checkbox("Shadow Enable", &settings.enabled);
        changed |= ImGuiWidgets::SliderFloatWithControls("Normal Bias", &settings.normalBias, 0.0f, 0.1f, 0.001f, 0.01f);
        changed |= ImGuiWidgets::SliderFloatWithControls("Ray TMin", &settings.rayTMin, 0.0f, 0.1f, 0.001f, 0.001f);
        changed |= ImGuiWidgets::SliderFloatWithControls("Ray TMax", &settings.rayTMax, 1.0f, 10000.0f, 100.0f, 10000.0f);
        if (changed)
        {
            renderer.SetShadowSettings(settings);
        }
    }

    void SceneRendererDebugUi::DrawDiffuseEnvironmentVisibility(SceneRenderer& renderer)
    {
        if (!ImGui::CollapsingHeader("Diffuse IBL Visibility"))
        {
            return;
        }
        ImGui::PushID("DiffuseEnvironmentVisibility");
        auto settings = renderer.GetDiffuseEnvironmentVisibilitySettings();
        constexpr DiffuseEnvironmentVisibilitySettings defaults{};
        bool changed = ImGui::Checkbox("Enabled", &settings.enabled);
        changed |= ImGuiWidgets::SliderFloatWithControls("Strength", &settings.strength, 0.0f, 1.0f, 0.05f, defaults.strength);
        changed |= ImGui::Checkbox("Per-Pixel Sample Shift", &settings.sampleRotationEnabled);
        changed |= ImGui::Checkbox("Spatial Filter", &settings.spatialFilterEnabled);
        changed |= ImGuiWidgets::SliderFloatWithControls("Filter Plane Distance", &settings.filterPlaneDistance,
            0.000001f, 1000.0f, 0.001f, defaults.filterPlaneDistance, "%.6f", ImGuiSliderFlags_Logarithmic);
        changed |= ImGuiWidgets::SliderFloatWithControls("Filter World Radius", &settings.filterWorldRadius,
            0.000001f, 1000.0f, 0.001f, defaults.filterWorldRadius, "%.6f", ImGuiSliderFlags_Logarithmic);
        int samples = static_cast<int>(settings.sampleCount);
        if (ImGuiWidgets::SliderIntWithControls("Rays Per Pixel", &samples, 1, 64, 1, static_cast<int>(defaults.sampleCount)))
        {
            settings.sampleCount = static_cast<uint32_t>(samples);
            changed = true;
        }
        changed |= ImGuiWidgets::SliderFloatWithControls("Normal Bias", &settings.normalBias,
            0.0f, 1.0f, 0.0001f, defaults.normalBias, "%.4f", ImGuiSliderFlags_Logarithmic);
        changed |= ImGuiWidgets::SliderFloatWithControls("Ray TMin", &settings.rayTMin,
            0.0f, 1.0f, 0.0001f, defaults.rayTMin, "%.4f", ImGuiSliderFlags_Logarithmic);
        changed |= ImGuiWidgets::SliderFloatWithControls("Trace Distance", &settings.traceDistance,
            1.001f, 100000.0f, 1.0f, defaults.traceDistance, "%.3f", ImGuiSliderFlags_Logarithmic);
        const char* status = renderer.GetDiffuseEnvironmentVisibilityStatus();
        if (std::strstr(status, "MASK") != nullptr)
        {
            ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.2f, 1.0f),
                               "MASK transparency is unsupported; forced rays treat it as opaque.");
            if (ImGui::Checkbox("Force ON (MASK)", &settings.forceMaskedGeometry))
            {
                if (settings.forceMaskedGeometry)
                {
                    settings.enabled = true;
                }
                changed = true;
            }
        }
        if (changed && settings.IsValid())
        {
            renderer.SetDiffuseEnvironmentVisibilitySettings(settings);
        }
        ImGui::Text("Effective: %s", renderer.IsDiffuseEnvironmentVisibilityActive() ? "ON" : "OFF");
        status = renderer.GetDiffuseEnvironmentVisibilityStatus();
        if (std::strncmp(status, "Ready", 5) != 0 || std::strstr(status, "forced") != nullptr)
        {
            ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.2f, 1.0f), "%s", status);
        }
        else
        {
            ImGui::TextUnformatted(status);
        }
        ImGui::PopID();
    }

    void SceneRendererDebugUi::DrawContents(SceneRenderer& renderer, EnvironmentMappingUiState* environment)
    {
        ImGui::PushID("RtPbrSurvey.SceneRendererDebugUi");
        DrawRayTracingDiagnostics(renderer);
        if (ImGui::CollapsingHeader("DLSS", ImGuiTreeNodeFlags_DefaultOpen))
        {
            DrawTemporalUpscalerControls(renderer);
        }
        if (ImGui::CollapsingHeader("Tone Mapping", ImGuiTreeNodeFlags_DefaultOpen))
        {
            DrawToneMapControls(renderer);
        }
        ImGui::Separator();

        if (ImGui::CollapsingHeader("Back Buffer", ImGuiTreeNodeFlags_DefaultOpen))
        {
            DrawBackBufferControls(renderer);
        }

        if (ImGui::CollapsingHeader("Direct Lighting###PBR Lighting", ImGuiTreeNodeFlags_DefaultOpen))
        {
            DrawLightingControls(renderer);
        }
        if (environment != nullptr &&
            ImGui::CollapsingHeader("Image Based Lighting (IBL)", ImGuiTreeNodeFlags_DefaultOpen))
        {
            DrawEnvironmentMapping(renderer, *environment);
        }

        if (renderer.GetRenderingPath() != RtPbrSurveyEngine::RenderingPath::PathTracing)
        {
            DrawDiffuseEnvironmentVisibility(renderer);
            if (ImGui::CollapsingHeader("Hybrid Reflection", ImGuiTreeNodeFlags_DefaultOpen))
            {
                DrawHybridReflectionControls(renderer);
            }
        }

        if (renderer.GetRenderingPath() == RtPbrSurveyEngine::RenderingPath::PathTracing)
        {
            if (ImGui::CollapsingHeader("Path Tracing Ray Settings", ImGuiTreeNodeFlags_DefaultOpen))
            {
                DrawPathTracingRaySettings(renderer);
            }
        }
        else if (ImGui::CollapsingHeader("RayQuery Shadow", ImGuiTreeNodeFlags_DefaultOpen))
        {
            DrawShadowControls(renderer);
        }

        if (ImGui::CollapsingHeader("Render View", ImGuiTreeNodeFlags_DefaultOpen))
        {
            DrawRenderViewControls(renderer);
        }

        if (ImGui::Button("Open RenderGraph Window"))
        {
            g_renderGraphWindowOpen = true;
        }
        ImGui::PopID();
    }

    void SceneRendererDebugUi::DrawAuxiliaryWindows(SceneRenderer& renderer)
    {
        DrawRenderGraphWindow(renderer, &g_renderGraphWindowOpen);
    }
}
