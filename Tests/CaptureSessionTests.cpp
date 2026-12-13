#include "stdafx.h"

#include "Platform/CommandLineOptions.h"
#include "Renderer/AnimatedGifEncoder.h"
#include "Runtime/CaptureSession.h"
#include "Runtime/CaptureSessionUi.h"
#include "Runtime/CaptureRequestGate.h"
#include "Runtime/CaptureFrameClock.h"

#include <array>
#include <chrono>
#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>
#include <nlohmann/json.hpp>
#include <imgui.h>

namespace
{
bool Check(bool condition, const char* message)
{
    if (!condition)
    {
        std::cerr << "FAILED: " << message << '\n';
    }
    return condition;
}

RtPbrSurvey::CaptureSessionConfig MakeConfig(RtPbrSurvey::CaptureSessionClock clock)
{
    RtPbrSurvey::CaptureSessionConfig config;
    config.outputDirectory = "Captures";
    config.baseName = "frame";
    config.clock = clock;
    config.framesPerSecond = 60;
    config.frameLimit = 2;
    return config;
}

bool TestStableOutputPath()
{
    bool passed = true;
    for (bool singleOutput : {false, true})
    {
        RtPbrSurvey::CaptureSession session;
        auto config = MakeConfig(RtPbrSurvey::CaptureSessionClock::FixedStep);
        config.outputDirectory = "Captures/../Captures";
        if (singleOutput)
        {
            config.singleOutputPath = "Captures/../single.png";
            config.frameLimit = 1;
        }
        std::string error;
        passed &= Check(session.Start(config, error), "path session starts");
        session.Update({0, 0.0, 0.0});
        const auto request = session.AcquireReadyRequest();
        if (!request)
        {
            return Check(false, "path request exists");
        }
        passed &= Check(request->path.is_absolute() && request->path == request->path.lexically_normal(),
                        "request path is normalized and absolute");
        session.MarkRequestAccepted();
        const auto acceptedPath = session.GetStatus().lastOutputPath;
        session.CompleteRequest({request->path.filename(), true, {}, 1, 1, request->requestId});
        passed &= Check(session.GetStatus().lastOutputPath == acceptedPath,
                        "completion does not replace accepted path with renderer spelling");
    }
    return passed;
}

bool TestMouseRegionCoordinates()
{
    using Ui = RtPbrSurvey::CaptureSessionUi;
    const auto forward = Ui::RegionFromDrag(565, 285, 715, 435, 1280, 720, 2560, 1440);
    bool passed = Check(forward && forward->x == 1130 && forward->y == 570 &&
                        forward->width == 300 && forward->height == 300,
                        "mouse ROI maps logical coordinates to output pixels");
    const auto reverse = Ui::RegionFromDrag(715, 435, 565, 285, 1280, 720, 2560, 1440);
    passed &= Check(reverse && reverse->x == 1130 && reverse->y == 570 &&
                    reverse->width == 300 && reverse->height == 300, "reverse drag selects the same rectangle");
    const auto clamped = Ui::RegionFromDrag(-20, -10, 1400, 800, 1280, 720, 2560, 1440);
    passed &= Check(clamped && clamped->x == 0 && clamped->y == 0 &&
                    clamped->width == 2560 && clamped->height == 1440, "drag is clamped to output bounds");
    passed &= Check(!Ui::RegionFromDrag(10.5f, 10.5f, 10.5f, 10.5f, 1280, 720, 2560, 1440),
                    "a click cannot overwrite ROI with an empty selection");
    return passed;
}

bool TestMouseRegionInteraction()
{
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(800, 600);
    io.DeltaTime = 1.0f / 60.0f;
    unsigned char* pixels = nullptr;
    int width = 0;
    int height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    RtPbrSurvey::CaptureSessionStatus status;
    RtPbrSurvey::CaptureSessionUiState state;
    state.selectingRegion = true;
    const auto draw = [&]()
    {
        ImGui::NewFrame();
        RtPbrSurvey::CaptureSessionUi::DrawRegionOverlay(status, state, 1600, 1200);
        ImGui::Render();
    };
    draw();
    io.AddMousePosEvent(100, 80);
    draw();
    io.AddMouseButtonEvent(0, true);
    draw();
    io.AddMousePosEvent(400, 300);
    draw();
    io.AddMouseButtonEvent(0, false);
    draw();
    bool passed = Check(!state.selectingRegion && state.useRegion && state.showRegionOverlay &&
                        state.regionX == 200 && state.regionY == 160 &&
                        state.regionWidth == 600 && state.regionHeight == 440,
                        "mouse release commits the scaled selection to numeric ROI fields");
    state.selectingRegion = true;
    draw();
    io.AddMouseButtonEvent(1, true);
    draw();
    passed &= Check(!state.selectingRegion && state.regionWidth == 600,
                    "right-click cancels while retaining the previous ROI");
    io.AddMouseButtonEvent(1, false);
    draw();
    state.selectingRegion = true;
    io.AddKeyEvent(ImGuiKey_Escape, true);
    draw();
    passed &= Check(!state.selectingRegion && state.regionHeight == 440,
                    "Escape cancels without changing the selected region");
    io.AddKeyEvent(ImGuiKey_Escape, false);
    draw();
    state.selectingRegion = true;
    io.AddMousePosEvent(700, 500);
    draw();
    io.AddMouseButtonEvent(0, true);
    draw();
    io.AddMousePosEvent(900, 700);
    draw();
    io.AddMouseButtonEvent(0, false);
    draw();
    passed &= Check(!state.selectingRegion && state.regionX == 1400 && state.regionY == 1000 &&
                        state.regionWidth == 200 && state.regionHeight == 200,
                    "release beyond display bounds commits a clamped ROI");
    state.showRegionOverlay = false;
    draw();
    passed &= Check(ImGui::GetDrawData()->CmdListsCount == 0, "overlay toggle hides the selected region");
    state.showRegionOverlay = true;
    draw();
    passed &= Check(ImGui::GetDrawData()->CmdListsCount > 0, "ROI stays visible without a settings panel");
    state.selectingRegion = true;
    status.state = RtPbrSurvey::CaptureSessionState::Recording;
    draw();
    passed &= Check(!state.selectingRegion && ImGui::GetDrawData()->CmdListsCount == 0,
                    "capture suppresses ROI selection and overlay drawing");
    ImGui::DestroyContext();
    return passed;
}

bool TestStableStopButton()
{
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(800, 800);
    io.DeltaTime = 1.0f / 60.0f;
    unsigned char* pixels = nullptr;
    int width = 0;
    int height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    RtPbrSurvey::CaptureSessionStatus status;
    status.state = RtPbrSurvey::CaptureSessionState::Recording;
    RtPbrSurvey::CaptureSessionUiState state;
    ImVec2 stopPosition;
    const auto draw = [&]()
    {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImVec2(440, 780));
        ImGui::Begin("Capture test", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize);
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImGuiStyle& style = ImGui::GetStyle();
        stopPosition = ImVec2(origin.x + ImGui::CalcTextSize("Start Capture [F8]").x +
                                 style.FramePadding.x * 2 + style.ItemSpacing.x + 5,
                             origin.y + ImGui::GetFrameHeight() * 0.5f);
        const auto action = RtPbrSurvey::CaptureSessionUi::Draw(status, state);
        ImGui::End();
        ImGui::Render();
        return action;
    };
    draw();
    io.AddMousePosEvent(stopPosition.x, stopPosition.y);
    draw();
    io.AddMouseButtonEvent(0, true);
    draw();
    status.lastOutputPath = std::string(240, 'x') + "/frame_000001.png";
    status.error = "A variable-height diagnostic appears while the mouse button is held.";
    state.message = std::string(160, 'm');
    io.AddMouseButtonEvent(0, false);
    const bool passed = Check(draw() == RtPbrSurvey::CaptureSessionUiAction::Stop,
                              "Stop retains its click target and ID when wrapped status changes");
    ImGui::DestroyContext();
    return passed;
}

bool TestStartButtonAvailability()
{
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(800, 800);
    io.DeltaTime = 1.0f / 60.0f;
    unsigned char* pixels = nullptr;
    int width = 0;
    int height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);

    RtPbrSurvey::CaptureSessionStatus status;
    RtPbrSurvey::CaptureSessionUiState state;
    ImVec2 startPosition;
    const auto draw = [&status, &state, &startPosition](const char* startBlockedReason)
    {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImVec2(440, 780));
        ImGui::Begin("Capture start test", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize);
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        startPosition = ImVec2(origin.x + 5.0f, origin.y + ImGui::GetFrameHeight() * 0.5f);
        const RtPbrSurvey::CaptureSessionUiAction action =
            RtPbrSurvey::CaptureSessionUi::Draw(status, state, startBlockedReason);
        ImGui::End();
        ImGui::Render();
        return action;
    };
    const auto clickStart = [&draw, &startPosition](const char* startBlockedReason)
    {
        draw(startBlockedReason);
        ImGui::GetIO().AddMousePosEvent(startPosition.x, startPosition.y);
        draw(startBlockedReason);
        ImGui::GetIO().AddMouseButtonEvent(0, true);
        draw(startBlockedReason);
        ImGui::GetIO().AddMouseButtonEvent(0, false);
        return draw(startBlockedReason);
    };

    bool passed = Check(clickStart(nullptr) == RtPbrSurvey::CaptureSessionUiAction::Start,
                        "Start is available after a terminal capture status");
    status.state = RtPbrSurvey::CaptureSessionState::Recording;
    passed &= Check(clickStart(nullptr) == RtPbrSurvey::CaptureSessionUiAction::None,
                    "Start is disabled while recording");
    status.state = RtPbrSurvey::CaptureSessionState::Failed;
    passed &= Check(clickStart("A screenshot request is still saving.") == RtPbrSurvey::CaptureSessionUiAction::None,
                    "Start is disabled while the host capture gate is blocked");
    ImGui::DestroyContext();
    return passed;
}

bool TestOutputOrderAndStopDrain()
{
    RtPbrSurvey::CaptureSession session;
    std::string error;
    bool passed = Check(session.Start(MakeConfig(RtPbrSurvey::CaptureSessionClock::RealTime), error), "session starts");

    session.Update({0, 0.0, 0.0});
    const auto first = session.AcquireReadyRequest();
    passed &= Check(first.has_value() && first->path.filename() == "frame_000000.png", "first output uses numbered path");
    session.MarkRequestAccepted();
    session.Stop();
    passed &= Check(session.GetStatus().state == RtPbrSurvey::CaptureSessionState::Draining, "stop drains an accepted request");
    session.CompleteRequest({first->path, true, {}, 1, 1, first->requestId});
    passed &= Check(session.GetStatus().state == RtPbrSurvey::CaptureSessionState::Completed, "drain completes after output");
    passed &= Check(session.GetStatus().savedFrameCount == 1, "drain preserves completed output");
    return passed;
}

bool TestOutputNumbering()
{
    RtPbrSurvey::CaptureSession session;
    std::string error;
    bool passed = Check(session.Start(MakeConfig(RtPbrSurvey::CaptureSessionClock::FixedStep), error), "fixed session starts");
    session.Update({0, 0.0, 0.0});
    const auto first = session.AcquireReadyRequest();
    session.MarkRequestAccepted();
    session.CompleteRequest({first->path, true, {}, 1, 1, first->requestId});
    session.Update({1, 0.1, 0.1});
    const auto second = session.AcquireReadyRequest();
    passed &= Check(second.has_value() && second->path.filename() == "frame_000001.png", "second output preserves ordering");
    session.MarkRequestAccepted();
    session.CompleteRequest({second->path, true, {}, 1, 1, second->requestId});
    passed &= Check(session.GetStatus().state == RtPbrSurvey::CaptureSessionState::Completed, "frame limit completes after final result");
    return passed;
}

bool TestRealTimeDropAndFixedStepBackpressure()
{
    std::string error;
    RtPbrSurvey::CaptureSession realTime;
    bool passed = Check(realTime.Start(MakeConfig(RtPbrSurvey::CaptureSessionClock::RealTime), error), "real-time session starts");
    realTime.Update({0, 0.0, 0.0});
    const auto request = realTime.AcquireReadyRequest();
    realTime.MarkRequestAccepted();
    realTime.Update({1, 0.050, 0.050});
    passed &= Check(realTime.GetStatus().droppedFrameCount == 3, "real-time busy frames are explicitly dropped");
    realTime.CompleteRequest({request->path, true, {}, 1, 1, request->requestId});

    RtPbrSurvey::CaptureSession fixedStep;
    passed &= Check(fixedStep.Start(MakeConfig(RtPbrSurvey::CaptureSessionClock::FixedStep), error), "fixed-step session starts");
    fixedStep.Update({0, 0.0, 0.0});
    const auto fixedRequest = fixedStep.AcquireReadyRequest();
    passed &= Check(!fixedStep.CanAdvanceFixedStep(), "fixed-step host waits while a capture request is ready");
    fixedStep.MarkRequestAccepted();
    passed &= Check(!fixedStep.CanAdvanceFixedStep(), "fixed-step host waits while renderer readback is in flight");
    fixedStep.Update({1, 1.0, 1.0});
    passed &= Check(fixedStep.GetStatus().droppedFrameCount == 0, "fixed-step capture never drops busy frames");
    fixedStep.CompleteRequest({fixedRequest->path, true, {}, 1, 1, fixedRequest->requestId});
    passed &= Check(fixedStep.CanAdvanceFixedStep(), "fixed-step host advances after its renderer result is polled");
    fixedStep.Update({2, 1.1, 1.1});
    passed &= Check(fixedStep.AcquireReadyRequest().has_value(), "fixed-step capture waits for and schedules the required frame");
    return passed;
}

bool TestValidationAndLegacyCli()
{
    RtPbrSurvey::CaptureSession session;
    RtPbrSurvey::CaptureSessionConfig config = MakeConfig(RtPbrSurvey::CaptureSessionClock::RealTime);
    config.outputFormat = RtPbrSurvey::CaptureSessionOutputFormat::Gif;
    std::string error;
    bool passed = Check(session.Start(config, error), "GIF format starts");
    session.Update({0, 0.0, 0.0});
    const auto gifFirst = session.AcquireReadyRequest();
    passed &= Check(gifFirst.has_value() && gifFirst->path.filename() == "frame.gif" &&
                        gifFirst->outputFormat == RtPbrSurvey::ScreenshotOutputFormat::Gif &&
                        gifFirst->frameDelayCentiseconds == 2 && gifFirst->gifRepeatCount == 0 &&
                        gifFirst->gifDisposal == static_cast<std::uint8_t>(RtPbrSurvey::CaptureSessionGifDisposal::Keep),
                    "GIF uses one output path, centisecond frame delay, infinite repeat, and frame disposal");
    session.MarkRequestAccepted();
    session.CompleteRequest({gifFirst->path, true, {}, 1, 1, gifFirst->requestId});
    session.Update({1, 0.1, 0.1});
    const auto gifSecond = session.AcquireReadyRequest();
    passed &= Check(gifSecond.has_value() && gifSecond->path == gifFirst->path,
                    "GIF frames append to the same output path");

    WCHAR executable[] = L"RtPbrSurvey.exe";
    WCHAR option[] = L"-CapturePath";
    WCHAR path[] = L"legacy.png";
    WCHAR* argv[] = {executable, option, path};
    const Platform::CommandLineOptions options = Platform::ParseCommandLineOptions(argv, 3);
    passed &= Check(options.capturePath == "legacy.png", "legacy CapturePath CLI remains supported");
    passed &= Check(!options.disableD3D12DebugLayer, "D3D12 validation remains enabled by default");
    WCHAR windowSizeOption[] = L"-WindowSize";
    WCHAR windowWidth[] = L"256";
    WCHAR windowHeight[] = L"144";
    WCHAR* windowArgv[] = {executable, windowSizeOption, windowWidth, windowHeight};
    const auto windowOptions = Platform::ParseCommandLineOptions(windowArgv, 4);
    passed &= Check(windowOptions.windowWidth == 256 && windowOptions.windowHeight == 144 &&
                        options.windowWidth == 0 && options.windowHeight == 0,
                    "Capture window size is explicit and preserves the default when omitted");
    for (const wchar_t* value : {L"0", L"63", L"4097", L"256x144"})
    {
        WCHAR* invalidWindowArgv[] = {executable, windowSizeOption, const_cast<WCHAR*>(value), windowHeight};
        bool rejected = false;
        try
        {
            Platform::ParseCommandLineOptions(invalidWindowArgv, 4);
        }
        catch (const std::invalid_argument&)
        {
            rejected = true;
        }
        passed &= Check(rejected, "Invalid window size rejected");
    }
    for (int count : {2, 3})
    {
        bool rejected = false;
        try
        {
            Platform::ParseCommandLineOptions(windowArgv, count);
        }
        catch (const std::invalid_argument&)
        {
            rejected = true;
        }
        passed &= Check(rejected, "Incomplete window dimensions rejected");
    }
    WCHAR disableDebugLayer[] = L"-DisableD3D12DebugLayer";
    WCHAR reconstructionOption[] = L"-PathTracingReconstruction";
    WCHAR reconstructionValue[] = L"rr";
    WCHAR* reconstructionArgv[] = {executable, reconstructionOption, reconstructionValue};
    const auto reconstructionOptions = Platform::ParseCommandLineOptions(reconstructionArgv, 3);
    passed &= Check(reconstructionOptions.enablePathTracing && reconstructionOptions.pathTracingReconstruction == "rr",
                    "Explicit reconstruction CLI selects PT backend");
    WCHAR nativeRrOption[] = L"-EnableExperimentalNativeRayReconstruction";
    WCHAR* nativeRrArgv[] = {executable, reconstructionOption, reconstructionValue, nativeRrOption};
    auto nativeRrOptions = Platform::ParseCommandLineOptions(nativeRrArgv, 4);
    passed &= Check(!Platform::HasPathTracingDlssConflict(nativeRrOptions) &&
                        nativeRrOptions.enableExperimentalNativeRayReconstruction,
                    "PT RR selection permits native opt-in");
    WCHAR completionFenceOption[] = L"-PathTracingRrSeparateCompletionFence";
    WCHAR chainedScheduleOption[] = L"-PathTracingRrSchedule";
    WCHAR chainedScheduleValue[] = L"chained";
    WCHAR* completionFenceArgv[] = {executable, completionFenceOption, chainedScheduleOption, chainedScheduleValue};
    const auto completionFenceOptions = Platform::ParseCommandLineOptions(completionFenceArgv, 4);
    passed &= Check(completionFenceOptions.pathTracingRrSeparateCompletionFence && completionFenceOptions.pathTracingRrChained,
                    "Chained RR accepts the separate completion fence");
    bool completionFenceWithoutChainedRejected = false;
    try
    {
        Platform::ParseCommandLineOptions(completionFenceArgv, 2);
    }
    catch (const std::invalid_argument&)
    {
        completionFenceWithoutChainedRejected = true;
    }
    passed &= Check(completionFenceWithoutChainedRejected, "Separate RR completion requires Chained");
    WCHAR continuousRrOption[] = L"-PathTracingRrContinuous";
    WCHAR* continuousRrArgv[] = {executable, continuousRrOption, nativeRrOption};
    const auto continuousRrOptions = Platform::ParseCommandLineOptions(continuousRrArgv, 3);
    passed &=
        Check(continuousRrOptions.pathTracingRrContinuous && continuousRrOptions.pathTracingReconstruction == "rr" &&
                  !Platform::HasPathTracingDlssConflict(continuousRrOptions),
              "Continuous RR selects the admitted PT backend and permits native opt-in");
    WCHAR rrInputCaptureOption[] = L"-PathTracingRrInputCapture";
    WCHAR rrInputCaptureDirectory[] = L"captures";
    WCHAR* rrInputCaptureArgv[] = {executable, rrInputCaptureOption, rrInputCaptureDirectory, nativeRrOption};
    const auto rrInputCaptureOptions = Platform::ParseCommandLineOptions(rrInputCaptureArgv, 4);
    passed &= Check(rrInputCaptureOptions.pathTracingRrInputCaptureDirectory == L"captures" &&
                        rrInputCaptureOptions.pathTracingRrContinuous &&
                        rrInputCaptureOptions.pathTracingReconstruction == "rr" &&
                        !Platform::HasPathTracingDlssConflict(rrInputCaptureOptions),
                    "RR input capture selects live RR and retries unsupported startup inputs");
    nativeRrOptions.pathTracingReconstruction = "nrd";
    passed &= Check(Platform::HasPathTracingDlssConflict(nativeRrOptions), "NRD does not enable the Hybrid RR path");
    nativeRrOptions.pathTracingReconstruction = "rr";
    nativeRrOptions.enableDlssSr = true;
    passed &=
        Check(Platform::HasPathTracingDlssConflict(nativeRrOptions), "PT RR does not permit DLSS SR simultaneously");
    bool reconstructionMissingRejected = false;
    try
    {
        Platform::ParseCommandLineOptions(reconstructionArgv, 2);
    }
    catch (const std::invalid_argument&)
    {
        reconstructionMissingRejected = true;
    }
    passed &= Check(reconstructionMissingRejected, "Missing reconstruction backend rejected");
    WCHAR* disableDebugLayerArgv[] = {executable, disableDebugLayer};
    const Platform::CommandLineOptions fastOptions = Platform::ParseCommandLineOptions(disableDebugLayerArgv, 2);
    passed &= Check(fastOptions.disableD3D12DebugLayer && !fastOptions.enablePathTracing && fastOptions.disableVSync,
                    "Disabling process-local D3D12 validation does not alter rendering or sampling options");
    WCHAR enableVSync[] = L"-EnableVSync";
    WCHAR disableVSync[] = L"-DisableVSync";
    WCHAR* defaultVSyncArgv[] = {executable};
    WCHAR* enableVSyncArgv[] = {executable, enableVSync};
    WCHAR* disableVSyncArgv[] = {executable, enableVSync, disableVSync};
    passed &= Check(Platform::ParseCommandLineOptions(defaultVSyncArgv, 1).disableVSync,
                    "VSync is off by default");
    passed &= Check(!Platform::ParseCommandLineOptions(enableVSyncArgv, 2).disableVSync,
                    "EnableVSync overrides the default");
    passed &= Check(Platform::ParseCommandLineOptions(disableVSyncArgv, 3).disableVSync,
                    "DisableVSync can override EnableVSync");
    WCHAR nrdOption[] = L"-NrdPreview";
    WCHAR* nrdArgv[] = {executable, nrdOption};
    const auto nrdOptions = Platform::ParseCommandLineOptions(nrdArgv, 2);
    passed &= Check(nrdOptions.nrdPreview && nrdOptions.enablePathTracing,
                    "NRD presentation opt-in enables PT without silently changing sampling settings");
    WCHAR nrdFailureOption[] = L"-NrdDiagnosticFailure";
    WCHAR componentOption[] = L"-PathTracingReferenceComponent";
    for (std::wstring value : {L"diffuse", L"specular", L"stable", L"background"})
    {
        WCHAR* componentArgv[] = {executable, componentOption, value.data()};
        const auto parsed = Platform::ParseCommandLineOptions(componentArgv, 3);
        passed &= Check(std::wstring(parsed.pathTracingReferenceComponent.begin(),
                                    parsed.pathTracingReferenceComponent.end()) == value && parsed.enablePathTracing &&
                            !parsed.nrdPreview,
                        "reference component is explicit PT diagnostics, not NRD preview");
    }
    for (int count : {2, 3})
    {
        WCHAR invalid[] = L"invalid";
        WCHAR* componentArgv[] = {executable, componentOption, invalid};
        bool rejected = false;
        try
        {
            Platform::ParseCommandLineOptions(componentArgv, count);
        }
        catch (const std::invalid_argument&)
        {
            rejected = true;
        }
        passed &= Check(rejected, "missing/unknown reference component is rejected");
    }
    WCHAR prepassOption[] = L"-NrdPrepassProfile";
    for (const std::wstring profile : {L"control", L"specular-10", L"diffuse-5"})
    {
        std::wstring value = profile;
        WCHAR* profileArgv[] = {executable, prepassOption, value.data()};
        const auto parsed = Platform::ParseCommandLineOptions(profileArgv, 3);
        passed &= Check(std::wstring(parsed.nrdPrepassProfile.begin(), parsed.nrdPrepassProfile.end()) == profile &&
                            parsed.enablePathTracing && parsed.nrdPreview,
                        "explicit prepass profile enables diagnostic NRD preview");
    }
    passed &= Check(options.nrdPrepassProfile.empty(), "prepass diagnostics remain opt-in");
    passed &= Check(!options.nrdDisableAntilag, "NRD antilag remains unchanged by default");
    WCHAR antilagOption[] = L"-NrdDisableAntilag";
    WCHAR* antilagArgv[] = {executable, antilagOption};
    const auto antilagOptions = Platform::ParseCommandLineOptions(antilagArgv, 2);
    passed &= Check(antilagOptions.nrdDisableAntilag && antilagOptions.enablePathTracing && antilagOptions.nrdPreview &&
                        antilagOptions.nrdPrepassProfile.empty(),
                    "Explicit antilag diagnostic enables preview without changing prepass profile");
    for (int count : {2, 3})
    {
        WCHAR invalidProfile[] = L"invalid";
        WCHAR* profileArgv[] = {executable, prepassOption, invalidProfile};
        bool rejected = false;
        try
        {
            Platform::ParseCommandLineOptions(profileArgv, count);
        }
        catch (const std::invalid_argument&)
        {
            rejected = true;
        }
        passed &= Check(rejected, "missing or unknown prepass profile is rejected");
    }
    WCHAR nrdFailureMode[] = L"after-four-frames";
    WCHAR* failureArgv[] = {executable, nrdFailureOption, nrdFailureMode};
    const auto failureOptions = Platform::ParseCommandLineOptions(failureArgv, 3);
    passed &= Check(failureOptions.nrdDiagnosticFailure == "after-four-frames" && failureOptions.enablePathTracing,
                    "diagnostic failure mode parses explicitly");
    for (int count : {2, 3})
    {
        WCHAR invalidMode[] = L"invalid";
        WCHAR* invalidArgv[] = {executable, nrdFailureOption, invalidMode};
        bool rejected = false;
        try
        {
            Platform::ParseCommandLineOptions(invalidArgv, count);
        }
        catch (const std::invalid_argument&)
        {
            rejected = true;
        }
        passed &= Check(rejected, "missing or unknown NRD failure mode is rejected");
    }

    WCHAR outputDirectoryOption[] = L"-CaptureSessionOutputDir";
    WCHAR outputDirectory[] = L"Captures";
    WCHAR baseNameOption[] = L"-CaptureSessionBaseName";
    WCHAR baseName[] = L"turntable";
    WCHAR subfolderOption[] = L"-CaptureSessionSubfolder";
    WCHAR subfolder[] = L"run01";
    WCHAR formatOption[] = L"-CaptureSessionFormat";
    WCHAR format[] = L"exr";
    WCHAR gifRepeatOption[] = L"-CaptureSessionGifRepeat";
    WCHAR gifRepeat[] = L"3";
    WCHAR gifDisposalOption[] = L"-CaptureSessionGifDisposal";
    WCHAR gifDisposal[] = L"background";
    WCHAR frameOption[] = L"-CaptureSessionFrames";
    WCHAR frames[] = L"12";
    WCHAR roiOption[] = L"-CaptureSessionRoi";
    WCHAR roiX[] = L"8";
    WCHAR roiY[] = L"12";
    WCHAR roiWidth[] = L"320";
    WCHAR roiHeight[] = L"180";
    WCHAR durationOption[] = L"-CaptureSessionDurationSeconds";
    WCHAR duration[] = L"2.5";
    WCHAR* sessionArgv[] = {
        executable,
        outputDirectoryOption,
        outputDirectory,
        baseNameOption,
        baseName,
        subfolderOption,
        subfolder,
        formatOption,
        format,
        gifRepeatOption,
        gifRepeat,
        gifDisposalOption,
        gifDisposal,
        frameOption,
        frames,
        roiOption,
        roiX,
        roiY,
        roiWidth,
        roiHeight,
        durationOption,
        duration,
    };
    const Platform::CommandLineOptions sessionOptions = Platform::ParseCommandLineOptions(sessionArgv, 22);
    passed &= Check(sessionOptions.captureSessionEnabled && sessionOptions.captureSessionOutputDirectory == "Captures" &&
                        sessionOptions.captureSessionBaseName == L"turntable" &&
                        sessionOptions.captureSessionOutputSubdirectory == "run01" &&
                        sessionOptions.captureSessionGifRepeat == L"3" &&
                        sessionOptions.captureSessionGifDisposal == L"background" &&
                        sessionOptions.captureSessionFormat == L"exr" && sessionOptions.captureSessionFrameLimit == 12,
                    "Capture Session CLI parses common output settings");
    RtPbrSurvey::CaptureSessionConfig sessionConfig;
    std::string configError;
    passed &= Check(Platform::BuildCaptureSessionConfig(sessionOptions, sessionConfig, configError),
                    "Capture Session CLI builds shared config");
    passed &= Check(sessionConfig.outputSubdirectory == "run01" &&
                        sessionConfig.gifRepeatMode == RtPbrSurvey::CaptureSessionGifRepeatMode::Count &&
                        sessionConfig.gifRepeatCount == 3 &&
                        sessionConfig.gifDisposal == RtPbrSurvey::CaptureSessionGifDisposal::Background &&
                        sessionConfig.durationSeconds == 2.5 && sessionConfig.region.has_value() &&
                        sessionConfig.region->x == 8 && sessionConfig.region->height == 180 &&
                        sessionConfig.source == RtPbrSurvey::ScreenshotCaptureSource::PreToneMapSceneColor,
                    "shared CLI config preserves ROI, duration, and EXR source");
    return passed;
}

bool TestGifOutputPathDoesNotOverwrite()
{
    const std::filesystem::path root = std::filesystem::temp_directory_path() /
        ("RtPbrSurveyCaptureSessionTests_" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const std::filesystem::path subfolder = root / "take";
    std::error_code fileError;
    std::filesystem::create_directories(subfolder, fileError);
    if (fileError)
    {
        return Check(false, "GIF collision test directory is created");
    }

    const std::filesystem::path existingGif = subfolder / "frame.gif";
    std::ofstream(existingGif, std::ios::binary).put('\0');

    RtPbrSurvey::CaptureSession session;
    auto config = MakeConfig(RtPbrSurvey::CaptureSessionClock::FixedStep);
    config.outputDirectory = root;
    config.outputSubdirectory = "take";
    config.outputFormat = RtPbrSurvey::CaptureSessionOutputFormat::Gif;
    std::string error;
    bool passed = Check(session.Start(config, error), "GIF collision session starts");
    session.Update({0, 0.0, 0.0});
    const auto request = session.AcquireReadyRequest();
    passed &= Check(request.has_value() && request->path == (subfolder / "frame_000001.gif"),
                    "GIF collision appends a numbered suffix below the selected subfolder");

    std::filesystem::remove_all(root, fileError);
    return passed;
}

bool TestGifMetadataEncoding()
{
    const std::filesystem::path path = std::filesystem::temp_directory_path() /
        ("RtPbrSurveyAnimatedGifTests_" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".gif");
    const std::vector<std::uint8_t> rgba = {255, 0, 0, 255};
    Engine::AnimatedGifEncoder encoder;
    std::string error;
    bool passed = Check(encoder.AppendFrame(path, 1, 1, rgba.data(), 5, 3, 2, error),
                        "GIF encoder writes a frame with repeat and disposal metadata");
    passed &= Check(encoder.Finalize(error), "GIF encoder finalizes metadata test output");

    std::ifstream input(path, std::ios::binary);
    const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    const std::string text(bytes.begin(), bytes.end());
    const size_t applicationOffset = text.find("NETSCAPE2.0");
    passed &= Check(applicationOffset != std::string::npos && applicationOffset + 15 < bytes.size() &&
                        bytes[applicationOffset + 11] == 3 && bytes[applicationOffset + 12] == 1 &&
                        bytes[applicationOffset + 13] == 3 && bytes[applicationOffset + 14] == 0 &&
                        bytes[applicationOffset + 15] == 0,
                    "GIF repeat count is written to the NETSCAPE extension");
    constexpr std::array<std::uint8_t, 3> graphicControlSignature = {0x21, 0xf9, 0x04};
    const auto graphicControl = std::search(bytes.begin(), bytes.end(),
                                            graphicControlSignature.begin(), graphicControlSignature.end());
    passed &= Check(graphicControl != bytes.end() && ((*(graphicControl + 3) >> 2) & 0x07) == 2,
                    "GIF graphic control writes the requested disposal mode");

    std::error_code fileError;
    std::filesystem::remove(path, fileError);
    return passed;
}

bool TestOutputFailureCompletesCleanup()
{
    RtPbrSurvey::CaptureSession session;
    std::string error;
    bool passed = Check(session.Start(MakeConfig(RtPbrSurvey::CaptureSessionClock::RealTime), error), "failure session starts");
    session.Update({0, 0.0, 0.0});
    const auto request = session.AcquireReadyRequest();
    session.MarkRequestAccepted();
    session.CompleteRequest({request->path, false, "write failed", 0, 0, request->requestId});
    passed &= Check(session.GetStatus().state == RtPbrSurvey::CaptureSessionState::Failed,
                    "output failure reaches failed after cleanup");
    passed &= Check(session.GetStatus().error == "write failed", "output failure is retained in status");
    passed &= Check(session.Start(MakeConfig(RtPbrSurvey::CaptureSessionClock::RealTime), error),
                    "a failed capture session can be started again");
    passed &= Check(session.GetStatus().state == RtPbrSurvey::CaptureSessionState::Recording,
                    "restart resets the terminal failure state");
    return passed;
}

bool TestWarmupExcludedFromDuration()
{
    RtPbrSurvey::CaptureSessionConfig config = MakeConfig(RtPbrSurvey::CaptureSessionClock::RealTime);
    config.frameLimit.reset();
    config.warmupFrames = 3;
    config.durationSeconds = 1.0;
    RtPbrSurvey::CaptureSession session;
    std::string error;
    bool passed = Check(session.Start(config, error), "duration session starts");
    session.Update({0, 10.0, 10.0});
    session.Update({3, 20.0, 20.0});
    passed &= Check(session.GetStatus().state == RtPbrSurvey::CaptureSessionState::Recording,
                    "warmup completion starts recording");
    const auto request = session.AcquireReadyRequest();
    session.MarkRequestAccepted();
    session.Update({4, 20.9, 20.9});
    passed &= Check(session.GetStatus().state == RtPbrSurvey::CaptureSessionState::Recording,
                    "duration excludes warmup time");
    session.Update({5, 21.0, 21.0});
    passed &= Check(session.GetStatus().state == RtPbrSurvey::CaptureSessionState::Draining,
                    "duration drains an in-flight request from recording start");
    session.CompleteRequest({request->path, true, {}, 1, 1, request->requestId});
    passed &= Check(session.GetStatus().state == RtPbrSurvey::CaptureSessionState::Completed,
                    "duration completes after its in-flight result");
    return passed;
}

bool TestRealtimeDurationAccountsFinalDrops()
{
    RtPbrSurvey::CaptureSessionConfig config = MakeConfig(RtPbrSurvey::CaptureSessionClock::RealTime);
    config.frameLimit.reset();
    config.durationSeconds = 1.0;
    RtPbrSurvey::CaptureSession session;
    std::string error;
    bool passed = Check(session.Start(config, error), "real-time duration session starts");
    session.Update({0, 0.0, 0.0});
    const auto request = session.AcquireReadyRequest();
    passed &= Check(request.has_value(), "duration session schedules its initial output");
    session.MarkRequestAccepted();
    session.Update({15, 0.25, 0.25});
    const std::uint64_t dropsBeforeEnd = session.GetStatus().droppedFrameCount;
    session.Update({60, 1.0, 1.0});
    passed &= Check(session.GetStatus().state == RtPbrSurvey::CaptureSessionState::Draining,
                    "duration limit drains accepted output");
    passed &= Check(session.GetStatus().acceptedFrameCount + session.GetStatus().droppedFrameCount == 60 &&
                        session.GetStatus().droppedFrameCount > dropsBeforeEnd,
                    "duration end accounts every unaccepted real-time interval as dropped");
    if (request)
    {
        session.CompleteRequest({request->path, true, {}, 1, 1, request->requestId});
    }
    passed &= Check(session.GetStatus().state == RtPbrSurvey::CaptureSessionState::Completed,
                    "duration session completes after its accepted request drains");
    return passed;
}

bool TestMismatchedResultDoesNotCompleteSession()
{
    RtPbrSurvey::CaptureSession session;
    std::string error;
    bool passed = Check(session.Start(MakeConfig(RtPbrSurvey::CaptureSessionClock::FixedStep), error),
                        "token session starts");
    session.Update({0, 0.0, 0.0});
    const auto request = session.AcquireReadyRequest();
    session.MarkRequestAccepted();
    session.CompleteRequest({request->path, true, {}, 1, 1, 0});
    passed &= Check(session.GetStatus().savedFrameCount == 0 && !session.CanAdvanceFixedStep(),
                    "legacy result cannot complete an in-flight session request");
    session.CompleteRequest({request->path, true, {}, 1, 1, request->requestId});
    passed &= Check(session.GetStatus().savedFrameCount == 1 && session.CanAdvanceFixedStep(),
                    "matching session token completes the request");
    return passed;
}

bool TestCaptureRequestGate()
{
    using RtPbrSurvey::CaptureRequestGate;
    using RtPbrSurvey::PendingHostAction;

    CaptureRequestGate gate;
    bool previewPending = true;
    CaptureRequestGate::Inputs previewInputs;
    bool previewPassed = true;
    for (int source = 0; source < 3; ++source)
    {
        previewInputs = {};
        previewInputs.captureSessionActive = source == 0;
        previewInputs.singleScreenshotInFlight = source == 1;
        previewInputs.diagnosticCaptureInFlight = source == 2;
        previewPending = true;
        gate.Update(previewInputs);
        previewPassed &= Check(!gate.TakePendingPreviewRebuild(previewPending, true) && previewPending,
                               "preview remains pending while any capture output is in flight");
        gate.Update({});
        previewPassed &= Check(gate.TakePendingPreviewRebuild(previewPending, true) && !previewPending,
                               "preview is consumed after capture output completes");
        previewPassed &= Check(!gate.TakePendingPreviewRebuild(previewPending, true),
                               "consumed preview is not retried, including after a rebuild failure");
    }
    previewPending = true;
    gate.Update(previewInputs);
    previewPassed &= Check(!gate.TakePendingPreviewRebuild(previewPending, false) && !previewPending,
                           "leaving edit mode cancels the old document preview request");
    gate.Update({});
    if (!previewPassed)
    {
        return false;
    }
    std::string reason;
    bool passed = Check(gate.CanStart(reason), "start is allowed when no capture work exists");

    gate.Update({true, false, false, false, false});
    passed &= Check(!gate.CanStart(reason) && reason == "A capture session is already active.",
                    "start is refused while a capture session is active");
    gate.Update({false, true, false, false, false});
    passed &= Check(!gate.CanStart(reason) && reason == "A single screenshot request is still saving.",
                    "start is refused while a single screenshot request is saving");
    gate.Update({false, false, true, false, false});
    passed &= Check(!gate.CanStart(reason) &&
                        reason == "Capture session is unavailable while automated capture is pending.",
                    "start is refused while an automated capture is pending");
    gate.Update({false, false, false, true, false});
    passed &= Check(!gate.CanStart(reason) && reason == "A diagnostic capture is still saving.",
                    "start is refused while a diagnostic capture is saving");

    // A completed or failed automation is not pending work, so a recorded host action is not
    // blocked forever and a later request can start.
    RtPbrSurvey::CaptureSessionStatus failedStatus;
    failedStatus.state = RtPbrSurvey::CaptureSessionState::Failed;
    passed &= Check(!RtPbrSurvey::CaptureSessionUi::IsActive(failedStatus),
                    "failed state is not pending capture work");

    gate.Update({true, false, false, false, false});
    passed &= Check(gate.RequestPendingAction(PendingHostAction::SceneEditorReturnToTopMenu) ==
                        PendingHostAction::SceneEditorReturnToTopMenu,
                    "scene switch is recorded while capture work is pending");
    passed &= Check(!gate.CanStart(reason) &&
                        reason == "A pending exit or scene switch is waiting for capture output to complete.",
                    "start is refused while a host action is pending");
    passed &= Check(!gate.CanExecutePendingAction(),
                    "pending action does not run while capture work is pending");
    passed &= Check(gate.RequestPendingAction(PendingHostAction::CloseApplication) ==
                        PendingHostAction::CloseApplication,
                    "application close outranks the recorded scene switch");
    passed &= Check(gate.RequestPendingAction(PendingHostAction::CloseRunningScene) ==
                        PendingHostAction::CloseApplication,
                    "a duplicate request keeps the higher priority action");
    passed &= Check(gate.TakeResolvedAction() == PendingHostAction::None,
                    "pending action still waits while capture work is pending");

    // A confirmation decision must be resolved before the recorded action runs.
    gate.Update({false, false, false, false, true});
    passed &= Check(!gate.CanExecutePendingAction(), "pending action waits for the confirmation decision");
    gate.Update({false, false, false, false, false});
    passed &= Check(gate.TakeResolvedAction() == PendingHostAction::CloseApplication,
                    "pending action runs once after capture output and the decision are resolved");
    passed &= Check(gate.TakeResolvedAction() == PendingHostAction::None,
                    "pending action is consumed once");
    passed &= Check(gate.CanStart(reason), "start is allowed again after the pending action ran");

    // Cancel releases the recorded action so editing continues.
    gate.RequestPendingAction(PendingHostAction::SceneEditorLoadDocument);
    gate.ClearPendingAction();
    passed &= Check(gate.GetPendingAction() == PendingHostAction::None, "cancel releases the pending action");
    return passed;
}
bool TestPathTracingCapturePlan()
{
    WCHAR executable[] = L"RtPbrSurvey.exe";
    WCHAR option[] = L"-PathTracingCapturePlan";
    WCHAR planName[] = L"timeline.json";
    WCHAR* argv[] = {executable, option, planName};
    const auto options = Platform::ParseCommandLineOptions(argv, 3);
    bool passed = Check(options.enablePathTracing && !options.captureReflectionResolvedRadiance &&
                            options.pathTracingCapturePlanPath == "timeline.json",
                        "PT timeline must not imply Reflection rendering");
    bool rejected = false;
    try
    {
        Platform::ParseCommandLineOptions(argv, 2);
    }
    catch (const std::invalid_argument&)
    {
        rejected = true;
    }
    passed &= Check(rejected, "PT timeline requires a filename");
    const auto path = std::filesystem::temp_directory_path() /
                      ("RtPbrSurvey-pt-plan-" +
                       std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".json");
    struct Cleanup
    {
        std::filesystem::path path;
        ~Cleanup()
        {
            std::error_code ignored;
            std::filesystem::remove(path, ignored);
        }
    } cleanup{path};
    const nlohmann::json baseline = {
        {"version", 1},
        {"cameraKeyframes", {{{"frame", 0}, {"yawDegrees", 0}}, {{"frame", 40}, {"yawDegrees", 20}}}},
        {"captures",
         {{{"frame", 36}, {"caseId", "forward"}, {"path", "forward-{variant}.ptbuf"}},
          {{"frame", 44}, {"caseId", "reverse"}, {"path", "reverse-{variant}.ptbuf"}}}}};
    const auto write = [&](const nlohmann::json& document)
    {
        std::ofstream output(path, std::ios::binary);
        output << document.dump(2) << "\r\n";
    };
    Platform::ReflectionCapturePlan plan;
    std::string error;
    write(baseline);
    passed &= Check(Platform::LoadPathTracingCapturePlan(path, plan, error) && plan.captures.size() == 2 &&
                        plan.captures[0].path.filename() == "forward-pt.ptbuf",
                    "PT raw timeline loads using the existing keyframe contract");
    passed &= Check(!Platform::LoadReflectionCapturePlan(path, "a", plan, error), "Reflection plans remain PNG-only");
    for (int invalid = 0; invalid < 7; ++invalid)
    {
        auto document = baseline;
        if (invalid == 0)
            document["captures"][1]["path"] = "forward-{variant}.ptbuf";
        if (invalid == 1)
            document["captures"][0]["path"] = "../outside-{variant}.ptbuf";
        if (invalid == 2)
            document["captures"][1]["frame"] = 36;
        if (invalid == 3)
            document["captures"][0]["path"] = "no-token.ptbuf";
        if (invalid == 4)
            document["captures"][1]["caseId"] = "forward";
        if (invalid == 5)
            document["captures"][1]["path"] = "FORWARD-{variant}.ptbuf";
        if (invalid == 6)
            document["captures"][1]["path"] = "./forward-{variant}.ptbuf";
        write(document);
        passed &= Check(!Platform::LoadPathTracingCapturePlan(path, plan, error) && !error.empty(),
                        "PT timeline rejects invalid frame/path/case contracts");
    }
    auto png = baseline;
    png["captures"][0]["path"] = "forward-{variant}.png";
    png["captures"][1]["path"] = "reverse-{variant}.png";
    write(png);
    passed &= Check(Platform::LoadReflectionCapturePlan(path, "a", plan, error), "Reflection PNG loading is unchanged");
    passed &= Check(!Platform::LoadPathTracingCapturePlan(path, plan, error), "PT plans reject PNG output");
    return passed;
}

bool TestCaptureFrameClock()
{
    using namespace RtPbrSurvey;
    CaptureFrameClock clock;
    clock.Reset(CaptureSessionClock::FixedStep, 60);
    bool passed = Check(clock.ChooseUpdateMode(CaptureSessionState::Recording, true, false) ==
                            CaptureFrameUpdateMode::CapacityWait,
                        "fixed recording waits before advancing a pose when output capacity is full");
    for (CaptureFrameUpdateMode mode :
         {CaptureFrameUpdateMode::Paused, CaptureFrameUpdateMode::CapacityWait, CaptureFrameUpdateMode::DrainOnly})
    {
        passed &= Check(clock.AdvanceSceneUpdate(mode, 100) == 0 && clock.MakeTiming(100).renderFrameIndex == 0 &&
                            clock.GetSimulationSeconds() == 0,
                        "polling, pause and drain do not advance the update clock");
    }
    passed &=
        Check(clock.ChooseUpdateMode(CaptureSessionState::Delaying, true, false) == CaptureFrameUpdateMode::LiveScene,
              "start delay keeps a live scene and is not driven by encoder capacity");
    clock.AdvanceSceneUpdate(CaptureFrameUpdateMode::LiveScene, 2);
    passed &= Check(clock.GetSimulationSeconds() == 0 && clock.MakeTiming(2).renderFrameIndex == 1,
                    "delay scene updates do not consume fixed capture ticks");
    for (std::uint64_t frame = 1; frame <= 1800; ++frame)
    {
        clock.AdvanceSceneUpdate(CaptureFrameUpdateMode::FixedCapture, 99);
        passed &= Check(clock.GetSimulationSeconds() == static_cast<double>(frame) / 60,
                        "fixed time is derived from the logical update index without accumulated drift");
        clock.AdvanceSceneUpdate(CaptureFrameUpdateMode::CapacityWait, 99);
    }
    passed &=
        Check(clock.ChooseUpdateMode(CaptureSessionState::Recording, false, true) == CaptureFrameUpdateMode::Paused,
              "pause wins over available capture capacity");
    for (CaptureSessionState state : {CaptureSessionState::Draining, CaptureSessionState::Finalizing})
        passed &= Check(clock.ChooseUpdateMode(state, true, true) == CaptureFrameUpdateMode::DrainOnly,
                        "fixed drain never advances scene simulation even with free capacity");
    passed &=
        Check(clock.ChooseUpdateMode(CaptureSessionState::Completed, true, false) == CaptureFrameUpdateMode::LiveScene,
              "live updates resume after capture completes");
    clock.Reset(CaptureSessionClock::RealTime, 30);
    passed &=
        Check(clock.ChooseUpdateMode(CaptureSessionState::Recording, true, false) == CaptureFrameUpdateMode::LiveScene,
              "real-time scene updates stay independent of encoder capacity");
    clock.AdvanceSceneUpdate(CaptureFrameUpdateMode::LiveScene, 0.25f);
    clock.AdvanceSceneUpdate(CaptureFrameUpdateMode::LiveScene, 0.5f);
    const CaptureSessionTiming timing = clock.MakeTiming(9);
    passed &= Check(timing.realTimeSeconds == 9 && timing.simulationTimeSeconds == 0.75 && timing.renderFrameIndex == 2,
                    "wall time, live simulation and qualifying update count remain separate");
    return passed;
}

bool TestWarmupWithPresentationOnlyPolls()
{
    using namespace RtPbrSurvey;
    CaptureFrameClock clock;
    clock.Reset(CaptureSessionClock::FixedStep, 60);
    CaptureSession session;
    CaptureSessionConfig config = MakeConfig(CaptureSessionClock::FixedStep);
    config.outputFormat = CaptureSessionOutputFormat::Mp4;
    config.startDelayMilliseconds = 1000;
    config.warmupFrames = 2;
    std::string error;
    bool passed = Check(session.Start(config, error, 2), "delayed fixed capture starts");
    session.Update(clock.MakeTiming(0));
    clock.AdvanceSceneUpdate(clock.ChooseUpdateMode(session.GetStatus().state, true, false), 0.5f);
    session.Update(clock.MakeTiming(0.5));
    session.Update(clock.MakeTiming(1));
    passed &= Check(session.GetStatus().state == CaptureSessionState::Warmup,
                    "wall-time delay can finish without a new scene update");
    for (int poll = 0; poll < 100; ++poll)
        session.Update(clock.MakeTiming(2 + poll));
    passed &= Check(session.GetStatus().state == CaptureSessionState::Warmup && !session.AcquireReadyRequest(),
                    "paused presentation/completion polls do not satisfy warmup");
    for (int update = 0; update < 2; ++update)
    {
        clock.AdvanceSceneUpdate(clock.ChooseUpdateMode(session.GetStatus().state, true, true), 10);
        session.Update(clock.MakeTiming(102 + update));
    }
    const auto first = session.AcquireReadyRequest();
    if (!Check(first.has_value(), "two actual warmup updates produce the first capture"))
        return false;
    session.MarkRequestAccepted();
    const CaptureSessionTiming beforeWait = clock.MakeTiming(104);
    for (int poll = 0; poll < 100; ++poll)
    {
        clock.AdvanceSceneUpdate(clock.ChooseUpdateMode(session.GetStatus().state, true, false), 10);
        session.Update(clock.MakeTiming(104 + poll), false);
    }
    passed &= Check(clock.MakeTiming(204).renderFrameIndex == beforeWait.renderFrameIndex &&
                        clock.GetSimulationSeconds() == beforeWait.simulationTimeSeconds,
                    "capacity wait freezes pose cadence and fixed capture time");
    session.CompleteRequest({first->path, true, {}, 2, 2, first->requestId});
    clock.AdvanceSceneUpdate(clock.ChooseUpdateMode(session.GetStatus().state, true, true), 10);
    session.Update(clock.MakeTiming(204));
    const auto second = session.AcquireReadyRequest();
    if (!Check(second.has_value(), "capture resumes at the next logical time after capacity returns"))
        return false;
    session.MarkRequestAccepted();
    passed &= Check(!session.CanAdvanceFixedStep(), "frame limit prevents an extra pose even when capacity is free");
    session.CompleteRequest({second->path, true, {}, 2, 2, second->requestId});
    const auto drainMode = clock.ChooseUpdateMode(session.GetStatus().state, true, true);
    const double stoppedTime = clock.GetSimulationSeconds();
    clock.AdvanceSceneUpdate(drainMode, 100);
    passed &= Check(drainMode == CaptureFrameUpdateMode::DrainOnly && clock.GetSimulationSeconds() == stoppedTime,
                    "finalize polling cannot consume another simulation update");
    return passed;
}
bool TestIntegerClockCaptureCadence()
{
    using namespace RtPbrSurvey;
    for (unsigned int fps : {24u, 30u, 60u, 120u, 240u})
    {
        for (bool durationLimit : {false, true})
        {
            CaptureFrameClock clock;
            clock.Reset(CaptureSessionClock::FixedStep, fps);
            CaptureSession session;
            CaptureSessionConfig config = MakeConfig(CaptureSessionClock::FixedStep);
            config.outputFormat = CaptureSessionOutputFormat::Mp4;
            config.framesPerSecond = fps;
            config.frameLimit = 1800;
            if (durationLimit)
            {
                config.frameLimit.reset();
                config.durationSeconds = 1800.0 / fps;
            }
            config.warmupFrames = 3;
            std::string error;
            if (!Check(session.Start(config, error), "integer cadence session starts"))
                return false;
            for (std::uint64_t update = 1; update <= 1803; ++update)
            {
                clock.AdvanceSceneUpdate(CaptureFrameUpdateMode::FixedCapture, 99);
                session.Update(clock.MakeTiming(static_cast<double>(update)));
                const auto request = session.AcquireReadyRequest();
                if (!Check(request.has_value() == (update >= 4),
                           "integer-derived timing must schedule each post-warmup tick without rounding skips"))
                    return false;
                if (request)
                {
                    session.MarkRequestAccepted();
                    session.CompleteRequest({request->path, true, {}, 2, 2, request->requestId});
                }
            }
            if (!Check(session.GetStatus().acceptedFrameCount == 1800 &&
                           session.GetStatus().state == CaptureSessionState::Finalizing,
                       "1800 integer-clock frames reach finalize without extra updates"))
                return false;
        }
    }
    return true;
}
bool TestPausedFixedCaptureStart()
{
    using namespace RtPbrSurvey;
    bool passed = true;
    for (unsigned int delay : {0u, 1000u})
    {
        CaptureSession session;
        CaptureFrameClock clock;
        clock.Reset(CaptureSessionClock::FixedStep, 30);
        CaptureSessionConfig config = MakeConfig(CaptureSessionClock::FixedStep);
        config.outputFormat = CaptureSessionOutputFormat::Mp4;
        config.framesPerSecond = 30;
        config.frameLimit.reset();
        config.durationSeconds = 3.0 / 30;
        config.startDelayMilliseconds = delay;
        config.warmupFrames = 0;
        std::string error;
        passed &= Check(session.Start(config, error), "paused-start session starts");
        for (unsigned int poll = 0; poll < 10; ++poll)
        {
            session.Update(clock.MakeTiming(poll), false);
            passed &= Check(!session.AcquireReadyRequest(), "paused timing polls do not generate an output pose");
        }
        passed &= Check(session.GetStatus().state == CaptureSessionState::Recording,
                        "wall-time delay can finish while the capture clock is paused");
        for (unsigned int frame = 0; frame < 3; ++frame)
        {
            clock.AdvanceSceneUpdate(CaptureFrameUpdateMode::FixedCapture, 99);
            session.Update(clock.MakeTiming(10 + frame));
            const auto request = session.AcquireReadyRequest();
            if (!Check(request.has_value(), "resume produces every duration-limited logical frame"))
                return false;
            session.MarkRequestAccepted();
            session.CompleteRequest({request->path, true, {}, 2, 2, request->requestId});
            session.Update(clock.MakeTiming(20 + frame), false);
        }
        passed &= Check(session.GetStatus().acceptedFrameCount == 3 &&
                            session.GetStatus().state == CaptureSessionState::Finalizing,
                        "paused start does not shorten the fixed-step media duration");
    }
    return passed;
}
bool TestCaptureOrbitCli()
{
    WCHAR executable[] = L"RtPbrSurvey.exe";
    WCHAR flag[] = L"-CaptureSessionOrbitDegreesPerSecond";
    WCHAR rate[] = L"-45";
    WCHAR* argv[] = {executable, flag, rate};
    auto options = Platform::ParseCommandLineOptions(argv, 3);
    bool passed = Check(options.hasCaptureSessionOrbit && options.captureSessionEnabled &&
                            options.captureSessionOrbitDegreesPerSecond == -45,
                        "signed orbit rate is parsed");
    options.captureSessionOutputDirectory = "Captures";
    options.captureSessionBaseName = L"orbit";
    options.captureSessionFrameLimit = 12;
    RtPbrSurvey::CaptureSessionConfig config;
    std::string error;
    passed &= Check(!Platform::BuildCaptureSessionConfig(options, config, error), "orbit rejects real-time clock");
    options.captureSessionFixedStep = true;
    passed &= Check(Platform::BuildCaptureSessionConfig(options, config, error), "fixed orbit config is accepted");
    options.reflectionOrbitFrames = 10;
    passed &= Check(!Platform::BuildCaptureSessionConfig(options, config, error), "competing camera automation fails");
    for (std::wstring invalid : {L"nan", L"inf", L"361", L"bad", L""})
    {
        WCHAR* invalidArgv[] = {executable, flag, invalid.data()};
        bool rejected = false;
        try
        {
            Platform::ParseCommandLineOptions(invalidArgv, 3);
        }
        catch (const std::invalid_argument&)
        {
            rejected = true;
        }
        passed &= Check(rejected, "invalid orbit rates fail explicitly");
    }
    return passed;
}
bool TestCaptureEncoderDelayCli()
{
    WCHAR executable[] = L"RtPbrSurvey.exe";
    WCHAR flag[] = L"-CaptureSessionEncoderDelayMs";
    WCHAR delay[] = L"100";
    WCHAR* argv[] = {executable, flag, delay};
    auto options = Platform::ParseCommandLineOptions(argv, 3);
    bool passed = Check(options.captureSessionEnabled && options.captureSessionEncoderDelayMilliseconds == 100,
                        "encoder delay CLI is explicit and bounded");
    options.captureSessionOutputDirectory = "Captures";
    options.captureSessionBaseName = L"delay";
    options.captureSessionFrameLimit = 12;
    RtPbrSurvey::CaptureSessionConfig config;
    std::string error;
    passed &=
        Check(!Platform::BuildCaptureSessionConfig(options, config, error), "diagnostic delay rejects non-MP4 output");
    options.captureSessionFormat = L"mp4";
    passed &=
        Check(Platform::BuildCaptureSessionConfig(options, config, error), "MP4 diagnostic delay config is accepted");
    return passed;
}
} // namespace

int main()
{
    return TestMouseRegionCoordinates() && TestMouseRegionInteraction() && TestStableOutputPath() &&
                   TestStableStopButton() && TestStartButtonAvailability() && TestOutputOrderAndStopDrain() &&
                   TestOutputNumbering() && TestRealTimeDropAndFixedStepBackpressure() &&
                   TestValidationAndLegacyCli() && TestGifOutputPathDoesNotOverwrite() && TestGifMetadataEncoding() &&
                   TestOutputFailureCompletesCleanup() && TestWarmupExcludedFromDuration() &&
                   TestRealtimeDurationAccountsFinalDrops() &&
                   TestMismatchedResultDoesNotCompleteSession() && TestCaptureRequestGate() &&
                   TestCaptureFrameClock() && TestWarmupWithPresentationOnlyPolls() &&
                   TestIntegerClockCaptureCadence() && TestPausedFixedCaptureStart() && TestCaptureOrbitCli() &&
                   TestCaptureEncoderDelayCli() && TestPathTracingCapturePlan()
               ? 0
               : 1;
}
