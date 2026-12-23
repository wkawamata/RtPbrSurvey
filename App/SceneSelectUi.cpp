#include "stdafx.h"
#include "SceneSelectUi.h"
#include "RtPbrSurveyApp.h"
#include "SavedSceneFiles.h"

#include <cstring>

#include <imgui.h>

namespace App
{

void DrawSceneSelectUi(RtPbrSurveyApp& app, bool& evaluationCasesWindowOpen)
{
    ImGui::SetNextWindowSize(ImVec2(360, 400), ImGuiCond_FirstUseEver);
    ImGui::Begin("Top Menu");
    bool vsync = app.m_sceneRenderer.EngineForDebugTools().VSyncEnabled();
    if (ImGui::Checkbox("VSync", &vsync))
    {
        app.m_sceneRenderer.EngineForDebugTools().SetVSyncEnabled(vsync);
    }
    ImGui::Checkbox("Evaluation Cases", &evaluationCasesWindowOpen);

    if (ImGui::Button("Scene Editor"))
    {
        app.m_sceneEditorSession.reset();
        app.m_sceneEditorPreviewScene.reset();
        app.m_sceneEditorDocumentPath.clear();
        app.m_sceneEditorStatus.clear();
        app.m_appMode = RtPbrSurveyApp::AppMode::SceneEditorStart;
        ImGui::End();
        return;
    }
    ImGui::Separator();

    static std::vector<std::filesystem::path> sceneFiles =
        FindSavedSceneFiles(std::filesystem::current_path() / "Assets");
    static std::filesystem::path selectedPath;
    static std::string loadError;
    static int sectionIndex = 0;
    const int prevSelectedSceneIndex = app.m_selectedSceneIndex;

    if (ImGui::TreeNode("Saved Scenes"))
    {
        if (ImGui::Button("Refresh##SavedScenes"))
        {
            sceneFiles = FindSavedSceneFiles(std::filesystem::current_path() / "Assets");
            if (std::find(sceneFiles.begin(), sceneFiles.end(), selectedPath) == sceneFiles.end())
            {
                selectedPath.clear();
            }
            loadError.clear();
        }
        if (ImGui::BeginListBox("##SavedScenes", ImVec2(-1.0f, 130.0f)))
        {
            for (const std::filesystem::path& path : sceneFiles)
            {
                ImGui::PushID(path.generic_string().c_str());
                if (ImGui::Selectable(path.parent_path().filename().string().c_str(), selectedPath == path))
                {
                    selectedPath = path;
                    loadError.clear();
                    sectionIndex = 0;
                }
                ImGui::PopID();
            }
            ImGui::EndListBox();
        }
        if (!loadError.empty())
        {
            ImGui::TextWrapped("Load failed: %s", loadError.c_str());
        }
        ImGui::TreePop();
    }
    ImGui::Separator();

    const int sceneCount = static_cast<int>(app.m_sampleScenes.size());
    const int benchmarkStart = app.m_gltfViewerCount;
    const int demoSceneStart = app.m_gltfViewerCount + app.m_gltfSceneCount;

    ImGui::Text("glTF Viewer");
    ImGui::Separator();
    ImGui::PushID("gltf-viewer");
    const bool viewerSelectionActive = app.m_selectedSceneIndex >= 0 && app.m_selectedSceneIndex < app.m_gltfViewerCount;
    const char* viewerPreview =
        viewerSelectionActive ? app.m_sampleScenes[static_cast<size_t>(app.m_selectedSceneIndex)]->Name() : "Select viewer asset";
    if (ImGui::BeginCombo("Asset", viewerPreview))
    {
        int bistroIndex = -1;
        int bistroNightIndex = -1;
        for (int i = 0; i < app.m_gltfViewerCount; ++i)
        {
            if (std::strcmp(app.m_sampleScenes[static_cast<size_t>(i)]->Name(), "Bistro") == 0)
            {
                bistroIndex = i;
            }
            if (std::strcmp(app.m_sampleScenes[static_cast<size_t>(i)]->Name(), "Bistro Night") == 0)
            {
                bistroNightIndex = i;
            }
        }

        const auto drawAsset = [&](int i)
        {
            const bool available = app.m_sampleScenes[static_cast<size_t>(i)]->Available();
            const bool selected = app.m_selectedSceneIndex == i;
            ImGui::BeginDisabled(!available);
            if (ImGui::Selectable(app.m_sampleScenes[static_cast<size_t>(i)]->Name(), selected))
            {
                app.m_selectedSceneIndex = i;
            }
            ImGui::EndDisabled();
            if (selected)
            {
                ImGui::SetItemDefaultFocus();
            }
        };
        bool bistroDrawn = false;
        for (int i = 0; i < app.m_gltfViewerCount; ++i)
        {
            if (i != bistroIndex && i != bistroNightIndex)
            {
                drawAsset(i);
                if (bistroIndex >= 0 && std::strcmp(app.m_sampleScenes[static_cast<size_t>(i)]->Name(), "Sponza") == 0)
                {
                    drawAsset(bistroIndex);
                    if (bistroNightIndex >= 0)
                    {
                        drawAsset(bistroNightIndex);
                    }
                    bistroDrawn = true;
                }
            }
        }
        if (bistroIndex >= 0 && !bistroDrawn)
        {
            drawAsset(bistroIndex);
            if (bistroNightIndex >= 0)
            {
                drawAsset(bistroNightIndex);
            }
        }
        ImGui::EndCombo();
    }
    ImGui::PopID();

    ImGui::Dummy(ImVec2(0.0f, 4.0f));
    ImGui::Text("glTF Grid Benchmark");
    ImGui::Separator();
    ImGui::PushID("gltf-grid-benchmark");
    const bool benchmarkSelectionActive =
        app.m_selectedSceneIndex >= benchmarkStart && app.m_selectedSceneIndex < benchmarkStart + app.m_gltfSceneCount;
    const char* benchmarkPreview = benchmarkSelectionActive
        ? app.m_sampleScenes[static_cast<size_t>(app.m_selectedSceneIndex)]->Name()
        : "Select benchmark asset";
    if (ImGui::BeginCombo("Asset", benchmarkPreview))
    {
        for (int i = benchmarkStart; i < benchmarkStart + app.m_gltfSceneCount; i++)
        {
            const bool available = app.m_sampleScenes[static_cast<size_t>(i)]->Available();
            const bool selected = app.m_selectedSceneIndex == i;
            ImGui::BeginDisabled(!available);
            if (ImGui::Selectable(app.m_sampleScenes[static_cast<size_t>(i)]->Name(), selected))
            {
                app.m_selectedSceneIndex = i;
            }
            ImGui::EndDisabled();
            if (selected)
            {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
    ImGui::PopID();

    ImGui::Dummy(ImVec2(0.0f, 4.0f));
    ImGui::Text("Demo Scenes");
    ImGui::Separator();
    const bool demoSelectionActive = app.m_selectedSceneIndex >= demoSceneStart && app.m_selectedSceneIndex < sceneCount;
    bool shadowTestStarted = false;
    bool shadowTestOpen = false;
    static constexpr const char* kShadowTestPrefix = "Shadow Test: ";
    static constexpr size_t kShadowTestPrefixLength = 13;
    for (int i = demoSceneStart; i < sceneCount; i++)
    {
        const char* sceneName = app.m_sampleScenes[static_cast<size_t>(i)]->Name();
        if (strncmp(sceneName, kShadowTestPrefix, kShadowTestPrefixLength) == 0)
        {
            if (!shadowTestStarted)
            {
                ImGui::Dummy(ImVec2(0.0f, 2.0f));
                shadowTestOpen = ImGui::TreeNode("Shadow Test");
                shadowTestStarted = true;
            }
            if (shadowTestOpen)
            {
                ImGui::RadioButton(sceneName + kShadowTestPrefixLength, &app.m_selectedSceneIndex, i);
            }
        }
        else
        {
            if (shadowTestOpen)
            {
                ImGui::TreePop();
                shadowTestOpen = false;
            }
#ifdef RTPBRSURVEY_WITH_RTFLUID
            if (app.m_sampleScenes[static_cast<size_t>(i)].get() == app.m_fluidParticleTestScene)
            {
                ImGui::Dummy(ImVec2(0.0f, 2.0f));
                if (ImGui::TreeNodeEx("RtFluidSurvey", ImGuiTreeNodeFlags_DefaultOpen))
                {
                    ImGui::RadioButton("Dam Break", &app.m_selectedSceneIndex, i);
                    ImGui::BeginDisabled(app.m_menuSceneLoad.valid());
                    app.m_fluidParticleTest.DrawConfiguration();
                    ImGui::EndDisabled();
                    ImGui::TreePop();
                }
                continue;
            }
#endif
            ImGui::RadioButton(sceneName, &app.m_selectedSceneIndex, i);
        }
    }
    if (shadowTestOpen)
    {
        ImGui::TreePop();
    }

    if (app.m_selectedSceneIndex != prevSelectedSceneIndex)
    {
        if (app.m_selectedSceneIndex < benchmarkStart)
        {
            sectionIndex = 1;
        }
        else if (app.m_selectedSceneIndex < demoSceneStart)
        {
            sectionIndex = 2;
        }
        else if (app.m_selectedSceneIndex < sceneCount)
        {
            sectionIndex = 3;
        }
    }

    ImGui::Separator();
    constexpr const char* kSectionNames[] = { "Saved Scenes", "glTF Viewer", "glTF Grid Benchmark", "Demo Scenes" };
    ImGui::Text("対象セクション");
    if (ImGui::BeginCombo("##section", kSectionNames[sectionIndex]))
    {
        for (int i = 0; i < 4; ++i)
        {
            const bool selected = sectionIndex == i;
            if (ImGui::Selectable(kSectionNames[i], selected))
            {
                sectionIndex = i;
            }
            if (selected)
            {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }

    const bool selectionActive =
        sectionIndex == 0 ? !selectedPath.empty()
        : sectionIndex == 1 ? viewerSelectionActive
        : sectionIndex == 2 ? benchmarkSelectionActive
                            : demoSelectionActive;
    ImGui::BeginDisabled(!selectionActive);
    const bool loadAndRun = ImGui::Button("Load & Run");
    ImGui::EndDisabled();
    if (loadAndRun)
    {
        if (sectionIndex == 0)
        {
            try
            {
                app.OpenFileScene(selectedPath);
                loadError.clear();
                ImGui::End();
                return;
            }
            catch (const std::exception& error)
            {
                loadError = error.what();
            }
        }
        else
        {
            app.BeginMenuSceneLoad();
        }
    }

    const bool hasLoadedScene = app.m_loadedSceneIndex >= 0;
    const bool selectedSceneIsLoaded = hasLoadedScene && app.m_selectedSceneIndex == app.m_loadedSceneIndex;
    if (!hasLoadedScene)
    {
        ImGui::Text("Scene CPU data not loaded");
    }
    else if (!selectedSceneIsLoaded)
    {
        ImGui::Text("Scene CPU data will reload");
    }
    else if (!app.m_sceneResourcesLoaded)
    {
        ImGui::Text("Scene GPU resources unloaded");
    }

    ImGui::End();
}

} // namespace App
