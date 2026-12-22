cbuffer GridConstants : register(b0)
{
    // The engine uploads the transposed DirectXMath matrix.
    column_major float4x4 viewProjection;
    float4 originSpacing;
    float4 color;
    float4 parameters; // HDR white scale, pixel width, viewport width, viewport height
    uint4 counts; // drawn lines, available lines, X lines, Y lines
    uint4 gridCells; // XYZ cell counts, line stride
};

struct VSOutput
{
    float4 position : SV_POSITION;
    float4 color : COLOR0;
};

void ClipAgainstPositiveW(inout float4 a, inout float4 b, out bool valid)
{
    const float minimumW = 1e-5f;
    valid = true;
    if (a.w <= minimumW && b.w <= minimumW)
    {
        valid = false;
        return;
    }
    if (a.w <= minimumW)
    {
        a = lerp(a, b, saturate((minimumW - a.w) / (b.w - a.w)));
    }
    if (b.w <= minimumW)
    {
        b = lerp(a, b, saturate((a.w - minimumW) / (a.w - b.w)));
    }
}

void ClipAgainstNearPlane(inout float4 a, inout float4 b, out bool valid)
{
    valid = true;
    if (a.z < 0.0f && b.z < 0.0f)
    {
        valid = false;
        return;
    }
    if (a.z < 0.0f)
    {
        a = lerp(a, b, saturate(-a.z / (b.z - a.z)));
    }
    if (b.z < 0.0f)
    {
        b = lerp(a, b, saturate(a.z / (a.z - b.z)));
    }
}

VSOutput VSMain(uint vertexId : SV_VertexID)
{
    const uint drawLineId = vertexId / 6;
    const uint cornerId = vertexId % 6;
    const uint lineId = counts.x == counts.y ? drawLineId : min(
        uint((float(drawLineId) * float(counts.y)) / float(max(counts.x, 1))), counts.y - 1);
    const uint stride = max(gridCells.w, 1);
    const uint3 nodes = (gridCells.xyz + stride - 1) / stride + 1;
    float3 start = originSpacing.xyz;
    float3 end;
    if (lineId < counts.z)
    {
        start.yz += float2(min(uint2(lineId / nodes.z, lineId % nodes.z) * stride, gridCells.yz)) * originSpacing.w;
        end = start + float3(gridCells.x * originSpacing.w, 0, 0);
    }
    else if (lineId - counts.z < counts.w)
    {
        const uint localId = lineId - counts.z;
        start.xz += float2(min(uint2(localId / nodes.z, localId % nodes.z) * stride, gridCells.xz)) * originSpacing.w;
        end = start + float3(0, gridCells.y * originSpacing.w, 0);
    }
    else
    {
        const uint localId = lineId - counts.z - counts.w;
        start.xy += float2(min(uint2(localId / nodes.y, localId % nodes.y) * stride, gridCells.xy)) * originSpacing.w;
        end = start + float3(0, 0, gridCells.z * originSpacing.w);
    }
    float4 clipA = mul(float4(start, 1.0f), viewProjection);
    float4 clipB = mul(float4(end, 1.0f), viewProjection);
    bool validW;
    ClipAgainstPositiveW(clipA, clipB, validW);
    bool validNear;
    if (validW)
    {
        ClipAgainstNearPlane(clipA, clipB, validNear);
    }
    else
    {
        validNear = false;
    }

    const float2 ndcA = clipA.xy / max(clipA.w, 1e-5f);
    const float2 ndcB = clipB.xy / max(clipB.w, 1e-5f);
    const float2 pixelDelta = (ndcB - ndcA) * parameters.zw * 0.5f;
    const float pixelLength = length(pixelDelta);
    const float2 perpendicular = pixelLength > 1e-4f
        ? float2(-pixelDelta.y, pixelDelta.x) / pixelLength
        : float2(0.0f, 1.0f);
    const float2 ndcOffset = perpendicular * (parameters.y / parameters.zw);

    const bool useB = cornerId == 1 || cornerId == 3 || cornerId == 4;
    const bool positiveSide = cornerId == 0 || cornerId == 1 || cornerId == 3;
    float4 clipPosition = useB ? clipB : clipA;
    clipPosition.xy += ndcOffset * (positiveSide ? 1.0f : -1.0f) * clipPosition.w;

    VSOutput output;
    output.position = validNear ? clipPosition : float4(2.0f, 2.0f, 2.0f, 1.0f);
    output.color = color;
    return output;
}

float4 PSMain(VSOutput input) : SV_TARGET
{
    if (parameters.x <= 0)
        return input.color;
    const float3 rgb = saturate(input.color.rgb);
    const float3 linear709 = lerp(pow((rgb + 0.055) / 1.055, 2.4), rgb / 12.92, rgb <= 0.04045);
    const float3x3 rec709ToRec2020 = float3x3(
        0.6274040, 0.3292820, 0.0433136,
        0.0690970, 0.9195400, 0.0113612,
        0.0163916, 0.0880132, 0.8955950);
    const float3 l = pow(saturate(mul(rec709ToRec2020, linear709) * parameters.x), 2610.0 / 16384.0);
    return float4(pow((3424.0 / 4096.0 + (2413.0 / 128.0) * l) /
                      (1.0 + (2392.0 / 128.0) * l), 2523.0 / 32.0), input.color.a);
}
