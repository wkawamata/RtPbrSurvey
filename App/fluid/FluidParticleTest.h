#pragma once

#ifdef RTPBRSURVEY_WITH_RTFLUID
#include <RtFluid/PicSimulation.h>
#include "Renderer/fluid/WaterMeshPass.h"

class RtPbrSurveyEngine;

namespace Engine
{
class SceneBuilder;
struct ProceduralGridDesc;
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
    void SetSliceRange(unsigned int axis, int first, int last);
    void SetDisplayStride(int stride);
    void ConfigurePicGrid(Engine::ProceduralGridDesc& grid) const;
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

    struct RegionControls
    {
        bool enabled = false;
        std::array<int, 3> first = {};
        std::array<int, 3> last = {};
        int stride = 1;

        void Draw(const std::array<std::uint32_t, 3>& dimensions);
        void SetRange(unsigned int axis, int a, int b, const std::array<std::uint32_t, 3>& dimensions);
        RtFluid::PicDebugRegion Resolve(const std::array<std::uint32_t, 3>& dimensions) const;
    };

    RtFluid::PicSimulation m_simulation;
    int m_display = 5;
    int m_renderDisplay = 5;
    RegionControls m_picRegion{false, {}, {
        int(RtFluid::PicGridConfig::Cells[0]) - 1, int(RtFluid::PicGridConfig::Cells[1]) - 1,
        int(RtFluid::PicGridConfig::Cells[2]) - 1}, 1};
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
    RegionControls m_densityRegion{false, {},
        {WATER_RECONSTRUCTION_NX - 1, WATER_RECONSTRUCTION_NY - 1, WATER_RECONSTRUCTION_NZ - 1}, 1};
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
