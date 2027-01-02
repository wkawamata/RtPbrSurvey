#include "stdafx.h"

#include "PathTracingPass.h"

#include <pix3.h>

namespace Engine
{
namespace
{

struct PathTracingShaderConstants
{
    float throughputThreshold;
    UINT vertexCount;
    UINT indexCount;
    UINT primarySamplingFlags;
    UINT debugOutput;
    UINT environmentEnabled;
    UINT emissiveEnabled;
    UINT samplesPerFrame;
    UINT sampleStartIndex;
    UINT randomSeed;
    float previousSampleCount;
    float rayTMin;
    float rayTMax;
    UINT maxBounces;
    UINT directLightingEnabled;
    UINT shadowEnabled;
    float normalBias;
    float environmentIntensity;
    UINT russianRouletteMode;
    UINT skyboxEnabled;
    UINT environmentSamplingMode;
    std::array<float, 3> backgroundColor;
    UINT emissiveTriangleCount;
    UINT emissiveSamplingMode;
};

static_assert(sizeof(PathTracingShaderConstants) == 26 * sizeof(UINT));

} // namespace

void RecordPathTracingUavClear(ID3D12GraphicsCommandList* commandList,
                               const PathTracingUavClearDesc& desc,
                               const wchar_t* eventName)
{
    assert(commandList != nullptr);
    assert(desc.resource != nullptr);
    assert(desc.clearColor != nullptr);

    PIXBeginEvent(commandList, 0, eventName);
    commandList->ClearUnorderedAccessViewFloat(
        desc.gpuUav, desc.cpuUav, desc.resource, desc.clearColor, 0, nullptr);
    PIXEndEvent(commandList);
}

void RecordPathTracingPass(ID3D12GraphicsCommandList* commandList, const PathTracingPassDesc& desc)
{
    assert(commandList != nullptr);
    assert(desc.rootSignature != nullptr);
    assert(desc.pipelineState != nullptr);

    PIXBeginEvent(commandList, 0, L"PathTracingPass");
    commandList->SetComputeRootSignature(desc.rootSignature);
    commandList->SetPipelineState(desc.pipelineState);
    commandList->SetComputeRootDescriptorTable(0, desc.sceneColorUav);
    commandList->SetComputeRootDescriptorTable(1, desc.accumulationUav);
    if (desc.writeGuides)
    {
        commandList->SetComputeRootDescriptorTable(2, desc.normalRoughnessUav);
        commandList->SetComputeRootDescriptorTable(3, desc.viewZUav);
        commandList->SetComputeRootDescriptorTable(4, desc.motionVectorsUav);
        commandList->SetComputeRootDescriptorTable(5, desc.albedoUav);
        commandList->SetComputeRootDescriptorTable(6, desc.diffuseRadianceHitTUav);
        commandList->SetComputeRootDescriptorTable(7, desc.specularRadianceHitTUav);
    }
    commandList->SetComputeRootDescriptorTable(8, desc.scene.tlasSrv);
    commandList->SetComputeRootDescriptorTable(9, desc.scene.cameraCbv);
    commandList->SetComputeRootShaderResourceView(10, desc.scene.vertexBufferSrv);
    commandList->SetComputeRootShaderResourceView(11, desc.scene.indexBufferSrv);
    commandList->SetComputeRootShaderResourceView(12, desc.scene.instanceBufferSrv);
    commandList->SetComputeRootDescriptorTable(13, desc.scene.materialBufferSrv);
    commandList->SetComputeRootDescriptorTable(14, desc.scene.textureTableSrv);
    commandList->SetComputeRootShaderResourceView(15, desc.scene.meshRangeBufferSrv);
    commandList->SetComputeRootDescriptorTable(16, desc.environmentMapSrv);
    commandList->SetComputeRootDescriptorTable(18, desc.lightCbv);
    commandList->SetComputeRootShaderResourceView(19, desc.emissiveTriangleSrv);
    if (desc.writeGuides)
    {
        commandList->SetComputeRootDescriptorTable(20, desc.currentFrameRadianceUav);
        commandList->SetComputeRootDescriptorTable(21, desc.materialF0MetallicUav);
        commandList->SetComputeRootDescriptorTable(22, desc.stableRadianceUav);
        commandList->SetComputeRootDescriptorTable(23, desc.backgroundRadianceUav);
        commandList->SetComputeRootDescriptorTable(24, desc.secondaryRayDataUav);
        commandList->SetComputeRootDescriptorTable(25, desc.physicalSignalUavTable);
    }

    const PathTracingShaderConstants constants = {
        desc.throughputThreshold,
        desc.scene.vertexCount,
        desc.scene.indexCount,
        (desc.pixelCenterPrimary ? 1u : 0u) | (desc.denoiserDistanceDiagnostics ? 2u : 0u) |
            (desc.rrTransmissionPrimaryGuide ? 64u : 0u) | (desc.thinTransmissionActive ? 4u : 0u) | (desc.alphaMaskActive ? 8u : 0u) |
            (desc.doubleSidedActive ? 16u : 0u) | (desc.volumeTransmissionActive ? 32u : 0u) |
            ((desc.primaryGlassMaxBounces & 31u) << 8) |
            (desc.rrDistanceGuides ? (1u << 13) : 0u) |
            (desc.writeNrdOnlyGuides ? 0u : (1u << 14)) |
            (desc.classifiedBinaryShadows ? (1u << 15) : 0u) |
            (desc.waterEnabled ? (1u << 16) : 0u) |
            ((desc.rrGlassGuideMode & 127u) << 17) |
            (desc.rrPlanarReflectionPsr ? (1u << 24) : 0u),
        desc.debugOutput,
        desc.environmentEnabled,
        desc.emissiveEnabled,
        desc.samplesPerFrame,
        desc.sampleStartIndex,
        desc.randomSeed,
        desc.previousSampleCount,
        desc.rayTMin,
        desc.rayTMax,
        desc.maxBounces,
        desc.directLightingEnabled,
        desc.shadowEnabled,
        desc.normalBias,
        desc.environmentIntensity,
        desc.russianRouletteMode,
        desc.skyboxEnabled,
        desc.environmentSamplingMode,
        {desc.backgroundColor[0], desc.backgroundColor[1], desc.backgroundColor[2]},
        desc.emissiveTriangleCount,
        desc.emissiveSamplingMode,
    };
    commandList->SetComputeRoot32BitConstants(17, 26, &constants, 0);
    commandList->SetComputeRootShaderResourceView(26, desc.waterTlas);
    commandList->SetComputeRootShaderResourceView(27, desc.waterDensity);
    commandList->SetComputeRootShaderResourceView(28, desc.waterVertices);

    constexpr UINT kThreadGroupSize = 8;
    const UINT dispatchX = (desc.width + kThreadGroupSize - 1) / kThreadGroupSize;
    const UINT dispatchY = (desc.height + kThreadGroupSize - 1) / kThreadGroupSize;
    commandList->Dispatch(dispatchX, dispatchY, 1);
    PIXEndEvent(commandList);
}

} // namespace Engine
