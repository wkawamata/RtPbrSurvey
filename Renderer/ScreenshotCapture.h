#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include <d3d12.h>
#include <dxgiformat.h>
#include <wrl/client.h>

#include "Shared/Screenshot.h"

namespace Engine
{
struct ScreenshotReadback
{
    Microsoft::WRL::ComPtr<ID3D12Resource> resource;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout = {};
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
    UINT width = 0;
    UINT height = 0;
    bool hdr10 = false;
    float paperWhiteNits = 300.0f;
    bool normalizeAccumulation = false;
    std::string diagnosticMetadata;
    std::uint64_t allocationCount = 0;

    bool IsValid() const;
    void Reset();
};

struct ScreenshotReadbackPoolStatus
{
    std::size_t pendingFrames = 0;
    std::size_t allocatedBytes = 0;
    std::uint64_t allocations = 0;
    std::uint64_t reuses = 0;
};

void RecordScreenshotCapture(ID3D12GraphicsCommandList* commandList,
                             ID3D12Device* device,
                             ID3D12Resource* source,
                             bool hdr10,
                             float paperWhiteNits,
                             bool normalizeAccumulation,
                             const std::optional<RtPbrSurvey::ScreenshotRegion>& region,
                             ScreenshotReadback& readback);

bool IsScreenshotRegionValid(UINT sourceWidth,
                             UINT sourceHeight,
                             const std::optional<RtPbrSurvey::ScreenshotRegion>& region);

std::vector<std::uint8_t> ConvertScreenshotToRgba8(const std::uint8_t* sourceData,
                                                   UINT width,
                                                   UINT height,
                                                   UINT rowPitch,
                                                   DXGI_FORMAT format,
                                                   bool hdr10,
                                                   float paperWhiteNits);

std::vector<float> ConvertRgba16fToRgba32f(
    const std::uint8_t* sourceData, UINT width, UINT height, UINT rowPitch);

std::vector<float> ConvertRgba32fToRgba32f(const std::uint8_t* sourceData,
                                           UINT width,
                                           UINT height,
                                           UINT rowPitch,
                                           bool normalizeAccumulation);

bool SaveRgba8Png(
    const std::filesystem::path& path, UINT width, UINT height, const std::uint8_t* rgba8, std::string& error);

bool SaveRgba32fExr(const std::filesystem::path& path,
                    UINT width,
                    UINT height,
                    const float* rgba32f,
                    std::string& error,
                    bool saveAsHalf = true);

bool SaveScreenshotReadback(ScreenshotReadback& readback, const std::filesystem::path& path, std::string& error);

bool SaveExrScreenshotReadback(ScreenshotReadback& readback, const std::filesystem::path& path, std::string& error);

bool SaveAccumulationPfm(const std::filesystem::path& path, UINT width, UINT height,
                          const std::uint8_t* source, UINT rowPitch, std::string& error);
} // namespace Engine
