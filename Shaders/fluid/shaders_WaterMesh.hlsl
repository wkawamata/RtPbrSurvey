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
RWStructuredBuffer<uint> density : register(u1);
RWStructuredBuffer<float3> vertices : register(u2);
RWByteAddressBuffer counter : register(u3);
#define WATER_PARTICLE_POSITION(i) (particles[i].position + float3(0.8, 0, 0.5))
#include "WaterMeshConfig.h"
#include "WaterReconstruction.hlsli"

cbuffer MeshPreparation : register(b0)
{
    uint preparationPhase;
};

void SmoothDensity(uint id)
{
    int3 p = Coord(id, nodes);
    if (any(p <= 0) || any(p >= nodes - 1))
    {
        counter.Store(4 + id * 4, 0);
        return;
    }
    const float center = Node(p);
    const float3 low = float3(Node(p - int3(1,0,0)), Node(p - int3(0,1,0)), Node(p - int3(0,0,1)));
    const float3 high = float3(Node(p + int3(1,0,0)), Node(p + int3(0,1,0)), Node(p + int3(0,0,1)));
    const float3 gradient = high - low;
    const float3 curvature = abs(high + low - 2 * center);
    float3 normal;
    if (dot(gradient, gradient) > 0.04)
        normal = normalize(gradient);
    else
    {
        // At the middle of a thin layer, use the strongest axial curvature.
        normal = curvature.x > curvature.y && curvature.x > curvature.z ? float3(1,0,0) :
            (curvature.y > curvature.z ? float3(0,1,0) : float3(0,0,1));
    }
    float total = center;
    float weightSum = 1;
    for (int z = -1; z <= 1; ++z)
        for (int y = -1; y <= 1; ++y)
            for (int x = -1; x <= 1; ++x)
            {
                int3 step = int3(x,y,z);
                if (all(step == 0)) continue;
                const float3 offset = float3(step);
                const float distanceSquared = dot(offset, offset);
                const float normalAlignment = dot(offset, normal);
                const float weight = exp(-0.55 * distanceSquared - 5.0 * normalAlignment * normalAlignment);
                total += Node(p + step) * weight;
                weightSum += weight;
            }
    const float value = lerp(center, total / weightSum, 0.7);
    counter.Store(4 + id * 4, uint(round(max(value, 0) * 1024)));
}

[numthreads(64,1,1)]
void ClearVertices(uint3 tid : SV_DispatchThreadID)
{
    if (preparationPhase != 0)
    {
        if (tid.x < nodes.x * nodes.y * nodes.z)
        {
            if (preparationPhase == 1)
                SmoothDensity(tid.x);
            else
                density[tid.x] = counter.Load(4 + tid.x * 4);
        }
        return;
    }
    if (tid.x < MaxTriangles * 3)
    {
        // DXR ignores a triangle with NaN in a vertex's X coordinate.
        vertices[tid.x] = float3(asfloat(0x7fc00000), 0, 0);
    }
}
