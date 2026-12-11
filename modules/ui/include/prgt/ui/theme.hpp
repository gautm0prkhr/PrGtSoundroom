#pragma once

#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace prgt::ui {

struct Palette {
    static constexpr ImU32 BgDeep        = IM_COL32(16, 20, 28, 255);
    static constexpr ImU32 BgPanel       = IM_COL32(23, 28, 38, 255);
    static constexpr ImU32 BgPanelHeader = IM_COL32(30, 36, 48, 255);
    static constexpr ImU32 BgSurface     = IM_COL32(35, 42, 56, 255);
    static constexpr ImU32 BgPadOff      = IM_COL32(41, 49, 64, 255);
    static constexpr ImU32 BorderSubtle  = IM_COL32(55, 65, 84, 255);
    static constexpr ImU32 TextPrimary   = IM_COL32(232, 237, 245, 255);
    static constexpr ImU32 TextMuted     = IM_COL32(142, 154, 175, 255);

    static constexpr ImU32 AmberBright   = IM_COL32(255, 176, 46, 255);
    static constexpr ImU32 AmberCore     = IM_COL32(245, 158, 30, 255);
    static constexpr ImU32 AmberGlow     = IM_COL32(255, 176, 46, 70);
    static constexpr ImU32 CyanBright    = IM_COL32(44, 232, 245, 255);
    static constexpr ImU32 CyanCore      = IM_COL32(0, 206, 224, 255);
    static constexpr ImU32 CyanGlow      = IM_COL32(0, 212, 232, 70);
    static constexpr ImU32 CoralClip     = IM_COL32(232, 106, 66, 255);
    static constexpr ImU32 TealClip      = IM_COL32(28, 197, 183, 255);
    static constexpr ImU32 RecordRed     = IM_COL32(235, 76, 66, 255);
    static constexpr ImU32 LedGreen      = IM_COL32(72, 224, 112, 255);
    static constexpr ImU32 LedYellow     = IM_COL32(245, 204, 48, 255);
    static constexpr ImU32 LedRed        = IM_COL32(235, 72, 66, 255);
    static constexpr ImU32 LedOff        = IM_COL32(34, 41, 54, 255);
};

inline void ApplyObsidianAmberTheme() {
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding    = 6.0f;
    s.ChildRounding     = 6.0f;
    s.FrameRounding     = 4.0f;
    s.GrabRounding      = 4.0f;
    s.TabRounding       = 5.0f;
    s.ScrollbarRounding = 4.0f;
    s.WindowBorderSize  = 1.0f;
    s.ChildBorderSize   = 1.0f;
    s.FrameBorderSize   = 1.0f;
    s.WindowPadding     = ImVec2(8.0f, 8.0f);
    s.FramePadding      = ImVec2(8.0f, 4.0f);
    s.ItemSpacing       = ImVec2(6.0f, 5.0f);

    ImVec4* c = s.Colors;
    c[ImGuiCol_WindowBg]             = ImVec4(0.063f, 0.078f, 0.110f, 1.00f);
    c[ImGuiCol_ChildBg]              = ImVec4(0.090f, 0.110f, 0.149f, 1.00f);
    c[ImGuiCol_PopupBg]              = ImVec4(0.098f, 0.122f, 0.165f, 0.98f);
    c[ImGuiCol_Border]               = ImVec4(0.215f, 0.255f, 0.330f, 0.85f);
    c[ImGuiCol_FrameBg]              = ImVec4(0.137f, 0.165f, 0.220f, 1.00f);
    c[ImGuiCol_FrameBgHovered]       = ImVec4(0.180f, 0.216f, 0.286f, 1.00f);
    c[ImGuiCol_FrameBgActive]        = ImVec4(0.220f, 0.265f, 0.350f, 1.00f);
    c[ImGuiCol_TitleBg]              = ImVec4(0.082f, 0.102f, 0.137f, 1.00f);
    c[ImGuiCol_TitleBgActive]        = ImVec4(0.118f, 0.141f, 0.188f, 1.00f);
    c[ImGuiCol_MenuBarBg]            = ImVec4(0.082f, 0.102f, 0.137f, 1.00f);
    c[ImGuiCol_Button]               = ImVec4(0.165f, 0.196f, 0.259f, 1.00f);
    c[ImGuiCol_ButtonHovered]        = ImVec4(0.235f, 0.282f, 0.368f, 1.00f);
    c[ImGuiCol_ButtonActive]         = ImVec4(0.960f, 0.620f, 0.120f, 1.00f);
    c[ImGuiCol_Header]               = ImVec4(0.180f, 0.220f, 0.295f, 0.90f);
    c[ImGuiCol_HeaderHovered]        = ImVec4(0.245f, 0.298f, 0.392f, 1.00f);
    c[ImGuiCol_HeaderActive]         = ImVec4(0.960f, 0.620f, 0.120f, 0.85f);
    c[ImGuiCol_Tab]                  = ImVec4(0.110f, 0.133f, 0.180f, 1.00f);
    c[ImGuiCol_TabHovered]           = ImVec4(0.196f, 0.235f, 0.310f, 1.00f);
    c[ImGuiCol_TabActive]            = ImVec4(0.165f, 0.200f, 0.268f, 1.00f);
    c[ImGuiCol_SliderGrab]           = ImVec4(0.960f, 0.650f, 0.140f, 1.00f);
    c[ImGuiCol_SliderGrabActive]     = ImVec4(1.000f, 0.750f, 0.240f, 1.00f);
    c[ImGuiCol_CheckMark]            = ImVec4(0.960f, 0.650f, 0.140f, 1.00f);
    c[ImGuiCol_Text]                 = ImVec4(0.910f, 0.930f, 0.960f, 1.00f);
    c[ImGuiCol_TextDisabled]         = ImVec4(0.556f, 0.604f, 0.686f, 1.00f);
    c[ImGuiCol_ScrollbarBg]          = ImVec4(0.070f, 0.086f, 0.118f, 1.00f);
    c[ImGuiCol_ScrollbarGrab]        = ImVec4(0.230f, 0.275f, 0.360f, 1.00f);
}

inline bool RotaryArcKnob(const char* id, float* value, float minVal, float maxVal,
                          float radius, ImU32 arcColor, const char* tooltip = nullptr) {
    ImGui::PushID(id);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float diam = radius * 2.0f;
    ImGui::InvisibleButton("##knob", ImVec2(diam, diam));
    bool changed = false;

    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
        const float delta = -ImGui::GetIO().MouseDelta.y * 0.006f * (maxVal - minVal);
        *value = (std::max)(minVal, (std::min)(maxVal, *value + delta));
        changed = true;
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        *value = 0.5f * (minVal + maxVal);
        changed = true;
    }
    if (tooltip && ImGui::IsItemHovered()) {
        ImGui::SetTooltip("%s: %.2f", tooltip, *value);
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 center(pos.x + radius, pos.y + radius);
    const float norm = (*value - minVal) / (std::max)(1e-5f, maxVal - minVal);
    constexpr float aMin = 3.14159265f * 0.75f;
    constexpr float aMax = 3.14159265f * 2.25f;
    const float angle = aMin + norm * (aMax - aMin);

    dl->PathArcTo(center, radius - 1.5f, aMin, aMax, 24);
    dl->PathStroke(IM_COL32(42, 50, 66, 255), ImDrawFlags_None, 2.5f);

    dl->PathArcTo(center, radius - 1.5f, aMin, angle, 24);
    dl->PathStroke(arcColor, ImDrawFlags_None, 2.8f);

    dl->AddCircleFilled(center, radius - 4.0f, IM_COL32(28, 34, 46, 255), 24);
    dl->AddCircle(center, radius - 4.0f, IM_COL32(62, 74, 96, 255), 24, 1.0f);

    const ImVec2 p0(center.x + std::cos(angle) * (radius * 0.25f),
                    center.y + std::sin(angle) * (radius * 0.25f));
    const ImVec2 p1(center.x + std::cos(angle) * (radius - 5.5f),
                    center.y + std::sin(angle) * (radius - 5.5f));
    dl->AddLine(p0, p1, IM_COL32(240, 244, 252, 255), 1.8f);

    ImGui::PopID();
    return changed;
}

inline void DrawHorizontalLedMeter(ImDrawList* dl, ImVec2 origin, ImVec2 size, float level01, int segments = 18) {
    const float gap = 2.0f;
    const float segW = (size.x - gap * static_cast<float>(segments - 1)) / static_cast<float>(segments);
    const float clamped = (std::max)(0.0f, (std::min)(1.0f, level01));
    for (int i = 0; i < segments; ++i) {
        const float frac = static_cast<float>(i + 1) / static_cast<float>(segments);
        const bool lit = clamped >= (frac - 0.04f);
        ImU32 col = Palette::LedOff;
        if (lit) {
            if (frac < 0.68f) col = Palette::LedGreen;
            else if (frac < 0.88f) col = Palette::LedYellow;
            else col = Palette::LedRed;
        }
        const float x0 = origin.x + static_cast<float>(i) * (segW + gap);
        dl->AddRectFilled(ImVec2(x0, origin.y), ImVec2(x0 + segW, origin.y + size.y), col, 1.5f);
    }
}

inline void DrawVerticalDualLedMeter(ImDrawList* dl, ImVec2 origin, ImVec2 size, float peakL, float peakR, int segments = 18) {
    const float gapY = 1.5f;
    const float segH = (size.y - gapY * static_cast<float>(segments - 1)) / static_cast<float>(segments);
    const float barW = (size.x - 2.0f) * 0.5f;
    auto drawCol = [&](float x0, float level) {
        const float lv = (std::max)(0.0f, (std::min)(1.0f, level));
        for (int i = 0; i < segments; ++i) {
            const float frac = static_cast<float>(i + 1) / static_cast<float>(segments);
            const bool lit = lv >= (frac - 0.04f);
            ImU32 col = Palette::LedOff;
            if (lit) {
                if (frac < 0.65f) col = Palette::LedGreen;
                else if (frac < 0.86f) col = Palette::LedYellow;
                else col = Palette::LedRed;
            }
            const float y1 = origin.y + size.y - static_cast<float>(i) * (segH + gapY);
            const float y0 = y1 - segH;
            dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + barW, y1), col, 1.0f);
        }
    };
    drawCol(origin.x, peakL);
    drawCol(origin.x + barW + 2.0f, peakR);
}

} // namespace prgt::ui
