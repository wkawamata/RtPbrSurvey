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
    const uint32_t backdrop = builder.AddSolidColorMaterial(24, 28, 36, 255);
    builder.AddInstance(cube, DirectX::XMMatrixScaling(1.6f, 0.1f, 1.0f) *
        DirectX::XMMatrixTranslation(0.0f, -0.05f, 0.0f), floor);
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

void FluidParticleTest::DrawControls(bool rasterRendering)
{
    if (rasterRendering)
    {
        ImGui::Text("GPU PIC: %u particles, %.0f steps/s", RtFluid::PicSimulation::ParticleCount,
                    1.0 / RtFluid::PicSimulation::FixedStepSeconds);
    }
    else
    {
        ImGui::TextUnformatted("GPU PIC requires raster rendering.");
        return;
    }

    const char* displays[] = {"Particles", "Velocity vectors", "Pressure", "Divergence (after projection)", "Liquid cells", "Water surface (SSFR)"};
    ImGui::Combo("Fluid field", &m_display, displays, IM_ARRAYSIZE(displays));
    if (m_display > 0 && m_display < 5)
    {
        ImGui::SliderInt("Z slice", &m_slice, 0, 19);
        if (m_display == 1)
            ImGui::TextUnformatted("Blue -> amber: 0 - 1.5 m/s");
        else if (m_display == 2)
            ImGui::TextUnformatted("Blue - gray - red: -2500 / 0 / +2500 Pa");
        else if (m_display == 3)
            ImGui::TextUnformatted("Blue - gray - red: -0.2 / 0 / +0.2 1/s");
        else
            ImGui::TextUnformatted("Green: liquid cell");
    }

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

bool FluidParticleTest::CheckControls(std::uint64_t frame)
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
        renderer.SetParticleGpuProducer([this](ID3D12GraphicsCommandList& commands, ID3D12Resource& particles,
                                               ID3D12Resource& args, UINT capacity)
        {
            RecordOutput(commands, particles, args, capacity);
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

    if (active && advance && !m_paused)
    {
        const float elapsed = scriptedCapture ? RtFluid::PicSimulation::FixedStepSeconds : frameSeconds;
        m_elapsedSeconds = (std::min)(m_elapsedSeconds + elapsed, 0.1f);
    }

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
    m_simulation.RecordRenderOutput(commands, particles, args, capacity,
                                    static_cast<RtFluid::PicDisplay>(m_renderDisplay == 5 ? 0 : m_renderDisplay), m_slice);
}

} // namespace App
#endif
