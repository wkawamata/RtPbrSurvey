#include "stdafx.h"

#include "Runtime/SceneRendererSettings.h"
#include "Runtime/DirectLightJson.h"

#include <nlohmann/json.hpp>

#include <algorithm>

namespace
{
using json = nlohmann::json;

json Float4ToJson(const std::array<float, 4>& value)
{
    return json{value[0], value[1], value[2], value[3]};
}

std::array<float, 3> Float3FromJson(const json& value, const std::array<float, 3>& defaults)
{
    if (!value.is_array() || value.size() != 3)
    {
        return defaults;
    }

    return {value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
}

std::array<float, 4> Float4FromJson(const json& value, const std::array<float, 4>& defaults)
{
    if (!value.is_array() || value.size() != 4)
    {
        return defaults;
    }

    return {value[0].get<float>(), value[1].get<float>(), value[2].get<float>(), value[3].get<float>()};
}

template <typename Enum> Enum EnumValue(const json& object, const char* name, Enum defaults)
{
    return static_cast<Enum>(object.value(name, static_cast<int>(defaults)));
}
} // namespace

namespace RtPbrSurvey
{
nlohmann::json SceneRendererSettingsToJson(const SceneRendererSettings& settings)
{
    json lighting;
    lighting["lights"] = DirectLightsToJson(settings.lighting.lights);
    lighting["primaryShadowLightId"] = settings.lighting.primaryShadowLightId;
    lighting["iblIntensity"] = settings.lighting.iblIntensity;
    lighting["skyboxEnabled"] = settings.lighting.skyboxEnabled;
    lighting["skyboxPreview"] = settings.lighting.skyboxPreview;
    lighting["skyboxPreviewExposure"] = settings.lighting.skyboxPreviewExposure;
    lighting["directLightEnabled"] = settings.lighting.directLightEnabled;
    lighting["diffuseIblEnabled"] = settings.lighting.diffuseIblEnabled;
    lighting["specularIblEnabled"] = settings.lighting.specularIblEnabled;
    lighting["emissiveEnabled"] = settings.lighting.emissiveEnabled;
    lighting["emissiveMultiplier"] = settings.lighting.emissiveMultiplier;
    json emissiveOverrides = json::array();
    for (const auto& emissiveOverride : settings.lighting.emissiveOverrides)
    {
        json entry;
        entry["material"] = emissiveOverride.materialName;
        entry["emissiveFactor"] = {emissiveOverride.emissiveFactor[0], emissiveOverride.emissiveFactor[1],
            emissiveOverride.emissiveFactor[2]};
        entry["emissiveScale"] = emissiveOverride.emissiveScale;
        if (!emissiveOverride.emissiveTextureFromMaterial.empty())
        {
            entry["emissiveTextureFrom"] = emissiveOverride.emissiveTextureFromMaterial;
        }
        emissiveOverrides.push_back(std::move(entry));
    }
    lighting["emissiveOverrides"] = std::move(emissiveOverrides);
    lighting["iblDebugMip"] = settings.lighting.iblDebugMip;
    lighting["iblDebugExposure"] = settings.lighting.iblDebugExposure;

    json shadow;
    shadow["enabled"] = settings.shadow.enabled;
    shadow["normalBias"] = settings.shadow.normalBias;
    shadow["rayTMin"] = settings.shadow.rayTMin;
    shadow["rayTMax"] = settings.shadow.rayTMax;
    shadow["softShadowEnabled"] = settings.shadow.softShadowEnabled;
    shadow["sampleCount"] = settings.shadow.sampleCount;
    shadow["lightAngularRadius"] = settings.shadow.lightAngularRadius;
    shadow["jitterStrength"] = settings.shadow.jitterStrength;

    json temporalUpscaler;
    temporalUpscaler["enabled"] = settings.temporalUpscaler.enabled;
    temporalUpscaler["backend"] = static_cast<int>(settings.temporalUpscaler.backend);
    temporalUpscaler["qualityMode"] = static_cast<int>(settings.temporalUpscaler.qualityMode);
    temporalUpscaler["renderScale"] = settings.temporalUpscaler.renderScale;
    temporalUpscaler["sharpness"] = settings.temporalUpscaler.sharpness;
    temporalUpscaler["autoExposure"] = settings.temporalUpscaler.autoExposure;

    json rayReconstruction;
    rayReconstruction["enabled"] = settings.rayReconstruction.enabled;
    rayReconstruction["experimentalNativeEvaluationEnabled"] =
        settings.rayReconstruction.experimentalNativeEvaluationEnabled;
    rayReconstruction["backend"] = static_cast<int>(settings.rayReconstruction.backend);

    json hybridReflection;
    hybridReflection["enabled"] = settings.hybridReflection.enabled;
    hybridReflection["materialGateEnabled"] = settings.hybridReflection.materialGateEnabled;
    hybridReflection["maxRoughness"] = settings.hybridReflection.maxRoughness;
    hybridReflection["minMetallic"] = settings.hybridReflection.minMetallic;
    hybridReflection["hitOverlayEnabled"] = settings.hybridReflection.hitOverlayEnabled;
    hybridReflection["hitOverlayMode"] = settings.hybridReflection.hitOverlayMode;
    hybridReflection["hitOverlayIntensity"] = settings.hybridReflection.hitOverlayIntensity;
    hybridReflection["hitNormalSource"] = settings.hybridReflection.hitNormalSource;
    hybridReflection["contributionEnabled"] = settings.hybridReflection.contributionEnabled;
    hybridReflection["mirrorEnvironmentOcclusionEnabled"] = settings.hybridReflection.mirrorEnvironmentOcclusionEnabled;
    hybridReflection["roughEnvironmentOcclusionEnabled"] = settings.hybridReflection.roughEnvironmentOcclusionEnabled;
    hybridReflection["roughEnvironmentOcclusionForceMask"] = settings.hybridReflection.roughEnvironmentOcclusionForceMask;
    hybridReflection["roughEnvironmentRadianceWeighted"] = settings.hybridReflection.roughEnvironmentRadianceWeighted;
    hybridReflection["roughEnvironmentIntegrateRgb"] = settings.hybridReflection.roughEnvironmentIntegrateRgb;
    hybridReflection["roughEnvironmentSpatialFilter"] = settings.hybridReflection.roughEnvironmentSpatialFilter;
    hybridReflection["contributionIntensity"] = settings.hybridReflection.contributionIntensity;
    hybridReflection["contributionMaxDistance"] = settings.hybridReflection.contributionMaxDistance;
    hybridReflection["temporalHistoryWeight"] = settings.hybridReflection.temporalHistoryWeight;
    hybridReflection["temporalNoiseStrength"] = settings.hybridReflection.temporalNoiseStrength;
    hybridReflection["rejectedPixelNeighborhoodEnabled"] =
        settings.hybridReflection.rejectedPixelNeighborhoodEnabled;
    hybridReflection["surfaceVarianceFilterEnabled"] = settings.hybridReflection.surfaceVarianceFilterEnabled;

    json pathTracing;
    pathTracing["accumulate"] = settings.pathTracing.accumulate;
    pathTracing["samplesPerFrame"] = settings.pathTracing.samplesPerFrame;
    pathTracing["pixelCenterPrimary"] = settings.pathTracing.pixelCenterPrimary;
    pathTracing["resetSamplingSequenceOnCameraMotion"] = settings.pathTracing.resetSamplingSequenceOnCameraMotion;
    pathTracing["denoiserDistanceDiagnostics"] = settings.pathTracing.denoiserDistanceDiagnostics;
    pathTracing["nrdPreview"] = settings.pathTracing.nrdPreview;
    if (settings.pathTracing.reconstructionBackend != Engine::PathTracingReconstructionBackend::Legacy)
        pathTracing["reconstructionBackend"] =
            Engine::PathTracingReconstructionBackendName(settings.pathTracing.reconstructionBackend);
    pathTracing["reconstructionDiagnostics"] = settings.pathTracing.reconstructionDiagnostics;
    pathTracing["svgfHistoryCap"] = settings.pathTracing.svgfHistoryCap;
    pathTracing["svgfIterations"] = settings.pathTracing.svgfIterations;
    pathTracing["svgfSigmaLuminance"] = settings.pathTracing.svgfSigmaLuminance;
    pathTracing["rrQualityMode"] = static_cast<int>(settings.pathTracing.rrQualityMode);
    pathTracing["rrContinuous"] = settings.pathTracing.rrContinuous;
    pathTracing["rrThinExperiment"] = settings.pathTracing.rrThinExperiment;
    pathTracing["rrSmoothVolumeExperiment"] = settings.pathTracing.rrSmoothVolumeExperiment;
    pathTracing["rrRoughVolumeExperiment"] = settings.pathTracing.rrRoughVolumeExperiment;
    pathTracing["rrTransmissionMotionExperiment"] = settings.pathTracing.rrTransmissionMotionExperiment;
    pathTracing["maxBounces"] = settings.pathTracing.maxBounces;
    pathTracing["primaryGlassBounceOverride"] = settings.pathTracing.primaryGlassBounceOverride;
    pathTracing["primaryGlassMaxBounces"] = settings.pathTracing.primaryGlassMaxBounces;
    pathTracing["randomSeed"] = settings.pathTracing.randomSeed;
    pathTracing["directLightingEnabled"] = settings.pathTracing.directLightingEnabled;
    pathTracing["environmentEnabled"] = settings.pathTracing.environmentEnabled;
    pathTracing["environmentSamplingMode"] = settings.pathTracing.environmentSamplingMode;
    pathTracing["emissiveSamplingMode"] = settings.pathTracing.emissiveSamplingMode;
    pathTracing["emissiveEnabled"] = settings.pathTracing.emissiveEnabled;
    pathTracing["throughputThreshold"] = settings.pathTracing.throughputThreshold;
    pathTracing["russianRouletteEnabled"] = settings.pathTracing.russianRouletteEnabled;
    pathTracing["russianRouletteRtxgi"] = settings.pathTracing.russianRouletteRtxgi;
    pathTracing["russianRouletteLuminanceEarly"] = settings.pathTracing.russianRouletteLuminanceEarly;
    pathTracing["debugOutput"] = static_cast<int>(settings.pathTracing.debugOutput);

    json toneMap;
    toneMap["operatorIndex"] = settings.toneMap.operatorIndex;
    toneMap["exposure"] = settings.toneMap.exposure;
    toneMap["paperWhiteNits"] = settings.toneMap.paperWhiteNits;
    toneMap["maxDisplayNits"] = settings.toneMap.maxDisplayNits;

    json specularDebugLines;
    specularDebugLines["enabled"] = settings.specularDebugLines.enabled;
    specularDebugLines["lineLength"] = settings.specularDebugLines.lineLength;
    specularDebugLines["showViewRay"] = settings.specularDebugLines.showViewRay;
    specularDebugLines["showNormal"] = settings.specularDebugLines.showNormal;
    specularDebugLines["showReflection"] = settings.specularDebugLines.showReflection;

    json result;
    result["schemaVersion"] = SceneRendererSettings::kSchemaVersion;
    result["lighting"] = std::move(lighting);
    result["shadow"] = std::move(shadow);
    const auto& visibility = settings.diffuseEnvironmentVisibility;
    result["diffuseEnvironmentVisibility"] = {
        {"enabled", visibility.enabled}, {"strength", visibility.strength}, {"sampleCount", visibility.sampleCount},
        {"normalBias", visibility.normalBias}, {"rayTMin", visibility.rayTMin}, {"traceDistance", visibility.traceDistance},
        {"sampleRotationEnabled", visibility.sampleRotationEnabled}, {"spatialFilterEnabled", visibility.spatialFilterEnabled},
        {"filterPlaneDistance", visibility.filterPlaneDistance}, {"filterWorldRadius", visibility.filterWorldRadius},
        {"forceMaskedGeometry", visibility.forceMaskedGeometry}};
    result["temporalUpscaler"] = std::move(temporalUpscaler);
    result["rayReconstruction"] = std::move(rayReconstruction);
    result["hybridReflection"] = std::move(hybridReflection);
    result["pathTracing"] = std::move(pathTracing);
    result["toneMap"] = std::move(toneMap);
    result["specularDebugLines"] = std::move(specularDebugLines);
    result["renderingPath"] = static_cast<int>(settings.renderingPath);
    result["renderViewMode"] = static_cast<int>(settings.renderViewMode);
    result["backBufferClearColor"] = Float4ToJson(settings.backBufferClearColor);
    result["lightingPassDebugGradient"] = settings.lightingPassDebugGradient;
    return result;
}

bool SceneRendererSettingsFromJson(const nlohmann::json& value,
                                   const SceneRendererSettings& defaults,
                                   SceneRendererSettings& settings,
                                   std::string* error)
{
    try
    {
        if (!value.is_object())
        {
            throw std::runtime_error("SceneRenderer settings JSON must be an object.");
        }

        SceneRendererSettings parsed = defaults;
        if (value.contains("schemaVersion") && !value.at("schemaVersion").is_number_integer())
        {
            throw std::runtime_error("Renderer settings schemaVersion must be an integer.");
        }
        if (value.contains("schemaVersion") &&
            (value.at("schemaVersion") < 1 || value.at("schemaVersion") > SceneRendererSettings::kSchemaVersion))
        {
            throw std::runtime_error("Unsupported renderer settings schemaVersion.");
        }
        const int version = value.value("schemaVersion", 1);

        if (value.contains("lighting"))
        {
            const json& lighting = value.at("lighting");
            if (!lighting.is_object())
            {
                throw std::runtime_error("lighting must be an object.");
            }
            const bool legacy = lighting.contains("lightDirection") || lighting.contains("lightColor") ||
                lighting.contains("diffuseIntensity");
            if (lighting.contains("primaryShadowLightId") && (version != 4 || legacy))
            {
                throw std::runtime_error("primaryShadowLightId requires schemaVersion 4 without legacy light fields.");
            }
            if (lighting.contains("primaryShadowLightId"))
            {
                parsed.lighting.primaryShadowLightId = LightIdFromJson(lighting.at("primaryShadowLightId"));
            }
            if (lighting.contains("lights"))
            {
                if (version != 4 || legacy)
                {
                    throw std::runtime_error("Light arrays require schemaVersion 4 and cannot mix legacy light fields.");
                }
                parsed.lighting.lights = DirectLightsFromJson(lighting.at("lights"));
                parsed.lighting.primaryShadowLightId = LightIdFromJson(lighting.at("primaryShadowLightId"));
            }
            else if (legacy)
            {
                if (version == 4)
                {
                    throw std::runtime_error("Legacy light fields are not valid in schemaVersion 4.");
                }
                DirectLight light;
                if (const DirectLight* previous = FindShadowLight(defaults.lighting.lights,
                                                                  defaults.lighting.primaryShadowLightId))
                {
                    // Preserve the existing partial-preset behavior for omitted legacy fields.
                    light.color = previous->color;
                    light.intensity = previous->intensity;
                    light.direction = previous->direction;
                }
                if (lighting.contains("lightDirection"))
                {
                    const DirectX::XMFLOAT3 direction = LightFloat3FromJson(lighting.at("lightDirection"));
                    light.direction = {-direction.x, -direction.y, -direction.z};
                }
                if (lighting.contains("lightColor"))
                {
                    light.color = LightFloat3FromJson(lighting.at("lightColor"));
                }
                light.intensity = lighting.value("diffuseIntensity", light.intensity);
                light.enabled = lighting.value("directLightEnabled", parsed.lighting.directLightEnabled);
                ValidateDirectLight(light);
                parsed.lighting.lights = {light};
                parsed.lighting.primaryShadowLightId = light.id;
            }
            parsed.lighting.iblIntensity = lighting.value("iblIntensity", parsed.lighting.iblIntensity);
            parsed.lighting.skyboxEnabled = lighting.value("skyboxEnabled", parsed.lighting.skyboxEnabled);
            parsed.lighting.skyboxPreview = lighting.value("skyboxPreview", parsed.lighting.skyboxPreview);
            parsed.lighting.skyboxPreviewExposure =
                lighting.value("skyboxPreviewExposure", parsed.lighting.skyboxPreviewExposure);
            parsed.lighting.directLightEnabled =
                lighting.value("directLightEnabled", parsed.lighting.directLightEnabled);
            parsed.lighting.diffuseIblEnabled = lighting.value("diffuseIblEnabled", parsed.lighting.diffuseIblEnabled);
            parsed.lighting.specularIblEnabled =
                lighting.value("specularIblEnabled", parsed.lighting.specularIblEnabled);
            parsed.lighting.emissiveEnabled = lighting.value("emissiveEnabled", parsed.lighting.emissiveEnabled);
            parsed.lighting.emissiveMultiplier = lighting.value("emissiveMultiplier", parsed.lighting.emissiveMultiplier);
            if (lighting.contains("emissiveOverrides"))
            {
                const json& emissiveOverrides = lighting.at("emissiveOverrides");
                if (!emissiveOverrides.is_array())
                {
                    throw std::runtime_error("lighting.emissiveOverrides must be an array.");
                }
                parsed.lighting.emissiveOverrides.clear();
                for (const json& entry : emissiveOverrides)
                {
                    if (!entry.is_object() || !entry.contains("material"))
                    {
                        throw std::runtime_error("lighting.emissiveOverrides entries require a material name.");
                    }
                    RtPbrSurveyEngine::LightingParams::EmissiveOverride emissiveOverride;
                    emissiveOverride.materialName = entry.at("material").get<std::string>();
                    const std::array<float, 3> emissiveFactor =
                        Float3FromJson(entry.value("emissiveFactor", json()), {1.0f, 1.0f, 1.0f});
                    emissiveOverride.emissiveFactor[0] = emissiveFactor[0];
                    emissiveOverride.emissiveFactor[1] = emissiveFactor[1];
                    emissiveOverride.emissiveFactor[2] = emissiveFactor[2];
                    emissiveOverride.emissiveScale = entry.value("emissiveScale", 1.0f);
                    emissiveOverride.emissiveTextureFromMaterial =
                        entry.value("emissiveTextureFrom", std::string{});
                    parsed.lighting.emissiveOverrides.push_back(std::move(emissiveOverride));
                }
            }
            parsed.lighting.iblDebugMip = lighting.value("iblDebugMip", parsed.lighting.iblDebugMip);
            parsed.lighting.iblDebugExposure = lighting.value("iblDebugExposure", parsed.lighting.iblDebugExposure);
        }

        if (value.contains("shadow"))
        {
            const json& shadow = value.at("shadow");
            parsed.shadow.enabled = shadow.value("enabled", parsed.shadow.enabled);
            parsed.shadow.normalBias = shadow.value("normalBias", parsed.shadow.normalBias);
            parsed.shadow.rayTMin = shadow.value("rayTMin", parsed.shadow.rayTMin);
            parsed.shadow.rayTMax = shadow.value("rayTMax", parsed.shadow.rayTMax);
            parsed.shadow.softShadowEnabled = shadow.value("softShadowEnabled", parsed.shadow.softShadowEnabled);
            parsed.shadow.sampleCount = shadow.value("sampleCount", parsed.shadow.sampleCount);
            parsed.shadow.lightAngularRadius = shadow.value("lightAngularRadius", parsed.shadow.lightAngularRadius);
            parsed.shadow.jitterStrength = shadow.value("jitterStrength", parsed.shadow.jitterStrength);
        }

        if (value.contains("diffuseEnvironmentVisibility"))
        {
            const json& visibility = value.at("diffuseEnvironmentVisibility");
            auto& config = parsed.diffuseEnvironmentVisibility;
            config.enabled = visibility.value("enabled", config.enabled);
            config.forceMaskedGeometry = visibility.value("forceMaskedGeometry", false);
            config.strength = visibility.value("strength", config.strength);
            config.sampleCount = visibility.value("sampleCount", config.sampleCount);
            config.normalBias = visibility.value("normalBias", config.normalBias);
            config.rayTMin = visibility.value("rayTMin", config.rayTMin);
            config.traceDistance = visibility.value("traceDistance", config.traceDistance);
            config.sampleRotationEnabled = visibility.value("sampleRotationEnabled", config.sampleRotationEnabled);
            config.spatialFilterEnabled = visibility.value("spatialFilterEnabled", config.spatialFilterEnabled);
            config.filterPlaneDistance = visibility.value("filterPlaneDistance", config.filterPlaneDistance);
            config.filterWorldRadius = visibility.value("filterWorldRadius", config.filterWorldRadius);
            if (!config.IsValid())
            {
                throw std::invalid_argument("Invalid diffuse environment visibility settings");
            }
        }

        if (value.contains("temporalUpscaler"))
        {
            const json& temporal = value.at("temporalUpscaler");
            parsed.temporalUpscaler.enabled = temporal.value("enabled", parsed.temporalUpscaler.enabled);
            parsed.temporalUpscaler.backend = EnumValue(temporal, "backend", parsed.temporalUpscaler.backend);
            parsed.temporalUpscaler.qualityMode =
                EnumValue(temporal, "qualityMode", parsed.temporalUpscaler.qualityMode);
            parsed.temporalUpscaler.renderScale = temporal.value("renderScale", parsed.temporalUpscaler.renderScale);
            parsed.temporalUpscaler.sharpness = temporal.value("sharpness", parsed.temporalUpscaler.sharpness);
            parsed.temporalUpscaler.autoExposure = temporal.value("autoExposure", parsed.temporalUpscaler.autoExposure);
        }

        if (value.contains("rayReconstruction"))
        {
            const json& rayReconstruction = value.at("rayReconstruction");
            parsed.rayReconstruction.enabled =
                rayReconstruction.value("enabled", parsed.rayReconstruction.enabled);
            parsed.rayReconstruction.experimentalNativeEvaluationEnabled =
                rayReconstruction.value("experimentalNativeEvaluationEnabled",
                                        parsed.rayReconstruction.experimentalNativeEvaluationEnabled);
            parsed.rayReconstruction.backend =
                EnumValue(rayReconstruction, "backend", parsed.rayReconstruction.backend);
        }

        if (value.contains("hybridReflection"))
        {
            const json& reflection = value.at("hybridReflection");
            parsed.hybridReflection.enabled = reflection.value("enabled", parsed.hybridReflection.enabled);
            parsed.hybridReflection.materialGateEnabled =
                reflection.value("materialGateEnabled", parsed.hybridReflection.materialGateEnabled);
            parsed.hybridReflection.maxRoughness =
                reflection.value("maxRoughness", parsed.hybridReflection.maxRoughness);
            parsed.hybridReflection.minMetallic = reflection.value("minMetallic", parsed.hybridReflection.minMetallic);
            parsed.hybridReflection.hitOverlayEnabled =
                reflection.value("hitOverlayEnabled", parsed.hybridReflection.hitOverlayEnabled);
            parsed.hybridReflection.hitOverlayMode =
                reflection.value("hitOverlayMode", parsed.hybridReflection.hitOverlayMode);
            parsed.hybridReflection.hitOverlayIntensity =
                reflection.value("hitOverlayIntensity", parsed.hybridReflection.hitOverlayIntensity);
            parsed.hybridReflection.hitNormalSource =
                reflection.value("hitNormalSource", parsed.hybridReflection.hitNormalSource);
            parsed.hybridReflection.mirrorEnvironmentOcclusionEnabled =
                reflection.value("mirrorEnvironmentOcclusionEnabled", parsed.hybridReflection.mirrorEnvironmentOcclusionEnabled);
            parsed.hybridReflection.roughEnvironmentOcclusionEnabled =
                reflection.value("roughEnvironmentOcclusionEnabled", parsed.hybridReflection.roughEnvironmentOcclusionEnabled);
            parsed.hybridReflection.roughEnvironmentOcclusionForceMask =
                reflection.value("roughEnvironmentOcclusionForceMask", false);
            parsed.hybridReflection.roughEnvironmentRadianceWeighted =
                reflection.value("roughEnvironmentRadianceWeighted", false);
            parsed.hybridReflection.roughEnvironmentIntegrateRgb = reflection.value("roughEnvironmentIntegrateRgb", false);
            parsed.hybridReflection.roughEnvironmentSpatialFilter = reflection.value("roughEnvironmentSpatialFilter", false);
            parsed.hybridReflection.contributionEnabled =
                reflection.value("contributionEnabled", parsed.hybridReflection.contributionEnabled);
            parsed.hybridReflection.contributionIntensity =
                reflection.value("contributionIntensity", parsed.hybridReflection.contributionIntensity);
            parsed.hybridReflection.contributionMaxDistance =
                reflection.value("contributionMaxDistance", parsed.hybridReflection.contributionMaxDistance);
            parsed.hybridReflection.temporalHistoryWeight =
                reflection.value("temporalHistoryWeight", parsed.hybridReflection.temporalHistoryWeight);
            parsed.hybridReflection.temporalNoiseStrength =
                reflection.value("temporalNoiseStrength", parsed.hybridReflection.temporalNoiseStrength);
            parsed.hybridReflection.rejectedPixelNeighborhoodEnabled = reflection.value(
                "rejectedPixelNeighborhoodEnabled", parsed.hybridReflection.rejectedPixelNeighborhoodEnabled);
            parsed.hybridReflection.surfaceVarianceFilterEnabled = reflection.value(
                "surfaceVarianceFilterEnabled", parsed.hybridReflection.surfaceVarianceFilterEnabled);
        }

        if (value.contains("pathTracing"))
        {
            const json& pathTracing = value.at("pathTracing");
            parsed.pathTracing.accumulate = pathTracing.value("accumulate", parsed.pathTracing.accumulate);
            parsed.pathTracing.samplesPerFrame =
                (std::clamp)(pathTracing.value("samplesPerFrame", parsed.pathTracing.samplesPerFrame), 1u, 16u);
            parsed.pathTracing.pixelCenterPrimary =
                pathTracing.value("pixelCenterPrimary", parsed.pathTracing.pixelCenterPrimary);
            parsed.pathTracing.resetSamplingSequenceOnCameraMotion =
                pathTracing.value("resetSamplingSequenceOnCameraMotion",
                                  parsed.pathTracing.resetSamplingSequenceOnCameraMotion);
            parsed.pathTracing.denoiserDistanceDiagnostics =
                pathTracing.value("denoiserDistanceDiagnostics", parsed.pathTracing.denoiserDistanceDiagnostics);
            parsed.pathTracing.nrdPreview = pathTracing.value("nrdPreview", parsed.pathTracing.nrdPreview);
            parsed.pathTracing.reconstructionDiagnostics =
                pathTracing.value("reconstructionDiagnostics", parsed.pathTracing.reconstructionDiagnostics);
            parsed.pathTracing.svgfHistoryCap =
                (std::clamp)(pathTracing.value("svgfHistoryCap", parsed.pathTracing.svgfHistoryCap), 1u, 256u);
            parsed.pathTracing.svgfIterations =
                (std::clamp)(pathTracing.value("svgfIterations", parsed.pathTracing.svgfIterations), 1u, 5u);
            parsed.pathTracing.svgfSigmaLuminance =
                (std::clamp)(pathTracing.value("svgfSigmaLuminance", parsed.pathTracing.svgfSigmaLuminance), 0.1f, 64.0f);
            using Quality = Engine::TemporalUpscalerQualityMode;
            const Quality rrQuality = EnumValue(pathTracing, "rrQualityMode", parsed.pathTracing.rrQualityMode);
            parsed.pathTracing.rrQualityMode =
                rrQuality >= Quality::Native && rrQuality <= Quality::UltraPerformance ? rrQuality : Quality::Native;
            parsed.pathTracing.rrContinuous = pathTracing.value("rrContinuous", parsed.pathTracing.rrContinuous);
            parsed.pathTracing.rrThinExperiment =
                pathTracing.value("rrThinExperiment", parsed.pathTracing.rrThinExperiment);
            parsed.pathTracing.rrSmoothVolumeExperiment =
                pathTracing.value("rrSmoothVolumeExperiment", parsed.pathTracing.rrSmoothVolumeExperiment);
            parsed.pathTracing.rrRoughVolumeExperiment =
                pathTracing.value("rrRoughVolumeExperiment", parsed.pathTracing.rrRoughVolumeExperiment);
            parsed.pathTracing.rrTransmissionMotionExperiment =
                pathTracing.value("rrTransmissionMotionExperiment", parsed.pathTracing.rrTransmissionMotionExperiment);
            if (pathTracing.contains("reconstructionBackend"))
            {
                const std::string name = pathTracing.at("reconstructionBackend").get<std::string>();
                using Backend = Engine::PathTracingReconstructionBackend;
                if (name == "native")
                    parsed.pathTracing.reconstructionBackend = Backend::Native;
                else if (name == "nrd")
                    parsed.pathTracing.reconstructionBackend = Backend::Nrd;
                else if (name == "rr")
                    parsed.pathTracing.reconstructionBackend = Backend::Rr;
                else if (name == "svgf")
                    parsed.pathTracing.reconstructionBackend = Backend::Svgf;
                else
                {
                    if (error)
                        *error = "Unknown PT reconstruction backend: " + name;
                    return false;
                }
                parsed.pathTracing.nrdPreview = parsed.pathTracing.reconstructionBackend == Backend::Nrd;
            }
            parsed.pathTracing.maxBounces =
                (std::clamp)(pathTracing.value("maxBounces", parsed.pathTracing.maxBounces), 1u, 16u);
            parsed.pathTracing.primaryGlassBounceOverride =
                pathTracing.value("primaryGlassBounceOverride", parsed.pathTracing.primaryGlassBounceOverride);
            parsed.pathTracing.primaryGlassMaxBounces =
                (std::clamp)(pathTracing.value("primaryGlassMaxBounces", parsed.pathTracing.primaryGlassMaxBounces), 1u, 16u);
            parsed.pathTracing.randomSeed = pathTracing.value("randomSeed", parsed.pathTracing.randomSeed);
            parsed.pathTracing.directLightingEnabled =
                pathTracing.value("directLightingEnabled", parsed.pathTracing.directLightingEnabled);
            parsed.pathTracing.environmentEnabled =
                pathTracing.value("environmentEnabled", parsed.pathTracing.environmentEnabled);
            parsed.pathTracing.environmentSamplingMode = (std::min)(
                pathTracing.value("environmentSamplingMode", parsed.pathTracing.environmentSamplingMode), 7u);
            parsed.pathTracing.emissiveEnabled =
                pathTracing.value("emissiveEnabled", parsed.pathTracing.emissiveEnabled);
            parsed.pathTracing.emissiveSamplingMode = (std::min)(
                pathTracing.value("emissiveSamplingMode", parsed.pathTracing.emissiveSamplingMode), 2u);
            parsed.pathTracing.throughputThreshold =
                (std::clamp)(pathTracing.value("throughputThreshold", 0.0f), 0.0f, 1.0f);
            parsed.pathTracing.russianRouletteEnabled =
                pathTracing.value("russianRouletteEnabled", parsed.pathTracing.russianRouletteEnabled);
            parsed.pathTracing.russianRouletteRtxgi =
                pathTracing.value("russianRouletteRtxgi", parsed.pathTracing.russianRouletteRtxgi);
            parsed.pathTracing.russianRouletteLuminanceEarly =
                pathTracing.value("russianRouletteLuminanceEarly",
                    pathTracing.contains("russianRouletteEnabled") || pathTracing.contains("russianRouletteRtxgi")
                        ? false : parsed.pathTracing.russianRouletteLuminanceEarly);
            const int debugOutput = pathTracing.value("debugOutput", static_cast<int>(parsed.pathTracing.debugOutput));
            if (debugOutput >= static_cast<int>(RtPbrSurveyEngine::PathTracingDebugOutput::Albedo) &&
                debugOutput <= static_cast<int>(RtPbrSurveyEngine::PathTracingDebugOutput::OtherPrimaryPaths))
            {
                parsed.pathTracing.debugOutput =
                    static_cast<RtPbrSurveyEngine::PathTracingDebugOutput>(debugOutput);
            }
        }

        if (value.contains("toneMap"))
        {
            const json& toneMap = value.at("toneMap");
            parsed.toneMap.operatorIndex = toneMap.value("operatorIndex", parsed.toneMap.operatorIndex);
            parsed.toneMap.exposure = toneMap.value("exposure", parsed.toneMap.exposure);
            parsed.toneMap.paperWhiteNits = toneMap.value("paperWhiteNits", parsed.toneMap.paperWhiteNits);
            parsed.toneMap.maxDisplayNits = toneMap.value("maxDisplayNits", parsed.toneMap.maxDisplayNits);
        }

        if (value.contains("specularDebugLines"))
        {
            const json& debugLines = value.at("specularDebugLines");
            parsed.specularDebugLines.enabled = debugLines.value("enabled", parsed.specularDebugLines.enabled);
            parsed.specularDebugLines.lineLength = debugLines.value("lineLength", parsed.specularDebugLines.lineLength);
            parsed.specularDebugLines.showViewRay =
                debugLines.value("showViewRay", parsed.specularDebugLines.showViewRay);
            parsed.specularDebugLines.showNormal = debugLines.value("showNormal", parsed.specularDebugLines.showNormal);
            parsed.specularDebugLines.showReflection =
                debugLines.value("showReflection", parsed.specularDebugLines.showReflection);
        }

        const int renderingPathValue = value.value("renderingPath", static_cast<int>(parsed.renderingPath));
        if (renderingPathValue >= static_cast<int>(RtPbrSurveyEngine::RenderingPath::Forward) &&
            renderingPathValue <= static_cast<int>(RtPbrSurveyEngine::RenderingPath::PathTracing))
        {
            parsed.renderingPath = static_cast<RtPbrSurveyEngine::RenderingPath>(renderingPathValue);
        }
        parsed.renderViewMode = EnumValue(value, "renderViewMode", parsed.renderViewMode);
        if (value.contains("backBufferClearColor"))
            parsed.backBufferClearColor = Float4FromJson(value.at("backBufferClearColor"), parsed.backBufferClearColor);
        parsed.lightingPassDebugGradient = value.value("lightingPassDebugGradient", parsed.lightingPassDebugGradient);

        settings = parsed;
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

std::string SerializeSceneRendererSettings(const SceneRendererSettings& settings, int indent)
{
    return SceneRendererSettingsToJson(settings).dump(indent);
}

bool DeserializeSceneRendererSettings(std::string_view jsonText, SceneRendererSettings& settings, std::string* error)
{
    try
    {
        const json value = json::parse(jsonText);
        return SceneRendererSettingsFromJson(value, settings, settings, error);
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
} // namespace RtPbrSurvey
