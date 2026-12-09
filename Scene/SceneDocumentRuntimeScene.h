#pragma once

#include "Scene/SceneDocument.h"
#include "Scene/SceneDocumentBuilder.h"
#include "Scene/SampleScene.h"
#include "Shared/ParticleData.h"

#include <filesystem>
#include <optional>
#include <string>

namespace Engine
{

class SceneDocumentRuntimeScene final : public SampleScene
{
public:
    explicit SceneDocumentRuntimeScene(std::filesystem::path documentPath);

    bool LoadFromFile(std::string* error = nullptr);
    bool LoadFromDocument(const RtPbrSurvey::SceneDocument& document,
                          const std::filesystem::path& sceneDirectory,
                          std::string* error = nullptr);
    const std::filesystem::path& DocumentPath() const;
    const RtPbrSurvey::SceneDocument& Document() const;
    // Incremented on every successful document load; lets the app detect
    // that particle settings must be pushed to the renderer again.
    uint64_t DocumentGeneration() const { return m_documentGeneration; }
    // Builds renderer particle settings from the document's particles
    // block; returns disabled settings when the block is absent.
    RtPbrSurvey::ParticleSystemSettings BuildParticleSystemSettings() const;
    std::optional<std::string> FindNodeIdByInstanceIndex(size_t instanceIndex) const;

    const char* Name() const override;
    void Load() override;
    void Reset() override;
    void Update(float deltaTime, const SampleSceneUpdateContext& context) override;
    Scene& GetScene() override;
    const Scene& GetScene() const override;
    SceneMesh& GetMesh() override;
    const SceneMesh& GetMesh() const override;
    int DisplayInstanceCount() const override;
    int MaxDisplayInstanceCount() const override;
    void SetDisplayInstanceCount(int count) override;
    float DefaultMeshScale() const override;

private:
    std::filesystem::path m_documentPath;
    RtPbrSurvey::SceneDocument m_document;
    RtPbrSurvey::SceneDocumentBuilder m_builder;
    std::string m_name;
    uint64_t m_documentGeneration = 0;
    int m_displayInstanceCount = 0;
    std::optional<size_t> m_turntableInstance;
    DirectX::XMFLOAT4X4 m_turntableBaseWorld = {};
    float m_turntableAngle = 0.0f;
    double m_turntableTime = 0.0;
};

} // namespace Engine
