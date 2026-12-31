#ifndef RTPBRSURVEY_THIN_DIRECT_SHADOWS
#define RTPBRSURVEY_THIN_DIRECT_SHADOWS 0
#endif

#ifndef RTPBRSURVEY_CLASSIFIED_PATH_RAYS
#define RTPBRSURVEY_CLASSIFIED_PATH_RAYS 0
#endif

#ifndef RTPBRSURVEY_PT_NATIVE_RADIANCE_ONLY
#define RTPBRSURVEY_PT_NATIVE_RADIANCE_ONLY 0
#endif

#include "Material.hlsli"
#include "RayReconstructionInputConversion.hlsli"
#include "fluid/WaterMeshConfig.h"

RWTexture2D<float4> g_sceneColor : register(u0);
RWTexture2D<float4> g_accumulation : register(u1);
RWTexture2D<float4> g_normalRoughness : register(u2);
RWTexture2D<float> g_viewZ : register(u3);
RWTexture2D<float2> g_motionVectors : register(u4);
RWTexture2D<float4> g_albedo : register(u5);
RWTexture2D<float4> g_diffuseRadianceHitT : register(u6);
RWTexture2D<float4> g_specularRadianceHitT : register(u7);
RWTexture2D<float4> g_currentFrameRadiance : register(u8);
RWTexture2D<float4> g_materialF0Metallic : register(u9);
RWTexture2D<float4> g_stableRadiance : register(u10);
RWTexture2D<float4> g_backgroundRadiance : register(u11);
RWTexture2D<float4> g_secondaryRayData : register(u12);
RWTexture2D<float4> g_physicalDiffuse : register(u13);
RWTexture2D<float4> g_physicalSpecular : register(u14);
RWTexture2D<float4> g_primaryContinuation : register(u15);
RWTexture2D<float4> g_secondarySurfaceDistance : register(u16);
RWTexture2D<float4> g_denoiserDiffuseDirection : register(u17);
RWTexture2D<float4> g_denoiserSpecularDirection : register(u18);
RWTexture2D<float4> g_denoiserDiffuseDistance : register(u19);
RWTexture2D<float4> g_denoiserSpecularDistance : register(u20);
RWTexture2D<float4> g_denoiserPrimaryPosition : register(u21);
RaytracingAccelerationStructure g_tlas : register(t0);
ByteAddressBuffer g_sceneVertices : register(t1);
ByteAddressBuffer g_sceneIndices : register(t2);
ByteAddressBuffer g_instanceData : register(t3);
StructuredBuffer<Material> g_materialData : register(t4);
RaytracingAccelerationStructure g_waterTlas : register(t8);
StructuredBuffer<uint> g_waterDensity : register(t9);
StructuredBuffer<float3> g_waterVertices : register(t10);
ByteAddressBuffer g_meshRanges : register(t5);
TextureCube<float4> g_environmentMap : register(t6);
Texture2D g_texture[] : register(t0, space8);
SamplerState g_sampler : register(s0);

cbuffer CameraCB : register(b0)
{
    float4x4 viewProj;
    float4x4 prevViewProj;
    float4x4 invViewProj;
    float3 cameraPosition;
    float cbPad;
};

cbuffer PathTracingConstants : register(b1)
{
    float throughputThreshold;
    uint vertexCount;
    uint indexCount;
    uint primarySamplingFlags;
    uint debugOutput;
    uint environmentEnabled;
    uint emissiveEnabled;
    uint samplesPerFrame;
    uint sampleStartIndex;
    uint randomSeed;
    float previousSampleCount;
    float rayTMin;
    float rayTMax;
    uint maxBounces;
    uint directLightingEnabled;
    uint shadowEnabled;
    float normalBias;
    float environmentIntensity;
    uint russianRouletteMode;
    uint skyboxEnabled;
    uint environmentSamplingMode;
    float3 backgroundColor;
    uint emissiveTriangleCount;
    uint emissiveSamplingMode;
};

static const uint hitNormalSource = 0;
#include "../Shared/PathTracingVertexExperiment.h"
#define RTPBRSURVEY_PT_VERTEX_LAYOUT 1
#include "SceneRayQuery.hlsli"
#include "PathTracingSampling.hlsli"
#include "ThinTransmission.hlsli"
#include "VolumeTransmission.hlsli"
#include "RoughVolumeTransmission.hlsli"
#include "PathTracingDenoiserSampling.hlsli"
#include "EmissiveTriangleSampling.hlsli"
StructuredBuffer<EmissiveTriangleGpu> g_emissiveTriangles : register(t7);
#include "PathTracingDirectLightAdapter.hlsli"

static const uint kInstanceDataPreviousWorldOffset = 64;
static const uint kEnvironmentColumns = 16;
static const uint kEnvironmentRows = 8;
static const uint kEnvironmentCells = kEnvironmentColumns * kEnvironmentRows;
groupshared float g_environmentCdf[129];

float3 EnvironmentCellDirection(uint cell, float2 offset)
{
    const float z = 1.0 - 2.0 * ((float(cell / kEnvironmentColumns) + offset.y) / kEnvironmentRows);
    const float phi = 2.0 * kPathTracingPi * ((float(cell % kEnvironmentColumns) + offset.x) / kEnvironmentColumns);
    const float radius = sqrt(max(0.0, 1.0 - z * z));
    return float3(radius * cos(phi), radius * sin(phi), z);
}

void BuildEnvironmentDistribution(uint groupIndex)
{
    for (uint cell = groupIndex; cell < kEnvironmentCells; cell += 64)
    {
        const float3 value = g_environmentMap.SampleLevel(g_sampler, EnvironmentCellDirection(cell, 0.5), 0).rgb;
        const float weight = PathTracingLuminance(max(value, 0.0));
        g_environmentCdf[cell + 1] = isfinite(weight) ? min(weight, 1e20) : 0.0;
    }
    GroupMemoryBarrierWithGroupSync();
    if (groupIndex == 0)
    {
        float total = 0.0;
        for (uint cell = 0; cell < kEnvironmentCells; ++cell)
        {
            total += g_environmentCdf[cell + 1];
        }
        g_environmentCdf[0] = 0.0;
        float cumulative = 0.0;
        for (uint cell = 0; cell < kEnvironmentCells; ++cell)
        {
            const float probability = total > 0.0 ?
                0.95 * (g_environmentCdf[cell + 1] / total) + 0.05 / kEnvironmentCells :
                1.0 / kEnvironmentCells;
            cumulative += probability;
            g_environmentCdf[cell + 1] = cumulative;
        }
        g_environmentCdf[kEnvironmentCells] = 1.0;
    }
    GroupMemoryBarrierWithGroupSync();
}

float EnvironmentImportancePdf(float3 direction)
{
    float phi = atan2(direction.y, direction.x);
    if (phi < 0.0)
    {
        phi += 2.0 * kPathTracingPi;
    }
    const uint column = min(uint(phi * (kEnvironmentColumns / (2.0 * kPathTracingPi))), kEnvironmentColumns - 1);
    const uint row = min(uint(saturate(0.5 * (1.0 - direction.z)) * kEnvironmentRows), kEnvironmentRows - 1);
    const uint cell = row * kEnvironmentColumns + column;
    return (g_environmentCdf[cell + 1] - g_environmentCdf[cell]) * (kEnvironmentCells / (4.0 * kPathTracingPi));
}

PathTracingLightSample SampleEnvironmentImportance(float3 randomSample)
{
    uint lower = 0;
    uint upper = kEnvironmentCells;
    while (lower + 1 < upper)
    {
        const uint middle = (lower + upper) / 2;
        if (randomSample.x < g_environmentCdf[middle])
        {
            upper = middle;
        }
        else
        {
            lower = middle;
        }
    }
    const float3 direction = EnvironmentCellDirection(lower, randomSample.yz);
    PathTracingLightSample result = MakePathTracingDirectionalLightSample(direction,
        g_environmentMap.SampleLevel(g_sampler, direction, 0).rgb * environmentIntensity, rayTMax, 1.0, 0u);
    result.directionPdf = (g_environmentCdf[lower + 1] - g_environmentCdf[lower]) *
        (kEnvironmentCells / (4.0 * kPathTracingPi));
    result.isDelta = 0u;
    return result;
}

struct PrimarySurfaceData
{
    float4 normalRoughness;
    float viewZ;
    float2 motionVector;
    float4 albedo;
    float4 materialF0Metallic;
    float4 secondaryRayData;
    float4 primaryContinuation;
    float4 secondarySurfaceDistance;
    float4 denoiserDiffuseDirection;
    float4 denoiserSpecularDirection;
    float4 denoiserDiffuseDistance;
    float4 denoiserSpecularDistance;
    float4 denoiserPrimaryPosition;
    float hitT;
};

PrimarySurfaceData MakeMissPrimarySurfaceData()
{
    PrimarySurfaceData result;
    result.normalRoughness = float4(0.0, 0.0, 0.0, 1.0);
    result.viewZ = 0.0;
    result.motionVector = float2(0.0, 0.0);
    result.albedo = float4(0.0, 0.0, 0.0, 0.0);
    result.materialF0Metallic = 0.0;
    result.secondaryRayData = 0.0;
    result.primaryContinuation = 0.0;
    result.secondarySurfaceDistance = 0.0;
    result.denoiserDiffuseDirection = 0.0;
    result.denoiserSpecularDirection = 0.0;
    result.denoiserDiffuseDistance = 0.0;
    result.denoiserSpecularDistance = 0.0;
    result.denoiserPrimaryPosition = 0.0;
    result.hitT = 0.0;
    return result;
}

float3 TransformObjectPointToPreviousWorld(uint instanceId, float3 objectPosition)
{
    const uint matrixOffset = instanceId * kInstanceDataStride + kInstanceDataPreviousWorldOffset;
    const float4 objectPosition4 = float4(objectPosition, 1.0);
    return float3(dot(objectPosition4, asfloat(g_instanceData.Load4(matrixOffset))),
                  dot(objectPosition4, asfloat(g_instanceData.Load4(matrixOffset + 16))),
                  dot(objectPosition4, asfloat(g_instanceData.Load4(matrixOffset + 32))));
}

float ComputePrimaryViewZ(float3 worldPosition)
{
    float4 farCenter = mul(float4(0.0, 0.0, 1.0, 1.0), invViewProj);
    farCenter.xyz /= farCenter.w;
    const float4 farRight = mul(float4(1.0, 0.0, 1.0, 1.0), invViewProj);
    const float4 farUp = mul(float4(0.0, 1.0, 1.0, 1.0), invViewProj);
    // Lens shift changes the center ray, but not the far plane's view-axis normal.
    const float3 cameraForward = normalize(cross(farRight.xyz / farRight.w - farCenter.xyz,
                                                 farUp.xyz / farUp.w - farCenter.xyz));
    return max(dot(worldPosition - cameraPosition, cameraForward), 0.0);
}

float2 ComputePrimaryMotionVector(float3 worldPosition, float3 objectPosition, uint instanceId)
{
    const float3 previousWorldPosition =
        TransformObjectPointToPreviousWorld(instanceId, objectPosition);
    const float4 currentClipPosition = mul(float4(worldPosition, 1.0), viewProj);
    const float4 previousClipPosition = mul(float4(previousWorldPosition, 1.0), prevViewProj);
    if (abs(currentClipPosition.w) < 0.000001 || abs(previousClipPosition.w) < 0.000001)
    {
        return float2(0.0, 0.0);
    }
    const float2 currentNdc = currentClipPosition.xy / currentClipPosition.w;
    const float2 previousNdc = previousClipPosition.xy / previousClipPosition.w;
    return previousNdc - currentNdc;
}

uint HashUint(uint value)
{
    value ^= value >> 16;
    value *= 0x7feb352du;
    value ^= value >> 15;
    value *= 0x846ca68bu;
    value ^= value >> 16;
    return value;
}

uint MakeRandomState(uint2 pixel, uint sampleIndex)
{
    return HashUint(pixel.x ^ HashUint(pixel.y ^ HashUint(sampleIndex) ^ HashUint(randomSeed + 0x9e3779b9u)));
}

float NextRandom(inout uint state)
{
    state = HashUint(state + 0x9e3779b9u);
    return float(state >> 8) * (1.0 / 16777216.0);
}

RayDesc MakePrimaryRay(uint2 pixel, float2 subpixelPosition, uint2 dimensions)
{
    float2 uv = (float2(pixel) + subpixelPosition) / float2(dimensions);
    float2 clipUv = uv * 2.0 - 1.0;
    clipUv.y = -clipUv.y;

    float4 nearPosition4 = mul(float4(clipUv, 0.0, 1.0), invViewProj);
    float4 farPosition4 = mul(float4(clipUv, 1.0, 1.0), invViewProj);
    float3 nearPosition = nearPosition4.xyz / nearPosition4.w;
    float3 farPosition = farPosition4.xyz / farPosition4.w;

    RayDesc ray;
    ray.Origin = nearPosition;
    ray.Direction = normalize(farPosition - nearPosition);
    ray.TMin = rayTMin;
    ray.TMax = rayTMax;
    return ray;
}

float3 SampleEnvironmentLighting(float3 direction)
{
    if (environmentEnabled == 0)
    {
        return float3(0.0, 0.0, 0.0);
    }
    if (environmentSamplingMode == 1 || environmentSamplingMode == 2 || environmentSamplingMode == 5)
    {
        return environmentIntensity.xxx;
    }
    return g_environmentMap.SampleLevel(g_sampler, direction, 0).rgb * environmentIntensity;
}

float3 SamplePrimaryMiss(float3 direction)
{
    if (skyboxEnabled == 0)
    {
        return backgroundColor.rgb;
    }
    return g_environmentMap.SampleLevel(g_sampler, direction, 0).rgb;
}

static const uint kClassifiedShadowFlag = 1u << 15;

bool RequiresMaterialCandidates()
{
    return (primarySamplingFlags & 60u) != 0;
}

bool AcceptMaterialCandidate(uint instanceId, uint primitiveIndex, float2 barycentric, bool frontFace,
    bool cullBackFaces, bool allowThinBackface)
{
#if RTPBRSURVEY_THIN_DIRECT_SHADOWS
    // A front face without alpha cutouts needs no material-dependent filtering.
    if ((primarySamplingFlags & 8u) == 0 && (frontFace || !cullBackFaces))
    {
        return true;
    }
#endif

    uint i0, i1, i2;
    LoadPrimitiveVertexIndices(primitiveIndex, instanceId, i0, i1, i2);
    const uint materialId = LoadCommittedHitMaterialId(i0, i1, i2, barycentric, instanceId);
    const Material material = g_materialData[materialId];
    if ((material.flags & MaterialFlagAlphaMask) != 0)
    {
        const float2 uv = LoadCommittedHitUv(i0, i1, i2, barycentric) * material.uvScale + material.uvOffset;
        if (!PassMaterialAlphaMask(material, uv))
        {
            return false;
        }
    }
    if (frontFace || !cullBackFaces || (material.flags & MaterialFlagDoubleSided) != 0)
    {
        return true;
    }
    if (allowThinBackface && (material.flags & MaterialFlagThinTransmission) != 0)
    {
        const HitMaterialSample candidate = LoadCommittedHitMaterialSample(i0, i1, i2, barycentric, instanceId);
        return candidate.transmissionFactor * (1.0 - candidate.metallic) > 0.0;
    }
    if (allowThinBackface && (material.flags & MaterialFlagVolumeTransmission) != 0)
    {
        return true;
    }
    return false;
}

float TraceShadow(float3 worldPosition, float3 normal, PathTracingLightSample lightSample, uint rayFlags)
{
    if (shadowEnabled == 0)
    {
        return 1.0;
    }

    RayDesc shadowRay;
    shadowRay.Origin = worldPosition + normal * normalBias;
    shadowRay.Direction = lightSample.direction;
    shadowRay.TMin = rayTMin;
    shadowRay.TMax = lightSample.distance;
    ResolvePathTracingShadowRay(lightSample, shadowRay.Origin, shadowRay.Direction, shadowRay.TMax);
    if (shadowRay.TMax <= shadowRay.TMin)
    {
        return 1.0;
    }

    RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> query;
    // Two-sided binary shadows only filter alpha coverage.
    const bool classifiedBinaryShadow = (primarySamplingFlags & kClassifiedShadowFlag) != 0 && rayFlags == 0;
    const bool materialCandidates = RequiresMaterialCandidates() && !classifiedBinaryShadow;
    const uint flags = materialCandidates ?
        (rayFlags & ~RAY_FLAG_CULL_BACK_FACING_TRIANGLES) | RAY_FLAG_FORCE_NON_OPAQUE : rayFlags;
    query.TraceRayInline(g_tlas, flags, 0xff, shadowRay);
    while (query.Proceed())
    {
        if (query.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE &&
            AcceptMaterialCandidate(query.CandidateInstanceID(),
                ResolveMeshPrimitiveIndex(query.CandidateInstanceID(), query.CandidateGeometryIndex(),
                    query.CandidatePrimitiveIndex()),
                query.CandidateTriangleBarycentrics(), query.CandidateTriangleFrontFace(),
                (rayFlags & RAY_FLAG_CULL_BACK_FACING_TRIANGLES) != 0, false))
        {
            query.CommitNonOpaqueTriangleHit();
        }
    }
    return query.CommittedStatus() == COMMITTED_TRIANGLE_HIT ? 0.0 : 1.0;
}

#if RTPBRSURVEY_THIN_DIRECT_SHADOWS
struct ThinShadowResult
{
    float3 transmittance;
    uint status; // 1: interface budget; 2: unsupported rough/volume; 4: invalid data/advance.
    uint interfaces;
    uint queries;
};

ThinShadowResult TraceThinDirectShadow(float3 worldPosition, float3 normal, PathTracingLightSample lightSample)
{
    ThinShadowResult result = (ThinShadowResult)0;
    result.transmittance = 1.0;
    if (shadowEnabled == 0)
        return result;
    if ((primarySamplingFlags & 4u) == 0)
    {
        result.transmittance = TraceShadow(worldPosition, normal, lightSample, 0).xxx;
        result.queries = 1;
        return result;
    }
    RayDesc ray;
    ray.Origin = worldPosition + normal * normalBias;
    ray.Direction = lightSample.direction;
    ray.TMin = rayTMin;
    ray.TMax = lightSample.distance;
    ResolvePathTracingShadowRay(lightSample, ray.Origin, ray.Direction, ray.TMax);
    if (ray.TMax <= ray.TMin)
        return result;
    // Opacity classification only filters alpha coverage. The closest committed
    // triangle still supplies the material and distance for the next interface.
    const bool forceMaterialCandidates = (primarySamplingFlags & 8u) != 0 &&
        (primarySamplingFlags & kClassifiedShadowFlag) == 0;
    const uint flags = forceMaterialCandidates ? RAY_FLAG_FORCE_NON_OPAQUE : RAY_FLAG_NONE;

    // Sixteen transparent interfaces plus one final query to distinguish a miss
    // from an over-budget seventeenth interface. Candidates are not traversal ordered.
    [loop] for (uint step = 0; step <= 16u; ++step)
    {
        RayQuery<RAY_FLAG_NONE> query;
        query.TraceRayInline(g_tlas, flags, 0xff, ray);
        ++result.queries;
        while (query.Proceed())
        {
            if (query.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE &&
                AcceptMaterialCandidate(query.CandidateInstanceID(),
                    ResolveMeshPrimitiveIndex(query.CandidateInstanceID(), query.CandidateGeometryIndex(),
                        query.CandidatePrimitiveIndex()),
                    query.CandidateTriangleBarycentrics(), query.CandidateTriangleFrontFace(), false, true))
                query.CommitNonOpaqueTriangleHit();
        }
        if (query.CommittedStatus() != COMMITTED_TRIANGLE_HIT)
            return result;
        uint i0, i1, i2;
        const uint instanceId = query.CommittedInstanceID();
        const uint primitiveIndex =
            ResolveMeshPrimitiveIndex(instanceId, query.CommittedGeometryIndex(), query.CommittedPrimitiveIndex());
        LoadPrimitiveVertexIndices(primitiveIndex, instanceId, i0, i1, i2);
        const float2 barycentrics = query.CommittedTriangleBarycentrics();
        const Material material = g_materialData[LoadCommittedHitMaterialId(i0, i1, i2, barycentrics, instanceId)];
        if ((material.flags & MaterialFlagVolumeTransmission) != 0)
        {
            result.status = 2;
            result.transmittance = 0.0;
            return result;
        }
        if ((material.flags & MaterialFlagThinTransmission) == 0)
        {
            result.transmittance = 0.0;
            return result;
        }
        // Only thin transmission needs surface textures to resolve the shadow.
        const float2 uv = LoadCommittedHitUv(i0, i1, i2, barycentrics) * material.uvScale + material.uvOffset;
        const float4 metallicRoughness =
            g_texture[NonUniformResourceIndex(material.metallicRoughnessTexIndex)].SampleLevel(g_sampler, uv, 0);
        const float roughness = saturate(metallicRoughness.g * material.roughnessFactor);
        if (roughness > 0.0 && material.transmissionIor != 1.0)
        {
            result.status = 2;
            result.transmittance = 0.0;
            return result;
        }
        const float metallic = saturate(metallicRoughness.b * material.metallicFactor);
        if (metallic >= 1.0)
        {
            result.transmittance = 0.0;
            return result;
        }
        const float transmissionFactor = saturate(material.transmissionFactor *
            g_texture[NonUniformResourceIndex(material.transmissionTexIndex)].SampleLevel(g_sampler, uv, 0).r);
        if (transmissionFactor <= 0.0)
        {
            result.transmittance = 0.0;
            return result;
        }
        if (result.interfaces == 16u)
        {
            result.status = 1;
            result.transmittance = 0.0;
            return result;
        }
        const float3 transmissionTint = saturate(material.transmissionTint) * SrgbToLinear(
            g_texture[NonUniformResourceIndex(material.transmissionTintTexIndex)].SampleLevel(g_sampler, uv, 0).rgb);
        const float3 geometryNormal = LoadCommittedHitGeometricNormal(i0, i1, i2, query.CommittedObjectToWorld3x4());
        result.transmittance *= EvaluateSmoothThinShadowTransmission(dot(-ray.Direction, geometryNormal),
            material.transmissionIor, transmissionTint, transmissionFactor, metallic);
        ++result.interfaces;
        const float hitT = query.CommittedRayT();
        const float nextT = asfloat(asuint(hitT) + 1u);
        if (!all(isfinite(result.transmittance)) || !isfinite(nextT) || nextT <= hitT)
        {
            result.status = 4;
            result.transmittance = 0.0;
            return result;
        }
        // Advance along the original segment by one representable distance. Do
        // not offset the origin and accidentally skip closely spaced interfaces.
        ray.TMin = nextT;
        if (ray.TMin > ray.TMax || all(result.transmittance == 0.0))
            return result;
    }
    result.status = 1;
    result.transmittance = 0.0;
    return result;
}

#endif

uint FindSampledEmitter(uint instanceId, uint primitiveIndex)
{
    // CPU extraction and CDF compaction preserve (instance, primitive) order.
    uint first = 0;
    uint end = emissiveTriangleCount;
    while (first < end)
    {
        const uint middle = first + (end - first) / 2;
        const EmissiveTriangleGpu emitter = g_emissiveTriangles[middle];
        if (emitter.instanceId < instanceId ||
            (emitter.instanceId == instanceId && emitter.primitiveIndex < primitiveIndex))
        {
            first = middle + 1;
        }
        else if (emitter.instanceId == instanceId && emitter.primitiveIndex == primitiveIndex)
        {
            return middle;
        }
        else
        {
            end = middle;
        }
    }
    return emissiveTriangleCount;
}

float TraceEmitterVisibility(float3 origin, float3 direction, float distance, EmissiveTriangleGpu emitter)
{
    RayDesc shadowRay;
    shadowRay.Origin = origin;
    shadowRay.Direction = direction;
    shadowRay.TMin = rayTMin;
    shadowRay.TMax = min(rayTMax, asfloat(asuint(distance) + 1u));
    RayQuery<RAY_FLAG_NONE> query;
    query.TraceRayInline(g_tlas, RequiresMaterialCandidates() ? RAY_FLAG_FORCE_NON_OPAQUE : RAY_FLAG_CULL_BACK_FACING_TRIANGLES,
        0xff, shadowRay);
    while (query.Proceed())
    {
        if (query.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE &&
            AcceptMaterialCandidate(query.CandidateInstanceID(),
                ResolveMeshPrimitiveIndex(query.CandidateInstanceID(), query.CandidateGeometryIndex(),
                    query.CandidatePrimitiveIndex()),
                query.CandidateTriangleBarycentrics(), query.CandidateTriangleFrontFace(), true, false))
        {
            query.CommitNonOpaqueTriangleHit();
        }
    }
    if (query.CommittedStatus() != COMMITTED_TRIANGLE_HIT)
    {
        return 1.0;
    }
    return query.CommittedInstanceID() == emitter.instanceId &&
        ResolveMeshPrimitiveIndex(emitter.instanceId, query.CommittedGeometryIndex(),
            query.CommittedPrimitiveIndex()) == emitter.primitiveIndex ? 1.0 : 0.0;
}

float4 TraceDenoiserDistance(float3 hitPosition, float3 geometryNormal, float3 direction,
                            float pdf, bool active)
{
    if (!active)
    {
        return float4(0.0, 4.0, 0.0, 0.0);
    }
    if (!isfinite(pdf) || pdf <= 0.0 || !all(isfinite(direction)) || dot(direction, geometryNormal) <= 0.0)
    {
        return float4(0.0, 3.0, 0.0, 0.0);
    }
    RayDesc distanceRay;
    distanceRay.Origin = hitPosition + geometryNormal * normalBias;
    distanceRay.Direction = direction;
    distanceRay.TMin = rayTMin;
    distanceRay.TMax = rayTMax;
    RayQuery<RAY_FLAG_NONE> distanceQuery;
    distanceQuery.TraceRayInline(g_tlas,
        RequiresMaterialCandidates() ? RAY_FLAG_FORCE_NON_OPAQUE : RAY_FLAG_CULL_BACK_FACING_TRIANGLES, 0xff, distanceRay);
    while (distanceQuery.Proceed())
    {
        if (distanceQuery.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE &&
            AcceptMaterialCandidate(distanceQuery.CandidateInstanceID(),
                ResolveMeshPrimitiveIndex(distanceQuery.CandidateInstanceID(),
                    distanceQuery.CandidateGeometryIndex(), distanceQuery.CandidatePrimitiveIndex()),
                distanceQuery.CandidateTriangleBarycentrics(), distanceQuery.CandidateTriangleFrontFace(), true, false))
        {
            distanceQuery.CommitNonOpaqueTriangleHit();
        }
    }
    if (distanceQuery.CommittedStatus() != COMMITTED_TRIANGLE_HIT)
    {
        return float4(0.0, 2.0, distanceRay.TMax, 0.0);
    }
    const float hitT = distanceQuery.CommittedRayT();
    const float surfaceDistance = length((distanceRay.Origin - hitPosition) + direction * hitT);
    return float4(surfaceDistance, 1.0, hitT, 0.0);
}

void MakeDenoiserDistanceInputs(uint2 pixel, uint sampleIndex, float3 hitPosition,
                               float3 normal, float3 geometryNormal, float3 view,
                               HitMaterialSample material, bool writeNrdOnlyGuides, inout PrimarySurfaceData surface)
{
    float3 tangent, bitangent;
    surface.denoiserPrimaryPosition = float4(hitPosition, 1.0);
    BuildPathTracingTangentFrame(normal, tangent, bitangent);
    const float3 localView = float3(dot(view, tangent), dot(view, bitangent), dot(view, normal));
    uint specularState = HashUint(MakeRandomState(pixel, sampleIndex) ^ 0x63d83595u);
    const float specularU = NextRandom(specularState);
    const float specularV = NextRandom(specularState);
    const float2 specularSample = float2(specularU, specularV);
    const float3 localHalf = SampleDenoiserGgxVisibleNormal(specularSample, material.roughness, localView);
    const float halfPdf = DenoiserGgxVisibleNormalPdf(localHalf, material.roughness, localView);
    const float3 localSpecular = halfPdf > 0.0 ? reflect(-localView, localHalf) : float3(0.0, 0.0, 0.0);
    const float specularPdf = halfPdf > 0.0 && localSpecular.z > 0.0 ?
        halfPdf / (4.0 * dot(localView, localHalf)) : 0.0;
    const float3 specularDirection = halfPdf > 0.0 ?
        normalize(tangent * localSpecular.x + bitangent * localSpecular.y + normal * localSpecular.z) : float3(0.0, 0.0, 0.0);
    if (writeNrdOnlyGuides)
    {
        surface.denoiserSpecularDirection = float4(specularDirection, specularPdf);
        uint diffuseState = HashUint(MakeRandomState(pixel, sampleIndex) ^ 0xa511e9b3u);
        const float diffuseU = NextRandom(diffuseState);
        const float diffuseV = NextRandom(diffuseState);
        const float2 diffuseSample = float2(diffuseU, diffuseV);
        const float3 localDiffuse = SampleDenoiserCosineDirection(diffuseSample);
        const float3 diffuseDirection = normalize(tangent * localDiffuse.x + bitangent * localDiffuse.y + normal * localDiffuse.z);
        const float diffusePdf = localDiffuse.z / kDenoiserSamplingPi;
        surface.denoiserDiffuseDirection = float4(diffuseDirection, diffusePdf);
        const bool diffuseActive = material.metallic < 1.0 && any(material.albedo > 0.0);
        surface.denoiserDiffuseDistance = TraceDenoiserDistance(hitPosition, geometryNormal, diffuseDirection, diffusePdf, diffuseActive);
    }
    // Schlick Fresnel can be nonzero at grazing angles even when F0 is zero.
    const bool specularActive = true;
    surface.denoiserSpecularDistance = TraceDenoiserDistance(hitPosition, geometryNormal, specularDirection, specularPdf, specularActive);
}

void TracePathCandidates(inout RayQuery<RAY_FLAG_NONE> query, RayDesc ray, uint rayFlags,
    uint volumeInstance, uint volumePreviousPrimitive)
{
    query.TraceRayInline(g_tlas, rayFlags, 0xff, ray);
    while (query.Proceed())
    {
        if (query.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE)
        {
            const uint candidateInstance = query.CandidateInstanceID();
            const uint candidatePrimitive = ResolveMeshPrimitiveIndex(
                candidateInstance, query.CandidateGeometryIndex(), query.CandidatePrimitiveIndex());
            bool volumeSelfHit = false;
            if (volumeInstance != 0xffffffffu && candidateInstance == volumeInstance)
            {
                volumeSelfHit = candidatePrimitive == volumePreviousPrimitive;
                if (!volumeSelfHit)
                {
                    uint candidate0, candidate1, candidate2;
                    LoadPrimitiveVertexIndices(candidatePrimitive, volumeInstance, candidate0, candidate1, candidate2);
                    const float3 candidateNormal = LoadCommittedHitGeometricNormal(candidate0, candidate1, candidate2,
                        query.CandidateObjectToWorld3x4());
                    volumeSelfHit = dot(candidateNormal, ray.Direction) <= 0.0;
                }
            }
            if (!volumeSelfHit && AcceptMaterialCandidate(candidateInstance, candidatePrimitive,
                query.CandidateTriangleBarycentrics(), query.CandidateTriangleFrontFace(), true, true))
            {
                query.CommitNonOpaqueTriangleHit();
            }
        }
    }
}

struct RrGlassEndpoint
{
    float3 position;
    float3 normal;
    float roughness;
    float3 diffuse;
    float3 specular;
    float distance;
    bool valid;
};

RrGlassEndpoint TraceRrGlassEndpoint(float3 position, float3 paneNormal, float3 direction, bool reflection)
{
    RrGlassEndpoint endpoint = (RrGlassEndpoint)0;
    RayDesc ray;
    ray.Origin = position + paneNormal * (reflection ? normalBias : -normalBias);
    ray.Direction = direction;
    ray.TMin = rayTMin;
    ray.TMax = rayTMax;
    // A window can have several thin sheets. Continue through them before
    // choosing the opaque endpoint for the guide.
    [loop] for (uint sheet = 0; sheet < 5; ++sheet)
    {
        RayQuery<RAY_FLAG_NONE> query;
        TracePathCandidates(query, ray, RAY_FLAG_FORCE_NON_OPAQUE, 0xffffffffu, 0xffffffffu);
        if (query.CommittedStatus() != COMMITTED_TRIANGLE_HIT)
        {
            return endpoint;
        }

        const uint instanceId = query.CommittedInstanceID();
        const uint primitiveIndex =
            ResolveMeshPrimitiveIndex(instanceId, query.CommittedGeometryIndex(), query.CommittedPrimitiveIndex());
        uint i0, i1, i2;
        LoadPrimitiveVertexIndices(primitiveIndex, instanceId, i0, i1, i2);
        const float2 barycentrics = query.CommittedTriangleBarycentrics();
        const HitMaterialSample material = LoadCommittedHitMaterialSample(i0, i1, i2, barycentrics, instanceId);
        if ((material.flags & MaterialFlagVolumeTransmission) != 0)
        {
            return endpoint;
        }
        if ((material.flags & MaterialFlagThinTransmission) != 0 && material.transmissionFactor > 0.0)
        {
            if (material.roughness != 0.0 || material.transmissionFactor != 1.0 || material.metallic != 0.0)
            {
                return endpoint;
            }
            ray.Origin += direction * (query.CommittedRayT() + normalBias);
            continue;
        }

        const float3x4 transform = query.CommittedObjectToWorld3x4();
        const float3 vertexNormal = LoadCommittedHitVertexNormal(i0, i1, i2, barycentrics, transform);
        float3 normal = LoadCommittedHitShadingNormal(i0, i1, i2, barycentrics, transform, vertexNormal, material);
        normal = dot(normal, direction) > 0.0 ? -normal : normal;
        const PathTracingBrdfMaterial brdf =
            MakePathTracingMetallicRoughness(material.albedo, material.metallic, material.roughness);
        endpoint.diffuse = material.albedo * (1.0 - material.metallic);
        float3 f0 = brdf.f0;
        endpoint.roughness = material.roughness;
        if ((material.flags & MaterialFlagSpecularGlossiness) != 0)
        {
            const Material source = g_materialData[material.materialId];
            float4 specularGlossiness = 1.0;
            if (source.specularGlossinessTexIndex != 0xffffffffu)
            {
                specularGlossiness = g_texture[NonUniformResourceIndex(source.specularGlossinessTexIndex)]
                    .SampleLevel(g_sampler, material.uv, 0);
            }
            f0 = source.specularFactor * SrgbToLinear(specularGlossiness.rgb);
            endpoint.diffuse = material.albedo * (1.0 - max(f0.x, max(f0.y, f0.z)));
            endpoint.roughness = 1.0 - source.glossinessFactor * specularGlossiness.a;
        }
        endpoint.specular = saturate(RrSpecularAlbedo(f0, endpoint.roughness * endpoint.roughness, dot(normal, -direction)));
        endpoint.position = ray.Origin + direction * query.CommittedRayT();
        endpoint.distance = length(endpoint.position - position);
        endpoint.normal = reflection ? reflect(normal, paneNormal) : normal;
        if (reflection)
        {
            endpoint.position = position + reflect(endpoint.position - position, paneNormal);
        }
        endpoint.valid = endpoint.distance > 0.0 && all(isfinite(endpoint.normal));
        return endpoint;
    }
    return endpoint;
}

void MakeRrGlassGuides(float3 position, float3 paneNormal, float3 incident, float ior,
                       float3 tint, uint mode, inout PrimarySurfaceData surface)
{
    const RrGlassEndpoint reflected = TraceRrGlassEndpoint(position, paneNormal, reflect(incident, paneNormal), true);
    const RrGlassEndpoint transmitted = TraceRrGlassEndpoint(position, paneNormal, incident, false);
    if (!reflected.valid && !transmitted.valid)
    {
        return;
    }

    // Keep these weights identical in both modes to isolate depth and motion.
    const float fresnel = ThinTransmissionFresnel(dot(-incident, paneNormal), ior);
    const float transmission = (1.0 - fresnel) * dot(saturate(tint), float3(0.2126, 0.7152, 0.0722));
    const float reflectionWeight = !reflected.valid ? 0.0 : !transmitted.valid ? 1.0 :
        (fresnel + 0.05) / (fresnel + transmission + 0.1);
    const float3 normal = lerp(transmitted.normal, reflected.normal, reflectionWeight);
    if (dot(normal, normal) < 1e-6)
    {
        return;
    }

    // Bistro's pane and its endpoints are stationary in world space.
    const bool useReflection = reflected.valid && ((mode & 3u) == 1 || !transmitted.valid);
    const float3 virtualPosition = useReflection ? reflected.position : transmitted.position;
    const float4 currentClip = mul(float4(virtualPosition, 1.0), viewProj);
    const float4 previousClip = mul(float4(virtualPosition, 1.0), prevViewProj);
    const float depth = ComputePrimaryViewZ(virtualPosition);
    if (!all(isfinite(currentClip)) || !all(isfinite(previousClip)) ||
        currentClip.w <= 1e-6 || previousClip.w <= 1e-6 || !isfinite(depth) || depth <= 0.0)
    {
        return;
    }

    const float2 motion = previousClip.xy / previousClip.w - currentClip.xy / currentClip.w;
    // The ablation keeps the same endpoints and reprojection guides.
    if ((mode & 8u) == 0)
    {
        surface.normalRoughness.xyz = normalize(normal);
    }
    if ((mode & 16u) == 0)
    {
        surface.normalRoughness.w = saturate(lerp(transmitted.roughness, reflected.roughness, reflectionWeight));
    }
    if ((mode & 4u) != 0)
    {
        // Preserve the pane's base color. Pack its normal and scalar dielectric F0
        // so RR conversion can evaluate its original albedo with the same view vector.
        surface.materialF0Metallic = float4(saturate(paneNormal * 0.5 + 0.5),
            0.5 + 0.25 * surface.materialF0Metallic.x);
    }
    else
    {
        surface.albedo = float4(saturate(lerp(transmitted.diffuse, reflected.diffuse, reflectionWeight)), 1.0);
        surface.materialF0Metallic = float4(lerp(transmitted.specular, reflected.specular, reflectionWeight), 1.0);
    }
    surface.denoiserSpecularDistance = float4(depth, motion, reflected.valid ? -reflected.distance : -1e-6);
}

static const uint kRrGlassSplitProfile = 32u;
static const uint kRrGlassMaxForks = 2u;

struct RrGlassPath
{
    RayDesc ray;
    float3 throughput;
    float3x3 imageTransform;
    float travel;
    float probability;
    uint nextBounce;
    uint firstEvent;
    uint rng;
    bool cameraThroughSheets;
};

struct RrGlassLayer
{
    float3 position;
    float3 normal;
    float3 diffuse;
    float3 specular;
    float roughness;
    float throughput;
    float travel;
    uint firstEvent;
};

float3x3 RrGlassMirrorTransform(float3 normal)
{
    return float3x3(reflect(float3(1, 0, 0), normal), reflect(float3(0, 1, 0), normal),
                   reflect(float3(0, 0, 1), normal));
}

void BakeRrGlassSplitGuides(RrGlassLayer layers[3], uint count, bool preferReflection,
                           inout PrimarySurfaceData surface)
{
    if (count == 0)
    {
        return;
    }

    const uint desiredEvent = preferReflection ? 1u : 2u;
    uint dominant = 0;
    uint reflected = 0;
    bool hasReflection = false;
    float totalThroughput = 0.0;
    for (uint index = 0; index < count; ++index)
    {
        const RrGlassLayer layer = layers[index];
        totalThroughput += layer.throughput;
        const bool preferred = layer.firstEvent == desiredEvent;
        const bool previousPreferred = layers[dominant].firstEvent == desiredEvent;
        if ((preferred && !previousPreferred) ||
            (preferred == previousPreferred && layer.throughput > layers[dominant].throughput))
        {
            dominant = index;
        }
        if (layer.firstEvent == 1 && (!hasReflection || layer.throughput > layers[reflected].throughput))
        {
            reflected = index;
            hasReflection = true;
        }
    }

    // RTXPT's guide baker weights the base plane by residual throughput,
    // adds an equalization term, and biases toward the dominant layer.
    const float paneWeight = saturate(1.0 - totalThroughput) * 0.20 + 0.01;
    float3 normal = surface.normalRoughness.xyz * paneWeight;
    float roughness = surface.normalRoughness.w * paneWeight;
    float3 diffuse = 0.0;
    float3 specular = 0.0;
    float sumWeight = paneWeight;
    for (uint index = 0; index < count; ++index)
    {
        const RrGlassLayer layer = layers[index];
        const float weight = layer.throughput * 0.20 + 0.01 + (index == dominant ? 0.05 : 0.0);
        normal += layer.normal * weight;
        roughness += layer.roughness * weight;
        diffuse += layer.diffuse * weight;
        specular += layer.specular * weight;
        sumWeight += weight;
    }

    const float3 position = layers[dominant].position;
    const float4 currentClip = mul(float4(position, 1.0), viewProj);
    const float4 previousClip = mul(float4(position, 1.0), prevViewProj);
    const float depth = ComputePrimaryViewZ(position);
    if (!all(isfinite(currentClip)) || !all(isfinite(previousClip)) ||
        currentClip.w <= 1e-6 || previousClip.w <= 1e-6 || !isfinite(depth) || depth <= 0.0 ||
        dot(normal, normal) < 1e-6)
    {
        return;
    }

    surface.normalRoughness = float4(normalize(normal), saturate(roughness / sumWeight));
    surface.albedo = float4(saturate(diffuse / sumWeight), 1.0);
    surface.materialF0Metallic = float4(saturate(specular / sumWeight), 1.0);
    const float2 motion = previousClip.xy / previousClip.w - currentClip.xy / currentClip.w;
    const float hitDistance = hasReflection ? max(layers[reflected].travel - surface.hitT, rayTMin) : 1e-6;
    surface.denoiserSpecularDistance = float4(depth, motion, -hitDistance);
}

float WaterNode(int3 p)
{
    const int3 dimensions = int3(g_waterDensity[0], g_waterDensity[1], g_waterDensity[2]);
    if (any(p < 0) || any(p >= dimensions))
        return 0;
    return g_waterDensity[WATER_DENSITY_HEADER_UINTS + p.x + dimensions.x * (p.y + dimensions.y * p.z)] / 1024.0;
}
float WaterField(float3 world)
{
    const float3 offset = asfloat(uint3(g_waterDensity[4], g_waterDensity[5], g_waterDensity[6]));
    float3 p = (world + offset) / asfloat(g_waterDensity[3]) + 1;
    int3 base = int3(floor(p));
    float3 f = frac(p);
    float value = 0;
    [unroll] for (uint i = 0; i < 8; ++i)
    {
        int3 offset = int3(i & 1, (i >> 1) & 1, (i >> 2) & 1);
        float3 w = lerp(1 - f, f, float3(offset));
        value += WaterNode(base + offset) * w.x * w.y * w.z;
    }
    return value;
}
float3 WaterNormal(float3 p)
{
    const float e = asfloat(g_waterDensity[3]) * 0.5;
    float3 gradient = float3(WaterField(p + float3(e, 0, 0)) - WaterField(p - float3(e, 0, 0)),
                             WaterField(p + float3(0, e, 0)) - WaterField(p - float3(0, e, 0)),
                             WaterField(p + float3(0, 0, e)) - WaterField(p - float3(0, 0,e)));
    return dot(gradient, gradient) > 1e-10 ? -normalize(gradient) : float3(0,1,0);
}

float3 TracePath(uint2 pixel,
                 inout uint randomState,
                 uint2 dimensions,
                 uint distanceSampleIndex,
                 bool captureDenoiserDistances,
                 out PrimarySurfaceData primarySurface,
                 out float3 diffuseRadiance,
                 out float3 specularRadiance,
                 out float3 stableRadiance,
                 out float3 backgroundRadiance,
                 out float3 physicalDiffuse,
                 out float3 physicalSpecular)
{
    primarySurface = MakeMissPrimarySurfaceData();
    diffuseRadiance = 0.0;
    specularRadiance = 0.0;
    stableRadiance = 0.0;
    backgroundRadiance = 0.0;
    physicalDiffuse = 0.0;
    physicalSpecular = 0.0;
    float3 primaryDiffuseFraction = 0.0;
    float3 primarySpecularFraction = 0.0;
    float3 primaryContinuationOriginOffset = 0.0;
    const float2 randomSubpixelPosition = float2(NextRandom(randomState), NextRandom(randomState));
    const float2 subpixelPosition = (primarySamplingFlags & 1u) != 0 ? float2(0.5, 0.5) : randomSubpixelPosition;
    const RayDesc primaryRay = MakePrimaryRay(pixel, subpixelPosition, dimensions);
    RayDesc ray = primaryRay;
    float3 radiance = 0.0;
    float3 throughput = 1.0;
    bool primarySpecularPath = false;
    uint thinPrimaryEvent = 0;
    bool primaryTransmission = false;
    float primaryTransmissionFraction = 0.0;
    float previousBsdfPdf = 0.0;
    float previousEnvironmentPdf = 0.0;
    bool previousEmissiveNeeActive = false;
    bool previousEnvironmentNeeActive = false;
    bool cameraThroughThinSheets = true;
    bool insideWater = false;
    uint volumeInstance = 0xffffffffu;
    uint volumePreviousPrimitive = 0xffffffffu;
    float volumeIor = 1.0;
    VolumeAbsorptionParameters volumeAbsorption;
    volumeAbsorption.attenuationColor = 1.0;
    volumeAbsorption.attenuationDistance = asfloat(0x7f800000u);
    float3 volumeTransmittance = 1.0;
    float3 volumeSegmentOrigin = 0.0;
    float volumeEntries = 0.0;
    float volumeExits = 0.0;
    float volumeDistance = 0.0;
    float volumeInternalReflections = 0.0;
    uint volumeError = 0;
#if RTPBRSURVEY_THIN_DIRECT_SHADOWS
    uint thinShadowStatus = 0;
    uint thinShadowInterfaces = 0;
    uint thinShadowQueries = 0;
#endif
    float3 volumeOutgoingDirection = 0.0;
    float3 volumeExitPosition = 0.0;
    const bool emissiveNeeEnabled = emissiveSamplingMode >= 1 && emissiveEnabled != 0 &&
        shadowEnabled != 0 && emissiveTriangleCount != 0;
    const bool environmentMisEnabled = environmentSamplingMode >= 5 && shadowEnabled != 0;

    const uint rrGlassGuideMode = (primarySamplingFlags >> 17) & 127u;
    const uint glassForkBudget = (rrGlassGuideMode & 64u) != 0 ? 1u : kRrGlassMaxForks;
    const bool splitProfile = (rrGlassGuideMode & kRrGlassSplitProfile) != 0;
    const bool splitColor = splitProfile && (primarySamplingFlags & (1u << 16)) == 0 &&
        (debugOutput == 3 || (debugOutput >= 14 && debugOutput <= 16));
    const bool bakeSplitGuides = splitColor && captureDenoiserDistances && (primarySamplingFlags & 64u) != 0;
    RrGlassPath pendingPaths[kRrGlassMaxForks];
    RrGlassLayer glassLayers[kRrGlassMaxForks + 1];
    uint queuedPaths = 0;
    uint forkCount = 0;
    uint layerCount = 0;
    uint startBounce = 0;
    bool didSplitPrefix = false;
    bool exploringDeltaPrefix = false;
    float travel = 0.0;
    float branchProbability = 1.0;
    float3x3 imageTransform = float3x3(1, 0, 0, 0, 1, 0, 0, 0, 1);
    float3 reflectionRadiance = 0.0;
    float3 transmissionRadiance = 0.0;
    float3 paneRadiance = 0.0;
    float3 layerRadianceStart = 0.0;

    uint bounceLimit = max(maxBounces, 1u);
    [loop] for (;;)
    {
        [loop] for (uint bounce = startBounce; bounce < bounceLimit; ++bounce)
        {
            const bool thinScene = (primarySamplingFlags & 4u) != 0;
            RayQuery<RAY_FLAG_NONE> query;
            const uint defaultRayFlags = RequiresMaterialCandidates() ?
                RAY_FLAG_FORCE_NON_OPAQUE : RAY_FLAG_CULL_BACK_FACING_TRIANGLES;
#if RTPBRSURVEY_CLASSIFIED_PATH_RAYS
            const bool useClassifiedPath = volumeInstance == 0xffffffffu && defaultRayFlags == RAY_FLAG_FORCE_NON_OPAQUE;
            uint rayFlags = useClassifiedPath ? RAY_FLAG_NONE : defaultRayFlags;
            [loop] for (uint attempt = 0; attempt < 2; ++attempt)
            {
                TracePathCandidates(query, ray, rayFlags, volumeInstance, volumePreviousPrimitive);
                if (!useClassifiedPath || attempt != 0 || query.CommittedStatus() != COMMITTED_TRIANGLE_HIT ||
                    query.CommittedTriangleFrontFace())
                {
                    break;
                }

                // A committed opaque back face still needs the same material acceptance test.
                const uint instanceId = query.CommittedInstanceID();
                const uint primitiveIndex = ResolveMeshPrimitiveIndex(
                    instanceId, query.CommittedGeometryIndex(), query.CommittedPrimitiveIndex());
                if (AcceptMaterialCandidate(instanceId, primitiveIndex, query.CommittedTriangleBarycentrics(),
                        false, true, true))
                {
                    break;
                }

                // Re-run the full interval so the original candidate order and sidedness rules apply.
                rayFlags = defaultRayFlags;
            }
#else
            TracePathCandidates(query, ray, defaultRayFlags, volumeInstance, volumePreviousPrimitive);
#endif

            if ((primarySamplingFlags & (1u << 16)) != 0)
            {
                RayDesc waterRay = ray;
                if (query.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
                    waterRay.TMax = min(waterRay.TMax, query.CommittedRayT());
                RayQuery<RAY_FLAG_FORCE_OPAQUE> waterQuery;
                waterQuery.TraceRayInline(g_waterTlas, RAY_FLAG_NONE, 255, waterRay);
                while (waterQuery.Proceed()) {}
                const bool waterHit = waterQuery.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
                if (insideWater)
                    throughput *= exp(-float3(2.5, 0.7, 0.25) *
                        (waterHit ? waterQuery.CommittedRayT() : waterRay.TMax));
                if (waterHit)
                {
                    const float3 position = ray.Origin + ray.Direction * waterQuery.CommittedRayT();
                    const uint waterVertex = waterQuery.CommittedPrimitiveIndex() * 3;
                    const float3 a = g_waterVertices[waterVertex];
                    const float3 b = g_waterVertices[waterVertex + 1];
                    const float3 c = g_waterVertices[waterVertex + 2];
                    float3 normal = WaterNormal(position);
                    float3 geometric = cross(b - a, c - a);
                    geometric = dot(geometric, geometric) > 1e-16 ? normalize(geometric) : normal;
                    if (dot(geometric, ray.Direction) > 0)
                        geometric = -geometric;
                    if (dot(normal, geometric) < 0)
                        normal = -normal;
                    if (dot(normal, ray.Direction) >= 0)
                        normal = geometric;
                    if (bounce == 0)
                    {
                        primarySurface.normalRoughness = float4(normal, 0.0);
                        primarySurface.viewZ = ComputePrimaryViewZ(position);
                        primarySurface.albedo = float4(1, 1, 1, 1);
                        primarySurface.materialF0Metallic = float4(0.0204, 0.0204, 0.0204, 0);
                        primarySurface.hitT = waterQuery.CommittedRayT();
                        primarySpecularPath = true;
                        primarySpecularFraction = 1;
                    }
                    cameraThroughThinSheets = false;
                    const float eta = insideWater ? 1.333 : 1.0 / 1.333;
                    float3 transmitted = refract(ray.Direction, normal, eta);
                    float3 reflected = reflect(ray.Direction, normal);
                    // Shading normals may not send a ray through the wrong triangle side.
                    if (dot(reflected, geometric) <= 0 ||
                        (dot(transmitted, transmitted) > 1e-8 && dot(transmitted, geometric) >= 0))
                    {
                        normal = geometric;
                        transmitted = refract(ray.Direction, normal, eta);
                        reflected = reflect(ray.Direction, normal);
                    }
                    const float fresnel = 0.0204 + 0.9796 * pow(1 - saturate(dot(-ray.Direction, normal)), 5);
                    const bool reflectPath = dot(transmitted, transmitted) < 1e-8 || NextRandom(randomState) < fresnel;
                    if (reflectPath)
                        ray.Direction = reflected;
                    else
                    {
                        ray.Direction = normalize(transmitted);
                        insideWater = !insideWater;
                        primaryTransmission = true;
                    }
                    // Offset across the real triangle, with a small bias to retain thin films.
                    ray.Origin = position + geometric * (reflectPath ? 0.00015 : -0.00015);
                    ray.TMin = 0.00005;
                    ray.TMax = rayTMax;
                    previousEnvironmentNeeActive = false;
                    previousEmissiveNeeActive = false;
                    continue;
                }
            }

            if (bounce == 1 && startBounce == 0)
            {
                const bool secondaryHit = query.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
                primarySurface.secondaryRayData = float4(
                    secondaryHit ? query.CommittedRayT() : ray.TMax,
                    primaryTransmission ? 3.0 : (primarySpecularPath ? 2.0 : 1.0),
                    secondaryHit ? 1.0 : 2.0,
                    primaryTransmissionFraction);
                const float surfaceDistance = secondaryHit ?
                    length(primaryContinuationOriginOffset + ray.Direction * query.CommittedRayT()) : 0.0;
                primarySurface.secondarySurfaceDistance = float4(surfaceDistance, secondaryHit ? 1.0 : 2.0, 0.0, 0.0);
            }

            if (query.CommittedStatus() != COMMITTED_TRIANGLE_HIT)
            {
                if (volumeInstance != 0xffffffffu)
                {
                    volumeError = 1;
                    break;
                }
                float3 missRadiance = cameraThroughThinSheets ? SamplePrimaryMiss(ray.Direction) : SampleEnvironmentLighting(ray.Direction);
                if (bounce > 0 && previousEnvironmentNeeActive && environmentSamplingMode >= 2)
                {
                    missRadiance *= environmentMisEnabled ?
                        PathTracingPowerHeuristic(previousBsdfPdf, previousEnvironmentPdf) : 0.0;
                }
                const float3 contribution = throughput * missRadiance;
                radiance += contribution;
                physicalDiffuse += primaryDiffuseFraction * contribution;
                physicalSpecular += primarySpecularFraction * contribution;
                if (bounce == 0)
                {
                    backgroundRadiance = contribution;
                }
                if (bounce > 0)
                {
                    if (primarySpecularPath)
                    {
                        specularRadiance += contribution;
                    }
                    else
                    {
                        diffuseRadiance += contribution;
                    }
                }
                break;
            }

            uint index0;
            uint index1;
            uint index2;
            const uint instanceId = query.CommittedInstanceID();
            const uint primitiveIndex =
                ResolveMeshPrimitiveIndex(instanceId, query.CommittedGeometryIndex(), query.CommittedPrimitiveIndex());
            const float2 barycentric = query.CommittedTriangleBarycentrics();
            LoadPrimitiveVertexIndices(primitiveIndex, instanceId, index0, index1, index2);

            const float3x4 objectToWorld = query.CommittedObjectToWorld3x4();
            float3 geometryNormal = LoadCommittedHitGeometricNormal(index0, index1, index2, objectToWorld);
            const bool volumeEntering = dot(geometryNormal, ray.Direction) < 0.0;
            float3 vertexNormal =
                LoadCommittedHitVertexNormal(index0, index1, index2, barycentric, objectToWorld);
            HitMaterialSample hitMaterial =
                LoadCommittedHitMaterialSample(index0, index1, index2, barycentric, instanceId);
            PathTracingBrdfMaterial brdfMaterial =
                MakePathTracingMetallicRoughness(hitMaterial.albedo, hitMaterial.metallic, hitMaterial.roughness);
            if ((hitMaterial.flags & MaterialFlagSpecularGlossiness) != 0)
            {
                const Material source = g_materialData[hitMaterial.materialId];
                float4 specularGlossiness = 1.0;
                if (source.specularGlossinessTexIndex != 0xffffffffu)
                {
                    specularGlossiness = g_texture[NonUniformResourceIndex(source.specularGlossinessTexIndex)]
                        .SampleLevel(g_sampler, hitMaterial.uv, 0);
                }
                brdfMaterial.specularGlossiness = true;
                brdfMaterial.f0 = source.specularFactor * SrgbToLinear(specularGlossiness.rgb);
                brdfMaterial.diffuseColor = hitMaterial.albedo *
                    (1.0 - max(brdfMaterial.f0.r, max(brdfMaterial.f0.g, brdfMaterial.f0.b)));
                hitMaterial.roughness = 1.0 - source.glossinessFactor * specularGlossiness.a;
                brdfMaterial.roughness = hitMaterial.roughness;
            }
            if (dot(geometryNormal, ray.Direction) > 0.0)
            {
                geometryNormal = -geometryNormal;
            }
            if (dot(vertexNormal, geometryNormal) < 0.0)
            {
                vertexNormal = -vertexNormal;
            }
            float3 hitNormal = LoadCommittedHitShadingNormal(index0,
                                                             index1,
                                                             index2,
                                                             barycentric,
                                                             objectToWorld,
                                                             vertexNormal,
                                                             hitMaterial);
            hitNormal = dot(hitNormal, geometryNormal) >= 0.0 ? hitNormal : -hitNormal;
            const float3 hitPosition = ray.Origin + ray.Direction * query.CommittedRayT();
            const bool volumeBoundary = (hitMaterial.flags & MaterialFlagVolumeTransmission) != 0;
            if (volumeInstance != 0xffffffffu)
            {
                if (!volumeBoundary || instanceId != volumeInstance || volumeEntering)
                {
                    volumeError = 2;
                    break;
                }
                const float segmentLength = length(hitPosition - volumeSegmentOrigin);
                const VolumeAttenuation attenuation = EvaluateVolumeAttenuation(volumeAbsorption.attenuationColor,
                    volumeAbsorption.attenuationDistance, segmentLength);
                if (!attenuation.valid)
                {
                    volumeError = 6;
                    break;
                }
                volumeDistance += segmentLength;
                volumeTransmittance *= attenuation.transmittance;
                throughput *= attenuation.transmittance;
            }

            travel += query.CommittedRayT();
            const bool unlit = (hitMaterial.flags & MaterialFlagUnlit) != 0;
            const bool canSplitDelta = splitColor && (bounce == 0 || exploringDeltaPrefix) &&
                !unlit && !volumeBoundary && volumeInstance == 0xffffffffu &&
                (hitMaterial.flags & MaterialFlagThinTransmission) != 0 &&
                hitMaterial.transmissionFactor == 1.0 && hitMaterial.metallic == 0.0 &&
                (hitMaterial.roughness == 0.0 || hitMaterial.transmissionIor == 1.0);
            const float splitFresnel = canSplitDelta ?
                ThinTransmissionFresnel(dot(-ray.Direction, geometryNormal), hitMaterial.transmissionIor) : 0.0;
            // One continuation can advance in-place. Only two-way splits consume a queue slot.
            const bool forkBoth = splitFresnel > 0.0 && splitFresnel < 1.0;
            const bool followDelta = canSplitDelta && (!forkBoth || forkCount < glassForkBudget);

            if (exploringDeltaPrefix && !followDelta)
            {
                if (bakeSplitGuides)
                {
                    RrGlassLayer layer;
                    layer.position = primaryRay.Origin + primaryRay.Direction * travel;
                    layer.normal = normalize(mul(imageTransform, hitNormal));
                    layer.roughness = hitMaterial.roughness;
                    layer.diffuse = brdfMaterial.specularGlossiness ? brdfMaterial.diffuseColor :
                        hitMaterial.albedo * (1.0 - hitMaterial.metallic);
                    layer.specular = RrSpecularAlbedo(brdfMaterial.f0, layer.roughness * layer.roughness,
                        dot(hitNormal, -ray.Direction));
                    layer.throughput = saturate(dot(throughput, float3(0.2126, 0.7152, 0.0722)));
                    layer.travel = travel;
                    layer.firstEvent = thinPrimaryEvent;
                    glassLayers[layerCount++] = layer;
                }
                exploringDeltaPrefix = false;
            }

            if (bounce == 0)
            {
                const float barycentric0 = 1.0 - barycentric.x - barycentric.y;
                const float3 objectPosition =
                    LoadSceneVertexPosition(index0) * barycentric0 +
                    LoadSceneVertexPosition(index1) * barycentric.x +
                    LoadSceneVertexPosition(index2) * barycentric.y;
                const bool pureGlass = (primarySamplingFlags & 64u) != 0 && hitMaterial.metallic == 0.0 &&
                    (volumeBoundary || ((hitMaterial.flags & MaterialFlagThinTransmission) != 0 &&
                                        hitMaterial.transmissionFactor == 1.0));
                const uint primaryGlassMaxBounces = (primarySamplingFlags >> 8) & 31u;
                if (primaryGlassMaxBounces > bounceLimit && hitMaterial.metallic == 0.0 &&
                    (volumeBoundary || ((hitMaterial.flags & MaterialFlagThinTransmission) != 0 &&
                                        hitMaterial.transmissionFactor > 0.0)))
                {
                    bounceLimit = primaryGlassMaxBounces;
                }
                // Glass transport samples the geometric normal, including at the rim.
                // The RR guide must describe that same lobe, not an interpolated normal.
                primarySurface.normalRoughness = float4(pureGlass ? geometryNormal : hitNormal, hitMaterial.roughness);
                if ((primarySamplingFlags & 64u) != 0)
                    primaryTransmissionFraction = volumeBoundary ? 1.0 :
                        ((hitMaterial.flags & MaterialFlagThinTransmission) != 0 ? saturate(hitMaterial.transmissionFactor) : 0.0);
                primarySurface.viewZ = ComputePrimaryViewZ(hitPosition);
                primarySurface.motionVector = ComputePrimaryMotionVector(hitPosition, objectPosition, instanceId);
                primarySurface.albedo = float4(
                    brdfMaterial.specularGlossiness ? brdfMaterial.diffuseColor : hitMaterial.albedo, 1.0);
                primarySurface.materialF0Metallic = float4(brdfMaterial.f0, hitMaterial.metallic);
                if (pureGlass)
                {
                    const float reflectance = (hitMaterial.transmissionIor - 1.0) / (hitMaterial.transmissionIor + 1.0);
                    primarySurface.materialF0Metallic.xyz = (reflectance * reflectance).xxx;
                }
                primarySurface.hitT = query.CommittedRayT();
                const bool rrDistanceGuides = (primarySamplingFlags & (1u << 13)) != 0;
                const bool writeNrdOnlyGuides = (primarySamplingFlags & (1u << 14)) == 0;
                if (captureDenoiserDistances && (rrDistanceGuides || (primarySamplingFlags & 64u) != 0))
                {
                    primarySurface.denoiserPrimaryPosition = float4(hitPosition, 1.0);
                }
                const bool primaryThinTransmission = (hitMaterial.flags & MaterialFlagThinTransmission) != 0 &&
                    hitMaterial.transmissionFactor > 0.0 && hitMaterial.metallic < 1.0;
                // Leave NRD guides invalid on transmissive primary hits so composition keeps Native PT.
                // Trace the mirror guide independently of the sampled Fresnel branch.
                // The fourth component distinguishes this guide from ordinary distance diagnostics.
                if (!splitProfile && captureDenoiserDistances && !writeNrdOnlyGuides && pureGlass && primaryThinTransmission &&
                    !volumeBoundary && hitMaterial.roughness == 0.0 && hitMaterial.transmissionIor != 1.0)
                {
                    primarySurface.denoiserSpecularDistance = TraceDenoiserDistance(
                        hitPosition, geometryNormal, reflect(ray.Direction, geometryNormal), 1.0, true);
                    primarySurface.denoiserSpecularDistance.w = 1.0;
                    const float hitDistance = primarySurface.denoiserSpecularDistance.x;
                    if ((primarySamplingFlags & (1u << 24)) != 0 && primarySurface.denoiserSpecularDistance.y == 1 &&
                        hitDistance > 0.0)
                    {
                        // Reflect the hit through the tangent plane. The virtual hit continues along the
                        // incident ray. This experiment assumes a stationary planar pane and reflected scene.
                        const float3 virtualPosition = hitPosition + ray.Direction * hitDistance;
                        const float4 currentClip = mul(float4(virtualPosition, 1.0), viewProj);
                        const float4 previousClip = mul(float4(virtualPosition, 1.0), prevViewProj);
                        const float virtualDepth = ComputePrimaryViewZ(virtualPosition);
                        if (all(isfinite(currentClip)) && all(isfinite(previousClip)) &&
                            currentClip.w > 1e-6 && previousClip.w > 1e-6 &&
                            isfinite(virtualDepth) && virtualDepth > 0.0)
                        {
                            const float2 virtualMotion = previousClip.xy / previousClip.w - currentClip.xy / currentClip.w;
                            // Negative w marks PSR depth/motion and carries the glass-to-hit distance.
                            primarySurface.denoiserSpecularDistance = float4(virtualDepth, virtualMotion, -hitDistance);
                        }
                    }
                }
                if (rrGlassGuideMode != 0 && !splitProfile && captureDenoiserDistances && !writeNrdOnlyGuides &&
                    pureGlass && primaryThinTransmission && !volumeBoundary && hitMaterial.roughness == 0.0 &&
                    hitMaterial.transmissionIor != 1.0)
                {
                    MakeRrGlassGuides(hitPosition, geometryNormal, ray.Direction, hitMaterial.transmissionIor,
                        hitMaterial.albedo, rrGlassGuideMode, primarySurface);
                }
                const bool nrdDistanceGuides = writeNrdOnlyGuides && (primarySamplingFlags & 2u) != 0 &&
                    !primaryThinTransmission;
                if (captureDenoiserDistances && writeNrdOnlyGuides && primaryThinTransmission)
                    primarySurface.denoiserPrimaryPosition = float4(hitPosition, 2.0);
                if (captureDenoiserDistances && ((rrDistanceGuides && !thinScene) || nrdDistanceGuides) &&
                    (primarySamplingFlags & 32u) == 0)
                {
                    if ((hitMaterial.flags & MaterialFlagUnlit) != 0)
                    {
                        primarySurface.denoiserPrimaryPosition = float4(hitPosition, 1.0);
                    }
                    else
                    {
                        MakeDenoiserDistanceInputs(pixel, distanceSampleIndex, hitPosition, hitNormal,
                            geometryNormal, -ray.Direction, hitMaterial, writeNrdOnlyGuides, primarySurface);
                    }
                }
            }

            if (bounce == 0 && debugOutput < 3)
            {
                if (debugOutput == 1)
                {
                    return hitNormal * 0.5 + 0.5;
                }
                if (debugOutput == 2)
                {
                    return hitMaterial.emissive;
                }
                return hitMaterial.albedo + (emissiveEnabled != 0 ? hitMaterial.emissive : 0.0);
            }

            if (volumeBoundary)
            {
                const bool inside = volumeInstance != 0xffffffffu;
                if (!inside && !volumeEntering)
                {
                    volumeError = 5;
                    break;
                }
                if (bounce + 1 >= bounceLimit)
                {
                    volumeError = 3;
                    break;
                }
                VolumeBoundarySample boundary = SampleSmoothVolumeBoundary(ray.Direction, geometryNormal,
                    inside ? volumeIor : 1.0, inside ? 1.0 : hitMaterial.transmissionIor, NextRandom(randomState));
                if (hitMaterial.roughness > 0.0)
                {
                    float3 tangent, bitangent;
                    BuildPathTracingTangentFrame(geometryNormal, tangent, bitangent);
                    const float3 localIncident = float3(dot(ray.Direction, tangent), dot(ray.Direction, bitangent),
                        dot(ray.Direction, geometryNormal));
                    const float eventRandom = NextRandom(randomState);
                    const float directionRandomX = NextRandom(randomState);
                    const float directionRandomY = NextRandom(randomState);
                    const RoughVolumeBoundarySample roughBoundary = SampleRoughVolumeBoundary(localIncident,
                        hitMaterial.roughness, inside ? volumeIor : 1.0, inside ? 1.0 : hitMaterial.transmissionIor,
                        eventRandom, float2(directionRandomX, directionRandomY));
                    if (!roughBoundary.valid)
                    {
                        // VNDF samples outside the macro hemisphere are zero-contribution events.
                        volumeError = 7;
                        break;
                    }
                    boundary.direction = normalize(tangent * roughBoundary.direction.x +
                        bitangent * roughBoundary.direction.y + geometryNormal * roughBoundary.direction.z);
                    boundary.weight = roughBoundary.weight;
                    boundary.reflected = roughBoundary.reflected;
                    boundary.valid = true;
                }
                if (!boundary.valid)
                {
                    volumeError = 4;
                    break;
                }
                if (!boundary.reflected)
                {
                    if (inside)
                    {
                        volumeExits += 1.0;
                        volumeExitPosition = hitPosition;
                        volumeInstance = 0xffffffffu;
                        volumeIor = 1.0;
                    }
                    else
                    {
                        volumeEntries += 1.0;
                        volumeInstance = instanceId;
                        volumeIor = hitMaterial.transmissionIor;
                        volumeAbsorption = g_materialData[hitMaterial.materialId].volumeAbsorption;
                    }
                }
                else if (inside)
                {
                    volumeInternalReflections += 1.0;
                }
                volumeSegmentOrigin = hitPosition;
                if (volumeInstance == 0xffffffffu)
                {
                    volumeOutgoingDirection = boundary.direction;
                }
                throughput *= boundary.weight;
                previousEnvironmentNeeActive = false;
                previousEmissiveNeeActive = false;
                previousBsdfPdf = 0.0;
                cameraThroughThinSheets = cameraThroughThinSheets && !boundary.reflected;
                if (bounce == 0)
                {
                    primarySpecularPath = true;
                    primaryDiffuseFraction = 0.0;
                    primarySpecularFraction = 1.0;
                    primaryTransmission = !boundary.reflected && (primarySamplingFlags & 64u) != 0;
                    primarySurface.primaryContinuation = float4(boundary.direction, 0.0);
                }
                ray.Direction = boundary.direction;
                // Inside a qualified convex solid, reject the previous boundary instead of stepping past a thin exit.
                const bool continuingInsideVolume = volumeInstance != 0xffffffffu;
                volumePreviousPrimitive = primitiveIndex;
                ray.Origin = continuingInsideVolume ? hitPosition : hitPosition + ray.Direction * normalBias;
                if (bounce == 0)
                {
                    primaryContinuationOriginOffset = ray.Origin - hitPosition;
                }
                ray.TMin = continuingInsideVolume ? 0.0 : rayTMin;
                ray.TMax = rayTMax;
                continue;
            }

            if (unlit)
            {
                const float3 contribution = throughput *
                    (hitMaterial.albedo + (emissiveEnabled != 0 ? hitMaterial.emissive : 0.0));
                radiance += contribution;
                physicalDiffuse += primaryDiffuseFraction * contribution;
                physicalSpecular += primarySpecularFraction * contribution;
                if (bounce == 0)
                {
                    stableRadiance += contribution;
                }
                if (bounce == 0 || !primarySpecularPath)
                {
                    diffuseRadiance += contribution;
                }
                else
                {
                    specularRadiance += contribution;
                }
                break;
            }

            if (emissiveEnabled != 0)
            {
                float emissionWeight = 1.0;
                if (bounce > 0 && previousEmissiveNeeActive && any(hitMaterial.emissive > 0.0))
                {
                    const uint emitterIndex = FindSampledEmitter(instanceId, primitiveIndex);
                    if (emitterIndex < emissiveTriangleCount)
                    {
                        const float lightPdf = EmissiveTriangleSolidAnglePdf(
                            g_emissiveTriangles[emitterIndex], ray.Origin, hitPosition,
                            (hitMaterial.flags & MaterialFlagDoubleSided) != 0);
                        if (lightPdf > 0.0)
                        {
                            emissionWeight = emissiveSamplingMode == 2 ?
                                PathTracingPowerHeuristic(previousBsdfPdf, lightPdf) : 0.0;
                        }
                    }
                }
                const float3 contribution = throughput * hitMaterial.emissive * emissionWeight;
                radiance += contribution;
                physicalDiffuse += primaryDiffuseFraction * contribution;
                physicalSpecular += primarySpecularFraction * contribution;
                if (bounce == 0)
                {
                    stableRadiance += contribution;
                }
                if (bounce == 0 || !primarySpecularPath)
                {
                    diffuseRadiance += contribution;
                }
                else
                {
                    specularRadiance += contribution;
                }
            }

            if (followDelta && bounce + 1 < bounceLimit)
            {
                if (bounce == 0)
                {
                    didSplitPrefix = true;
                    paneRadiance = radiance;
                    layerRadianceStart = radiance;
                    primarySpecularPath = true;
                    primarySpecularFraction = 1.0;
                }

                const float3x3 reflectedTransform = mul(imageTransform, RrGlassMirrorTransform(geometryNormal));
                const float3 reflectedDirection = reflect(ray.Direction, geometryNormal);
                if (forkBoth)
                {
                    // The prefix has already been shaded. Resume this queued reflection
                    // with the above hit, transform and throughput as its provenance.
                    RrGlassPath reflected;
                    reflected.ray = ray;
                    reflected.ray.Origin = hitPosition + geometryNormal * normalBias;
                    reflected.ray.Direction = reflectedDirection;
                    reflected.ray.TMin = rayTMin;
                    reflected.ray.TMax = rayTMax;
                    reflected.throughput = throughput * splitFresnel;
                    reflected.imageTransform = reflectedTransform;
                    reflected.travel = travel;
                    reflected.probability = branchProbability * splitFresnel;
                    reflected.nextBounce = bounce + 1;
                    reflected.firstEvent = bounce == 0 ? 1u : thinPrimaryEvent;
                    reflected.rng = HashUint(randomState ^ (0x63d83595u + forkCount));
                    reflected.cameraThroughSheets = false;
                    pendingPaths[queuedPaths++] = reflected;
                    ++forkCount;
                }

                const bool onlyReflection = splitFresnel == 1.0;
                const float continuation = onlyReflection ? 1.0 : 1.0 - splitFresnel;
                throughput *= onlyReflection ? 1.0.xxx : continuation * hitMaterial.transmissionTint;
                branchProbability *= continuation;
                ray.Origin = hitPosition + geometryNormal * (onlyReflection ? normalBias : -normalBias);
                ray.Direction = onlyReflection ? reflectedDirection : ray.Direction;
                ray.TMin = rayTMin;
                ray.TMax = rayTMax;
                if (onlyReflection)
                {
                    imageTransform = reflectedTransform;
                    cameraThroughThinSheets = false;
                }
                if (bounce == 0)
                {
                    primaryContinuationOriginOffset = ray.Origin - hitPosition;
                    primaryTransmission = !onlyReflection && (primarySamplingFlags & 64u) != 0;
                    thinPrimaryEvent = onlyReflection ? 1u : 2u;
                    primarySurface.primaryContinuation = float4(ray.Direction, 0.0);
                }
                exploringDeltaPrefix = true;
                previousEnvironmentNeeActive = false;
                previousEmissiveNeeActive = false;
                previousBsdfPdf = 0.0;
                continue;
            }

            // Select the mixture before NEE so both estimators retain the opaque component's conditional PDF.
            bool sampleThin = false;
            if (hitMaterial.transmissionFactor > 0.0 && hitMaterial.metallic < 1.0)
            {
                const ThinMetallicMixtureSample mixture = SampleThinMetallicMixture(
                    hitMaterial.transmissionFactor, hitMaterial.metallic, NextRandom(randomState));
                sampleThin = mixture.thin;
                hitMaterial.metallic = mixture.opaqueMetallic;
            }
            if (sampleThin)
            {
                if (bounce + 1 >= bounceLimit)
                {
                    break;
                }
                const float branchRandom = NextRandom(randomState);
                ThinTransmissionSample thin;
                if (hitMaterial.roughness > 0.0 && hitMaterial.transmissionIor != 1.0)
                {
                    const float2 directionRandom = float2(NextRandom(randomState), NextRandom(randomState));
                    thin = SampleRoughThinTransmission(ray.Direction, geometryNormal, hitMaterial.roughness,
                        hitMaterial.transmissionIor, hitMaterial.transmissionTint, branchRandom, directionRandom);
                }
                else
                {
                    thin = SampleThinTransmission(ray.Direction, geometryNormal, hitMaterial.transmissionIor,
                        hitMaterial.transmissionTint, branchRandom);
                }
                if (!thin.valid || (dot(thin.direction, geometryNormal) > 0.0) != thin.reflected)
                {
                    break;
                }
                throughput *= thin.weight;
                previousEnvironmentNeeActive = false;
                previousEmissiveNeeActive = false;
                previousBsdfPdf = thin.pdf;
                cameraThroughThinSheets = cameraThroughThinSheets && !thin.reflected;
                if (bounce == 0)
                {
                    primarySpecularPath = true;
                    primaryDiffuseFraction = 0.0;
                    primarySpecularFraction = 1.0;
                    primaryTransmission = !thin.reflected && (primarySamplingFlags & 64u) != 0;
                    thinPrimaryEvent = thin.reflected ? 1u : 2u;
                    primarySurface.primaryContinuation = float4(thin.direction, thin.pdf);
                }
                ray.Origin = hitPosition + geometryNormal * (thin.reflected ? normalBias : -normalBias);
                if (bounce == 0)
                {
                    primaryContinuationOriginOffset = ray.Origin - hitPosition;
                }
                ray.Direction = thin.direction;
                ray.TMin = rayTMin;
                ray.TMax = rayTMax;
                continue;
            }
            previousEnvironmentNeeActive = true;
            cameraThroughThinSheets = false;

            if (directLightingEnabled != 0)
            {
                // One deterministic candidate per enabled light: each source has selection probability 1.
                [loop] for (uint lightIndex = 0; lightIndex < min(ptLightCount, 16u); ++lightIndex)
                {
                    float2 diskSample = 0.0;
                    if (ptLights[lightIndex].enabled != 0u && ptLights[lightIndex].type == 0u &&
                        ptLights[lightIndex].angularRadiusTangent > 0.0)
                    {
                        diskSample.x = NextRandom(randomState);
                        diskSample.y = NextRandom(randomState);
                    }
                    const PathTracingLightSample lightSample = MakePathTracingSceneLightSample(
                        lightIndex, hitPosition, rayTMin, rayTMax, diskSample);
                    const PathTracingDirectLightCandidate candidate = MakePathTracingDirectLightCandidate(
                        lightSample, brdfMaterial,
                        hitNormal, geometryNormal, -ray.Direction);
                    if (candidate.valid == 0)
                    {
                        continue;
                    }
#if RTPBRSURVEY_THIN_DIRECT_SHADOWS
                    const ThinShadowResult shadow = TraceThinDirectShadow(hitPosition, geometryNormal, candidate.lightSample);
                    thinShadowStatus |= shadow.status;
                    thinShadowInterfaces = max(thinShadowInterfaces, shadow.interfaces);
                    thinShadowQueries += shadow.queries;
                    const float3 visibility = shadow.transmittance;
#else
                    const float visibility = TraceShadow(hitPosition, geometryNormal, candidate.lightSample, 0);
#endif
                    const float3 brdf = candidate.diffuseBrdf + candidate.specularBrdf;
                    const float3 lighting = candidate.lightSample.radiance *
                        (candidate.normalDotLight * visibility / candidate.lightSample.selectionPdf);
                    const float3 contribution = throughput * brdf * lighting;
                    radiance += contribution;
                    physicalDiffuse += primaryDiffuseFraction * contribution;
                    physicalSpecular += primarySpecularFraction * contribution;
                    if (bounce == 0)
                    {
                        diffuseRadiance += throughput * candidate.diffuseBrdf * lighting;
                        specularRadiance += throughput * candidate.specularBrdf * lighting;
                        physicalDiffuse += throughput * candidate.diffuseBrdf * lighting;
                        physicalSpecular += throughput * candidate.specularBrdf * lighting;
                    }
                    else if (primarySpecularPath)
                    {
                        specularRadiance += contribution;
                    }
                    else
                    {
                        diffuseRadiance += contribution;
                    }
                }
            }

            const bool emissiveNeeActive = emissiveNeeEnabled && bounce + 1 < bounceLimit;
            if (emissiveNeeActive)
            {
                const uint emitterIndex = SelectEmissiveTriangle(g_emissiveTriangles, emissiveTriangleCount,
                    NextRandom(randomState));
                if (emitterIndex < emissiveTriangleCount)
                {
                    const EmissiveTriangleGpu emitter = g_emissiveTriangles[emitterIndex];
                    const float3 bary = EmissiveTriangleBarycentrics(
                        float2(NextRandom(randomState), NextRandom(randomState)));
                    const float3 samplePosition = emitter.position0 * bary.x + emitter.position1 * bary.y +
                        emitter.position2 * bary.z;
                    const float3 origin = hitPosition + geometryNormal * normalBias;
                    const float3 delta = samplePosition - origin;
                    const float distance = length(delta);
                    const Material material = g_materialData[emitter.materialId];
                    const float lightPdf = EmissiveTriangleSolidAnglePdf(emitter, origin, samplePosition,
                        (material.flags & MaterialFlagDoubleSided) != 0);
                    if (lightPdf > 0.0 && distance > rayTMin && distance <= rayTMax)
                    {
                        const float2 uv = (emitter.uv0 * bary.x + emitter.uv1 * bary.y + emitter.uv2 * bary.z) *
                            material.uvScale + material.uvOffset;
                        const float3 emission = PassMaterialAlphaMask(material, uv) ?
                            SrgbToLinear(g_texture[NonUniformResourceIndex(material.emissiveTexIndex)].
                                SampleLevel(g_sampler, uv, 0).rgb) * material.emissiveScale * material.emissiveFactor : 0.0;
                        const PathTracingLightSample lightSample = MakePathTracingDirectionalLightSample(
                            delta / distance, emission, distance, 1.0, 0u);
                        const PathTracingDirectLightCandidate candidate = MakePathTracingDirectLightCandidate(
                            lightSample, brdfMaterial,
                            hitNormal, geometryNormal, -ray.Direction);
                        // Alpha cutouts and black emitter texels have no direct contribution.
                        if (candidate.valid != 0 && any(emission != 0.0))
                        {
                            const float visibility = TraceEmitterVisibility(origin, lightSample.direction, distance, emitter);
                            const float bsdfPdf = EvaluatePathTracingBsdfPdf(brdfMaterial, hitNormal, -ray.Direction, lightSample.direction);
                            const float misWeight = emissiveSamplingMode == 2 ?
                                PathTracingPowerHeuristic(lightPdf, bsdfPdf) : 1.0;
                            const float3 lighting = emission * (candidate.normalDotLight * visibility * misWeight / lightPdf);
                            const float3 diffuseContribution = throughput * candidate.diffuseBrdf * lighting;
                            const float3 specularContribution = throughput * candidate.specularBrdf * lighting;
                            const float3 contribution = diffuseContribution + specularContribution;
                            radiance += contribution;
                            physicalDiffuse += primaryDiffuseFraction * contribution;
                            physicalSpecular += primarySpecularFraction * contribution;
                            if (bounce == 0)
                            {
                                diffuseRadiance += diffuseContribution;
                                specularRadiance += specularContribution;
                                physicalDiffuse += diffuseContribution;
                                physicalSpecular += specularContribution;
                            }
                            else if (primarySpecularPath)
                            {
                                specularRadiance += contribution;
                            }
                            else
                            {
                                diffuseRadiance += contribution;
                            }
                        }
                    }
                }
            }

            if (environmentEnabled != 0 && environmentSamplingMode >= 2 && bounce + 1 < bounceLimit)
            {
                const float2 environmentRandom = float2(NextRandom(randomState), NextRandom(randomState));
                PathTracingLightSample environmentSample = MakePathTracingConstantEnvironmentSample(
                    environmentRandom, environmentIntensity.xxx, rayTMax);
                if (environmentSamplingMode == 3 || environmentSamplingMode == 6)
                {
                    environmentSample.radiance = SampleEnvironmentLighting(environmentSample.direction);
                }
                else if (environmentSamplingMode == 4 || environmentSamplingMode == 7)
                {
                    environmentSample = SampleEnvironmentImportance(float3(environmentRandom, NextRandom(randomState)));
                }
                const PathTracingDirectLightCandidate environmentCandidate = MakePathTracingDirectLightCandidate(
                    environmentSample, brdfMaterial,
                    hitNormal, geometryNormal, -ray.Direction);
                if (environmentCandidate.valid != 0)
                {
                    const float visibility = TraceShadow(hitPosition, geometryNormal, environmentSample,
                        RAY_FLAG_CULL_BACK_FACING_TRIANGLES);
                    const float lightPdf = environmentSample.selectionPdf * environmentSample.directionPdf;
                    const float bsdfPdf = EvaluatePathTracingBsdfPdf(brdfMaterial, hitNormal, -ray.Direction, environmentSample.direction);
                    const float misWeight = environmentMisEnabled ? PathTracingPowerHeuristic(lightPdf, bsdfPdf) : 1.0;
                    const float3 lighting = environmentSample.radiance * (environmentCandidate.normalDotLight *
                        visibility * misWeight / lightPdf);
                    const float3 diffuseContribution = throughput * environmentCandidate.diffuseBrdf * lighting;
                    const float3 specularContribution = throughput * environmentCandidate.specularBrdf * lighting;
                    const float3 contribution = diffuseContribution + specularContribution;
                    radiance += contribution;
                    physicalDiffuse += primaryDiffuseFraction * contribution;
                    physicalSpecular += primarySpecularFraction * contribution;
                    if (bounce == 0)
                    {
                        diffuseRadiance += diffuseContribution;
                        specularRadiance += specularContribution;
                        physicalDiffuse += diffuseContribution;
                        physicalSpecular += specularContribution;
                    }
                    else if (primarySpecularPath)
                    {
                        specularRadiance += contribution;
                    }
                    else
                    {
                        diffuseRadiance += contribution;
                    }
                }
            }

            if (bounce + 1 >= bounceLimit)
            {
                break;
            }

            if ((russianRouletteMode == 2 && bounce > 3) || (russianRouletteMode == 3 && bounce >= 2))
            {
                const float continuationProbability = min(0.95, PathTracingLuminance(throughput) / branchProbability);
                if (NextRandom(randomState) >= continuationProbability)
                {
                    break;
                }
                throughput /= continuationProbability;
            }

            const float lobeSample = NextRandom(randomState);
            const float2 directionSample = float2(NextRandom(randomState), NextRandom(randomState));
            const PathTracingBsdfSample bsdfSample = SamplePathTracingBsdf(
                brdfMaterial, hitNormal, -ray.Direction, lobeSample, directionSample);
            if (bsdfSample.valid == 0 || dot(bsdfSample.direction, geometryNormal) <= 0.0)
            {
                break;
            }

            if (bounce == 0)
            {
                primarySpecularPath = bsdfSample.sampledSpecular != 0;
                float3 diffuseBrdf, specularBrdf;
                EvaluatePathTracingBrdfComponents(brdfMaterial, hitNormal, -ray.Direction, bsdfSample.direction,
                    diffuseBrdf, specularBrdf);
                const float3 totalBrdf = diffuseBrdf + specularBrdf;
                const float3 denominator = float3(totalBrdf.x > 0.0 ? totalBrdf.x : 1.0,
                    totalBrdf.y > 0.0 ? totalBrdf.y : 1.0, totalBrdf.z > 0.0 ? totalBrdf.z : 1.0);
                primaryDiffuseFraction = diffuseBrdf / denominator;
                primarySpecularFraction = specularBrdf / denominator;
                primarySurface.primaryContinuation = float4(bsdfSample.direction, bsdfSample.pdf);
            }

            throughput *= bsdfSample.weight;
            if (throughputThreshold > 0.0 && PathTracingLuminance(throughput) / branchProbability < throughputThreshold)
            {
                break;
            }
            previousEmissiveNeeActive = emissiveNeeActive;
            previousBsdfPdf = bsdfSample.pdf;
            previousEnvironmentPdf = environmentEnabled != 0 && environmentMisEnabled && environmentSamplingMode == 7 ?
                EnvironmentImportancePdf(bsdfSample.direction) : 1.0 / (4.0 * kPathTracingPi);
            if (russianRouletteMode == 1 && bounce >= 2)
            {
                const float continuationProbability =
                    clamp(max(throughput.x, max(throughput.y, throughput.z)) / branchProbability, 0.05, 0.95);
                if (NextRandom(randomState) >= continuationProbability)
                {
                    break;
                }
                throughput /= continuationProbability;
            }

            ray.Origin = hitPosition + geometryNormal * normalBias;
            if (bounce == 0)
            {
                primaryContinuationOriginOffset = ray.Origin - hitPosition;
            }
            ray.Direction = bsdfSample.direction;
            ray.TMin = rayTMin;
            ray.TMax = rayTMax;
        }
        if (didSplitPrefix)
        {
            if (thinPrimaryEvent == 1)
            {
                reflectionRadiance += radiance - layerRadianceStart;
            }
            else if (thinPrimaryEvent == 2)
            {
                transmissionRadiance += radiance - layerRadianceStart;
            }
        }
        if (queuedPaths == 0)
        {
            break;
        }

        const RrGlassPath next = pendingPaths[--queuedPaths];
        ray = next.ray;
        throughput = next.throughput;
        imageTransform = next.imageTransform;
        travel = next.travel;
        branchProbability = next.probability;
        startBounce = next.nextBounce;
        thinPrimaryEvent = next.firstEvent;
        randomState = next.rng;
        cameraThroughThinSheets = next.cameraThroughSheets;
        previousEnvironmentNeeActive = false;
        previousEmissiveNeeActive = false;
        previousBsdfPdf = 0.0;
        volumeInstance = 0xffffffffu;
        volumePreviousPrimitive = 0xffffffffu;
        exploringDeltaPrefix = true;
        layerRadianceStart = radiance;
    }
    if (bakeSplitGuides)
    {
        BakeRrGlassSplitGuides(glassLayers, layerCount, (rrGlassGuideMode & 3u) == 1, primarySurface);
    }
    if (volumeInstance != 0xffffffffu && volumeError == 0)
    {
        volumeError = 3;
    }
    if (debugOutput == 8)
    {
        return float3(volumeEntries, volumeExits, volumeDistance);
    }
    if (debugOutput == 9)
    {
        return float3(volumeError, volumeInstance != 0xffffffffu ? 1.0 : 0.0, volumeInternalReflections);
    }
    if (debugOutput == 10)
    {
        return volumeOutgoingDirection;
    }
    if (debugOutput == 11)
    {
        return volumeExitPosition;
    }
    if (debugOutput == 12)
    {
        return volumeTransmittance;
    }
#if RTPBRSURVEY_THIN_DIRECT_SHADOWS
    if (debugOutput == 13)
    {
        return float3(thinShadowStatus, thinShadowInterfaces, thinShadowQueries);
    }
#endif
    if (debugOutput >= 14 && debugOutput <= 16)
    {
        const uint selectedEvent = debugOutput == 16 ? 0u : debugOutput - 13u;
        if (didSplitPrefix)
        {
            return selectedEvent == 1 ? reflectionRadiance : selectedEvent == 2 ? transmissionRadiance : paneRadiance;
        }
        return thinPrimaryEvent == selectedEvent ? radiance : 0.0;
    }
    return radiance;
}

[numthreads(8, 8, 1)]
void CSMain(uint3 dispatchThreadId : SV_DispatchThreadID, uint groupIndex : SV_GroupIndex)
{
    if (environmentEnabled != 0 && (environmentSamplingMode == 4 || environmentSamplingMode == 7))
    {
        BuildEnvironmentDistribution(groupIndex);
    }
    uint2 pixel = dispatchThreadId.xy;
    uint width;
    uint height;
    g_sceneColor.GetDimensions(width, height);
    if (pixel.x >= width || pixel.y >= height)
    {
        return;
    }

    const uint sampleCount = max(samplesPerFrame, 1u);
    float3 frameRadianceSum = 0.0;
    float3 frameDiffuseRadianceSum = 0.0;
    float3 frameSpecularRadianceSum = 0.0;
    float3 frameStableRadianceSum = 0.0;
    float3 frameBackgroundRadianceSum = 0.0;
    float3 framePhysicalDiffuseSum = 0.0;
    float3 framePhysicalSpecularSum = 0.0;
    PrimarySurfaceData primarySurface = MakeMissPrimarySurfaceData();
    for (uint sampleOffset = 0; sampleOffset < sampleCount; ++sampleOffset)
    {
        uint randomState = MakeRandomState(pixel, sampleStartIndex + sampleOffset);
        PrimarySurfaceData samplePrimarySurface;
        float3 sampleDiffuseRadiance;
        float3 sampleSpecularRadiance;
        float3 sampleStableRadiance;
        float3 sampleBackgroundRadiance;
        float3 samplePhysicalDiffuse, samplePhysicalSpecular;
        frameRadianceSum += TracePath(pixel,
                                      randomState,
                                      uint2(width, height),
                                      sampleStartIndex + sampleOffset,
                                      sampleOffset == 0,
                                      samplePrimarySurface,
                                      sampleDiffuseRadiance,
                                      sampleSpecularRadiance,
                                      sampleStableRadiance,
                                      sampleBackgroundRadiance,
                                      samplePhysicalDiffuse,
                                      samplePhysicalSpecular);
        frameDiffuseRadianceSum += sampleDiffuseRadiance;
        frameSpecularRadianceSum += sampleSpecularRadiance;
        frameStableRadianceSum += sampleStableRadiance;
        frameBackgroundRadianceSum += sampleBackgroundRadiance;
        framePhysicalDiffuseSum += samplePhysicalDiffuse;
        framePhysicalSpecularSum += samplePhysicalSpecular;
        if (sampleOffset == 0)
        {
            primarySurface = samplePrimarySurface;
        }
    }

    float3 referenceRadiance = frameRadianceSum;
    if (debugOutput == 4)
        referenceRadiance = framePhysicalDiffuseSum;
    else if (debugOutput == 5)
        referenceRadiance = framePhysicalSpecularSum;
    else if (debugOutput == 6)
        referenceRadiance = frameStableRadianceSum;
    else if (debugOutput == 7)
        referenceRadiance = frameBackgroundRadianceSum;
    float3 accumulatedRadiance = referenceRadiance;
    float totalSampleCount = float(sampleCount);
    // RR pose changes preserve retained inputs/output and can defer the history
    // clear. A zero sample count must ignore the old native accumulation too.
    if (previousSampleCount > 0)
        accumulatedRadiance += g_accumulation[pixel].rgb;
    totalSampleCount += previousSampleCount;

    g_accumulation[pixel] = float4(accumulatedRadiance, totalSampleCount);
    g_sceneColor[pixel] = float4(accumulatedRadiance / max(totalSampleCount, 1.0), 1.0);
#if !RTPBRSURVEY_PT_NATIVE_RADIANCE_ONLY
    g_normalRoughness[pixel] = primarySurface.normalRoughness;
    g_viewZ[pixel] = primarySurface.viewZ;
    g_motionVectors[pixel] = primarySurface.motionVector;
    g_albedo[pixel] = primarySurface.albedo;
    g_diffuseRadianceHitT[pixel] =
        float4(frameDiffuseRadianceSum / float(sampleCount), primarySurface.hitT);
    g_specularRadianceHitT[pixel] =
        float4(frameSpecularRadianceSum / float(sampleCount), primarySurface.hitT);
    g_currentFrameRadiance[pixel] = float4(frameRadianceSum / float(sampleCount), 1.0);
    g_materialF0Metallic[pixel] = primarySurface.materialF0Metallic;
    g_secondaryRayData[pixel] = primarySurface.secondaryRayData;
    g_primaryContinuation[pixel] = primarySurface.primaryContinuation;
    g_secondarySurfaceDistance[pixel] = primarySurface.secondarySurfaceDistance;
    if ((primarySamplingFlags & (1u << 14)) == 0)
    {
        g_stableRadiance[pixel] = float4(frameStableRadianceSum / float(sampleCount), 0.0);
        g_backgroundRadiance[pixel] = float4(frameBackgroundRadianceSum / float(sampleCount), 0.0);
        g_physicalDiffuse[pixel] = float4(framePhysicalDiffuseSum / float(sampleCount), 0.0);
        g_physicalSpecular[pixel] = float4(framePhysicalSpecularSum / float(sampleCount), 0.0);
        g_denoiserDiffuseDirection[pixel] = primarySurface.denoiserDiffuseDirection;
        g_denoiserSpecularDirection[pixel] = primarySurface.denoiserSpecularDirection;
        g_denoiserDiffuseDistance[pixel] = primarySurface.denoiserDiffuseDistance;
    }
    g_denoiserSpecularDistance[pixel] = primarySurface.denoiserSpecularDistance;
    g_denoiserPrimaryPosition[pixel] = primarySurface.denoiserPrimaryPosition;
#endif
}
