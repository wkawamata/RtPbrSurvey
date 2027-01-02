#include "RayReconstructionInputSafety.hlsli"

// Standalone tests use uint status. Live diagnostics use a float scalar so the
// existing raw screenshot/preview path can expose the same exact integer codes.
Texture2D<float4> g_frameRadiance : register(t0);
Texture2D<float4> g_normalRoughness : register(t1);
Texture2D<float> g_viewZ : register(t2);
Texture2D<float2> g_motionNdc : register(t3);
Texture2D<float4> g_baseColor : register(t4);
Texture2D<float4> g_f0Metallic : register(t5);
Texture2D<float4> g_primaryPosition : register(t6);
Texture2D<float4> g_specularDistance : register(t7);
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
Texture2D<float4> g_secondaryRayData : register(t8);
Texture2D<float4> g_secondarySurfaceDistance : register(t9);
#endif
RWTexture2D<float4> g_color : register(u0);
RWTexture2D<float4> g_diffuseAlbedo : register(u1);
RWTexture2D<float4> g_specularAlbedo : register(u2);
RWTexture2D<float4> g_normal : register(u3);
RWTexture2D<float> g_roughness : register(u4);
RWTexture2D<float> g_linearDepth : register(u5);
RWTexture2D<float2> g_motion : register(u6);
RWTexture2D<float> g_hitDistance : register(u7);
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
RWTexture2D<float> g_status : register(u8);
#else
RWTexture2D<uint> g_status : register(u8);
#endif
cbuffer ConversionFrame : register(b0)
{
    row_major float4x4 inverseViewProjection;
    uint width;
    uint height;
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
    uint hostGate;
    uint actualContinuation;
    row_major float4x4 previousViewProjection;
    float2 jitterNdc;
    uint stationaryCamera;
    uint safeInputProfile;
    uint recoveryFault;
#endif
};

[numthreads(8, 8, 1)] void CSMain(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= width || id.y >= height)
        return;
    uint2 pixel = id.xy;
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
    if (hostGate != 0)
    {
        g_color[pixel] = 0;
        g_diffuseAlbedo[pixel] = 0;
        g_specularAlbedo[pixel] = 0;
        g_normal[pixel] = 0;
        g_roughness[pixel] = 0;
        g_linearDepth[pixel] = 0;
        g_motion[pixel] = 0;
        g_hitDistance[pixel] = 0;
        g_status[pixel] = 6; // Host metadata/provenance rejected.
        return;
    }
#endif
    float2 ndc = ((float2(pixel) + .5) / float2(width, height) * 2 - 1) * float2(1, -1);
    float4 nearPoint = mul(float4(ndc, 0, 1), inverseViewProjection);
    float4 farPoint = mul(float4(ndc, 1, 1), inverseViewProjection);
    // Ray direction rather than cameraPosition - hitPosition supports ortho too.
    float3 view = 0;
    if (all(isfinite(nearPoint)) && all(isfinite(farPoint)) && nearPoint.w != 0 && farPoint.w != 0)
        view = normalize(nearPoint.xyz / nearPoint.w - farPoint.xyz / farPoint.w);
    RrConvertedInputs converted;
    float4 distance = g_specularDistance[pixel];
    bool allowTracedSpecularMiss = false;
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
    if (actualContinuation != 0)
    {
        float4 ray = g_secondaryRayData[pixel];
        float4 surface = g_secondarySurfaceDistance[pixel];
        // Producer motion uses current jittered VP and previous unjittered VP.
        // RR consumes dense motion without projection jitter.
        float2 motion = g_motionNdc[pixel] + jitterNdc;
        if (all(g_primaryPosition[pixel] == 0))
        {
            // Reproject a direction at infinity. Translation cancels (w=0).
            // A previous behind-camera direction or orthographic background has
            // no supported correspondence; reject locally without changing the
            // shared raw background guides used by Native/NRD.
            const float4 previousSky = mul(float4(-view, 0), previousViewProjection);
            motion = inverseViewProjection[2][3] != 0 && previousSky.w > 1e-6 && all(isfinite(previousSky))
                         ? (stationaryCamera != 0 ? float2(0, 0) : previousSky.xy / previousSky.w - ndc + jitterNdc)
                         : float2(asfloat(0x7fc00000), asfloat(0x7fc00000));
        }
        converted = ConvertRrLiveInputs(g_frameRadiance[pixel].xyz,
                                        g_normalRoughness[pixel],
                                        g_viewZ[pixel],
                                        motion,
                                        g_baseColor[pixel],
                                        g_f0Metallic[pixel],
                                        g_primaryPosition[pixel],
                                        ray,
                                        surface,
                                        view);
        if (converted.diagnostics.x == kRrConversionCandidate && all(isfinite(distance)) &&
            distance.w < 0 && distance.x > 0)
        {
            // The virtual primary already represents the reflection hit. Use the reflection
            // distance as the SDK guide, while replacing the primary reprojection guides.
            converted.depthMotionHit = float4(distance.x, (distance.yz + jitterNdc) * float2(.5, -.5),
                                              -distance.w);
            const float4 material = g_f0Metallic[pixel];
            if (material.w == 1.0)
            {
                converted.diffuseAlbedo = float4(g_baseColor[pixel].xyz, 1.0);
                converted.specularAlbedo = float4(material.xyz, 1.0);
            }
            else if (material.w >= 0.5 && material.w <= 0.75)
            {
                const float3 paneNormal = normalize(material.xyz * 2.0 - 1.0);
                const float f0 = (material.w - 0.5) * 4.0;
                converted.diffuseAlbedo = float4(g_baseColor[pixel].xyz * (1.0 - ray.w), 1.0);
                converted.specularAlbedo = float4(RrSpecularAlbedo(f0.xxx, 0.0, dot(paneNormal, normalize(view))), 1.0);
            }
            if (distance.w == -1e-6)
            {
                converted.depthMotionHit.w = 0.0;
            }
        }
        else if (converted.diagnostics.x == kRrConversionCandidate && distance.w == 1 &&
            all(isfinite(distance)) && distance.z > 0)
        {
            if (distance.y == 1 && distance.x > 0)
                converted.depthMotionHit.w = distance.x;
            else if (distance.y == 2 && distance.x == 0)
                converted.depthMotionHit.w = kRrSpecularEnvironmentDistance;
        }
    }
    else
    {
#endif
        converted = ConvertRrInputs(g_frameRadiance[pixel].xyz,
                                    g_normalRoughness[pixel],
                                    g_viewZ[pixel],
                                    g_motionNdc[pixel],
                                    g_baseColor[pixel],
                                    g_f0Metallic[pixel],
                                    g_primaryPosition[pixel],
                                    distance,
                                    view,
                                    allowTracedSpecularMiss);
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
    }
#endif
#ifdef RTPBRSURVEY_RR_CONVERSION_DIAGNOSTICS
    if (safeInputProfile != 0 && (recoveryFault == 2 || (recoveryFault == 1 && all(pixel == 0))))
        converted.color.x = asfloat(0x7fc00000); // Sanitize before the SDK, preserve rejection status.
    if (safeInputProfile != 0 && all(pixel == 0) && (recoveryFault == 8 || recoveryFault == 9))
        converted.color.x = asfloat(recoveryFault == 8 ? 0x7f800000 : 0x7f7fffff);
    if (safeInputProfile != 0)
        converted = SanitizeRrInputs(converted,
            actualContinuation != 0 && all(g_primaryPosition[pixel] == 0) && converted.diagnostics.x == 0);
#elif defined(RTPBRSURVEY_RR_SAFE_INPUT_TEST)
    converted = SanitizeRrInputs(converted, false);
#endif
    g_color[pixel] = converted.color;
    g_diffuseAlbedo[pixel] = converted.diffuseAlbedo;
    g_specularAlbedo[pixel] = converted.specularAlbedo;
    g_normal[pixel] = float4(converted.normalRoughness.xyz, 0);
    g_roughness[pixel] = converted.normalRoughness.w;
    g_linearDepth[pixel] = converted.depthMotionHit.x;
    g_motion[pixel] = converted.depthMotionHit.yz;
    g_hitDistance[pixel] = converted.depthMotionHit.w;
    g_status[pixel] = (uint)converted.diagnostics.x;
}
