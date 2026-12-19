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
#include "WaterReconstruction.hlsli"

[numthreads(64,1,1)]
void ClearVertices(uint3 tid : SV_DispatchThreadID)
{
    if (tid.x < MaxTriangles * 3)
    {
        // DXR ignores a triangle with NaN in a vertex's X coordinate.
        vertices[tid.x] = float3(asfloat(0x7fc00000), 0, 0);
    }
}
