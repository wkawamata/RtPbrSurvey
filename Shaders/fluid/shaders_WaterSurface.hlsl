
cbuffer WaterConstants : register(b0)
{
    float4x4 viewProjection;
    float4x4 inverseViewProjection;
    float3 cameraPosition;
    float radius;
    float3 cameraRight;
    float width;
    float3 cameraUp;
    float height;
    uint filterAxis;
};
struct Particle
{
    float3 position;
    float rotation;
    float4 color;
    float4 uv;
    float2 size;
    float2 padding;
};
StructuredBuffer<Particle> particles : register(t0);
Texture2D<float> opaqueDepth : register(t1);
Texture2D<float> surfaceDepth : register(t2);
Texture2D<float> thickness : register(t3);
Texture2D<float4> opaqueColor : register(t4);
SamplerState linearClamp : register(s0);
static const float InvalidDepth = 10000;

float3 Unproject(float2 pixel, float depth)
{
    float2 ndc = pixel / float2(width, height) * float2(2, -2) + float2(-1, 1);
    float4 world = mul(float4(ndc, depth, 1), inverseViewProjection);
    return world.xyz / world.w;
}

float3 Ray(float2 pixel)
{
    return normalize(Unproject(pixel, 0.5) - cameraPosition);
}

float SceneDistance(int2 pixel)
{
    float depth = opaqueDepth.Load(int3(pixel, 0));
    return depth >= 0.999999 ? InvalidDepth :
        length(Unproject(float2(pixel) + 0.5, depth) - cameraPosition);
}

struct Splat
{
    float4 position : SV_POSITION;
    nointerpolation float3 center : TEXCOORD0;
};

Splat SplatVS(uint vertex : SV_VertexID, uint instance : SV_InstanceID)
{
    Splat result;
    result.center = particles[instance].position;
    float2 corner = float2(vertex & 1, (vertex >> 1) & 1) * 2 - 1;
    float distance = length(result.center - cameraPosition);
    float extent = radius * 1.5;
    if (distance < radius * 2)
        extent = radius * 4;
    float3 world = result.center + extent * (corner.x * cameraRight + corner.y * cameraUp);
    result.position = mul(float4(world, 1), viewProjection);
    return result;
}
struct SplatOutput
{
    float depth : SV_Target0;
    float thickness : SV_Target1;
};
SplatOutput SplatPS(Splat input)
{
    float3 ray = Ray(input.position.xy);
    float3 offset = input.center - cameraPosition;
    float b = dot(ray, offset);
    float discriminant = b * b - dot(offset, offset) + radius * radius;
    if (discriminant <= 0)
        discard;
    float root = sqrt(discriminant);
    float front = max(b - root, 0.001);
    float back = min(b + root, SceneDistance(int2(input.position.xy)));
    if (back <= front)
        discard;
    SplatOutput output;
    output.depth = front;
    output.thickness = back - front;
    return output;
}

float4 FullscreenVS(uint id : SV_VertexID) : SV_POSITION
{
    float2 uv = float2((id << 1) & 2, id & 2);
    return float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
}

float FilterPS(float4 position : SV_POSITION) : SV_Target
{
    int2 p = int2(position.xy);
    float center = surfaceDepth.Load(int3(p, 0));
    if (center >= InvalidDepth)
        return InvalidDepth;
    float total = 0;
    float weightSum = 0;
    int2 direction = filterAxis == 0 ? int2(1, 0) : int2(0, 1);
    [unroll] for (int i = -4; i <= 4; ++i)
    {
        int2 q = clamp(p + 2 * i * direction, int2(0, 0), int2(width, height) - 1);
        float sampleDepth = surfaceDepth.Load(int3(q, 0));
        float edge = (sampleDepth - center) / (radius * 1.5);
        float weight = sampleDepth < InvalidDepth ? exp(-0.10 * i * i - edge * edge) : 0;
        total += sampleDepth * weight;
        weightSum += weight;
    }
    return total / max(weightSum, 0.00001);
}

float3 SurfacePoint(int2 p, float center)
{
    p = clamp(p, int2(0, 0), int2(width, height) - 1);
    float depth = surfaceDepth.Load(int3(p, 0));
    if (depth >= InvalidDepth || abs(depth - center) > radius * 3)
        depth = center;
    return cameraPosition + Ray(float2(p) + 0.5) * depth;
}

float4 CompositePS(float4 position : SV_POSITION) : SV_Target
{
    int2 p = int2(position.xy);
    float depth = surfaceDepth.Load(int3(p, 0));
    if (depth >= InvalidDepth || depth >= SceneDistance(p))
        discard;
    float3 ray = Ray(position.xy);
    float3 dx = SurfacePoint(p + int2(1, 0), depth) - SurfacePoint(p - int2(1, 0), depth);
    float3 dy = SurfacePoint(p + int2(0, 1), depth) - SurfacePoint(p - int2(0, 1), depth);
    float3 normal = cross(dx, dy);
    normal = dot(normal, normal) > 1e-12 ? normalize(normal) : -ray;
    if (dot(normal, ray) > 0)
        normal = -normal;
    float fresnel = 0.0204 + (1 - 0.0204) * pow(1 - saturate(dot(-ray, normal)), 5);
    float3 transmitted = refract(ray, normal, 1.0 / 1.333);
    float3 world = cameraPosition + ray * depth;
    float4 refractedClip = mul(float4(world + transmitted * 0.18, 1), viewProjection);
    float2 refractedUV = refractedClip.xy / max(refractedClip.w, 1e-5) * float2(0.5, -0.5) + 0.5;
    float2 originalUV = position.xy / float2(width, height);
    if (any(refractedUV < 0) || any(refractedUV > 1) ||
        SceneDistance(clamp(int2(refractedUV * float2(width, height)), int2(0, 0), int2(width, height) - 1)) < depth)
        refractedUV = originalUV;
    float3 background = opaqueColor.SampleLevel(linearClamp, refractedUV, 0).rgb;
    float path = thickness.Load(int3(p, 0)) * 0.22;
    float3 transmission = exp(-float3(2.6, 0.85, 0.32) * path);
    float3 reflected = reflect(ray, normal);
    float sky = saturate(reflected.y * 0.5 + 0.5);
    float3 environment = lerp(float3(0.07, 0.1, 0.12), float3(0.65, 0.83, 1.1), sky);
    float highlight = pow(saturate(dot(reflected, normalize(float3(-0.5, 0.8, 0.4)))), 48);
    environment += 3 * highlight;
    float3 scatter = float3(0.025, 0.12, 0.17) * (1 - transmission);
    return float4(lerp(background * transmission + scatter, environment, fresnel), 1);
}
