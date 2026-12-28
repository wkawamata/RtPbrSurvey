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

cbuffer ViewProjCB : register(b0)
{
    float4x4 viewProjection;
};

cbuffer PresentationColor : register(b1)
{
    float hdrWhiteScale;
};

struct VSInput
{
    float3 position : POSITION;
    float4 color : COLOR;
};

struct PSInput
{
    float4 position : SV_POSITION;
    float4 color : COLOR;
};

PSInput VSMain(VSInput input)
{
    PSInput result;
    result.position = mul(float4(input.position, 1.0f), viewProjection);
    result.color = input.color;
    return result;
}

float4 PSMain(PSInput input) : SV_TARGET
{
    if (hdrWhiteScale <= 0.0)
    {
        return input.color;
    }

    const float3 rgb = saturate(input.color.rgb);
    const float3 linear709 = lerp(pow((rgb + 0.055) / 1.055, 2.4), rgb / 12.92, rgb <= 0.04045);
    const float3x3 rec709ToRec2020 = float3x3(
        0.6274040, 0.3292820, 0.0433136,
        0.0690970, 0.9195400, 0.0113612,
        0.0163916, 0.0880132, 0.8955950);
    const float3 pqInput = saturate(mul(rec709ToRec2020, linear709) * hdrWhiteScale);
    const float3 l = pow(pqInput, 2610.0 / 16384.0);
    const float3 pq = pow((3424.0 / 4096.0 + (2413.0 / 128.0) * l) /
                          (1.0 + (2392.0 / 128.0) * l), 2523.0 / 32.0);
    return float4(pq, input.color.a);
}
