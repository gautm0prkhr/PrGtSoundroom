// File: modules/ui/include/prgt/ui/theme.hpp
// Purpose: Original "PrGt Obsidian & Amber" visual design tokens and Dear ImGui styling
#pragma once

#include <imgui.h>

namespace prgt::ui {

struct ThemePalette {
    static constexpr ImU32 kBgDeep        = IM_COL32(18, 20, 24, 255);
    static constexpr ImU32 kBgSurface     = IM_COL32(27, 30, 37, 255);
    static constexpr ImU32 kBgElevated    = IM_COL32(36, 41, 51, 255);
    static constexpr ImU32 kBorderSubtle  = IM_COL32(55, 62, 76, 255);
    static constexpr ImU32 kAmberActive   = IM_COL32(245, 158, 11, 255);
    static constexpr ImU32 kAmberDim      = IM_COL32(146, 94, 14, 255);
    static constexpr ImU32 kCyanAccent    = IM_COL32(56, 189, 248, 255);
    static constexpr ImU32 kEmeraldOk     = IM_COL32(16, 185, 129, 255);
    static constexpr ImU32 kCrimsonClip   = IM_COL32(239, 68, 68, 255);
    static constexpr ImU32 kTextPrimary   = IM_COL32(236, 240, 246, 255);
    static constexpr ImU32 kTextMuted     = IM_COL32(148, 163, 184, 255);
    static constexpr ImU32 kGridLineBeat  = IM_COL32(71, 85, 105, 180);
    static constexpr ImU32 kGridLineSub   = IM_COL32(51, 65, 85, 90);
    static constexpr ImU32 kPlayhead      = IM_COL32(56, 189, 248, 230);
};

inline void applyPrGtTheme() {
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding    = 6.0f;
    s.ChildRounding     = 5.0f;
    s.FrameRounding     = 4.0f;
    s.PopupRounding     = 5.0f;
    s.ScrollbarRounding = 6.0f;
    s.GrabRounding      = 4.0f;
    s.TabRounding       = 5.0f;
    s.WindowPadding     = ImVec2(10.0f, 10.0f);
    s.FramePadding      = ImVec2(8.0f, 4.0f);
    s.ItemSpacing       = ImVec2(8.0f, 6.0f);
    s.WindowBorderSize  = 1.0f;
    s.FrameBorderSize   = 1.0f;

    ImVec4* c = s.Colors;
    c[ImGuiCol_Text]                 = ImVec4(0.93f, 0.94f, 0.96f, 1.00f);
    c[ImGuiCol_TextDisabled]         = ImVec4(0.58f, 0.64f, 0.72f, 1.00f);
    c[ImGuiCol_WindowBg]             = ImVec4(0.08f, 0.09f, 0.11f, 1.00f);
    c[ImGuiCol_ChildBg]              = ImVec4(0.10f, 0.12f, 0.15f, 1.00f);
    c[ImGuiCol_PopupBg]              = ImVec4(0.11f, 0.13f, 0.16f, 0.98f);
    c[ImGuiCol_Border]               = ImVec4(0.22f, 0.25f, 0.31f, 0.85f);
    c[ImGuiCol_FrameBg]              = ImVec4(0.14f, 0.16f, 0.20f, 1.00f);
    c[ImGuiCol_FrameBgHovered]       = ImVec4(0.19f, 0.22f, 0.28f, 1.00f);
    c[ImGuiCol_FrameBgActive]        = ImVec4(0.24f, 0.28f, 0.35f, 1.00f);
    c[ImGuiCol_TitleBg]              = ImVec4(0.07f, 0.08f, 0.10f, 1.00f);
    c[ImGuiCol_TitleBgActive]        = ImVec4(0.11f, 0.13f, 0.17f, 1.00f);
    c[ImGuiCol_MenuBarBg]            = ImVec4(0.09f, 0.10f, 0.13f, 1.00f);
    c[ImGuiCol_CheckMark]            = ImVec4(0.96f, 0.62f, 0.04f, 1.00f);
    c[ImGuiCol_SliderGrab]           = ImVec4(0.96f, 0.62f, 0.04f, 0.95f);
    c[ImGuiCol_SliderGrabActive]     = ImVec4(0.22f, 0.74f, 0.97f, 1.00f);
    c[ImGuiCol_Button]               = ImVec4(0.16f, 0.19f, 0.24f, 1.00f);
    c[ImGuiCol_ButtonHovered]        = ImVec4(0.24f, 0.28f, 0.35f, 1.00f);
    c[ImGuiCol_ButtonActive]         = ImVec4(0.96f, 0.62f, 0.04f, 0.90f);
    c[ImGuiCol_Header]               = ImVec4(0.16f, 0.20f, 0.26f, 1.00f);
    c[ImGuiCol_HeaderHovered]        = ImVec4(0.22f, 0.27f, 0.35f, 1.00f);
    c[ImGuiCol_HeaderActive]         = ImVec4(0.96f, 0.62f, 0.04f, 0.75f);
    c[ImGuiCol_Tab]                  = ImVec4(0.11f, 0.13f, 0.17f, 1.00f);
    c[ImGuiCol_TabHovered]           = ImVec4(0.22f, 0.26f, 0.33f, 1.00f);
    c[ImGuiCol_TabActive]            = ImVec4(0.18f, 0.22f, 0.29f, 1.00f);
    c[ImGuiCol_DockingPreview]       = ImVec4(0.22f, 0.74f, 0.97f, 0.50f);
    c[ImGuiCol_PlotHistogram]        = ImVec4(0.96f, 0.62f, 0.04f, 1.00f);
}

} // namespace prgt::ui
