#pragma once

#include <DirectXMath.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace RtPbrSurvey
{

// GPU particle element shared by the CPU, the particle render pass, and
// external producers (e.g. a fluid simulator compute pass). The layout must
// match ParticleData in Shaders/shaders_Particle.hlsl exactly: every field
// sits on its HLSL packing boundary and the stride is 64 bytes.
struct ParticleGpuData
{
    DirectX::XMFLOAT3 position = {0.0f, 0.0f, 0.0f};
    float rotation = 0.0f;
    DirectX::XMFLOAT4 color = {1.0f, 1.0f, 1.0f, 1.0f};
    DirectX::XMFLOAT4 uvRect = {0.0f, 0.0f, 1.0f, 1.0f};
    DirectX::XMFLOAT2 size = {0.1f, 0.1f};
    DirectX::XMFLOAT2 padding = {0.0f, 0.0f};
};

static_assert(sizeof(ParticleGpuData) == 64);
static_assert(offsetof(ParticleGpuData, position) == 0);
static_assert(offsetof(ParticleGpuData, rotation) == 12);
static_assert(offsetof(ParticleGpuData, color) == 16);
static_assert(offsetof(ParticleGpuData, uvRect) == 32);
static_assert(offsetof(ParticleGpuData, size) == 48);

inline bool operator==(const ParticleGpuData& left, const ParticleGpuData& right)
{
    return left.position.x == right.position.x && left.position.y == right.position.y &&
        left.position.z == right.position.z && left.rotation == right.rotation &&
        left.color.x == right.color.x && left.color.y == right.color.y && left.color.z == right.color.z &&
        left.color.w == right.color.w && left.uvRect.x == right.uvRect.x && left.uvRect.y == right.uvRect.y &&
        left.uvRect.z == right.uvRect.z && left.uvRect.w == right.uvRect.w && left.size.x == right.size.x &&
        left.size.y == right.size.y;
}

inline bool operator!=(const ParticleGpuData& left, const ParticleGpuData& right)
{
    return !(left == right);
}

enum class ParticleBlendMode : uint8_t
{
    Alpha,
    Additive,
};

// Everything the renderer needs to draw one particle system. The particle
// array is the Phase 1 CPU-filled content; external producers may instead
// write the GPU buffer directly (see ParticleRenderPass) and only use this
// struct to declare capacity and blend mode.
struct ParticleSystemSettings
{
    bool enabled = false;
    ParticleBlendMode blendMode = ParticleBlendMode::Alpha;
    uint32_t capacity = 0;
    std::string texturePath;
    std::vector<ParticleGpuData> particles;
};

inline bool operator==(const ParticleSystemSettings& left, const ParticleSystemSettings& right)
{
    return left.enabled == right.enabled && left.blendMode == right.blendMode && left.capacity == right.capacity &&
        left.texturePath == right.texturePath && left.particles == right.particles;
}

inline bool operator!=(const ParticleSystemSettings& left, const ParticleSystemSettings& right)
{
    return !(left == right);
}

} // namespace RtPbrSurvey
