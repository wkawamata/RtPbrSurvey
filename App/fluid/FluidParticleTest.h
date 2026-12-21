#pragma once

#ifdef RTPBRSURVEY_WITH_RTFLUID
#include <RtFluid/PicSimulation.h>
#include "Renderer/fluid/WaterMeshPass.h"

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
    static void BuildScene(Engine::SceneBuilder& builder);
    void DrawControls(bool rasterRendering);
    void SetDisplay(int display) { m_display = display; }
    int Display() const { return m_display; }
    void SetSliceRange(int first, int last);
    void SetDensityGridVisible(bool visible) { m_densityGridVisible = visible; }
    bool Active() const { return m_active; }
    bool CheckControls(std::uint64_t frame, bool checkWaterModes);
    // Returns true when the GPU PIC scene was activated this frame.
    bool Update(RtPbrSurveyEngine& renderer, ID3D12Device* device, bool active, bool advance,
                float frameSeconds, bool scriptedCapture);

private:
    void SetPaused(bool paused);
    void RequestStep();
    void RequestReset();
    void RecordOutput(ID3D12GraphicsCommandList& commands, ID3D12Resource& particles,
                      ID3D12Resource& args, UINT capacity);

    RtFluid::PicSimulation m_simulation;
    int m_display = 5;
    int m_renderDisplay = 5;
    bool m_sliceEnabled = false;
    int m_firstSlice = 10;
    int m_lastSlice = 10;
    float m_arrowWidth = 2.0f;
    float m_arrowLengthScale = 0.03f;
    float m_arrowMaxLength = 0.045f;
    bool m_arrowDepthTest = true;
    std::array<float, 4> m_particleArrowColor = {1.0f, 0.65f, 0.05f, 0.85f};
    RtFluid::PicFieldStyle m_pressureStyle;
    RtFluid::PicFieldStyle m_divergenceStyle = {
        {0.05f, 0.45f, 1.0f, 0.85f}, {0.26f, 0.29f, 0.34f, 0.85f}, {1.0f, 0.22f, 0.05f, 0.85f},
        -0.2f, 0.2f, 0.038f, 0};
    RtFluid::PicFieldStyle m_liquidStyle = {
        {}, {}, {0.08f, 0.85f, 0.48f, 0.35f}, 0.0f, 1.0f, RtFluid::PicGridConfig::Spacing, 0};
    Engine::WaterDensityDebugDesc m_densityDebug;
    bool m_densitySliceEnabled = false;
    int m_densityFirst = (WATER_RECONSTRUCTION_NZ - 1) / 2;
    int m_densityLast = (WATER_RECONSTRUCTION_NZ - 1) / 2;
    bool m_densityGridVisible = false;
    float m_densityGridWidth = 1.0f;
    float m_densityGridColor[4] = {0.45f, 0.55f, 0.7f, 0.35f};
    bool m_active = false;
    bool m_paused = false;
    bool m_stepRequested = false;
    bool m_resetRequested = true;
    std::uint64_t m_completedSteps = 0;
    float m_elapsedSeconds = 0.0f;
};

} // namespace App
#endif
