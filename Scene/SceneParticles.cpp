#include "stdafx.h"

#include "Scene/SceneParticles.h"

#include <cmath>

namespace RtPbrSurvey
{
namespace
{

// Small deterministic generator (Numerical Recipes LCG) so scene documents
// produce identical particle placement on every load.
class DeterministicRandom
{
public:
    float Next()
    {
        m_state = m_state * 1664525u + 1013904223u;
        return static_cast<float>(m_state >> 8) * (1.0f / 16777216.0f);
    }

private:
    uint32_t m_state = 0x12345678u;
};

ParticleGpuData MakeParticle(const SceneParticles& block, const SceneFloat3& position)
{
    ParticleGpuData particle;
    particle.position = {position.x, position.y, position.z};
    particle.size = {block.defaultSize.x, block.defaultSize.y};
    particle.color = {block.defaultColor.x, block.defaultColor.y, block.defaultColor.z, block.defaultColor.w};
    return particle;
}

} // namespace

std::vector<ParticleGpuData> GenerateSceneParticles(const SceneParticles& particles)
{
    const SceneParticleGenerator& generator = particles.generator;
    std::vector<ParticleGpuData> result;
    switch (generator.kind)
    {
    case SceneParticleGeneratorKind::Sphere:
    {
        result.reserve(generator.count);
        DeterministicRandom random;
        for (uint32_t i = 0; i < generator.count; ++i)
        {
            const float z = random.Next() * 2.0f - 1.0f;
            const float theta = random.Next() * 6.28318530718f;
            const float radius = generator.radius * std::cbrt(random.Next());
            const float xy = std::sqrt((std::max)(0.0f, 1.0f - z * z));
            const SceneFloat3 position = {generator.center.x + radius * xy * std::cos(theta),
                                          generator.center.y + radius * z,
                                          generator.center.z + radius * xy * std::sin(theta)};
            result.push_back(MakeParticle(particles, position));
        }
        break;
    }
    case SceneParticleGeneratorKind::Grid:
    {
        const uint64_t total = static_cast<uint64_t>(generator.counts[0]) * generator.counts[1] * generator.counts[2];
        result.reserve(static_cast<size_t>(total));
        for (uint32_t z = 0; z < generator.counts[2]; ++z)
        {
            for (uint32_t y = 0; y < generator.counts[1]; ++y)
            {
                for (uint32_t x = 0; x < generator.counts[0]; ++x)
                {
                    const SceneFloat3 position = {
                        generator.center.x + (static_cast<float>(x) - 0.5f * static_cast<float>(generator.counts[0] - 1)) * generator.spacing.x,
                        generator.center.y + (static_cast<float>(y) - 0.5f * static_cast<float>(generator.counts[1] - 1)) * generator.spacing.y,
                        generator.center.z + (static_cast<float>(z) - 0.5f * static_cast<float>(generator.counts[2] - 1)) * generator.spacing.z};
                    result.push_back(MakeParticle(particles, position));
                }
            }
        }
        break;
    }
    case SceneParticleGeneratorKind::List:
    {
        result.reserve(generator.items.size());
        for (const SceneParticleItem& item : generator.items)
        {
            ParticleGpuData particle = MakeParticle(particles, item.position);
            if (item.size)
            {
                particle.size = {item.size->x, item.size->y};
            }
            if (item.rotation)
            {
                particle.rotation = *item.rotation;
            }
            if (item.color)
            {
                particle.color = {item.color->x, item.color->y, item.color->z, item.color->w};
            }
            result.push_back(particle);
        }
        break;
    }
    }
    return result;
}

} // namespace RtPbrSurvey
