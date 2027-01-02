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
#include "WaterMeshConfig.h"
#define WATER_RECONSTRUCTION_DYNAMIC 1
#define WATER_PARTICLE_POSITION(i) (particles[i].position + reconstructionOffset)

cbuffer MeshPreparation : register(b0)
{
    uint preparationPhase;
    uint debugCount;
    uint debugStride;
    uint debugPadding;
    uint3 debugFirst;
    uint debugPadding2;
    float densityMinimum;
    float densityMaximum;
    float nodeDiameter;
    uint filterRange;
    float4 densityLowColor;
    float4 densityHighColor;
    uint3 debugDimensions;
    uint debugPadding3;
    uint3 reconstructionNodes;
    uint reconstructionParticleCount;
    float reconstructionSpacing;
    float reconstructionSupport;
    float reconstructionDensityScale;
    uint meshCellOffset;
    float3 reconstructionOffset;
    uint meshCellCount;
    float3 reconstructionExtent;
    uint meshCounterOffset;
    uint meshTriangleOffset;
    uint meshTriangleCapacity;
    uint meshLatticeStride;
    uint meshPadding;
};

#include "WaterReconstruction.hlsli"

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
void SmoothDensityPass(uint3 tid : SV_DispatchThreadID)
{
    const uint id = LinearThreadId(tid);
    if (id < nodes.x * nodes.y * nodes.z)
    {
        if (preparationPhase == 1)
            SmoothDensity(id);
        else if (preparationPhase == 2)
            density[densityBase + id] = counter.Load(4 + id * 4);
        else if (preparationPhase == 3)
            density[densityBase + id] = uint(round(density[densityBase + id] * reconstructionDensityScale));
    }
}

[numthreads(64,1,1)]
void ClearVertices(uint3 tid : SV_DispatchThreadID)
{
    const uint id = LinearThreadId(tid);
    if (preparationPhase == 4 || preparationPhase == 5)
    {
        if (counter.Load(0) == 0)
            return;
        const int3 coarseCells = CoarseCells();
        const int3 coarseNodes = coarseCells + 1;
        if (preparationPhase == 4)
        {
            if (id < coarseNodes.x * coarseNodes.y * coarseNodes.z)
                counter.Store(4 + id * 4, 0);
        }
        else if (id < nodes.x * nodes.y * nodes.z)
        {
            const int3 p = Coord(id, nodes);
            if (all(p > 0) && all(p < nodes - 1))
            {
                const int3 q = clamp(int3(round(float3(p) * coarseCells / cells)), 1, coarseCells - 1);
                uint ignored;
                counter.InterlockedMax(4 + Index(q, coarseNodes) * 4, density[densityBase + id], ignored);
            }
        }
        return;
    }
    const uint capacity = meshTriangleCapacity;
    if (preparationPhase != 1)
    {
        if (id == 0)
        {
            const uint current = preparationPhase == 2 ? 0 : min(counter.Load(meshCounterOffset), capacity);
            if (preparationPhase == 3)
            {
                if (counter.Load(0) != 0)
                {
                    // The rejected fine mesh may have written beyond last frame's prefix.
                    counter.Store(meshCounterOffset + 4, max(counter.Load(meshCounterOffset + 4), current));
                    counter.Store(meshCounterOffset, 0);
                }
            }
            else
            {
                counter.Store(meshCounterOffset + 4, preparationPhase == 2 ? capacity : current);
                counter.Store(meshCounterOffset, 0);
            }
        }
        return;
    }

    const uint current = min(counter.Load(meshCounterOffset), capacity);
    const uint previous = min(counter.Load(meshCounterOffset + 4), capacity);
    // Entries beyond the previous count are already inactive. New triangles overwrite
    // the active prefix, so only the newly unused tail needs to be invalidated.
    if (previous > current && id < previous - current)
    {
        const uint vertex = (meshTriangleOffset + current + id) * 3;
        const float3 inactive = float3(asfloat(0x7fc00000), 0, 0);
        vertices[vertex] = inactive;
        vertices[vertex + 1] = inactive;
        vertices[vertex + 2] = inactive;
    }
}

StructuredBuffer<uint> debugDensity : register(t1);
RWStructuredBuffer<Particle> debugParticles : register(u4);
RWByteAddressBuffer debugArguments : register(u5);

[numthreads(64,1,1)]
void DebugNodes(uint3 tid : SV_DispatchThreadID)
{
    const uint id = LinearThreadId(tid);
    if (debugCount == 0)
    {
        if (id == 0)
            debugArguments.Store4(0, uint4(4, 0, 0, 0));
        return;
    }
    if (id >= debugCount)
        return;
    const int3 node = int3(debugFirst) + Coord(id, int3(debugDimensions)) * int(debugStride);
    const float value = debugDensity[densityBase + Index(node, nodes)] / 1024.0;
    if (filterRange != 0 && (value < densityMinimum || value > densityMaximum))
        return;
    const float fraction = saturate((value - densityMinimum) / max(densityMaximum - densityMinimum, 1e-6));
    const float4 color = lerp(densityLowColor, densityHighColor, fraction);
    if (color.a <= 0)
        return;
    uint outputIndex;
    debugArguments.InterlockedAdd(4, 1, outputIndex);
    Particle marker = (Particle)0;
    marker.position = origin + float3(node) * h - reconstructionOffset;
    marker.color = color;
    marker.uv = float4(0, 0, 1, 1);
    marker.size = nodeDiameter.xx;
    debugParticles[outputIndex] = marker;
}
