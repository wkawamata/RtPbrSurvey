//*********************************************************
//
// Copyright (c) Microsoft. All rights reserved.
// This code is licensed under the MIT License (MIT).
// THIS CODE IS PROVIDED *AS IS* WITHOUT WARRANTY OF
// ANY KIND, EITHER EXPRESS OR IMPLIED, INCLUDING ANY
// IMPLIED WARRANTIES OF FITNESS FOR A PARTICULAR
// PURPOSE, MERCHANTABILITY, OR NON-INFRINGEMENT.
//
//*********************************************************

// Billboard particle rendering (Phase 1: rendering only, no simulation).
// Each instance expands to one camera-facing quad in the vertex shader from
// the particle structured buffer. The layout of ParticleData must match
// RtPbrSurvey::ParticleGpuData in Shared/ParticleData.h (64 bytes).

cbuffer ParticleConstants : register(b0)
{
    float4x4 viewProjection;
    float3 cameraRight;
    float constantsPadding0;
    float3 cameraUp;
    float constantsPadding1;
    float3 cameraPosition;
    uint useTexture;
    float2 viewportSize;
    float arrowWidth;
    uint glyphMode;
    float arrowLengthScale;
    float arrowMaxLength;
    float hdrWhiteScale;
    float constantsPadding2;
};

struct ParticleData
{
    float3 position;
    float rotation;
    float4 color;
    float4 uvRect;
    float2 size;
    float2 padding;
};

StructuredBuffer<ParticleData> Particles : register(t0);
Texture2D SpriteTexture : register(t1);
SamplerState LinearSampler : register(s0);

struct PSInput
{
    float4 position : SV_POSITION;
    float4 color : COLOR;
    float2 uv : TEXCOORD0;
    float2 localUv : TEXCOORD1;
};

// Arrow instances use uvRect.xyz as world-space displacement and color as RGBA.
bool ClipSegment(inout float4 a, inout float4 b)
{
    if (a.w < 1e-5 && b.w < 1e-5)
        return false;
    if (a.w < 1e-5)
        a = lerp(a, b, (1e-5 - a.w) / (b.w - a.w));
    if (b.w < 1e-5)
        b = lerp(b, a, (1e-5 - b.w) / (a.w - b.w));
    if (a.z < 0 && b.z < 0)
        return false;
    if (a.z < 0)
        a = lerp(a, b, -a.z / (b.z - a.z));
    if (b.z < 0)
        b = lerp(b, a, -b.z / (a.z - b.z));
    return true;
}

PSInput ArrowVertex(ParticleData particle, uint vertexId)
{
    PSInput result = (PSInput)0;
    result.color = particle.color;
    result.position = float4(2, 2, 2, 1);
    float3 vector = particle.uvRect.xyz * arrowLengthScale;
    float rawLength = length(vector);
    if (arrowMaxLength > 0 && rawLength > arrowMaxLength)
        vector *= arrowMaxLength / rawLength;
    float magnitude = length(vector);
    if (magnitude < 1e-6)
        return result;
    float3 direction = vector / magnitude;
    float3 side = normalize(cross(direction, abs(direction.z) < 0.9 ? float3(0,0,1) : float3(0,1,0)));
    float3 tip = particle.position + vector;
    uint segment = vertexId / 6;
    float3 start = segment == 0 ? particle.position :
        tip - 0.35 * vector + (segment == 1 ? 1 : -1) * 0.22 * magnitude * side;
    float4 a = mul(float4(start, 1), viewProjection);
    float4 b = mul(float4(tip, 1), viewProjection);
    if (!ClipSegment(a, b))
        return result;
    float2 delta = (b.xy / b.w - a.xy / a.w) * viewportSize;
    float pixelLength = length(delta);
    if (pixelLength < 1e-4)
        return result;
    float2 offset = float2(-delta.y, delta.x) / pixelLength * arrowWidth / viewportSize;
    uint corner = vertexId % 6;
    bool end = corner == 1 || corner == 3 || corner == 4;
    bool positive = corner == 0 || corner == 1 || corner == 3;
    result.position = end ? b : a;
    result.position.xy += offset * (positive ? 1 : -1) * result.position.w;
    return result;
}

// A cell instance is a world-space cube with side length size.x.
PSInput CellVertex(ParticleData particle, uint vertexId)
{
    PSInput result = (PSInput)0;
    uint face = vertexId / 6;
    uint axis = face / 2;
    float side = (face & 1) == 0 ? -1.0 : 1.0;
    float halfSize = particle.size.x * 0.5;
    float3 view = cameraPosition - particle.position;
    bool inside = all(abs(view) <= halfSize);
    result.position = float4(2, 2, 2, 1);
    if (!inside && view[axis] * side <= halfSize)
        return result;

    const uint corner = vertexId % 6;
    const bool right = corner == 1 || corner == 3 || corner == 4;
    const bool top = corner == 2 || corner == 4 || corner == 5;
    float3 offset = 0;
    offset[axis] = side;
    offset[(axis + 1) % 3] = right ? 1.0 : -1.0;
    offset[(axis + 2) % 3] = top ? 1.0 : -1.0;
    result.position = mul(float4(particle.position + halfSize * offset, 1), viewProjection);
    result.color = particle.color;
    // Subtle face shading reveals the shape without changing the chosen alpha.
    result.color.rgb *= axis == 1 ? 1.0 : axis == 0 ? 0.78 : 0.9;
    return result;
}

PSInput VSMain(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
{
    ParticleData particle = Particles[instanceId];
    if (glyphMode == 1)
        return ArrowVertex(particle, vertexId);
    if (glyphMode == 2)
        return CellVertex(particle, vertexId);

    // Triangle-strip corners: (0,0), (1,0), (0,1), (1,1).
    float2 corner = float2(float(vertexId & 1), float((vertexId >> 1) & 1));
    float2 centered = corner * 2.0f - 1.0f;

    float sinRotation = sin(particle.rotation);
    float cosRotation = cos(particle.rotation);
    float2 rotated = float2(centered.x * cosRotation - centered.y * sinRotation,
                            centered.x * sinRotation + centered.y * cosRotation);

    float3 worldPosition = particle.position +
        cameraRight * (rotated.x * particle.size.x * 0.5f) +
        cameraUp * (rotated.y * particle.size.y * 0.5f);

    PSInput result;
    result.position = mul(float4(worldPosition, 1.0f), viewProjection);
    result.color = particle.color;
    result.uv = particle.uvRect.xy + corner * particle.uvRect.zw;
    result.localUv = corner;
    return result;
}

float4 PresentationColor(float4 color)
{
    if (hdrWhiteScale <= 0.0)
        return color;
    const float3 rgb = saturate(color.rgb);
    const float3 linear709 = lerp(pow((rgb + 0.055) / 1.055, 2.4), rgb / 12.92, rgb <= 0.04045);
    const float3x3 rec709ToRec2020 = float3x3(
        0.6274040, 0.3292820, 0.0433136,
        0.0690970, 0.9195400, 0.0113612,
        0.0163916, 0.0880132, 0.8955950);
    const float3 l = pow(saturate(mul(rec709ToRec2020, linear709) * hdrWhiteScale), 2610.0 / 16384.0);
    const float3 pq = pow((3424.0 / 4096.0 + (2413.0 / 128.0) * l) /
                          (1.0 + (2392.0 / 128.0) * l), 2523.0 / 32.0);
    return float4(pq, color.a);
}

float4 PSMain(PSInput input) : SV_TARGET
{
    if (glyphMode != 0)
        return PresentationColor(input.color);
    float4 textureColor = float4(1.0f, 1.0f, 1.0f, 1.0f);
    if (useTexture != 0)
    {
        textureColor = SpriteTexture.Sample(LinearSampler, input.uv);
    }
    else
    {
        // Procedural soft disc so the pass works with no texture asset.
        float2 centered = input.localUv * 2.0f - 1.0f;
        float falloff = saturate(1.0f - dot(centered, centered));
        textureColor = float4(1.0f, 1.0f, 1.0f, falloff * falloff);
    }
    return PresentationColor(input.color * textureColor);
}
