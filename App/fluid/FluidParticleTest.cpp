#include "stdafx.h"
#include "App/fluid/FluidParticleTest.h"

#ifdef RTPBRSURVEY_WITH_RTFLUID
#include "Engine/RtPbrSurveyEngine.h"
#include "Scene/SceneBuilder.h"
#include "Shared/Error.h"
#include "imgui.h"

#include <algorithm>

namespace App
{

void FluidParticleTest::BuildScene(Engine::SceneBuilder& builder)
{
    const Engine::SceneMeshId cube = builder.AddCube(1.0f);
    const uint32_t floor = builder.AddSolidColorMaterial(70, 76, 86, 255);
    const uint32_t floorLight = builder.AddSolidColorMaterial(160, 165, 170, 255);
    const uint32_t backdrop = builder.AddSolidColorMaterial(24, 28, 36, 255);
    for (int z = 0; z < 5; ++z)
    {
        for (int x = 0; x < 8; ++x)
        {
            builder.AddInstance(cube, DirectX::XMMatrixScaling(0.2f, 0.1f, 0.2f) *
                DirectX::XMMatrixTranslation(-0.7f + x * 0.2f, -0.085f, -0.4f + z * 0.2f),
                (x + z) % 2 == 0 ? floor : floorLight);
        }
    }
    builder.AddInstance(cube, DirectX::XMMatrixScaling(16.0f, 8.0f, 0.1f) *
        DirectX::XMMatrixTranslation(0.0f, 0.0f, -4.0f), backdrop);
    const uint32_t frame = builder.AddSolidColorMaterial(100, 112, 132, 255);
    constexpr float lineWidth = 0.012f;
    for (const float y : {0.0f, 1.2f})
    {
        for (const float x : {-0.8f, 0.8f})
        {
            builder.AddInstance(cube, DirectX::XMMatrixScaling(lineWidth, lineWidth, 1.0f) *
                DirectX::XMMatrixTranslation(x, y, 0.0f), frame);
        }
        for (const float z : {-0.5f, 0.5f})
        {
            builder.AddInstance(cube, DirectX::XMMatrixScaling(1.6f, lineWidth, lineWidth) *
                DirectX::XMMatrixTranslation(0.0f, y, z), frame);
        }
    }
    for (const float x : {-0.8f, 0.8f})
    {
        for (const float z : {-0.5f, 0.5f})
        {
            builder.AddInstance(cube, DirectX::XMMatrixScaling(lineWidth, 1.2f, lineWidth) *
                DirectX::XMMatrixTranslation(x, 0.6f, z), frame);
        }
    }
}

void FluidParticleTest::DrawControls(bool /*rasterRendering*/)
{
    ImGui::Text("GPU PIC: %u particles, %.0f steps/s", RtFluid::PicSimulation::ParticleCount,
                1.0 / RtFluid::PicSimulation::FixedStepSeconds);

    bool paused = m_paused;
    if (ImGui::Checkbox("Pause simulation", &paused))
    {
        SetPaused(paused);
    }

    ImGui::BeginDisabled(!m_paused);
    if (ImGui::Button("Step 1/120 s"))
    {
        RequestStep();
    }
    ImGui::EndDisabled();

    ImGui::SameLine();
    if (ImGui::Button("Reset GPU particles"))
    {
        RequestReset();
    }

    ImGui::Text("Steps: %llu  |  Time: %.6f s", static_cast<unsigned long long>(m_completedSteps),
                static_cast<double>(m_completedSteps) * RtFluid::PicSimulation::FixedStepSeconds);

    const char* displays[] = {"Particles", "Grid velocity vectors", "Pressure", "Divergence", "Liquid cells", "Water surface (SSFR)", "Water surface (Path Tracing)", "Particle velocity vectors", "Water density"};
    ImGui::Combo("Fluid field", &m_display, displays, IM_ARRAYSIZE(displays));
    if (m_display == 8)
    {
        ImGui::Text("Reconstruction: %d x %d x %d nodes, spacing %.4f m",
                    WATER_RECONSTRUCTION_NX, WATER_RECONSTRUCTION_NY, WATER_RECONSTRUCTION_NZ,
                    WATER_RECONSTRUCTION_SPACING);
        ImGui::Text("Smoothed kernel density; iso %.2f", WATER_RECONSTRUCTION_ISO);
        ImGui::Checkbox("Density nodes", &m_densityDebug.showNodes);
        ImGui::Checkbox("Density grid", &m_densityGridVisible);
        ImGui::Checkbox("Slice (Z nodes)", &m_densitySliceEnabled);
        ImGui::BeginDisabled(!m_densitySliceEnabled);
        if (ImGui::SliderInt("Slice A", &m_densityFirst, 0, WATER_RECONSTRUCTION_NZ - 1))
            m_densityLast = (std::max)(m_densityFirst, m_densityLast);
        if (ImGui::SliderInt("Slice B", &m_densityLast, 0, WATER_RECONSTRUCTION_NZ - 1))
            m_densityFirst = (std::min)(m_densityFirst, m_densityLast);
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!m_densityDebug.showNodes);
        if (ImGui::DragFloat("Density min", &m_densityDebug.minimum, 0.01f, 0.0f, 100.0f, "%.3f", ImGuiSliderFlags_AlwaysClamp))
            m_densityDebug.maximum = (std::max)(m_densityDebug.minimum, m_densityDebug.maximum);
        if (ImGui::DragFloat("Density max", &m_densityDebug.maximum, 0.01f, 0.0f, 100.0f, "%.3f", ImGuiSliderFlags_AlwaysClamp))
            m_densityDebug.minimum = (std::min)(m_densityDebug.minimum, m_densityDebug.maximum);
        ImGui::Checkbox("Hide outside density range", &m_densityDebug.filter);
        ImGui::ColorEdit4("Low density RGBA", m_densityDebug.lowColor.data());
        ImGui::ColorEdit4("High density RGBA", m_densityDebug.highColor.data());
        ImGui::SliderFloat("Node diameter (m)", &m_densityDebug.diameter, 0.003f, WATER_RECONSTRUCTION_SPACING, "%.3f");
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!m_densityGridVisible);
        ImGui::ColorEdit4("Density grid RGBA", m_densityGridColor);
        ImGui::SliderFloat("Grid width (pixels)", &m_densityGridWidth, 0.5f, 5.0f);
        ImGui::EndDisabled();
    }
    else if ((m_display > 0 && m_display < 5) || m_display == 7)
    {
        ImGui::Checkbox("Slice (Z)", &m_sliceEnabled);
        ImGui::BeginDisabled(!m_sliceEnabled);
        const int maxSlice = int(RtFluid::PicGridConfig::Cells[2]) - 1;
        if (ImGui::SliderInt("Slice A", &m_firstSlice, 0, maxSlice))
            m_lastSlice = (std::max)(m_firstSlice, m_lastSlice);
        if (ImGui::SliderInt("Slice B", &m_lastSlice, 0, maxSlice))
            m_firstSlice = (std::min)(m_firstSlice, m_lastSlice);
        ImGui::EndDisabled();
        ImGui::Text("Z layers: %d / %d", m_sliceEnabled ? m_lastSlice - m_firstSlice + 1 : maxSlice + 1, maxSlice + 1);
        if (m_display == 1 || m_display == 7)
        {
            if (m_display == 1)
                ImGui::TextUnformatted("Blue -> amber: 0 - 1.5 m/s");
            else
                ImGui::ColorEdit4("Arrow RGBA", m_particleArrowColor.data());
            ImGui::SliderFloat("Arrow width (pixels)", &m_arrowWidth, 1.0f, 8.0f);
            ImGui::SliderFloat("Arrow length scale (s)", &m_arrowLengthScale, 0.005f, 0.2f, "%.3f");
            ImGui::SliderFloat("Arrow max length (m)", &m_arrowMaxLength, 0.01f, 0.25f, "%.3f");
            ImGui::Checkbox("Arrow depth test", &m_arrowDepthTest);
        }
        else if (m_display == 2 || m_display == 3)
        {
            const bool pressure = m_display == 2;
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
        }
        else
        {
            ImGui::ColorEdit4("Liquid RGBA", m_liquidStyle.positive.data());
            ImGui::SliderFloat("Cell size (m)", &m_liquidStyle.size, 0.005f,
                               RtFluid::PicGridConfig::Spacing, "%.3f");
        }
    }
}

void FluidParticleTest::SetSliceRange(int first, int last)
{
    if (m_display == 8)
    {
        m_densityFirst = std::clamp((std::min)(first, last), 0, WATER_RECONSTRUCTION_NZ - 1);
        m_densityLast = std::clamp((std::max)(first, last), 0, WATER_RECONSTRUCTION_NZ - 1);
        m_densitySliceEnabled = true;
        return;
    }
    const int maxSlice = int(RtFluid::PicGridConfig::Cells[2]) - 1;
    m_firstSlice = std::clamp((std::min)(first, last), 0, maxSlice);
    m_lastSlice = std::clamp((std::max)(first, last), 0, maxSlice);
    m_sliceEnabled = true;
}

void FluidParticleTest::SetPaused(bool paused)
{
    m_paused = paused;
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
        const int expectedDisplay = frame > 8 && frame <= 16 ? 5 : 6;
        if (m_display != expectedDisplay)
            return false;
        if (frame == 8)
            SetDisplay(5);
        else if (frame == 16)
            SetDisplay(6);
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

bool FluidParticleTest::Update(RtPbrSurveyEngine& renderer, ID3D12Device* device, bool active, bool advance,
                               float frameSeconds, bool scriptedCapture)
{
    const bool activated = active && !m_active;
    if (activated)
    {
        if (!m_simulation.ParticleBuffer())
        {
            ThrowIfFailed(m_simulation.Initialize(device));
        }

        m_paused = false;
        m_stepRequested = false;
        m_resetRequested = true;
        m_completedSteps = 0;
        m_elapsedSeconds = 0.0f;
        renderer.SetParticleGpuProducer([this, &renderer](ID3D12GraphicsCommandList& commands, ID3D12Resource& particles,
                                               ID3D12Resource& args, UINT capacity)
        {
            const bool reset = m_resetRequested;
            const auto previousSteps = m_completedSteps;
            RecordOutput(commands, particles, args, capacity);
            if (m_renderDisplay == 6)
                renderer.SetWaterPathTracingEnabled(true, reset || previousSteps != m_completedSteps);
        });

        RtPbrSurvey::ParticleSystemSettings particles;
        particles.enabled = true;
        particles.capacity = RtFluid::PicSimulation::DisplayCapacity;
        renderer.SetParticleSystem(particles);
    }
    else if (!active && m_active)
    {
        renderer.SetParticleGpuProducer({});
        renderer.SetParticleSystem({});
    }
    m_active = active;
    m_renderDisplay = m_display;
    renderer.SetWaterSurfaceEnabled(active && m_renderDisplay == 5);
    m_densityDebug.enabled = active && m_renderDisplay == 8;
    m_densityDebug.firstLayer = m_densitySliceEnabled ? m_densityFirst : 0;
    m_densityDebug.lastLayer = m_densitySliceEnabled ? m_densityLast : WATER_RECONSTRUCTION_NZ - 1;
    Engine::ProceduralGridDesc densityGrid;
    densityGrid.enabled = m_densityDebug.enabled && m_densityGridVisible;
    densityGrid.explicitBounds = true;
    densityGrid.spacing = WATER_RECONSTRUCTION_SPACING;
    densityGrid.origin[0] = -WATER_RECONSTRUCTION_OFFSET_X - densityGrid.spacing;
    densityGrid.origin[1] = -densityGrid.spacing;
    densityGrid.origin[2] = -WATER_RECONSTRUCTION_OFFSET_Z +
        (float(m_densityDebug.firstLayer) - 1.0f) * densityGrid.spacing;
    densityGrid.cells[0] = WATER_RECONSTRUCTION_NX - 1;
    densityGrid.cells[1] = WATER_RECONSTRUCTION_NY - 1;
    densityGrid.cells[2] = m_densityDebug.lastLayer - m_densityDebug.firstLayer;
    densityGrid.lineWidthPixels = m_densityGridWidth;
    std::copy_n(m_densityGridColor, 4, densityGrid.color);
    renderer.SetWaterDensityDebug(m_densityDebug, densityGrid);
    renderer.SetParticleCells(active && m_renderDisplay == 4);
    renderer.SetParticleArrows(active && (m_renderDisplay == 1 || m_renderDisplay == 7), m_arrowWidth, m_arrowDepthTest,
                               m_arrowLengthScale, m_arrowMaxLength);

    if (active && advance && !m_paused)
    {
        const float elapsed = scriptedCapture ? RtFluid::PicSimulation::FixedStepSeconds : frameSeconds;
        m_elapsedSeconds = (std::min)(m_elapsedSeconds + elapsed, 0.1f);
    }

    renderer.SetWaterPathTracingEnabled(active && m_renderDisplay == 6,
        m_resetRequested || m_stepRequested || m_elapsedSeconds >= RtFluid::PicSimulation::FixedStepSeconds);
    return activated;
}

void FluidParticleTest::RecordOutput(ID3D12GraphicsCommandList& commands, ID3D12Resource& particles,
                                     ID3D12Resource& args, UINT capacity)
{
    if (m_resetRequested)
    {
        m_simulation.RecordReset(commands);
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
        while (m_elapsedSeconds >= RtFluid::PicSimulation::FixedStepSeconds)
        {
            m_simulation.RecordStep(commands, true);
            m_elapsedSeconds -= RtFluid::PicSimulation::FixedStepSeconds;
            ++m_completedSteps;
        }
    }
    const auto display = m_renderDisplay == 7 ? RtFluid::PicDisplay::ParticleVelocity :
        static_cast<RtFluid::PicDisplay>(m_renderDisplay >= 5 ? 0 : m_renderDisplay);
    const auto& style = m_renderDisplay == 3 ? m_divergenceStyle :
        m_renderDisplay == 4 ? m_liquidStyle : m_pressureStyle;
    m_simulation.RecordRenderOutput(commands, particles, args, capacity, display,
                                    m_sliceEnabled ? m_firstSlice : 0,
                                    m_sliceEnabled ? m_lastSlice : RtFluid::PicGridConfig::Cells[2] - 1, m_particleArrowColor, style);
}

} // namespace App
#endif
