#include "NrdRelaxComposition.hlsli"

Texture2D<float4> g_diffuse : register(t0);
Texture2D<float4> g_specular : register(t1);
Texture2D<float4> g_diffuseFactor : register(t2);
Texture2D<float4> g_specularFactor : register(t3);
Texture2D<float4> g_stable : register(t4);
Texture2D<float4> g_background : register(t5);
Texture2D<float4> g_native : register(t6);
Texture2D<float4> g_admission : register(t7);
Texture2D<float4> g_primary : register(t8);
Texture2D<float4> g_normalRoughness : register(t9);
Texture2D<float4> g_viewZ : register(t10);
RWTexture2D<float4> g_sceneColor : register(u0);
RWTexture2D<float4> g_diagnostics : register(u1);
cbuffer Dimensions : register(b0)
{
    uint width;
    uint height;
    uint forceNative;
    // 0..1000. Fades out as Native accumulation grows; see engine pass.
    uint transmissionFilterStrengthMilli;
};

// Thin-transmission pixels are excluded from RELAX and composed from Native
// PT, which is a raw 1 spp estimate while the camera moves (accumulation
// resets). A small joint-bilateral filter over neighbouring excluded pixels,
// guided by the primary normal and ViewZ, cuts that grain without touching
// NRD pixels. It is spatial only: temporal accumulation for the fallback
// region remains future work.
float3 FilterTransmissionFallback(uint2 p, float3 nativeColor)
{
    float3 centerNormal = g_normalRoughness[p].xyz;
    float centerNormalLength = length(centerNormal);
    float centerViewZ = g_viewZ[p].x;
    if (centerNormalLength <= 0 || any(!isfinite(centerNormal)) || !isfinite(centerViewZ) || centerViewZ <= 0)
        return nativeColor;
    centerNormal /= centerNormalLength;
    float3 sum = 0;
    float weightSum = 0;
    for (int dy = -2; dy <= 2; ++dy)
    {
        for (int dx = -2; dx <= 2; ++dx)
        {
            int2 q = int2(p) + int2(dx, dy);
            if (any(q < 0) || q.x >= (int)width || q.y >= (int)height)
                continue;
            uint2 neighbor = uint2(q);
            if (g_primary[neighbor].w != 2)
                continue;
            float4 neighborNative = g_native[neighbor];
            if (any(!isfinite(neighborNative)) || any(neighborNative.rgb < 0) || neighborNative.w != 1)
                continue;
            float3 neighborNormal = g_normalRoughness[neighbor].xyz;
            float neighborNormalLength = length(neighborNormal);
            float neighborViewZ = g_viewZ[neighbor].x;
            if (neighborNormalLength <= 0 || any(!isfinite(neighborNormal)) || !isfinite(neighborViewZ) ||
                neighborViewZ <= 0)
                continue;
            neighborNormal /= neighborNormalLength;
            float spatial = exp(-float(dx * dx + dy * dy) / (2.0 * 1.4 * 1.4));
            float normalWeight = pow(saturate(dot(centerNormal, neighborNormal)), 16.0);
            float relativeDepth = abs(neighborViewZ - centerViewZ) / max(centerViewZ, 1e-3);
            float depthWeight = exp(-relativeDepth * relativeDepth / (2.0 * 0.05 * 0.05));
            float weight = spatial * normalWeight * depthWeight;
            sum += neighborNative.rgb * weight;
            weightSum += weight;
        }
    }
    if (weightSum <= 0)
        return nativeColor;
    float strength = saturate(transmissionFilterStrengthMilli / 1000.0);
    return lerp(nativeColor, sum / weightSum, strength);
}

[numthreads(8, 8, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= width || id.y >= height)
        return;
    uint2 p = id.xy;
    NrdCompositionResult result = ComposeNrdRadiance(g_diffuse[p].rgb, g_specular[p].rgb,
        g_diffuseFactor[p], g_specularFactor[p], g_stable[p].rgb, g_background[p].rgb,
        g_native[p], forceNative != 0 ? float4(0, 1, 0, 0) : g_admission[p]);
    // diagnostics.y == 1: excluded from NRD, Native PT composed as-is.
    if (forceNative == 0 && result.diagnostics.y == 1 && g_primary[p].w == 2 &&
        transmissionFilterStrengthMilli > 0)
    {
        result.color.rgb = FilterTransmissionFallback(p, result.color.rgb);
    }
    g_sceneColor[p] = result.color;
    g_diagnostics[p] = result.diagnostics;
}
