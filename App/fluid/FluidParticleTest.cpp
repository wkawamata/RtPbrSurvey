#include "stdafx.h"
#include "App/fluid/FluidParticleTest.h"

#ifdef RTPBRSURVEY_WITH_RTFLUID
#include "Engine/RtPbrSurveyEngine.h"
#include "Scene/SceneBuilder.h"
#include "Shared/Error.h"
#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <dxgi1_6.h>

namespace App
{

void FluidParticleTest::RegionControls::Draw(const std::array<std::uint32_t, 3>& dimensions)
{
    ImGui::Checkbox("Slice", &enabled);
    ImGui::BeginDisabled(!enabled);
    const char* axes[] = {"X range (A-B)", "Y range (A-B)", "Z range (A-B)"};
    for (unsigned int axis = 0; axis < 3; ++axis)
    {
        ImGui::DragIntRange2(axes[axis], &first[axis], &last[axis], 1.0f, 0, int(dimensions[axis]) - 1,
                             "%d", "%d", ImGuiSliderFlags_AlwaysClamp);
    }
    ImGui::EndDisabled();
    ImGui::SliderInt("Display stride", &stride, 1, 8, "%d", ImGuiSliderFlags_AlwaysClamp);
}

void FluidParticleTest::RegionControls::SetRange(unsigned int axis, int a, int b,
                                                 const std::array<std::uint32_t, 3>& dimensions)
{
    if (axis >= dimensions.size())
        return;
    first[axis] = std::clamp((std::min)(a, b), 0, int(dimensions[axis]) - 1);
    last[axis] = std::clamp((std::max)(a, b), 0, int(dimensions[axis]) - 1);
    enabled = true;
}

RtFluid::PicDebugRegion FluidParticleTest::RegionControls::Resolve(const std::array<std::uint32_t, 3>& dimensions) const
{
    RtFluid::PicDebugRegion region;
    for (unsigned int axis = 0; axis < 3; ++axis)
    {
        const int maximum = int(dimensions[axis]) - 1;
        region.first[axis] = enabled ? std::clamp((std::min)(first[axis], last[axis]), 0, maximum) : 0;
        region.last[axis] = enabled ? std::clamp((std::max)(first[axis], last[axis]), 0, maximum) : maximum;
    }
    region.stride = std::clamp(stride, 1, 8);
    return region;
}

void FluidParticleTest::BuildScene(Engine::SceneBuilder& builder, const RtFluid::PicSimulationSettings& settings)
{
    const auto extent = settings.Extent();
    const float width = extent[0];
    const float height = extent[1];
    const float depth = extent[2];
    const Engine::SceneMeshId cube = builder.AddCube(1.0f);
    const uint32_t floor = builder.AddSolidColorMaterial(70, 76, 86, 255);
    const uint32_t floorLight = builder.AddSolidColorMaterial(160, 165, 170, 255);
    const uint32_t backdrop = builder.AddSolidColorMaterial(24, 28, 36, 255);
    for (int z = 0; z < 5; ++z)
    {
        for (int x = 0; x < 8; ++x)
        {
            builder.AddInstance(cube, DirectX::XMMatrixScaling(width / 8, 0.1f, depth / 5) *
                DirectX::XMMatrixTranslation((x + 0.5f) * width / 8 - width / 2, -0.085f, (z + 0.5f) * depth / 5 - depth / 2),
                (x + z) % 2 == 0 ? floor : floorLight);
        }
    }
    builder.AddInstance(cube, DirectX::XMMatrixScaling(16.0f, 8.0f, 0.1f) *
        DirectX::XMMatrixTranslation(0.0f, 0.0f, -4.0f), backdrop);
    const uint32_t frame = builder.AddSolidColorMaterial(100, 112, 132, 255);
    constexpr float lineWidth = 0.012f;
    for (const float y : {0.0f, height})
    {
        for (const float x : {-width / 2, width / 2})
        {
            builder.AddInstance(cube, DirectX::XMMatrixScaling(lineWidth, lineWidth, depth) *
                DirectX::XMMatrixTranslation(x, y, 0.0f), frame);
        }
        for (const float z : {-depth / 2, depth / 2})
        {
            builder.AddInstance(cube, DirectX::XMMatrixScaling(width, lineWidth, lineWidth) *
                DirectX::XMMatrixTranslation(0.0f, y, z), frame);
        }
    }
    for (const float x : {-width / 2, width / 2})
    {
        for (const float z : {-depth / 2, depth / 2})
        {
            builder.AddInstance(cube, DirectX::XMMatrixScaling(lineWidth, height, lineWidth) *
                DirectX::XMMatrixTranslation(x, height / 2, z), frame);
        }
    }
}

Engine::WaterMeshSettings FluidParticleTest::WaterSettings(const RtFluid::PicSimulationSettings& configuration)
{
    Engine::WaterMeshSettings settings;
    settings.particleCount = configuration.particleCount;
    settings.splatRadius = configuration.InitialParticleSpacing() * 1.4f;
    settings.spacing = configuration.cellSpacing / 1.5f;
    settings.support = settings.spacing * 2.25f;
    settings.extent = configuration.Extent();
    for (unsigned int axis = 0; axis < 3; ++axis)
        settings.nodes[axis] = (configuration.cells[axis] * 3 + 1) / 2 + 3;
    settings.offset = {settings.extent[0] / 2, 0, settings.extent[2] / 2};
    // Normalize the kernel sum to the reference water column's particle density.
    const float volume = configuration.InitialWaterVolume();
    const RtFluid::PicSimulationSettings reference;
    const float supportRatio = WATER_RECONSTRUCTION_SUPPORT / settings.support;
    settings.densityScale = (float(reference.particleCount) / settings.particleCount) *
                            (volume / reference.InitialWaterVolume()) *
                            supportRatio * supportRatio * supportRatio;
    return settings;
}

std::string FluidParticleTest::CheckMemoryBudget(ID3D12Device* device, IDXGIFactory4* factory,
                                                  const RtFluid::PicSimulationSettings& settings)
{
    if (const char* error = settings.ValidationError())
        return error;
    const auto water = WaterSettings(settings);

    // Include the worst-case debug displays and PT buffers even when SSFR is selected.
    const UINT64 particles = settings.particleCount;
    const UINT64 cells = settings.CellCount();
    const UINT64 faces = settings.FaceStride();
    const UINT64 nodes = water.NodeCount();
    UINT64 bytes = 36 * particles + 28 * cells + 48 * faces + settings.BoundaryBytes() + settings.FlipHistoryBytes() + settings.ApicAffineBytes();
    bytes += sizeof(RtPbrSurvey::ParticleGpuData) * (3 * particles + 7 * cells + nodes);
    bytes += 4 * (nodes + WATER_DENSITY_HEADER_UINTS) + water.CounterBytes();
    // Committed buffer alignment and miscellaneous small buffers.
    bytes += 64ull * D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;

    Microsoft::WRL::ComPtr<ID3D12Device5> rayDevice;
    if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&rayDevice))))
    {
        D3D12_FEATURE_DATA_D3D12_OPTIONS5 options{};
        if (SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &options, sizeof(options))) &&
            options.RaytracingTier != D3D12_RAYTRACING_TIER_NOT_SUPPORTED)
        {
            const UINT64 geometryBytes = Engine::WaterMeshPass::GeometryMemoryBytes(rayDevice.Get(), water);
            if (!geometryBytes)
                return "Unable to estimate water acceleration structure memory.";
            bytes += geometryBytes;
        }
    }

    Microsoft::WRL::ComPtr<IDXGIAdapter3> adapter;
    DXGI_QUERY_VIDEO_MEMORY_INFO memory{};
    if (FAILED(factory->EnumAdapterByLuid(device->GetAdapterLuid(), IID_PPV_ARGS(&adapter))) ||
        FAILED(adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &memory)))
        return "Unable to query the GPU memory budget. Apply cancelled.";
    const UINT64 available = memory.Budget > memory.CurrentUsage ? memory.Budget - memory.CurrentUsage : 0;
    // Reserve headroom for other renderer allocations and budget fluctuations.
    if (bytes > available - available / 5)
        return "Insufficient GPU memory budget (estimated " + std::to_string((bytes + 1048575) / 1048576) +
               " MiB, available " + std::to_string(available / 1048576) + " MiB). Reduce grid resolution or particles.";
    return {};
}

void FluidParticleTest::SetConfiguration(const RtFluid::PicSimulationSettings& settings)
{
    if (!settings.IsValid() || settings == m_settings)
        return;
    m_settings = m_draftSettings = settings;
    for (unsigned int axis = 0; axis < 3; ++axis)
    {
        m_picRegion.first[axis] = 0;
        m_picRegion.last[axis] = int(settings.cells[axis]) - 1;
    }
    m_liquidStyle.size = settings.cellSpacing;
    const auto densityDimensions = WaterSettings().nodes;
    for (unsigned int axis = 0; axis < 3; ++axis)
    {
        m_densityRegion.first[axis] = 0;
        m_densityRegion.last[axis] = int(densityDimensions[axis]) - 1;
    }
}

std::optional<RtFluid::PicSimulationSettings> FluidParticleTest::DrawConfiguration(bool allowApply, const std::string& status)
{
    if (!ImGui::TreeNode("Simulation settings"))
        return std::nullopt;
    auto& settings = m_draftSettings;
    const RtFluid::PicTransfer transfers[] = {RtFluid::PicTransfer::Pic, RtFluid::PicTransfer::Flip, RtFluid::PicTransfer::Apic};
    if (ImGui::BeginCombo("Velocity transfer", RtFluid::PicTransferName(settings.transfer)))
    {
        for (const auto transfer : transfers)
        {
            const bool selected = settings.transfer == transfer;
            if (ImGui::Selectable(RtFluid::PicTransferName(transfer), selected))
                settings.transfer = transfer;
            if (selected)
                ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    if (settings.transfer == RtFluid::PicTransfer::Flip)
    {
        ImGui::SliderFloat("FLIP ratio", &settings.flipRatio, 0.0f, 1.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
        ImGui::TextUnformatted("0 = PIC, 1 = pure FLIP");
    }
    int count = static_cast<int>(settings.particleCount);
    int cells[] = {int(settings.cells[0]), int(settings.cells[1]), int(settings.cells[2])};
    ImGui::DragInt("Particles", &count, 64, 1, 262144, "%d", ImGuiSliderFlags_AlwaysClamp);
    ImGui::DragInt3("Grid XYZ", cells, 1, 4, 64, "%d", ImGuiSliderFlags_AlwaysClamp);
    ImGui::DragFloat("Cell spacing (m)", &settings.cellSpacing, 0.001f, 0.005f, 0.25f, "%.3f", ImGuiSliderFlags_AlwaysClamp);
    ImGui::DragFloat3("Gravity (m/s^2)", settings.gravity.data(), 0.1f, -100, 100, "%.2f", ImGuiSliderFlags_AlwaysClamp);
    ImGui::DragFloat("Time step (s)", &settings.timeStep, 0.0001f, 0.001f, 1.0f / 30.0f, "%.6f", ImGuiSliderFlags_AlwaysClamp);
    settings.particleCount = static_cast<unsigned int>(count);
    for (unsigned int axis = 0; axis < 3; ++axis)
        settings.cells[axis] = static_cast<unsigned int>(cells[axis]);
    int obstacle = static_cast<int>(settings.obstacle.type);
    if (ImGui::Combo("Fixed demo obstacle", &obstacle, "None\0Sphere\0Box\0"))
        settings.obstacle = DemoObstacle(settings, static_cast<RtFluid::PicObstacleType>(obstacle));
    if (ImGui::Button("Restore defaults"))
        settings = {};
    const auto extent = settings.Extent();
    ImGui::Text("Domain: %.3f x %.3f x %.3f m", extent[0], extent[1], extent[2]);
    const char* validationError = settings.ValidationError();
    if (validationError)
        ImGui::TextWrapped("%s", validationError);
    else
    {
        ImGui::Text("Cells: %u", settings.CellCount());
        const auto water = settings.InitialWaterExtent();
        ImGui::Text("Initial water: %.3f x %.3f x %.3f m", water[0], water[1], water[2]);
        ImGui::Text("Initial spacing: %.4f m", settings.InitialParticleSpacing());
        const auto reconstruction = WaterSettings(settings);
        ImGui::Text("SSFR particle radius: %.4f m", reconstruction.splatRadius);
        ImGui::Text("PT density grid: %u x %u x %u (%u BLAS)", reconstruction.nodes[0],
                    reconstruction.nodes[1], reconstruction.nodes[2], reconstruction.ChunkCount());
        ImGui::Text("PT triangle budget: %u (fallback stride %u)",
                    reconstruction.VertexCount() / 3, reconstruction.FallbackStride());
        ImGui::Text("Particles per liquid cell (avg): %.2f", settings.InitialParticlesPerCell());
        ImGui::Text("Internal substeps: %u (%.6f s)", settings.SubstepCount(), settings.SubstepSeconds());
        ImGui::Text("Pressure sweeps per substep: %u", RtFluid::PicSimulationSettings::PressureSweeps);
        if (settings.SubstepCount() == RtFluid::PicSimulationSettings::MaxSubsteps)
            ImGui::TextWrapped("Warning: internal substep limit reached. Consider reducing time step.");
        if (settings.InitialParticlesPerCell() < 1.0f)
            ImGui::TextWrapped("Warning: sparse initial particles may leave empty liquid cells.");
        const float gravity = std::sqrt(settings.gravity[0] * settings.gravity[0] +
                                        settings.gravity[1] * settings.gravity[1] +
                                        settings.gravity[2] * settings.gravity[2]);
        if (gravity * settings.timeStep * settings.timeStep > settings.cellSpacing)
            ImGui::TextWrapped("Warning: gravity alone can move a particle more than one cell per step. Reduce the time step.");
    }
    ImGui::BeginDisabled(!allowApply || validationError != nullptr);
    const bool apply = ImGui::Button("Apply");
    ImGui::EndDisabled();
    if (!status.empty())
        ImGui::TextWrapped("%s", status.c_str());
    ImGui::TextWrapped("Apply resets the simulation and pauses playback.");
    if (!allowApply)
        ImGui::TextWrapped("Apply is unavailable while capture output is pending.");
    ImGui::TreePop();
    return apply ? std::optional<RtFluid::PicSimulationSettings>(settings) : std::nullopt;
}

void FluidParticleTest::DrawControls(const std::function<std::optional<std::uint64_t>()>& startCapture)
{
    if (m_settings.transfer == RtFluid::PicTransfer::Flip)
        ImGui::Text("GPU FLIP (%.2f): %u particles, %.0f steps/s", m_settings.flipRatio,
                    m_settings.particleCount, 1.0 / m_settings.timeStep);
    else
        ImGui::Text("GPU %s: %u particles, %.0f steps/s", RtFluid::PicTransferName(m_settings.transfer),
                    m_settings.particleCount, 1.0 / m_settings.timeStep);

    const float playPauseWidth = ImGui::CalcTextSize("Wait for start").x + 2.0f * ImGui::GetStyle().FramePadding.x;
    const char* playbackLabel = m_waitingToStart ? "Wait for start###SimulationPlayback" :
                                m_paused ? "Start###SimulationPlayback" : "Playing###SimulationPlayback";
    ImGui::BeginDisabled(m_waitingToStart);
    if (ImGui::Button(playbackLabel, ImVec2(playPauseWidth, 0.0f)))
    {
        TogglePlayback(startCapture);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();

    ImGui::BeginDisabled(!m_paused || m_waitingToStart);
    if (ImGui::Button("Step"))
    {
        RequestStep();
    }
    ImGui::EndDisabled();

    ImGui::SameLine();
    if (ImGui::Button("Reset"))
    {
        RequestReset();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(m_waitingToStart);
    ImGui::Checkbox("AutoCapture", &m_autoCapture);
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Start Capture Session (F8) before simulation playback.");
    }
    ImGui::SameLine();
    ImGui::Checkbox("Wait", &m_waitEnabled);
    ImGui::EndDisabled();

    int playbackDivisor = m_playbackDivisor;
    if (ImGui::SliderInt("Playback speed", &playbackDivisor, 1, 16,
                         "1/%d", ImGuiSliderFlags_AlwaysClamp))
    {
        SetPlaybackDivisor(playbackDivisor);
    }
    if (m_waitEnabled)
    {
        ImGui::BeginDisabled(m_waitingToStart);
        ImGui::SliderInt("Wait Frame", &m_waitFrames, 0, 600, "%d", ImGuiSliderFlags_AlwaysClamp);
        ImGui::EndDisabled();
    }

    ImGui::Text("Steps: %llu  |  Time: %.6f s", static_cast<unsigned long long>(m_completedSteps),
                static_cast<double>(m_completedSteps) * m_settings.timeStep);

    const char* waterModes[] = {"Off", "SSFR (Deferred)", "Marching Cubes (Path Tracing)"};
    ImGui::Combo("Water surface", &m_waterMode, waterModes, IM_ARRAYSIZE(waterModes));

    ImGui::SeparatorText("Debug visualization");
    ImGui::Checkbox("Depth test (opaque scene)", &m_debugDepthTest);
    if (!m_overlaySupported)
        ImGui::TextUnformatted("Debug overlays require native full-viewport rendering.");
    const char* names[] = {"Particles", "Grid velocity", "Pressure", "Divergence", "Liquid cells", "Particle velocity",
                           "Solid cells", "Solid distance (SDF)", "Boundary speed"};
    for (unsigned int index = 0; index < m_debugEnabled.size(); ++index)
        ImGui::Checkbox(names[index], &m_debugEnabled[index]);
    ImGui::Checkbox("PIC grid", &m_picGridVisible);
    ImGui::Checkbox("Density nodes", &m_densityDebug.showNodes);
    ImGui::Checkbox("Density grid", &m_densityGridVisible);

    if (ImGui::CollapsingHeader("PIC display region", ImGuiTreeNodeFlags_DefaultOpen))
    {
        ImGui::PushID("picRegion");
        m_picRegion.Draw(m_settings.cells);
        ImGui::PopID();
    }

    if (m_debugEnabled[0] && ImGui::TreeNode("Particle settings"))
    {
        ImGui::ColorEdit4("Particle RGBA", m_particleStyle.positive.data());
        ImGui::SliderFloat("Diameter (m)", &m_particleStyle.size, 0.003f, 0.1f, "%.3f");
        ImGui::TreePop();
    }
    if (m_debugEnabled[1] && ImGui::TreeNode("Grid velocity settings"))
    {
        bool fixedColor = (m_gridVelocityStyle.flags & 4) != 0;
        if (ImGui::Checkbox("Fixed color", &fixedColor))
            m_gridVelocityStyle.flags = fixedColor ? 4u : 0u;
        if (fixedColor)
            ImGui::ColorEdit4("Arrow RGBA", m_gridVelocityStyle.positive.data());
        else
        {
            ImGui::TextUnformatted("Blue -> amber: 0 - 1.5 m/s");
            ImGui::SliderFloat("Opacity", &m_gridVelocityStyle.positive[3], 0.0f, 1.0f);
        }
        m_gridArrow.Draw();
        ImGui::TreePop();
    }
    if (m_debugEnabled[5] && ImGui::TreeNode("Particle velocity settings"))
    {
        ImGui::ColorEdit4("Arrow RGBA", m_particleArrowColor.data());
        m_particleArrow.Draw();
        ImGui::TreePop();
    }
    for (unsigned int field : {2u, 3u})
    {
        const bool pressure = field == 2;
        if (!m_debugEnabled[field] || !ImGui::TreeNode(pressure ? "Pressure settings" : "Divergence settings"))
            continue;
        auto& style = pressure ? m_pressureStyle : m_divergenceStyle;
        const float step = pressure ? 10.0f : 0.001f;
        const float limit = pressure ? 100000.0f : 100.0f;
        ImGui::TextUnformatted(pressure ? "Pressure (Pa)" : "Divergence (1/s)");
        ImGui::DragFloat("Range min", &style.minimum, step, -limit, -0.000001f, "%.6g", ImGuiSliderFlags_AlwaysClamp);
        ImGui::DragFloat("Range max", &style.maximum, step, 0.000001f, limit, "%.6g", ImGuiSliderFlags_AlwaysClamp);
        bool filtered = (style.flags & 1) != 0;
        if (ImGui::Checkbox("Hide outside range", &filtered))
            style.flags = (style.flags & ~1u) | (filtered ? 1u : 0u);
        if (!pressure)
        {
            bool before = (style.flags & 2) != 0;
            if (ImGui::Checkbox("Before pressure projection", &before))
                style.flags = (style.flags & ~2u) | (before ? 2u : 0u);
        }
        ImGui::ColorEdit4("Negative RGBA", style.negative.data());
        ImGui::ColorEdit4("Zero RGBA", style.neutral.data());
        ImGui::ColorEdit4("Positive RGBA", style.positive.data());
        ImGui::SliderFloat("Marker diameter (m)", &style.size, 0.005f, 0.08f, "%.3f");
        ImGui::TreePop();
    }
    if (m_debugEnabled[4] && ImGui::TreeNode("Liquid cell settings"))
    {
        ImGui::ColorEdit4("Liquid RGBA", m_liquidStyle.positive.data());
        ImGui::SliderFloat("Cell size (m)", &m_liquidStyle.size, 0.005f, m_settings.cellSpacing, "%.3f");
        ImGui::TreePop();
    }
    if (m_debugEnabled[6] && ImGui::TreeNode("Solid cell settings"))
    {
        ImGui::ColorEdit4("Solid RGBA", m_solidStyle.positive.data());
        ImGui::SliderFloat("Cell size (m)", &m_solidStyle.size, 0.005f, m_settings.cellSpacing, "%.3f");
        ImGui::TreePop();
    }
    if (m_debugEnabled[7] && ImGui::TreeNode("Solid distance settings"))
    {
        float band = m_sdfStyle.maximum;
        if (ImGui::SliderFloat("Distance band (m)", &band, 0.005f, 0.25f, "%.3f"))
        {
            m_sdfStyle.minimum = -band;
            m_sdfStyle.maximum = band;
        }
        ImGui::TextUnformatted("Blue: inside. Red: outside.");
        ImGui::TreePop();
    }
    if (m_debugEnabled[8])
        ImGui::TextUnformatted("Boundary speed: green = stationary, red = 1 m/s or more.");
    if (m_picGridVisible && ImGui::TreeNode("PIC grid settings"))
    {
        ImGui::Text("MAC grid: %u x %u x %u cells; spacing %.3f m", m_settings.cells[0],
                    m_settings.cells[1], m_settings.cells[2], m_settings.cellSpacing);
        ImGui::ColorEdit4("Grid RGBA", m_picGridColor);
        ImGui::SliderFloat("Line width (pixels)", &m_picGridWidth, 0.5f, 5.0f);
        ImGui::TreePop();
    }
    if ((m_densityDebug.showNodes || m_densityGridVisible) && ImGui::CollapsingHeader("Water density settings", ImGuiTreeNodeFlags_DefaultOpen))
    {
        const auto water = WaterSettings();
        ImGui::Text("Reconstruction: %u x %u x %u nodes, spacing %.4f m",
                    water.nodes[0], water.nodes[1], water.nodes[2], water.spacing);
        ImGui::Text("Smoothed kernel density; iso %.2f", WATER_RECONSTRUCTION_ISO);
        ImGui::PushID("densityRegion");
        m_densityRegion.Draw(water.nodes);
        ImGui::PopID();
        ImGui::BeginDisabled(!m_densityDebug.showNodes);
        if (ImGui::DragFloat("Density min", &m_densityDebug.minimum, 0.01f, 0.0f, 100.0f, "%.3f", ImGuiSliderFlags_AlwaysClamp))
            m_densityDebug.maximum = (std::max)(m_densityDebug.minimum, m_densityDebug.maximum);
        if (ImGui::DragFloat("Density max", &m_densityDebug.maximum, 0.01f, 0.0f, 100.0f, "%.3f", ImGuiSliderFlags_AlwaysClamp))
            m_densityDebug.minimum = (std::min)(m_densityDebug.minimum, m_densityDebug.maximum);
        ImGui::Checkbox("Hide outside density range", &m_densityDebug.filter);
        ImGui::ColorEdit4("Low density RGBA", m_densityDebug.lowColor.data());
        ImGui::ColorEdit4("High density RGBA", m_densityDebug.highColor.data());
        ImGui::SliderFloat("Node diameter (m)", &m_densityDebug.diameter, 0.001f, (std::max)(0.001f, water.spacing), "%.3f");
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!m_densityGridVisible);
        ImGui::ColorEdit4("Density grid RGBA", m_densityGridColor);
        ImGui::SliderFloat("Grid width (pixels)", &m_densityGridWidth, 0.5f, 5.0f);
        ImGui::EndDisabled();
    }
}

void FluidParticleTest::ArrowControls::Draw()
{
    ImGui::SliderFloat("Arrow width (pixels)", &width, 1.0f, 8.0f);
    ImGui::SliderFloat("Arrow length scale (s)", &lengthScale, 0.005f, 0.2f, "%.3f");
    ImGui::SliderFloat("Arrow max length (m)", &maxLength, 0.01f, 0.25f, "%.3f");
}

RtFluid::PicObstacle FluidParticleTest::DemoObstacle(const RtFluid::PicSimulationSettings& settings,
                                                     RtFluid::PicObstacleType type)
{
    const auto domain = settings.Extent();
    const float size = 0.12f * (std::min)({domain[0], domain[1], domain[2]});
    return {type, {0.40f * domain[0], 0.19f * domain[1], 0.53f * domain[2]}, {size, size, size}};
}

void FluidParticleTest::SetDisplay(int display)
{
    // Compatibility with existing -FluidField automation.
    SetDebugMask(0);
    m_waterMode = display == 5 ? 1 : display == 6 ? 2 : 0;
    if (display >= 0 && display <= 4)
        m_debugEnabled[display] = true;
    else if (display == 7)
        m_debugEnabled[5] = true;
    else if (display == 8)
        m_densityDebug.showNodes = true;
    else if (display >= 9 && display <= 11)
        m_debugEnabled[display - 3] = true;
}

void FluidParticleTest::SetDebugMask(unsigned int mask)
{
    for (unsigned int index = 0; index < m_debugEnabled.size(); ++index)
        m_debugEnabled[index] = (mask & (1u << (index < 6 ? index : index + 3))) != 0;
    m_picGridVisible = (mask & 64u) != 0;
    m_densityDebug.showNodes = (mask & 128u) != 0;
    m_densityGridVisible = (mask & 256u) != 0;
}

unsigned int FluidParticleTest::DebugMask() const
{
    unsigned int mask = (m_picGridVisible ? 64u : 0u) |
        (m_densityDebug.showNodes ? 128u : 0u) | (m_densityGridVisible ? 256u : 0u);
    for (unsigned int index = 0; index < m_debugEnabled.size(); ++index)
        if (m_debugEnabled[index])
            mask |= 1u << (index < 6 ? index : index + 3);
    return mask;
}

void FluidParticleTest::SetSliceRange(unsigned int axis, int first, int last)
{
    m_densityRegion.SetRange(axis, first, last, WaterSettings().nodes);
    m_picRegion.SetRange(axis, first, last, m_settings.cells);
}

void FluidParticleTest::SetDisplayStride(int stride)
{
    m_picRegion.stride = m_densityRegion.stride = std::clamp(stride, 1, 8);
}

void FluidParticleTest::ConfigurePicGrid(Engine::ProceduralGridDesc& grid) const
{
    const auto region = m_picRegion.Resolve(m_settings.cells);
    grid.enabled = m_active && m_picGridVisible;
    grid.explicitBounds = true;
    grid.spacing = m_settings.cellSpacing;
    grid.lineStride = region.stride;
    const auto& cells = m_settings.cells;
    grid.maxLineCount = (cells[1] + 1) * (cells[2] + 1) +
                        (cells[0] + 1) * (cells[2] + 1) +
                        (cells[0] + 1) * (cells[1] + 1);
    const auto extent = m_settings.Extent();
    const float origin[] = {-extent[0] / 2, 0, -extent[2] / 2};
    grid.lineWidthPixels = m_picGridWidth;
    std::copy_n(m_picGridColor, 4, grid.color);
    for (unsigned int axis = 0; axis < 3; ++axis)
    {
        grid.origin[axis] = origin[axis] + float(region.first[axis]) * grid.spacing;
        grid.cells[axis] = region.last[axis] - region.first[axis] + 1;
    }
}

void FluidParticleTest::SetPlaybackDivisor(int divisor)
{
    m_playbackDivisor = std::clamp(divisor, 1, 16);
    m_playbackFrame = 0;
    m_elapsedSeconds = 0.0f;
}

bool FluidParticleTest::CheckPlaybackSpeed(std::uint64_t frame) const
{
    // Scripted capture advances one fixed step on every selected frame.
    const std::uint64_t expected = frame <= 1 ? 0 : (frame - 2) / m_playbackDivisor + 1;
    return m_active && !m_paused && m_completedSteps == expected;
}

void FluidParticleTest::TogglePlayback(const std::function<std::optional<std::uint64_t>()>& startCapture)
{
    if (!m_paused)
    {
        SetPaused(true);
    }
    else if (m_autoCapture)
    {
        if (const auto startFrame = startCapture())
        {
            m_captureStartFrame = *startFrame;
            m_waitingToStart = true;
        }
    }
    else if (m_waitEnabled && m_waitFrames > 0)
    {
        m_waitFramesRemaining = m_waitFrames;
        m_waitingToStart = true;
    }
    else
    {
        SetPaused(false);
    }
}

bool FluidParticleTest::CheckCaptureWait(bool activated, std::uint64_t acceptedFrames)
{
    if (activated)
    {
        if (!m_paused || m_completedSteps != 0 || acceptedFrames != 0)
        {
            return false;
        }
        m_autoCapture = true;
        TogglePlayback([acceptedFrames]() -> std::optional<std::uint64_t> { return acceptedFrames; });
    }
    if (acceptedFrames < static_cast<std::uint64_t>(m_waitFrames))
    {
        return m_paused && m_waitingToStart && m_completedSteps == 0;
    }
    return !m_paused && !m_waitingToStart &&
           (acceptedFrames < static_cast<std::uint64_t>(m_waitFrames + 5) || m_completedSteps > 0);
}

void FluidParticleTest::UpdatePlaybackWait(bool recording, bool preparing, std::uint64_t acceptedFrames)
{
    if (!m_waitingToStart)
    {
        return;
    }
    if (!m_autoCapture)
    {
        if (--m_waitFramesRemaining <= 0)
        {
            m_waitingToStart = false;
            SetPaused(false);
        }
        return;
    }
    if (recording && acceptedFrames >= m_captureStartFrame &&
        acceptedFrames - m_captureStartFrame >= static_cast<std::uint64_t>(m_waitEnabled ? m_waitFrames : 0))
    {
        m_waitingToStart = false;
        SetPaused(false);
    }
    else if (!recording && !preparing)
    {
        m_waitingToStart = false;
    }
}

void FluidParticleTest::SetPaused(bool paused)
{
    m_paused = paused;
    m_playbackFrame = 0;
    m_elapsedSeconds = 0.0f;
    m_stepRequested = false;
}

void FluidParticleTest::RequestStep()
{
    if (m_paused)
    {
        m_stepRequested = true;
    }
}

void FluidParticleTest::RequestReset()
{
    m_resetRequested = true;
    m_stepRequested = false;
}

bool FluidParticleTest::CheckControls(std::uint64_t frame, bool checkWaterModes)
{
    if (!m_active)
    {
        return false;
    }

    // Leave several ordinary render frames between operations to catch drift.
    const std::uint64_t expected = frame <= 5 || frame > 20 ? 0 : frame <= 12 ? 1 : 2;
    if (m_completedSteps != expected)
    {
        return false;
    }
    if (checkWaterModes)
    {
        const int expectedMode = frame > 8 && frame <= 16 ? 1 : 2;
        if (frame == 0)
            m_checkedDebugMask = DebugMask();
        if (m_waterMode != expectedMode || DebugMask() != m_checkedDebugMask)
            return false;
        if (frame == 8)
            SetWaterMode(1);
        else if (frame == 16)
            SetWaterMode(2);
    }
    switch (frame)
    {
    case 0: SetPaused(true); break;
    case 5:
    case 12: RequestStep(); break;
    case 20: RequestReset(); break;
    default: break;
    }
    return m_paused;
}

void FluidParticleTest::InitializePlayback(RtPbrSurveyEngine& renderer, bool paused)
{
    m_waitingToStart = false;
    m_paused = paused;
    m_playbackFrame = 0;
    m_stepRequested = false;
    m_resetRequested = true;
    m_completedSteps = 0;
    m_elapsedSeconds = 0.0f;
    renderer.SetFluidGpuProducers(
        [this](ID3D12GraphicsCommandList& commands) { return RecordSimulation(commands); },
        [this](UINT field, ID3D12GraphicsCommandList& commands, ID3D12Resource& particles,
               ID3D12Resource& args, UINT capacity)
        { RecordDebugOutput(field, commands, particles, args, capacity); });
    renderer.SetParticleGpuProducer([this](ID3D12GraphicsCommandList& commands, ID3D12Resource& particles,
                                           ID3D12Resource& args, UINT capacity)
    {
        m_simulation.RecordRenderOutput(commands, particles, args, capacity);
    });

    RtPbrSurvey::ParticleSystemSettings particles;
    particles.enabled = true;
    particles.capacity = m_settings.particleCount;
    renderer.SetParticleSystem(particles);
}

void FluidParticleTest::ReplaceSimulation(RtPbrSurveyEngine& renderer, RtFluid::PicSimulation&& simulation)
{
    // The host has drained the GPU and rebuilt the scene before replacing resources.
    SetConfiguration(simulation.Settings());
    m_simulation = std::move(simulation);
    InitializePlayback(renderer, true);
}

bool FluidParticleTest::CheckConfigurationApply(std::uint64_t frame, const RtFluid::PicSimulationSettings& custom)
{
    if (frame < 6)
        return true;
    const auto expected = frame < 20 ? custom : RtFluid::PicSimulationSettings{};
    const std::uint64_t steps = frame > 10 && frame < 20 ? 1 : 0;
    if (!m_paused || m_waitingToStart || m_settings != expected ||
        m_simulation.Settings() != expected || m_completedSteps != steps)
        return false;
    if (frame == 10)
        RequestStep();
    return true;
}

bool FluidParticleTest::Update(RtPbrSurveyEngine& renderer, ID3D12Device* device, bool active, bool advance,
                               float frameSeconds, bool scriptedCapture)
{
    const bool activated = active && !m_active;
    if (activated)
    {
        if (!m_simulation.ParticleBuffer() || m_simulation.Settings() != m_settings)
        {
            RtFluid::PicSimulation simulation;
            ThrowIfFailed(simulation.Initialize(device, m_settings));
            m_simulation = std::move(simulation);
        }

        InitializePlayback(renderer, !scriptedCapture);
    }
    else if (!active && m_active)
    {
        renderer.SetFluidGpuProducers({}, {});
        renderer.SetParticleGpuProducer({});
        renderer.SetParticleSystem({});
    }
    m_active = active;
    renderer.SetWaterSurfaceEnabled(active && m_waterMode == 1);
    renderer.SetWaterPathTracingEnabled(active && WaterMode() == 2, false);
    m_overlaySupported = renderer.SupportsFluidDebugPresentation();
    const auto water = WaterSettings();
    if (active)
        renderer.SetWaterMeshSettings(water);
    m_densityDebug.enabled = active && (m_densityDebug.showNodes || m_densityGridVisible);
    const auto densityRegion = m_densityRegion.Resolve(water.nodes);
    m_densityDebug.first = densityRegion.first;
    m_densityDebug.last = densityRegion.last;
    m_densityDebug.stride = densityRegion.stride;
    Engine::ProceduralGridDesc densityGrid;
    densityGrid.enabled = m_densityDebug.enabled && m_densityGridVisible;
    densityGrid.explicitBounds = true;
    densityGrid.spacing = water.spacing;
    for (unsigned int axis = 0; axis < 3; ++axis)
    {
        densityGrid.origin[axis] = -water.offset[axis] + (float(densityRegion.first[axis]) - 1.0f) * densityGrid.spacing;
        densityGrid.cells[axis] = densityRegion.last[axis] - densityRegion.first[axis];
    }
    densityGrid.lineStride = densityRegion.stride;
    densityGrid.lineWidthPixels = m_densityGridWidth;
    std::copy_n(m_densityGridColor, 4, densityGrid.color);
    renderer.SetWaterDensityDebug(m_densityDebug, densityGrid);
    const auto region = m_picRegion.Resolve(m_settings.cells);
    const std::array<RtFluid::PicFieldStyle, 9> styles = {
        m_particleStyle, m_gridVelocityStyle, m_pressureStyle, m_divergenceStyle, m_liquidStyle, {},
        m_solidStyle, m_sdfStyle, m_boundarySpeedStyle};
    if (region != m_renderRegion || styles != m_renderStyles || m_particleArrowColor != m_renderParticleArrowColor)
    {
        m_renderRegion = region;
        m_renderStyles = styles;
        m_renderParticleArrowColor = m_particleArrowColor;
        ++m_debugDataVersion;
    }
    std::array<RtPbrSurveyEngine::FluidDebugGlyph, RtPbrSurveyEngine::FluidDebugGlyphCount> glyphs;
    for (UINT field = 0; field < glyphs.size(); ++field)
    {
        auto& glyph = glyphs[field];
        glyph.enabled = active && m_debugEnabled[field];
        glyph.capacity = field == 0 || field == 5 ? m_settings.particleCount : m_settings.CellCount();
        glyph.dataVersion = m_debugDataVersion;
        glyph.draw.cells = field == 4 || field == 6;
        glyph.draw.arrows = field == 1 || field == 5;
        const auto& arrow = field == 5 ? m_particleArrow : m_gridArrow;
        glyph.draw.arrowWidth = arrow.width;
        glyph.draw.arrowLengthScale = arrow.lengthScale;
        glyph.draw.arrowMaxLength = arrow.maxLength;
    }
    renderer.SetFluidDebugGlyphs(glyphs, m_debugDepthTest);

    if (active && advance && !m_paused)
    {
        if (m_playbackFrame == 0)
        {
            const float elapsed = scriptedCapture ? m_settings.timeStep : frameSeconds;
            m_elapsedSeconds = (std::min)(m_elapsedSeconds + elapsed, 0.1f);
        }
        m_playbackFrame = (m_playbackFrame + 1) % m_playbackDivisor;
    }

    return activated;
}

bool FluidParticleTest::RecordSimulation(ID3D12GraphicsCommandList& commands)
{
    const bool reset = m_resetRequested;
    const auto previousSteps = m_completedSteps;
    if (m_resetRequested)
    {
        m_simulation.RecordReset(commands);
        m_playbackFrame = 0;
        m_elapsedSeconds = 0.0f;
        m_completedSteps = 0;
        m_resetRequested = false;
    }
    if (m_paused)
    {
        if (m_stepRequested)
        {
            m_simulation.RecordStep(commands, true);
            ++m_completedSteps;
            m_stepRequested = false;
        }
    }
    else
    {
        while (m_elapsedSeconds >= m_settings.timeStep)
        {
            m_simulation.RecordStep(commands, true);
            m_elapsedSeconds -= m_settings.timeStep;
            ++m_completedSteps;
        }
    }
    return reset || previousSteps != m_completedSteps;
}

void FluidParticleTest::RecordDebugOutput(UINT field, ID3D12GraphicsCommandList& commands, ID3D12Resource& particles,
                                         ID3D12Resource& args, UINT capacity)
{
    static constexpr RtFluid::PicDisplay displays[] = {RtFluid::PicDisplay::ParticleMarkers, RtFluid::PicDisplay::Velocity,
        RtFluid::PicDisplay::Pressure, RtFluid::PicDisplay::Divergence, RtFluid::PicDisplay::Liquid, RtFluid::PicDisplay::ParticleVelocity,
        RtFluid::PicDisplay::SolidCells, RtFluid::PicDisplay::SolidDistance, RtFluid::PicDisplay::BoundarySpeed};
    m_simulation.RecordRenderOutput(commands, particles, args, capacity, displays[field],
                                    m_renderRegion, m_renderParticleArrowColor, m_renderStyles[field]);
}

} // namespace App
#endif
