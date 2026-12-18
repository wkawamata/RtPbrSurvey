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
    builder.AddInstance(cube, DirectX::XMMatrixScaling(2.0f, 0.1f, 2.0f) *
        DirectX::XMMatrixTranslation(0.0f, -1.05f, 0.0f), floor);
    builder.AddInstance(cube, DirectX::XMMatrixScaling(16.0f, 8.0f, 0.1f) *
        DirectX::XMMatrixTranslation(0.0f, 2.0f, -4.0f), backdrop);
}

void FluidParticleTest::DrawControls(bool rasterRendering)
{
    if (rasterRendering)
    {
        ImGui::Text("GPU box: %u particles, %.0f steps/s", RtFluid::BoxSimulation::ParticleCount,
                    1.0 / RtFluid::BoxSimulation::FixedStepSeconds);
    }
    else
    {
        ImGui::TextUnformatted("GPU box requires raster rendering.");
        return;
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
                static_cast<double>(m_completedSteps) * RtFluid::BoxSimulation::FixedStepSeconds);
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
        particles.capacity = RtFluid::BoxSimulation::ParticleCount;
        renderer.SetParticleSystem(particles);
    }
    else if (!active && m_active)
    {
        renderer.SetParticleGpuProducer({});
        renderer.SetParticleSystem({});
    }
    m_active = active;

    if (active && advance && !m_paused)
    {
        const float elapsed = scriptedCapture ? RtFluid::BoxSimulation::FixedStepSeconds : frameSeconds;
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
            m_simulation.RecordStep(commands);
            ++m_completedSteps;
            m_stepRequested = false;
        }
    }
    else
    {
        while (m_elapsedSeconds >= RtFluid::BoxSimulation::FixedStepSeconds)
        {
            m_simulation.RecordStep(commands);
            m_elapsedSeconds -= RtFluid::BoxSimulation::FixedStepSeconds;
            ++m_completedSteps;
        }
    }
    m_simulation.RecordRenderOutput(commands, particles, args, capacity);
}

} // namespace App
#endif
