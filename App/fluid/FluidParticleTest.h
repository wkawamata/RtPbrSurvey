#pragma once

#ifdef RTPBRSURVEY_WITH_RTFLUID
#include <RtFluid/PicSimulation.h>
#include "Renderer/fluid/WaterMeshPass.h"
#include <functional>
#include <optional>
#include <string>

class RtPbrSurveyEngine;
struct IDXGIFactory4;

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
    static void BuildScene(Engine::SceneBuilder& builder, const RtFluid::PicSimulationSettings& settings);
    std::optional<RtFluid::PicSimulationSettings> DrawConfiguration(bool allowApply, const std::string& status);
    static std::string CheckMemoryBudget(ID3D12Device* device, IDXGIFactory4* factory,
                                         const RtFluid::PicSimulationSettings& settings);
    void ReplaceSimulation(RtPbrSurveyEngine& renderer, RtFluid::PicSimulation&& simulation);
    bool CheckConfigurationApply(std::uint64_t frame, const RtFluid::PicSimulationSettings& custom);
    void SetConfiguration(const RtFluid::PicSimulationSettings& settings);
    const RtFluid::PicSimulationSettings& Configuration() const { return m_settings; }

    void DrawControls(const std::function<std::optional<std::uint64_t>()>& startCapture);
    void UpdatePlaybackWait(bool recording, bool preparing, std::uint64_t acceptedFrames);
    void SetDisplay(int display);
    void SetWaterMode(int mode) { m_waterMode = mode; }
    void SetWaterMeshBudget(UINT budget) { m_waterMeshBudget = budget; }
    int WaterMode() const { return m_waterMode; }
    static RtFluid::PicObstacle DemoObstacle(const RtFluid::PicSimulationSettings& settings,
                                               RtFluid::PicObstacleType type);
    void SetDebugMask(unsigned int mask);
    unsigned int DebugMask() const;
    void SetPicGridVisible(bool visible) { m_picGridVisible = visible; }
    void SetSliceRange(unsigned int axis, int first, int last);
    void SetDisplayStride(int stride);
    void SetPlaybackDivisor(int divisor);
    bool CheckPlaybackSpeed(std::uint64_t frame) const;
    void ConfigurePicGrid(Engine::ProceduralGridDesc& grid) const;
    void SetDensityGridVisible(bool visible) { m_densityGridVisible = visible; }
    bool Active() const { return m_active; }
    bool CheckControls(std::uint64_t frame, bool checkWaterModes);
    bool CheckCaptureWait(bool activated, std::uint64_t acceptedFrames);
    // Returns true when the GPU PIC scene was activated this frame.
    bool Update(RtPbrSurveyEngine& renderer, ID3D12Device* device, bool active, bool advance,
                float frameSeconds, bool scriptedCapture);

private:
    static Engine::WaterMeshSettings WaterSettings(const RtFluid::PicSimulationSettings& configuration);
    Engine::WaterMeshSettings WaterSettings() const
    {
        auto settings = WaterSettings(m_settings);
        if (m_waterMeshBudget != 0)
            settings.triangleBudget = m_waterMeshBudget;
        return settings;
    }
    void InitializePlayback(RtPbrSurveyEngine& renderer, bool paused);
    void TogglePlayback(const std::function<std::optional<std::uint64_t>()>& startCapture);
    void SetPaused(bool paused);
    void RequestStep();
    void RequestReset();
    bool RecordSimulation(ID3D12GraphicsCommandList& commands);
    void RecordDebugOutput(UINT field, ID3D12GraphicsCommandList& commands, ID3D12Resource& particles,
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

    RtFluid::PicSimulationSettings m_settings;
    RtFluid::PicSimulationSettings m_draftSettings;
    RtFluid::PicSimulation m_simulation;
    int m_waterMode = 1;
    UINT m_waterMeshBudget = 0;
    std::array<bool, 9> m_debugEnabled = {};
    bool m_debugDepthTest = true;
    bool m_overlaySupported = true;
    unsigned int m_checkedDebugMask = 0;
    struct ArrowControls
    {
        float width = 2.0f;
        float lengthScale = 0.03f;
        float maxLength = 0.045f;
        void Draw();
    };
    ArrowControls m_gridArrow;
    ArrowControls m_particleArrow;
    RtFluid::PicFieldStyle m_particleStyle = {
        {}, {}, {0.08f, 0.55f, 0.95f, 0.85f}, 0, 1, 0.028f, 0};
    RtFluid::PicFieldStyle m_gridVelocityStyle = {
        {}, {}, {1.0f, 0.65f, 0.05f, 1.0f}, 0, 1, 0.009f, 0};
    RtFluid::PicDebugRegion m_renderRegion;
    std::array<RtFluid::PicFieldStyle, 9> m_renderStyles;
    std::array<float, 4> m_renderParticleArrowColor = {};
    std::uint64_t m_debugDataVersion = 0;
    bool m_picGridVisible = false;
    float m_picGridWidth = 1.0f;
    float m_picGridColor[4] = {0.35f, 0.4f, 0.48f, 0.09f};
    RegionControls m_picRegion{false, {}, {
        int(RtFluid::PicGridConfig::Cells[0]) - 1, int(RtFluid::PicGridConfig::Cells[1]) - 1,
        int(RtFluid::PicGridConfig::Cells[2]) - 1}, 1};
    std::array<float, 4> m_particleArrowColor = {1.0f, 0.65f, 0.05f, 0.85f};
    RtFluid::PicFieldStyle m_pressureStyle;
    RtFluid::PicFieldStyle m_divergenceStyle = {
        {0.05f, 0.45f, 1.0f, 0.85f}, {0.26f, 0.29f, 0.34f, 0.85f}, {1.0f, 0.22f, 0.05f, 0.85f},
        -0.2f, 0.2f, 0.038f, 0};
    RtFluid::PicFieldStyle m_liquidStyle = {
        {}, {}, {0.08f, 0.85f, 0.48f, 0.35f}, 0.0f, 1.0f, RtFluid::PicGridConfig::Spacing, 0};
    RtFluid::PicFieldStyle m_solidStyle{.positive = {1.0f, 0.52f, 0.1f, 0.85f}};
    RtFluid::PicFieldStyle m_sdfStyle{.minimum = -0.08f, .maximum = 0.08f, .size = 0.019f};
    RtFluid::PicFieldStyle m_boundarySpeedStyle{
        .neutral = {0.2f, 0.85f, 0.48f, 0.85f}, .minimum = 0, .maximum = 1, .size = 0.016f};
    Engine::WaterDensityDebugDesc m_densityDebug{false, false};
    RegionControls m_densityRegion{false, {},
        {WATER_RECONSTRUCTION_NX - 1, WATER_RECONSTRUCTION_NY - 1, WATER_RECONSTRUCTION_NZ - 1}, 1};
    bool m_densityGridVisible = false;
    float m_densityGridWidth = 1.0f;
    float m_densityGridColor[4] = {0.45f, 0.55f, 0.7f, 0.35f};
    bool m_active = false;
    bool m_paused = true;
    bool m_autoCapture = false;
    bool m_waitEnabled = true;
    bool m_waitingToStart = false;
    int m_waitFrames = 60;
    int m_waitFramesRemaining = 0;
    std::uint64_t m_captureStartFrame = 0;
    int m_playbackDivisor = 1;
    int m_playbackFrame = 0;
    bool m_stepRequested = false;
    bool m_resetRequested = true;
    std::uint64_t m_completedSteps = 0;
    float m_elapsedSeconds = 0.0f;
};

} // namespace App
#endif
