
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
    float3 boundsMinimum;
    float3 boundsMaximum;
    float foamEnabled;
    uint wideShape;
    float wideTime;
    float wideFlow;
    float wideLevel;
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
Texture2D<float2> thickness : register(t3);
Texture2D<float4> opaqueColor : register(t4);
StructuredBuffer<float4> riverSamples : register(t5);
SamplerState linearClamp : register(s0);
static const float InvalidDepth = 10000;

float3 Unproject(float2 pixel, float depth)
{
    float2 ndc = pixel / float2(width, height) * float2(2, -2) + float2(-1, 1);
    float4 world = mul(float4(ndc, depth, 1), inverseViewProjection);
    return world.xyz / world.w;
}

bool OrthographicView()
{
    return (filterAxis & 2u) != 0;
}

struct WaterRay
{
    float3 origin;
    float3 direction;
};

WaterRay ViewRay(float2 pixel)
{
    WaterRay ray;
    if (OrthographicView())
    {
        ray.origin = Unproject(pixel, 0.0);
        ray.direction = normalize(Unproject(pixel, 1.0) - ray.origin);
    }
    else
    {
        ray.origin = cameraPosition;
        ray.direction = normalize(Unproject(pixel, 0.5) - cameraPosition);
    }
    return ray;
}

float SceneDistance(int2 pixel)
{
    const float depth = opaqueDepth.Load(int3(pixel, 0));
    if (depth >= 0.999999)
        return InvalidDepth;
    const float2 center = float2(pixel) + 0.5;
    const float3 world = Unproject(center, depth);
    if (!OrthographicView())
        return length(world - cameraPosition);
    const WaterRay ray = ViewRay(center);
    return dot(world - ray.origin, ray.direction);
}

// Restrict the splat ray segment to the fluid domain. Handle parallel rays
// explicitly to avoid NaNs when a ray lies on a box face.
bool WaterBounds(WaterRay ray, out float nearDistance, out float farDistance)
{
    nearDistance = 0.001;
    farDistance = InvalidDepth;
    [unroll] for (uint axis = 0; axis < 3; ++axis)
    {
        if (abs(ray.direction[axis]) < 1e-7)
        {
            if (ray.origin[axis] < boundsMinimum[axis] || ray.origin[axis] > boundsMaximum[axis])
                return false;
        }
        else
        {
            const float a = (boundsMinimum[axis] - ray.origin[axis]) / ray.direction[axis];
            const float b = (boundsMaximum[axis] - ray.origin[axis]) / ray.direction[axis];
            nearDistance = max(nearDistance, min(a, b));
            farDistance = min(farDistance, max(a, b));
        }
    }
    return farDistance > nearDistance;
}

struct Splat
{
    float4 position : SV_POSITION;
    nointerpolation float3 center : TEXCOORD0;
    nointerpolation float foam : TEXCOORD1;
};

Splat SplatVS(uint vertex : SV_VertexID, uint instance : SV_InstanceID)
{
    Splat result;
    result.center = particles[instance].position;
    result.foam = foamEnabled * saturate(particles[instance].padding.x);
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
    float2 thickness : SV_Target1;
};
SplatOutput SplatPS(Splat input)
{
    const WaterRay ray = ViewRay(input.position.xy);
    float3 offset = input.center - ray.origin;
    float b = dot(ray.direction, offset);
    float discriminant = b * b - dot(offset, offset) + radius * radius;
    if (discriminant <= 0)
        discard;
    float domainNear, domainFar;
    if (!WaterBounds(ray, domainNear, domainFar))
        discard;
    float root = sqrt(discriminant);
    float front = max(b - root, domainNear);
    float back = min(min(b + root, domainFar), SceneDistance(int2(input.position.xy)));
    if (back <= front)
        discard;
    SplatOutput output;
    output.depth = front;
    const float segment = back - front;
    output.thickness = float2(segment, segment * input.foam);
    return output;
}

float4 FullscreenVS(uint id : SV_VertexID) : SV_POSITION
{
    float2 uv = float2((id << 1) & 2, id & 2);
    return float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
}

float PixelRadius(float2 pixel, float depth)
{
    const WaterRay ray = ViewRay(pixel);
    float3 world = ray.origin + ray.direction * depth;
    float4 clip = mul(float4(world + cameraRight * radius, 1), viewProjection);
    float2 projected = (clip.xy / max(clip.w, 1e-5) * float2(0.5, -0.5) + 0.5) * float2(width, height);
    return max(length(projected - pixel), 1.0);
}

float FilterPS(float4 position : SV_POSITION) : SV_Target
{
    const int2 p = int2(position.xy);
    const int2 limit = int2(width, height) - 1;
    const int2 direction = (filterAxis & 1u) == 0 ? int2(1, 0) : int2(0, 1);
    float center = surfaceDepth.Load(int3(p, 0));
    const float opaque = SceneDistance(p);
    if (center >= InvalidDepth)
    {
        // Bridge single-pixel holes only if both sides belong to the same sheet.
        const float a = surfaceDepth.Load(int3(clamp(p - direction, 0, limit), 0));
        const float b = surfaceDepth.Load(int3(clamp(p + direction, 0, limit), 0));
        if (a >= InvalidDepth || b >= InvalidDepth || abs(a - b) > radius || max(a,b) >= opaque)
            return InvalidDepth;
        center = 0.5 * (a + b);
    }
    const int stride = int(clamp(round(PixelRadius(position.xy, center) / 4.0), 1, 4));
    float total = 0;
    float weightSum = 0;
    [unroll] for (int i = -6; i <= 6; ++i)
    {
        const int2 q = clamp(p + stride * i * direction, 0, limit);
        const float sampleDepth = surfaceDepth.Load(int3(q, 0));
        const float edge = (sampleDepth - center) / (radius * 1.15);
        const float weight = sampleDepth < InvalidDepth && sampleDepth < opaque ?
            exp(-0.055 * i * i - edge * edge) : 0;
        total += sampleDepth * weight;
        weightSum += weight;
    }
    return weightSum > 0.00001 ? total / weightSum : center;
}

float FilteredThickness(int2 p, float depth, out float coverage, out float foam)
{
    const int2 limit = int2(width, height) - 1;
    const float2 raw = thickness.Load(int3(p, 0));
    float2 total = 0;
    float weightSum = 0;
    [unroll] for (int y = -1; y <= 1; ++y)
    {
        [unroll] for (int x = -1; x <= 1; ++x)
        {
            const int2 q = clamp(p + int2(x, y) * 2, 0, limit);
            const float d = surfaceDepth.Load(int3(q, 0));
            const float edge = (d - depth) / max(radius, 1e-5);
            const float weight = d < InvalidDepth ? exp(-0.6 * (x*x+y*y) - edge*edge) : 0;
            total += thickness.Load(int3(q, 0)) * weight;
            weightSum += weight;
        }
    }
    const float2 smoothed = weightSum > 0.001 ? total / weightSum : raw;
    // Preserve the optical depth of thin sheets while softening subpixel edges.
    coverage = raw.x > 0 ? max(0.3, saturate(raw.x / 0.012)) : 0.35 * saturate(smoothed.x / 0.012);
    const float2 filtered = lerp(raw, smoothed, 0.55);
    foam = saturate(filtered.y / max(filtered.x, 0.001));
    return filtered.x * 0.22;
}
float3 SurfacePoint(int2 p, float center)
{
    p = clamp(p, int2(0, 0), int2(width, height) - 1);
    float depth = surfaceDepth.Load(int3(p, 0));
    if (depth >= InvalidDepth || abs(depth - center) > radius * 3)
        depth = center;
    const WaterRay ray = ViewRay(float2(p) + 0.5);
    return ray.origin + ray.direction * depth;
}

// The analytic height field is evaluated in world XZ. Each disturbance has
// a finite-width front that travels at the shallow-water reference speed.
float3 WideWave(float2 xz, float3 sourceAndAge, float amplitude)
{
    if (amplitude <= 0)
        return 0;
    const float2 offset = xz - sourceAndAge.xy;
    const float r = length(offset);
    const float age = sourceAndAge.z;
    const float delta = r - 2.5 * age;
    const float inverseWidth = 1.0 / 0.85;
    const float u = delta * inverseWidth;
    if (abs(u) >= 1)
        return 0;
    const float envelope = 1 - u * u;
    const float phase = 7.0 * delta;
    const float faded = amplitude * (1 - exp(-8 * age)) * exp(-0.36 * age) / sqrt(1 + r);
    const float slope = faded * (-4 * u * inverseWidth * envelope * cos(phase) -
                                  7 * envelope * envelope * sin(phase));
    return float3(slope * offset / max(r, 0.05), faded * envelope * envelope * cos(phase));
}

float3 WideHeightAndSlope(float2 xz)
{
    const float2 outletDirection = float2(boundsMinimum.y, boundsMaximum.y);
    const float outgoing = (wideShape & 4) != 0
        ? smoothstep(0, 0.5, dot(xz - cameraUp.xy, outletDirection)) : 1;
    return WideWave(xz, cameraRight, radius) + WideWave(xz, cameraUp, foamEnabled) * outgoing;
}

float RiverFootprint(float2 worldXZ, uint sampleCount, out float2 riverCoordinates)
{
    float closest = 3.402823e38;
    float outline = 2.0;
    riverCoordinates = 0;
    float4 a = riverSamples[0];
    [loop] for (uint i = 1; i < sampleCount; ++i)
    {
        const float4 b = riverSamples[i];
        const float2 segment = b.xy - a.xy;
        const float2 offset = worldXZ - a.xy;
        const float lengthSquared = dot(segment, segment);
        if (lengthSquared > 0)
        {
            const float t = saturate(dot(offset, segment) / lengthSquared);
            const float2 separation = offset - t * segment;
            const float distanceSquared = dot(separation, separation);
            if (distanceSquared < closest)
            {
                closest = distanceSquared;
                outline = sqrt(distanceSquared) / lerp(a.z, b.z, t);
                riverCoordinates = float2((segment.x * offset.y - segment.y * offset.x) * rsqrt(lengthSquared),
                    lerp(a.w, b.w, t));
            }
        }
        a = b;
    }
    return outline;
}

static const float3 WideWaterAbsorption = float3(1.35, 0.55, 0.28);
static const float3 WideWaterScatter = float3(0.032, 0.14, 0.18);
static const float3 WideWaterHorizon = float3(0.10, 0.16, 0.21);
static const float3 WideWaterSky = float3(0.67, 0.82, 0.96);

float4 CompositeWideWater(float2 pixel)
{
    const WaterRay viewRay = ViewRay(pixel);
    const float3 ray = viewRay.direction;
    if (abs(ray.y) < 1e-6)
        discard;
    const float planeDistance = (wideLevel - viewRay.origin.y) / ray.y;
    if (planeDistance <= 0)
        discard;
    float distance = planeDistance;
    if (abs(ray.y) > 0.04)
    {
        // Refine the ray hit around the horizontal reference plane.
        [unroll] for (int step = 0; step < 2; ++step)
        {
            const float2 xz = (viewRay.origin + ray * distance).xz;
            distance = planeDistance + WideHeightAndSlope(xz).z / ray.y;
        }
    }
    const int2 p = int2(pixel);
    const float opaque = SceneDistance(p);
    if (distance <= 0 || distance >= opaque)
        discard;

    const float3 world = viewRay.origin + ray * distance;
    const float2 halfSize = 0.5 * (boundsMaximum.xz - boundsMinimum.xz);
    const float2 center = 0.5 * (boundsMaximum.xz + boundsMinimum.xz);
    const float2 footprint = (world.xz - center) / halfSize;
    const uint shape = wideShape & 3;
    const float boundsDistance = max(abs(footprint.x), abs(footprint.y));
    float2 ripplePosition = world.xz;
    float outline = shape == 2 ? length(footprint) : boundsDistance;
    if (shape == 3)
    {
        if (boundsDistance > 1)
            discard;
        outline = RiverFootprint(world.xz, wideShape >> 8, ripplePosition);
    }
    if (outline >= 1)
        discard;

    // The opaque scene supplies optical path length, including terrain and immersed objects.
    const float path = min(opaque - distance, 3.0);
    const float depth = path * abs(ray.y);
    const float2 advance = float2(0, wideFlow * wideTime);
    const float2 ripple = ripplePosition - advance;
    const float3 wave = WideHeightAndSlope(world.xz);
    const float3 normal = normalize(float3(0.035 * sin(dot(ripple, float2(4.8, 2.1))) - wave.x,
        1, 0.035 * cos(dot(ripple, float2(-2.7, 5.3))) - wave.y));
    const float fresnel = 0.02 + 0.98 * pow(1 - saturate(dot(normal, -ray)), 5);
    const float3 transmission = exp(-WideWaterAbsorption * path);
    const float3 base = opaqueColor.Load(int3(p, 0)).rgb;
    const float3 scatter = WideWaterScatter;
    const float sky = saturate(reflect(ray, normal).y * 0.5 + 0.5);
    const float3 reflected = lerp(WideWaterHorizon, WideWaterSky, sky);
    const float3 water = lerp(base * transmission + scatter * (1 - transmission), reflected, fresnel)
        + float3(0.32, 0.46, 0.54) * saturate(4.0 * wave.z);
    const float shore = (1.0 - smoothstep(0.94, 1.0, outline)) * saturate(depth * 10.0);
    return float4(lerp(base, water, shore), 1);
}

float4 CompositePicWater(float4 position, bool hybrid)
{
    int2 p = int2(position.xy);
    float depth = surfaceDepth.Load(int3(p, 0));
    if (depth >= InvalidDepth)
        discard;
    const WaterRay viewRay = ViewRay(position.xy);
    const float3 ray = viewRay.direction;
    float domainNear, domainFar;
    if (!WaterBounds(viewRay, domainNear, domainFar) || depth >= domainFar)
        discard;
    depth = max(depth, domainNear);
    if (depth >= InvalidDepth || depth >= SceneDistance(p))
        discard;
    const float3 world = viewRay.origin + ray * depth;
    float blend = 1.0;
    const bool splineHybrid = hybrid && (wideShape & 3) == 3;
    if (hybrid)
    {
        const float2 edge = min(world.xz - boundsMinimum.xz, boundsMaximum.xz - world.xz);
        const float2 span = boundsMaximum.xz - boundsMinimum.xz;
        const float transition = splineHybrid ? clamp(0.25 * min(span.x, span.y), 0.75, 2.5) : 0.75;
        blend = smoothstep(0.0, transition, min(edge.x, edge.y));
        if (blend <= 0.0)
            discard;
    }
    const int normalStep = int(clamp(round(PixelRadius(position.xy, depth) / 3.0), 1, 4));
    float3 dx = SurfacePoint(p + int2(normalStep, 0), depth) - SurfacePoint(p - int2(normalStep, 0), depth);
    float3 dy = SurfacePoint(p + int2(0, normalStep), depth) - SurfacePoint(p - int2(0, normalStep), depth);
    float3 normal = cross(dx, dy);
    normal = dot(normal, normal) > 1e-12 ? normalize(normal) : -ray;
    if (dot(normal, ray) > 0)
        normal = -normal;
    if (splineHybrid)
    {
        const float3 flatNormal = ray.y <= 0.0 ? float3(0, 1, 0) : float3(0, -1, 0);
        normal = normalize(lerp(flatNormal, normal, blend));
    }
    float fresnel = 0.0204 + (1 - 0.0204) * pow(1 - saturate(dot(-ray, normal)), 5);
    float3 transmitted = refract(ray, normal, 1.0 / 1.333);
    float coverage;
    float foam;
    const float path = FilteredThickness(p, depth, coverage, foam);
    if (splineHybrid)
        foam *= blend;
    const float refractionDistance = min(path, 0.18) * (1.0 - foam) * (splineHybrid ? blend : 1.0);
    float4 refractedClip = mul(float4(world + transmitted * refractionDistance, 1), viewProjection);
    float2 refractedUV = refractedClip.xy / max(refractedClip.w, 1e-5) * float2(0.5, -0.5) + 0.5;
    float2 originalUV = position.xy / float2(width, height);
    if (any(refractedUV < 0) || any(refractedUV > 1) ||
        SceneDistance(clamp(int2(refractedUV * float2(width, height)), int2(0, 0), int2(width, height) - 1)) < depth)
        refractedUV = originalUV;
    float3 background = opaqueColor.SampleLevel(linearClamp, refractedUV, 0).rgb;
    float opticalPath = path;
    if (splineHybrid && abs(ray.y) > 1e-6)
    {
        const float referenceDepth = (wideLevel - viewRay.origin.y) / ray.y;
        const float opaqueDepthAlongRay = SceneDistance(p);
        if (referenceDepth > 0 && referenceDepth < opaqueDepthAlongRay)
            opticalPath = lerp(min(opaqueDepthAlongRay - referenceDepth, 3.0), path, blend);
    }
    const float3 absorption = splineHybrid ? WideWaterAbsorption : float3(2.6, 0.85, 0.32);
    float3 transmission = exp(-absorption * opticalPath);
    float3 reflected = reflect(ray, normal);
    float sky = saturate(reflected.y * 0.5 + 0.5);
    float3 environment = splineHybrid ? lerp(WideWaterHorizon, WideWaterSky, sky)
        : lerp(float3(0.07, 0.1, 0.12), float3(0.65, 0.83, 1.1), sky);
    float highlight = pow(saturate(dot(reflected, normalize(float3(-0.5, 0.8, 0.4)))), 48);
    environment += 3 * highlight * (1.0 - foam) * (splineHybrid ? blend : 1.0);
    float3 scatter = (splineHybrid ? WideWaterScatter : float3(0.025, 0.12, 0.17)) * (1 - transmission);
    const float3 clearWater = lerp(background * transmission + scatter, environment, fresnel);
    const float3 water = lerp(clearWater, float3(0.76, 0.82, 0.85), foam);
    if (hybrid)
        return float4(water, coverage * blend * (splineHybrid ? 0.50 : 1.0));
    return float4(lerp(opaqueColor.Load(int3(p, 0)).rgb, water, coverage), 1);
}

float4 CompositePS(float4 position : SV_POSITION) : SV_Target
{
    if (wideShape != 0)
        return CompositeWideWater(position.xy);
    return CompositePicWater(position, false);
}

float4 CompositeHybridPS(float4 position : SV_POSITION) : SV_Target
{
    return CompositePicWater(position, true);
}

struct SplashVertex
{
    float4 position : SV_POSITION;
    float2 corner : TEXCOORD0;
    float3 world : TEXCOORD1;
    nointerpolation float strength : TEXCOORD2;
};

SplashVertex SplashVS(uint vertex : SV_VertexID, uint instance : SV_InstanceID)
{
    SplashVertex result = (SplashVertex)0;
    result.position = float4(2, 2, 2, 1);
    if (instance >= 65536 || (instance & 15) != 0)
        return result;

    const Particle particle = particles[instance];
    result.strength = saturate(particle.padding.y);
    if (result.strength <= 0)
        return result;

    result.corner = float2(vertex & 1, (vertex >> 1) & 1) * 2 - 1;
    const float dropRadius = lerp(0.011, 0.027, result.strength);
    const float lift = radius * lerp(1.0, 2.5, result.strength);
    result.world = particle.position + float3(0, lift, 0) +
        dropRadius * (result.corner.x * cameraRight + result.corner.y * cameraUp);
    result.position = mul(float4(result.world, 1), viewProjection);
    return result;
}

float4 SplashPS(SplashVertex input) : SV_Target
{
    const float radiusSquared = dot(input.corner, input.corner);
    const int2 p = int2(input.position.xy);
    const WaterRay ray = ViewRay(input.position.xy);
    const float distance = OrthographicView() ? dot(input.world - ray.origin, ray.direction)
        : length(input.world - cameraPosition);
    const float water = surfaceDepth.Load(int3(p, 0));
    if (radiusSquared >= 1 || distance >= min(water, SceneDistance(p)))
        discard;
    return float4(float3(0.74, 0.86, 0.94), input.strength * (1 - smoothstep(0.35, 1.0, radiusSquared)));
}
