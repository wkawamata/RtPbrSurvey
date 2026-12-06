#pragma once

#include "imgui.h"
#include <algorithm>
#include <cmath>

namespace ImGuiWidgets
{

static constexpr float kMinControlLabelWidth = 180.0f;

inline float CalcButtonWidth(const char* text)
{
    return ImGui::CalcTextSize(text).x + ImGui::GetStyle().FramePadding.x * 2.0f;
}

inline bool SimpleDetailMode(const char* id, bool* detailed)
{
    const char* labels[] = {"Simple", "Detail"};
    const float width = (std::max)(80.0f, (std::max)(CalcButtonWidth(labels[0]), CalcButtonWidth(labels[1])));
    bool changed = false;

    ImGui::PushID(id);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, ImGui::GetStyle().ItemSpacing.y));
    for (int index = 0; index < 2; ++index)
    {
        const bool selected = *detailed == (index == 1);
        if (selected)
        {
            ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        }
        if (ImGui::Button(labels[index], ImVec2(width, 0.0f)) && !selected)
        {
            *detailed = index == 1;
            changed = true;
        }
        if (selected)
        {
            ImGui::PopStyleColor(2);
        }
        if (index == 0)
        {
            ImGui::SameLine();
        }
    }
    ImGui::PopStyleVar();
    ImGui::PopID();
    return changed;
}

inline float BeginSliderControl(const char* label, float totalButtonsWidth, float minimumLabelWidth = kMinControlLabelWidth)
{
    const ImGuiStyle& s = ImGui::GetStyle();
    const float labelWidth = (std::max)(minimumLabelWidth, ImGui::CalcTextSize(label).x) + s.ItemSpacing.x;

    ImGui::PushID(label);

    return (std::max)(1.0f, ImGui::GetContentRegionAvail().x - totalButtonsWidth - labelWidth);
}

inline void DrawSliderControlLabel(const char* label)
{
    ImGui::SameLine(0.0f, ImGui::GetStyle().ItemSpacing.x);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
}

inline void EndSliderControl()
{
    ImGui::PopID();
}

inline bool SliderFloatWithControls(const char* label,
                                    float* value,
                                    float min,
                                    float max,
                                    float delta,
                                    float defaultValue,
                                    const char* format = "%.3f",
                                    ImGuiSliderFlags flags = 0,
                                    bool applyOnRelease = false)
{
    const float btnW = CalcButtonWidth(">");
    const float totalButtons = btnW * 3.0f;
    const float sliderWidth = BeginSliderControl(label, totalButtons);

    ImGui::PushItemWidth(sliderWidth);
    bool changed = false;
    if (applyOnRelease)
    {
        ImGuiStorage* storage = ImGui::GetStateStorage();
        const ImGuiID draftId = ImGui::GetID("##draft");
        const ImGuiID editingId = ImGui::GetID("##editing");
        float draft = storage->GetBool(editingId) ? storage->GetFloat(draftId, *value) : *value;
        ImGui::SliderFloat("##slider", &draft, min, max, format, flags);
        const bool editing = ImGui::IsItemActive();
        storage->SetBool(editingId, editing);
        if (editing)
        {
            storage->SetFloat(draftId, draft);
        }
        if (ImGui::IsItemDeactivatedAfterEdit() && draft != *value)
        {
            *value = draft;
            changed = true;
        }
    }
    else
    {
        changed = ImGui::SliderFloat("##slider", value, min, max, format, flags);
    }
    ImGui::PopItemWidth();

    ImGui::SameLine(0.0f, 0.0f);
    if (ImGui::Button("<", ImVec2(btnW, 0.0f)))
    {
        *value = std::clamp(*value - delta, min, max);
        changed = true;
    }

    ImGui::SameLine(0.0f, 0.0f);
    if (ImGui::Button(">", ImVec2(btnW, 0.0f)))
    {
        *value = std::clamp(*value + delta, min, max);
        changed = true;
    }

    ImGui::SameLine(0.0f, 0.0f);
    if (ImGui::Button("|", ImVec2(btnW, 0.0f)))
    {
        *value = defaultValue;
        changed = true;
    }

    DrawSliderControlLabel(label);
    EndSliderControl();
    return changed;
}

inline bool ExposureEvSlider(float* exposure)
{
    constexpr float minEv = -10.0f;
    const float maxEv = std::log2(1000.0f);
    float ev = std::log2((std::max)(*exposure, std::exp2(minEv)));
    if (!SliderFloatWithControls("Exposure (EV)", &ev, minEv, maxEv, 1.0f, 0.0f, "%.2f",
                                 ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_NoRoundToFormat))
    {
        return false;
    }
    *exposure = (std::min)(1000.0f, std::exp2(ev));
    return true;
}

inline bool SliderIntWithControls(
    const char* label, int* value, int min, int max, int delta, int defaultValue, const char* format = "%d",
    float minimumLabelWidth = kMinControlLabelWidth)
{
    const float btnW = CalcButtonWidth(">");
    const float totalButtons = btnW * 3.0f;
    const float sliderWidth = BeginSliderControl(label, totalButtons, minimumLabelWidth);

    ImGui::PushItemWidth(sliderWidth);
    bool changed = ImGui::SliderInt("##slider", value, min, max, format);
    ImGui::PopItemWidth();

    ImGui::SameLine(0.0f, 0.0f);
    if (ImGui::Button("<", ImVec2(btnW, 0.0f)))
    {
        *value = std::clamp(*value - delta, min, max);
        changed = true;
    }

    ImGui::SameLine(0.0f, 0.0f);
    if (ImGui::Button(">", ImVec2(btnW, 0.0f)))
    {
        *value = std::clamp(*value + delta, min, max);
        changed = true;
    }

    ImGui::SameLine(0.0f, 0.0f);
    if (ImGui::Button("|", ImVec2(btnW, 0.0f)))
    {
        *value = defaultValue;
        changed = true;
    }

    DrawSliderControlLabel(label);
    EndSliderControl();
    return changed;
}

inline bool SliderUintWithControls(
    const char* label, ImU32* value, ImU32 min, ImU32 max, ImU32 defaultValue)
{
    const float btnW = CalcButtonWidth(">");
    const float sliderWidth = BeginSliderControl(label, btnW * 3.0f, kMinControlLabelWidth);
    // U64 keeps the full U32 range within ImGui's supported slider bounds.
    ImU64 sliderValue = *value;
    const ImU64 sliderMin = min;
    const ImU64 sliderMax = max;
    ImGui::PushItemWidth(sliderWidth);
    bool changed = ImGui::SliderScalar("##slider", ImGuiDataType_U64, &sliderValue, &sliderMin, &sliderMax);
    ImGui::PopItemWidth();
    if (changed)
    {
        *value = static_cast<ImU32>(sliderValue);
    }
    ImGui::SameLine(0.0f, 0.0f);
    if (ImGui::Button("<", ImVec2(btnW, 0.0f)))
    {
        *value = *value > min ? *value - 1 : min;
        changed = true;
    }
    ImGui::SameLine(0.0f, 0.0f);
    if (ImGui::Button(">", ImVec2(btnW, 0.0f)))
    {
        *value = *value < max ? *value + 1 : max;
        changed = true;
    }
    ImGui::SameLine(0.0f, 0.0f);
    if (ImGui::Button("|", ImVec2(btnW, 0.0f)))
    {
        *value = std::clamp(defaultValue, min, max);
        changed = true;
    }
    DrawSliderControlLabel(label);
    EndSliderControl();
    return changed;
}

inline bool IntStepperWithControls(const char* label, int* value, int min, int max, int delta, int defaultValue)
{
    const float btnW = CalcButtonWidth(">");

    ImGui::PushID(label);

    bool changed = false;
    if (ImGui::Button("<", ImVec2(btnW, 0.0f)))
    {
        *value = std::clamp(*value - delta, min, max);
        changed = true;
    }

    ImGui::SameLine(0.0f, 0.0f);
    if (ImGui::Button(">", ImVec2(btnW, 0.0f)))
    {
        *value = std::clamp(*value + delta, min, max);
        changed = true;
    }

    ImGui::SameLine(0.0f, 0.0f);
    if (ImGui::Button("|", ImVec2(btnW, 0.0f)))
    {
        *value = std::clamp(defaultValue, min, max);
        changed = true;
    }

    ImGui::SameLine(0.0f, ImGui::GetStyle().ItemSpacing.x);
    *value = std::clamp(*value, min, max);
    ImGui::AlignTextToFramePadding();
    ImGui::Text("%d / %d", *value, max);

    ImGui::SameLine(0.0f, ImGui::GetStyle().ItemSpacing.x);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    EndSliderControl();
    return changed;
}

inline bool SliderFloat3WithControls(const char* label,
                                     float* v,
                                     float v_min,
                                     float v_max,
                                     float delta,
                                     const float* defaultValue,
                                     const char* format = "%.3f",
                                     ImGuiSliderFlags flags = 0)
{
    const float btnW = CalcButtonWidth(">");
    const float totalButtons = btnW * 3.0f;
    const float sliderWidth = BeginSliderControl(label, totalButtons);

    ImGui::PushItemWidth(sliderWidth);
    bool changed = ImGui::SliderFloat3("##slider", v, v_min, v_max, format, flags);
    ImGui::PopItemWidth();

    ImGui::SameLine(0.0f, 0.0f);
    if (ImGui::Button("<", ImVec2(btnW, 0.0f)))
    {
        v[0] = std::clamp(v[0] - delta, v_min, v_max);
        v[1] = std::clamp(v[1] - delta, v_min, v_max);
        v[2] = std::clamp(v[2] - delta, v_min, v_max);
        changed = true;
    }

    ImGui::SameLine(0.0f, 0.0f);
    if (ImGui::Button(">", ImVec2(btnW, 0.0f)))
    {
        v[0] = std::clamp(v[0] + delta, v_min, v_max);
        v[1] = std::clamp(v[1] + delta, v_min, v_max);
        v[2] = std::clamp(v[2] + delta, v_min, v_max);
        changed = true;
    }

    ImGui::SameLine(0.0f, 0.0f);
    if (ImGui::Button("|", ImVec2(btnW, 0.0f)))
    {
        v[0] = defaultValue[0];
        v[1] = defaultValue[1];
        v[2] = defaultValue[2];
        changed = true;
    }

    DrawSliderControlLabel(label);
    EndSliderControl();
    return changed;
}

inline bool SliderFloatAxisWithControls(const char* groupLabel,
                                        const char* axisLabel,
                                        float* value,
                                        float v_min,
                                        float v_max,
                                        float delta,
                                        float defaultValue,
                                        float sliderWidth,
                                        float buttonWidth,
                                        const char* format = "%.3f",
                                        ImGuiSliderFlags flags = 0)
{
    ImGui::PushID(groupLabel);
    ImGui::PushID(axisLabel);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(axisLabel);
    ImGui::SameLine(0.0f, ImGui::GetStyle().ItemSpacing.x);

    ImGui::PushItemWidth(sliderWidth);
    bool changed = ImGui::SliderFloat("##slider", value, v_min, v_max, format, flags);
    ImGui::PopItemWidth();

    ImGui::SameLine(0.0f, 0.0f);
    if (ImGui::Button("<", ImVec2(buttonWidth, 0.0f)))
    {
        *value = std::clamp(*value - delta, v_min, v_max);
        changed = true;
    }
    ImGui::SameLine(0.0f, 0.0f);
    if (ImGui::Button(">", ImVec2(buttonWidth, 0.0f)))
    {
        *value = std::clamp(*value + delta, v_min, v_max);
        changed = true;
    }
    ImGui::SameLine(0.0f, 0.0f);
    if (ImGui::Button("|", ImVec2(buttonWidth, 0.0f)))
    {
        *value = defaultValue;
        changed = true;
    }

    ImGui::PopID();
    ImGui::PopID();
    return changed;
}

inline bool SliderFloat3AxisWithControls(const char* label,
                                         float* v,
                                         float v_min,
                                         float v_max,
                                         float delta,
                                         const float* defaultValue,
                                         const char* format = "%.3f",
                                         ImGuiSliderFlags flags = 0,
                                         const char* const axisLabels[3] = nullptr)
{
    static constexpr const char* defaultAxisLabels[3] = { "X", "Y", "Z" };
    const char* const* axes = axisLabels ? axisLabels : defaultAxisLabels;
    const float btnW = CalcButtonWidth(">");
    const float totalButtons = btnW * 3.0f;
    const ImGuiStyle& style = ImGui::GetStyle();
    const float axisWidth = ImGui::CalcTextSize("X").x + style.ItemSpacing.x;
    const float sliderWidth = (std::max)(1.0f,
        ImGui::GetContentRegionAvail().x - axisWidth - totalButtons);

    bool changed = false;
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(style.ItemSpacing.x, 0.0f));
    for (int axis = 0; axis < 3; ++axis)
    {
        changed |= SliderFloatAxisWithControls(label, axes[axis],
            &v[axis], v_min, v_max, delta, defaultValue[axis], sliderWidth, btnW, format, flags);
    }
    ImGui::PopStyleVar();
    return changed;
}

} // namespace ImGuiWidgets
