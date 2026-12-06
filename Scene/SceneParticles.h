#pragma once

#include "Scene/SceneDocument.h"
#include "Shared/ParticleData.h"

#include <vector>

namespace RtPbrSurvey
{

// Expands a scene document particles block into concrete particle data for
// ParticleRenderPass. Generation is deterministic (fixed-seed LCG) so the
// same document always produces the same initial placement.
std::vector<ParticleGpuData> GenerateSceneParticles(const SceneParticles& particles);

} // namespace RtPbrSurvey
