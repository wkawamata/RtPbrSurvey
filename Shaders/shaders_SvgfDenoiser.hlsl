// Built-in SVGF denoiser (Schied et al. 2017), Phase 1: combined radiance.
//
// TemporalMain: motion-vector reprojection of the accumulated radiance and
// luminance moments, with disocclusion rejection and a 3x3 luminance
// neighborhood clamp. Writes the new history, moments, previous-frame
// guides for the next frame, and the a-trous input (radiance + variance).
//
// AtrousMain: one variance-guided a-trous iteration. Run with step sizes
// 1, 2, 4, 8, 16, ping-ponging between two buffers; the last iteration
// writes the scene color target directly.

struct SvgfConstants
{
    uint width;
    uint height;
    uint resetHistory;
    uint stepSize;
    float historyCap;
    float sigmaLuminance;
    float sigmaDepth;
    float normalPower;
    uint finalOutput;
    uint padding0;
    uint padding1;
    uint padding2;
};

ConstantBuffer<SvgfConstants> g_constants : register(b0);

Texture2D<float4> g_currentRadiance : register(t0);
Texture2D<float4> g_normalRoughness : register(t1);
Texture2D<float> g_viewZ : register(t2);
Texture2D<float2> g_motionVectors : register(t3);
Texture2D<float4> g_historyPrevious : register(t4);
Texture2D<float2> g_momentsPrevious : register(t5);
Texture2D<float> g_viewZPrevious : register(t6);
Texture2D<float4> g_normalPrevious : register(t7);

RWTexture2D<float4> g_historyCurrent : register(u0);
RWTexture2D<float2> g_momentsCurrent : register(u1);
RWTexture2D<float4> g_filterOutput : register(u2);
RWTexture2D<float> g_viewZCurrent : register(u3);
RWTexture2D<float4> g_normalCurrent : register(u4);

float Luminance(float3 color)
{
    return dot(color, float3(0.2126, 0.7152, 0.0722));
}

float3 SanitizeRadiance(float3 color)
{
    color = max(color, 0.0);
    return float3(isfinite(color.x) ? color.x : 0.0,
                  isfinite(color.y) ? color.y : 0.0,
                  isfinite(color.z) ? color.z : 0.0);
}

int2 ClampPixel(int2 pixel)
{
    return clamp(pixel, int2(0, 0), int2(int(g_constants.width) - 1, int(g_constants.height) - 1));
}

// Manual bilinear fetch so reprojection needs no sampler state; the guides
// and history share the same weights.
float4 BilinearFetch4(Texture2D<float4> texture, float2 pixelPosition)
{
    const int2 base = int2(floor(pixelPosition));
    const float2 fraction = pixelPosition - float2(base);
    const float4 topLeft = texture.Load(int3(ClampPixel(base), 0));
    const float4 topRight = texture.Load(int3(ClampPixel(base + int2(1, 0)), 0));
    const float4 bottomLeft = texture.Load(int3(ClampPixel(base + int2(0, 1)), 0));
    const float4 bottomRight = texture.Load(int3(ClampPixel(base + int2(1, 1)), 0));
    return lerp(lerp(topLeft, topRight, fraction.x), lerp(bottomLeft, bottomRight, fraction.x), fraction.y);
}

float2 BilinearFetch2(Texture2D<float2> texture, float2 pixelPosition)
{
    const int2 base = int2(floor(pixelPosition));
    const float2 fraction = pixelPosition - float2(base);
    const float2 topLeft = texture.Load(int3(ClampPixel(base), 0));
    const float2 topRight = texture.Load(int3(ClampPixel(base + int2(1, 0)), 0));
    const float2 bottomLeft = texture.Load(int3(ClampPixel(base + int2(0, 1)), 0));
    const float2 bottomRight = texture.Load(int3(ClampPixel(base + int2(1, 1)), 0));
    return lerp(lerp(topLeft, topRight, fraction.x), lerp(bottomLeft, bottomRight, fraction.x), fraction.y);
}

[numthreads(8, 8, 1)]
void TemporalMain(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const int2 pixel = int2(dispatchThreadId.xy);
    if (pixel.x >= int(g_constants.width) || pixel.y >= int(g_constants.height))
    {
        return;
    }

    const float3 current = SanitizeRadiance(g_currentRadiance.Load(int3(pixel, 0)).rgb);
    const float4 normalRoughness = g_normalRoughness.Load(int3(pixel, 0));
    const float viewZ = g_viewZ.Load(int3(pixel, 0));
    const float2 motionNdc = g_motionVectors.Load(int3(pixel, 0));

    // Motion vectors store previous NDC minus current NDC.
    const float2 dimensions = float2(g_constants.width, g_constants.height);
    const float2 uv = (float2(pixel) + 0.5) / dimensions;
    const float2 previousUv = uv + float2(motionNdc.x * 0.5, -motionNdc.y * 0.5);
    const float2 previousPixel = previousUv * dimensions - 0.5;

    bool historyValid = g_constants.resetHistory == 0 && all(previousUv >= 0.0) && all(previousUv <= 1.0);

    float4 history = float4(current, 0.0);
    float2 moments = float2(Luminance(current), Luminance(current) * Luminance(current));
    if (historyValid)
    {
        // Validate against the nearest previous texel, not a bilinear blend:
        // blending depth across a silhouette or shrinking the normal by
        // interpolation falsely rejects history along edges and curved
        // surfaces during camera motion, dropping those pixels to a single
        // raw sample. Radiance and moments below stay bilinear.
        const int2 previousNearest = ClampPixel(int2(round(previousPixel)));
        const float previousViewZ = g_viewZPrevious.Load(int3(previousNearest, 0));
        const float3 previousNormalRaw = g_normalPrevious.Load(int3(previousNearest, 0)).xyz;
        const float previousNormalLength = length(previousNormalRaw);
        const float3 previousNormal =
            previousNormalLength > 0.5 ? previousNormalRaw / previousNormalLength : previousNormalRaw;

        // Disocclusion rejection: depth or normal disagreement, including
        // surface/background transitions (ViewZ == 0 marks a miss).
        const bool currentSurface = viewZ > 0.0;
        const bool previousSurface = previousViewZ > 0.0;
        if (currentSurface != previousSurface)
        {
            historyValid = false;
        }
        else if (currentSurface)
        {
            const float relativeDepthDifference = abs(viewZ - previousViewZ) / max(viewZ, 0.001);
            const float normalDot = dot(normalRoughness.xyz, previousNormal);
            if (relativeDepthDifference > 0.1 || normalDot < 0.9)
            {
                historyValid = false;
            }
        }
        else if (dot(normalRoughness.xyz, previousNormal) < 0.0 && length(previousNormal) > 0.5)
        {
            historyValid = false;
        }

        if (historyValid)
        {
            history = BilinearFetch4(g_historyPrevious, previousPixel);
            history.rgb = SanitizeRadiance(history.rgb);
            moments = BilinearFetch2(g_momentsPrevious, previousPixel);

            // Clamp stale history luminance to the current 3x3 neighborhood
            // so fireflies and leftover color cannot persist.
            float minLuminance = 1e30;
            float maxLuminance = 0.0;
            [unroll]
            for (int offsetY = -1; offsetY <= 1; ++offsetY)
            {
                [unroll]
                for (int offsetX = -1; offsetX <= 1; ++offsetX)
                {
                    const float3 neighbor = SanitizeRadiance(
                        g_currentRadiance.Load(int3(ClampPixel(pixel + int2(offsetX, offsetY)), 0)).rgb);
                    const float neighborLuminance = Luminance(neighbor);
                    minLuminance = min(minLuminance, neighborLuminance);
                    maxLuminance = max(maxLuminance, neighborLuminance);
                }
            }
            const float historyLuminance = Luminance(history.rgb);
            if (historyLuminance > 1e-6)
            {
                const float clampedLuminance = clamp(historyLuminance, minLuminance, maxLuminance);
                history.rgb *= clampedLuminance / historyLuminance;
            }
        }
    }

    const float previousLength = historyValid ? max(history.a, 0.0) : 0.0;
    const float historyLength = min(previousLength + 1.0, max(g_constants.historyCap, 1.0));
    const float alpha = 1.0 / historyLength;

    const float3 accumulated = lerp(history.rgb, current, alpha);
    const float currentLuminance = Luminance(current);
    const float2 currentMoments = float2(currentLuminance, currentLuminance * currentLuminance);
    const float2 accumulatedMoments = historyValid ? lerp(moments, currentMoments, alpha) : currentMoments;
    const float variance = max(accumulatedMoments.y - accumulatedMoments.x * accumulatedMoments.x, 0.0);

    g_historyCurrent[pixel] = float4(accumulated, historyLength);
    g_momentsCurrent[pixel] = accumulatedMoments;
    g_filterOutput[pixel] = float4(accumulated, variance);
    g_viewZCurrent[pixel] = viewZ;
    g_normalCurrent[pixel] = normalRoughness;
}

[numthreads(8, 8, 1)]
void AtrousMain(uint3 dispatchThreadId : SV_DispatchThreadID)
{
    const int2 pixel = int2(dispatchThreadId.xy);
    if (pixel.x >= int(g_constants.width) || pixel.y >= int(g_constants.height))
    {
        return;
    }

    // Atrous bindings reuse the temporal layout: t0 = filter input
    // (radiance + variance), t1 = normal/roughness, t2 = ViewZ,
    // t4 = current history (alpha = history length), u2 = filter output.
    const float4 center = g_currentRadiance.Load(int3(pixel, 0));
    const float3 centerNormal = g_normalRoughness.Load(int3(pixel, 0)).xyz;
    const float centerViewZ = g_viewZ.Load(int3(pixel, 0));
    const float centerLuminance = Luminance(center.rgb);

    float variance = max(center.a, 0.0);
    if (g_constants.stepSize == 1)
    {
        // Short-history pixels have unreliable temporal variance; fall back
        // to a spatial 7x7 luminance variance so newly exposed areas are
        // filtered as noisy instead of trusted.
        const float historyLength = g_historyPrevious.Load(int3(pixel, 0)).a;
        if (historyLength < 4.0)
        {
            float sum = 0.0;
            float sumSquares = 0.0;
            [unroll]
            for (int offsetY = -3; offsetY <= 3; ++offsetY)
            {
                [unroll]
                for (int offsetX = -3; offsetX <= 3; ++offsetX)
                {
                    const float neighborLuminance = Luminance(
                        g_currentRadiance.Load(int3(ClampPixel(pixel + int2(offsetX, offsetY)), 0)).rgb);
                    sum += neighborLuminance;
                    sumSquares += neighborLuminance * neighborLuminance;
                }
            }
            const float mean = sum / 49.0;
            const float spatialVariance = max(sumSquares / 49.0 - mean * mean, 0.0);
            variance = max(variance, spatialVariance);
        }
    }

    static const float kKernel[5] = {1.0 / 16.0, 4.0 / 16.0, 6.0 / 16.0, 4.0 / 16.0, 1.0 / 16.0};
    const float sigmaLuminance = max(g_constants.sigmaLuminance, 0.01) * sqrt(variance) + 1e-6;
    const bool centerHasNormal = length(centerNormal) > 0.5;

    float3 colorSum = float3(0.0, 0.0, 0.0);
    float weightSum = 0.0;
    float varianceSum = 0.0;
    float spatialWeightSum = 0.0;
    [unroll]
    for (int offsetY = -2; offsetY <= 2; ++offsetY)
    {
        [unroll]
        for (int offsetX = -2; offsetX <= 2; ++offsetX)
        {
            const int2 tapPixel = ClampPixel(pixel + int2(offsetX, offsetY) * int(g_constants.stepSize));
            const float4 tap = g_currentRadiance.Load(int3(tapPixel, 0));
            const float3 tapNormal = g_normalRoughness.Load(int3(tapPixel, 0)).xyz;
            const float tapViewZ = g_viewZ.Load(int3(tapPixel, 0));

            const float kernelWeight = kKernel[offsetX + 2] * kKernel[offsetY + 2];

            float depthWeight;
            if (centerViewZ <= 0.0 && tapViewZ <= 0.0)
            {
                depthWeight = 1.0;
            }
            else
            {
                const float denominator = max(g_constants.sigmaDepth, 0.001) * max(centerViewZ, 0.001) + 1e-6;
                depthWeight = exp(-abs(tapViewZ - centerViewZ) / denominator);
            }

            const bool tapHasNormal = length(tapNormal) > 0.5;
            float normalWeight;
            if (!centerHasNormal && !tapHasNormal)
            {
                normalWeight = 1.0;
            }
            else if (centerHasNormal && tapHasNormal)
            {
                normalWeight = pow(max(dot(centerNormal, tapNormal), 0.0), max(g_constants.normalPower, 1.0));
            }
            else
            {
                normalWeight = 0.0;
            }

            const float spatialWeight = kernelWeight * depthWeight * normalWeight;
            const float luminanceWeight =
                exp(-abs(Luminance(tap.rgb) - centerLuminance) / sigmaLuminance);
            const float weight = spatialWeight * luminanceWeight;

            colorSum += tap.rgb * weight;
            weightSum += weight;
            // Variance propagates with the spatial weights only, excluding
            // the luminance term (Schied et al. 2017, section 4.2).
            varianceSum += spatialWeight * spatialWeight * max(tap.a, 0.0);
            spatialWeightSum += spatialWeight;
        }
    }

    const float3 filtered = weightSum > 1e-6 ? colorSum / weightSum : center.rgb;
    const float filteredVariance =
        spatialWeightSum > 1e-6 ? varianceSum / (spatialWeightSum * spatialWeightSum) : variance;
    g_filterOutput[pixel] =
        float4(SanitizeRadiance(filtered), g_constants.finalOutput != 0 ? 1.0 : filteredVariance);
}
