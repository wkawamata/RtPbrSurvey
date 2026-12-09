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

PSInput VSMain(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
{
    ParticleData particle = Particles[instanceId];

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

float4 PSMain(PSInput input) : SV_TARGET
{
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
    return input.color * textureColor;
}
