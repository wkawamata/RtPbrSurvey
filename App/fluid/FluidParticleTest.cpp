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
    }

    if (ImGui::Button("Reset GPU particles"))
    {
        m_resetRequested = true;
    }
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

        m_resetRequested = true;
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

    if (active && advance)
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
        m_resetRequested = false;
    }
    while (m_elapsedSeconds >= RtFluid::BoxSimulation::FixedStepSeconds)
    {
        m_simulation.RecordStep(commands);
        m_elapsedSeconds -= RtFluid::BoxSimulation::FixedStepSeconds;
    }
    m_simulation.RecordRenderOutput(commands, particles, args, capacity);
}

} // namespace App
#endif
