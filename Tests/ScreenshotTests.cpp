#include "stdafx.h"

#include "Renderer/ScreenshotCapture.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <DirectXPackedVector.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <tinyexr.h>
#include <vector>
#include <limits>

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

std::uint32_t PackR10G10B10A2(std::uint32_t r, std::uint32_t g, std::uint32_t b, std::uint32_t a)
{
    return (r & 0x3ff) | ((g & 0x3ff) << 10) | ((b & 0x3ff) << 20) | ((a & 0x3) << 30);
}

std::uint32_t ReadBigEndian32(const std::uint8_t* data)
{
    return (static_cast<std::uint32_t>(data[0]) << 24) | (static_cast<std::uint32_t>(data[1]) << 16) |
           (static_cast<std::uint32_t>(data[2]) << 8) | static_cast<std::uint32_t>(data[3]);
}

bool TestSdrConversion()
{
    const std::array<std::uint32_t, 2> source = {
        PackR10G10B10A2(1023, 0, 512, 3),
        PackR10G10B10A2(0, 1023, 0, 0),
    };
    const std::vector<std::uint8_t> converted =
        Engine::ConvertScreenshotToRgba8(reinterpret_cast<const std::uint8_t*>(source.data()),
                                         2,
                                         1,
                                         sizeof(source),
                                         DXGI_FORMAT_R10G10B10A2_UNORM,
                                         false,
                                         300.0f);

    bool passed = Check(converted.size() == 8, "SDR conversion produces RGBA8 pixels");
    passed &= Check(converted[0] == 255 && converted[1] == 0 && converted[2] >= 127 && converted[2] <= 128 &&
                        converted[3] == 255,
                    "SDR conversion unpacks R10G10B10A2");
    passed &= Check(converted[4] == 0 && converted[5] == 255 && converted[6] == 0 && converted[7] == 0,
                    "SDR conversion preserves the second pixel and alpha");
    return passed;
}

float NitsToPq(float nits)
{
    const float m1 = 2610.0f / 16384.0f;
    const float m2 = 2523.0f / 32.0f;
    const float c1 = 3424.0f / 4096.0f;
    const float c2 = 2413.0f / 128.0f;
    const float c3 = 2392.0f / 128.0f;
    const float normalized = std::clamp(nits / 10000.0f, 0.0f, 1.0f);
    const float powered = std::pow(normalized, m1);
    return std::pow((c1 + c2 * powered) / (1.0f + c3 * powered), m2);
}

bool TestHdr10Conversion()
{
    const std::uint32_t paperWhiteCode = static_cast<std::uint32_t>(std::lround(NitsToPq(300.0f) * 1023.0f));
    const std::array<std::uint32_t, 1> source = {
        PackR10G10B10A2(paperWhiteCode, paperWhiteCode, paperWhiteCode, 3),
    };
    const std::vector<std::uint8_t> converted =
        Engine::ConvertScreenshotToRgba8(reinterpret_cast<const std::uint8_t*>(source.data()),
                                         1,
                                         1,
                                         sizeof(source),
                                         DXGI_FORMAT_R10G10B10A2_UNORM,
                                         true,
                                         300.0f);

    return Check(converted.size() == 4 && converted[0] >= 253 && converted[1] >= 253 && converted[2] >= 253 &&
                     converted[3] == 255,
                 "HDR10 paper white converts to displayable SDR white");
}

bool TestPfmEncoding()
{
    std::array<float, 12> data = {2, 4, 6, 2, 99, 99, 8, 12, 16, 4, 99, 99};
    const auto path = std::filesystem::temp_directory_path() / "RtPbrSurvey.ScreenshotTests.pfm";
    std::string error;
    bool passed = Check(Engine::SaveAccumulationPfm(path, 1, 2,
        reinterpret_cast<const std::uint8_t*>(data.data()), 6 * sizeof(float), error), "PFM saves padded rows");
    std::ifstream stream(path, std::ios::binary);
    std::string line;
    std::getline(stream, line);
    passed &= Check(line == "PF", "PFM RGB signature");
    std::getline(stream, line);
    passed &= Check(line == "1 2", "PFM dimensions");
    std::getline(stream, line);
    passed &= Check(line == "-1.0", "PFM little endian");
    std::array<float, 6> pixels = {};
    stream.read(reinterpret_cast<char*>(pixels.data()), sizeof(pixels));
    passed &= Check(pixels == std::array<float, 6>{2, 3, 4, 1, 2, 3}, "PFM bottom-up rows and sample normalization");
    stream.close();
    data[3] = 0;
    passed &= Check(!Engine::SaveAccumulationPfm(path, 1, 2,
        reinterpret_cast<const std::uint8_t*>(data.data()), 6 * sizeof(float), error), "PFM rejects zero samples");
    data[3] = 2;
    data[0] = std::numeric_limits<float>::infinity();
    passed &= Check(!Engine::SaveAccumulationPfm(path, 1, 2,
        reinterpret_cast<const std::uint8_t*>(data.data()), 6 * sizeof(float), error), "PFM rejects non-finite radiance");
    std::filesystem::remove(path);
    return passed;
}

bool TestPngEncoding()
{
    const std::array<std::uint8_t, 16> rgba = {
        255,
        0,
        0,
        255,
        0,
        255,
        0,
        255,
        0,
        0,
        255,
        255,
        255,
        255,
        255,
        255,
    };
    const std::filesystem::path path = std::filesystem::temp_directory_path() / "RtPbrSurvey.ScreenshotTests.png";
    std::string error;
    bool passed = Check(Engine::SaveRgba8Png(path, 2, 2, rgba.data(), error), "PNG encoding succeeds");
    if (!passed)
    {
        std::cerr << error << '\n';
        return false;
    }

    std::ifstream stream(path, std::ios::binary);
    const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    const std::array<std::uint8_t, 8> signature = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a};

    passed &= Check(bytes.size() >= 24, "PNG contains a complete signature and IHDR");
    passed &= Check(std::equal(signature.begin(), signature.end(), bytes.begin()), "PNG signature is valid");
    passed &= Check(ReadBigEndian32(bytes.data() + 16) == 2 && ReadBigEndian32(bytes.data() + 20) == 2,
                    "PNG dimensions are encoded in IHDR");

    std::error_code removeError;
    std::filesystem::remove(path, removeError);
    return passed;
}

bool TestPngSaveFailureForUnusableOutputPath()
{
    const std::array<std::uint8_t, 16> rgba = {
        255, 0, 0, 255,
        0, 255, 0, 255,
        0, 0, 255, 255,
        255, 255, 255, 255,
    };
    const std::filesystem::path root = std::filesystem::temp_directory_path() /
        ("RtPbrSurveyScreenshotTests_" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code createError;
    std::filesystem::create_directories(root, createError);
    if (createError)
    {
        return Check(false, "PNG failure test directory is created");
    }

    // A parent path that is an existing regular file cannot hold an output file.
    const std::filesystem::path blocker = root / "blocker.txt";
    std::ofstream(blocker, std::ios::binary).put('\0');
    const std::filesystem::path path = blocker / "frame.png";
    std::string error;
    bool passed = Check(!Engine::SaveRgba8Png(path, 2, 2, rgba.data(), error),
                        "PNG save reports an error when the output file cannot be created");
    passed &= Check(!error.empty(), "PNG save failure keeps an error message");
    passed &= Check(!std::filesystem::exists(path), "PNG save does not report success without an output file");

    std::error_code removeError;
    std::filesystem::remove(blocker, removeError);
    std::filesystem::remove(root, removeError);
    return passed;
}

bool TestRgba16fConversion()
{
    const std::array<std::uint16_t, 8> source = {
        DirectX::PackedVector::XMConvertFloatToHalf(0.0f),
        DirectX::PackedVector::XMConvertFloatToHalf(0.5f),
        DirectX::PackedVector::XMConvertFloatToHalf(2.0f),
        DirectX::PackedVector::XMConvertFloatToHalf(1.0f),
        DirectX::PackedVector::XMConvertFloatToHalf(0.25f),
        DirectX::PackedVector::XMConvertFloatToHalf(1.5f),
        DirectX::PackedVector::XMConvertFloatToHalf(4.0f),
        DirectX::PackedVector::XMConvertFloatToHalf(0.0f),
    };
    const std::vector<float> converted =
        Engine::ConvertRgba16fToRgba32f(reinterpret_cast<const std::uint8_t*>(source.data()), 2, 1, sizeof(source));

    bool passed = Check(converted.size() == 8, "RGBA16F conversion produces RGBA32F pixels");
    passed &= Check(std::abs(converted[0] - 0.0f) < 0.0001f && std::abs(converted[1] - 0.5f) < 0.0001f &&
                        std::abs(converted[2] - 2.0f) < 0.0001f && std::abs(converted[3] - 1.0f) < 0.0001f,
                    "RGBA16F conversion preserves the first linear HDR pixel");
    passed &= Check(std::abs(converted[4] - 0.25f) < 0.0001f && std::abs(converted[5] - 1.5f) < 0.0001f &&
                        std::abs(converted[6] - 4.0f) < 0.0001f && std::abs(converted[7] - 0.0f) < 0.0001f,
                    "RGBA16F conversion preserves values above one");
    return passed;
}

bool TestExrEncoding()
{
    const std::array<float, 8> rgba = {
        0.0f,
        0.5f,
        2.0f,
        1.0f,
        0.25f,
        1.5f,
        4.0f,
        0.0f,
    };
    const std::filesystem::path path = std::filesystem::temp_directory_path() / "RtPbrSurvey.ScreenshotTests.exr";
    std::string error;
    bool passed = Check(Engine::SaveRgba32fExr(path, 2, 1, rgba.data(), error), "EXR encoding succeeds");
    if (!passed)
    {
        std::cerr << error << '\n';
        return false;
    }

    std::ifstream stream(path, std::ios::binary);
    const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    const std::array<std::uint8_t, 4> signature = {0x76, 0x2f, 0x31, 0x01};
    passed &= Check(bytes.size() >= signature.size() && std::equal(signature.begin(), signature.end(), bytes.begin()),
                    "EXR contains its magic signature");

    float* decoded = nullptr;
    int width = 0;
    int height = 0;
    const char* tinyExrError = nullptr;
    const int loadResult = LoadEXR(&decoded, &width, &height, path.string().c_str(), &tinyExrError);
    passed &= Check(loadResult == TINYEXR_SUCCESS, "EXR can be decoded by TinyEXR");
    if (loadResult == TINYEXR_SUCCESS)
    {
        passed &= Check(width == 2 && height == 1, "EXR dimensions match the requested capture region");
        passed &= Check(std::abs(decoded[0] - 0.0f) < 0.0001f && std::abs(decoded[1] - 0.5f) < 0.0001f &&
                            std::abs(decoded[2] - 2.0f) < 0.0001f && std::abs(decoded[3] - 1.0f) < 0.0001f &&
                            std::abs(decoded[6] - 4.0f) < 0.0001f,
                        "EXR preserves linear HDR values without exposure compensation");
    }
    else if (tinyExrError != nullptr)
    {
        std::cerr << tinyExrError << '\n';
    }
    if (tinyExrError != nullptr)
    {
        FreeEXRErrorMessage(tinyExrError);
    }
    std::free(decoded);

    std::error_code removeError;
    std::filesystem::remove(path, removeError);
    return passed;
}

bool TestRgba32fConversion()
{
    const std::array<float, 12> source = {2, 4, 6, 2, 99, 99, 8, 12, 16, 4, 99, 99};
    const std::vector<float> direct = Engine::ConvertRgba32fToRgba32f(
        reinterpret_cast<const std::uint8_t*>(source.data()), 1, 2, 6 * sizeof(float), false);
    bool passed = Check(direct == std::vector<float>{2, 4, 6, 2, 8, 12, 16, 4},
                        "RGBA32F conversion preserves padded rows and alpha");

    const std::vector<float> normalized = Engine::ConvertRgba32fToRgba32f(
        reinterpret_cast<const std::uint8_t*>(source.data()), 1, 2, 6 * sizeof(float), true);
    passed &= Check(normalized == std::vector<float>{1, 2, 3, 1, 2, 3, 4, 1},
                    "RGBA32F accumulation conversion normalizes by sample count");

    std::array<float, 4> invalid = {1, 2, 3, 0};
    passed &= Check(Engine::ConvertRgba32fToRgba32f(reinterpret_cast<const std::uint8_t*>(invalid.data()),
                                                    1,
                                                    1,
                                                    sizeof(invalid),
                                                    true)
                        .empty(),
                    "RGBA32F accumulation conversion rejects zero samples");
    invalid = {std::numeric_limits<float>::infinity(), 2, 3, 1};
    passed &= Check(Engine::ConvertRgba32fToRgba32f(reinterpret_cast<const std::uint8_t*>(invalid.data()),
                                                    1,
                                                    1,
                                                    sizeof(invalid),
                                                    true)
                        .empty(),
                    "RGBA32F accumulation conversion rejects non-finite radiance");
    return passed;
}

bool TestFloatExrEncoding()
{
    const std::array<float, 4> rgba = {70000.25f, 1.0000001f, 0.25f, 1.0f};
    const std::filesystem::path path = std::filesystem::temp_directory_path() / "RtPbrSurvey.ScreenshotTests.float.exr";
    std::string error;
    bool passed = Check(Engine::SaveRgba32fExr(path, 1, 1, rgba.data(), error, false),
                        "float EXR encoding succeeds");
    if (!passed)
    {
        std::cerr << error << '\n';
        return false;
    }

    float* decoded = nullptr;
    int width = 0;
    int height = 0;
    const char* tinyExrError = nullptr;
    const int loadResult = LoadEXR(&decoded, &width, &height, path.string().c_str(), &tinyExrError);
    passed &= Check(loadResult == TINYEXR_SUCCESS && width == 1 && height == 1,
                    "float EXR can be decoded by TinyEXR");
    if (loadResult == TINYEXR_SUCCESS)
    {
        passed &= Check(decoded[0] == rgba[0] && decoded[1] == rgba[1] && decoded[2] == rgba[2] &&
                            decoded[3] == rgba[3],
                        "float EXR preserves float32 values beyond half range and precision");
    }
    else if (tinyExrError != nullptr)
    {
        std::cerr << tinyExrError << '\n';
    }
    if (tinyExrError != nullptr)
    {
        FreeEXRErrorMessage(tinyExrError);
    }
    std::free(decoded);

    std::error_code removeError;
    std::filesystem::remove(path, removeError);
    return passed;
}

bool TestScreenshotRegionValidation()
{
    bool passed = Check(Engine::IsScreenshotRegionValid(1920, 1080, std::nullopt), "full capture region is valid");
    passed &= Check(Engine::IsScreenshotRegionValid(1920, 1080, {{100, 200, 640, 480}}),
                    "interior capture region is valid");
    passed &= Check(Engine::IsScreenshotRegionValid(1920, 1080, {{1280, 600, 640, 480}}),
                    "edge-aligned capture region is valid");
    passed &= Check(!Engine::IsScreenshotRegionValid(1920, 1080, {{1920, 0, 1, 1}}),
                    "capture region cannot begin beyond the source width");
    passed &= Check(!Engine::IsScreenshotRegionValid(1920, 1080, {{0, 0, 0, 1}}),
                    "capture region width must be nonzero");
    passed &= Check(!Engine::IsScreenshotRegionValid(1920, 1080, {{1600, 900, 400, 200}}),
                    "capture region cannot exceed the source bounds");
    return passed;
}

bool TestReadbackReuseAfterFence()
{
    using Microsoft::WRL::ComPtr;
    ComPtr<IDXGIFactory4> factory;
    ComPtr<IDXGIAdapter> warp;
    ComPtr<ID3D12Device> device;
    if (!Check(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) &&
                   SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp))) &&
                   SUCCEEDED(D3D12CreateDevice(warp.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device))),
               "WARP device is available for readback reuse validation"))
        return false;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> commands;
    ComPtr<ID3D12Fence> fence;
    D3D12_COMMAND_QUEUE_DESC queueDesc = {};
    if (!Check(
            SUCCEEDED(device->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&queue))) &&
                SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator))) &&
                SUCCEEDED(device->CreateCommandList(
                    0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr, IID_PPV_ARGS(&commands))) &&
                SUCCEEDED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence))),
            "readback test queue is created"))
        return false;
    ComPtr<ID3D12Resource> source;
    const CD3DX12_HEAP_PROPERTIES heap(D3D12_HEAP_TYPE_DEFAULT);
    const CD3DX12_RESOURCE_DESC texture = CD3DX12_RESOURCE_DESC::Tex2D(DXGI_FORMAT_R10G10B10A2_UNORM, 64, 4);
    if (!Check(SUCCEEDED(device->CreateCommittedResource(&heap,
                                                         D3D12_HEAP_FLAG_NONE,
                                                         &texture,
                                                         D3D12_RESOURCE_STATE_COPY_SOURCE,
                                                         nullptr,
                                                         IID_PPV_ARGS(&source))),
               "readback test source is created"))
        return false;
    Engine::ScreenshotReadback readback;
    ComPtr<ID3D12Resource> firstAllocation;
    HANDLE event = CreateEvent(nullptr, FALSE, FALSE, nullptr);
    if (!Check(event != nullptr, "readback fence event is created"))
        return false;
    bool passed = true;
    for (UINT64 frame = 1; frame <= 4; ++frame)
    {
        if (frame > 1)
        {
            passed &= Check(SUCCEEDED(allocator->Reset()) && SUCCEEDED(commands->Reset(allocator.Get(), nullptr)),
                            "command resources reset only after fence completion");
        }
        const RtPbrSurvey::ScreenshotRegion region =
            frame < 3 ? RtPbrSurvey::ScreenshotRegion{0, 0, 16, 2} : RtPbrSurvey::ScreenshotRegion{0, 0, 64, 4};
        Engine::RecordScreenshotCapture(
            commands.Get(), device.Get(), source.Get(), false, 300, false, region, readback);
        if (frame == 1 || frame == 3)
        {
            if (frame == 3)
                passed &= Check(readback.resource.Get() != firstAllocation.Get(), "a larger footprint reallocates");
            firstAllocation = readback.resource;
        }
        else
            passed &= Check(readback.resource.Get() == firstAllocation.Get(), "same-size frames reuse the readback");
        passed &= Check(SUCCEEDED(commands->Close()), "copy list closes");
        ID3D12CommandList* lists[] = {commands.Get()};
        queue->ExecuteCommandLists(1, lists);
        passed &= Check(SUCCEEDED(queue->Signal(fence.Get(), frame)) &&
                            SUCCEEDED(fence->SetEventOnCompletion(frame, event)) &&
                            WaitForSingleObject(event, 5000) == WAIT_OBJECT_0,
                        "copy fence completes before slot reuse");
        if (!passed)
            break;
    }
    CloseHandle(event);
    return passed;
}
} // namespace

int main()
{
    if (TestSdrConversion() && TestHdr10Conversion() && TestPfmEncoding() && TestPngEncoding() &&
        TestPngSaveFailureForUnusableOutputPath() && TestRgba16fConversion() && TestRgba32fConversion() &&
        TestExrEncoding() && TestFloatExrEncoding() &&
        TestScreenshotRegionValidation() && TestReadbackReuseAfterFence())
    {
        std::cout << "Screenshot tests passed.\n";
        return 0;
    }
    return 1;
}
