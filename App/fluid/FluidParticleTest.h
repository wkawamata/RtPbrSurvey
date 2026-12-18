#pragma once

#ifdef RTPBRSURVEY_WITH_RTFLUID
#include <RtFluid/BoxSimulation.h>

class RtPbrSurveyEngine;

namespace Engine
{
class SceneBuilder;
}

namespace App
{

class FluidParticleTest
{
public:
    static constexpr int GridHalfExtent = 2;
    static constexpr float GridSpacing = 0.5f;

    static void BuildScene(Engine::SceneBuilder& builder);
    void DrawControls(bool rasterRendering);
    // Returns true when the GPU box was activated this frame.
    bool Update(RtPbrSurveyEngine& renderer, ID3D12Device* device, bool active, bool advance,
                float frameSeconds, bool scriptedCapture);

private:
    void RecordOutput(ID3D12GraphicsCommandList& commands, ID3D12Resource& particles,
                      ID3D12Resource& args, UINT capacity);

    RtFluid::BoxSimulation m_simulation;
    bool m_active = false;
    bool m_resetRequested = true;
    float m_elapsedSeconds = 0.0f;
};

} // namespace App
#endif
