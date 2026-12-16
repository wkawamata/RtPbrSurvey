cbuffer GridConstants : register(b0)
{
    // The engine uploads the transposed DirectXMath matrix.
    column_major float4x4 viewProjection;
    float4 originSpacing;
    float4 color;
    float4 parameters; // half extent, pixel width, viewport width, viewport height
    uint4 counts; // drawn lines, available lines
};

struct VSOutput
{
    float4 position : SV_POSITION;
    float4 color : COLOR0;
};

float3 GridPoint(uint axis, uint a, uint b)
{
    const int side = int(parameters.x * 2.0f + 1.0f);
    const float extent = parameters.x * originSpacing.w;
    const float coordA = (float(a) - parameters.x) * originSpacing.w;
    const float coordB = (float(b) - parameters.x) * originSpacing.w;

    if (axis == 0)
    {
        return originSpacing.xyz + float3(-extent, coordA, coordB);
    }
    if (axis == 1)
    {
        return originSpacing.xyz + float3(coordA, -extent, coordB);
    }
    return originSpacing.xyz + float3(coordA, coordB, -extent);
}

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
    const uint side = uint(parameters.x * 2.0f + 1.0f);
    const uint linesPerAxis = side * side;
    const uint lineId = min(
        uint((float(drawLineId) * float(counts.y)) / float(max(counts.x, 1))), counts.y - 1);
    const bool xzPlane = counts.z != 0;
    const uint axis = xzPlane ? (lineId < side ? 0u : 2u) : lineId / linesPerAxis;
    const uint localLineId = lineId % linesPerAxis;
    const uint aIndex = localLineId / side;
    const uint bIndex = localLineId % side;

    float3 start = GridPoint(axis, aIndex, bIndex);
    if (xzPlane)
    {
        const float offset = (float(lineId % side) - parameters.x) * originSpacing.w;
        start = originSpacing.xyz;
        if (axis == 0) start.z += offset;
        else start.x += offset;
    }
    float3 end = start;
    const float extent = parameters.x * originSpacing.w;
    if (axis == 0)
    {
        start.x = originSpacing.x - extent;
        end.x = originSpacing.x + extent;
    }
    else if (axis == 1)
    {
        start.y = originSpacing.y - extent;
        end.y = originSpacing.y + extent;
    }
    else
    {
        start.z = originSpacing.z - extent;
        end.z = originSpacing.z + extent;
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
    return input.color;
}
