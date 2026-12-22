// style.cpp — dark HVH theme, applied once before the first render.
//
// Palette: near-black background, muted desaturated crimson accent.
// Thin borders (1px), compact padding, slightly-translucent window bg so the
// game behind is still readable when the menu is open on a busy scene.
// No emoji, no default-blue tints.

#include "core/style.hpp"
#include "imgui.h"

namespace hvh::menu {

namespace {

// Palette.
constexpr float kBgR = 0.05f, kBgG = 0.05f, kBgB = 0.06f;
constexpr float kAccentR = 0.55f, kAccentG = 0.12f, kAccentB = 0.15f;

} // namespace

void apply_style() {
    auto& st = ImGui::GetStyle();

    // --- borders + rounding ---
    st.WindowBorderSize   = 1.0f;
    st.ChildBorderSize    = 1.0f;
    st.PopupBorderSize    = 1.0f;
    st.FrameBorderSize    = 1.0f;
    st.WindowRounding     = 4.0f;
    st.ChildRounding      = 3.0f;
    st.PopupRounding      = 3.0f;
    st.FrameRounding      = 2.0f;
    st.GrabRounding       = 2.0f;
    st.TabRounding        = 3.0f;
    st.ScrollbarRounding  = 4.0f;

    // --- spacing: compact ---
    st.WindowPadding      = ImVec2(8.0f, 8.0f);
    st.FramePadding       = ImVec2(6.0f, 3.0f);
    st.ItemSpacing        = ImVec2(6.0f, 4.0f);
    st.ItemInnerSpacing   = ImVec2(4.0f, 4.0f);
    st.IndentSpacing      = 12.0f;

    // --- grab / scrollbar sizing ---
    st.ScrollbarSize = 10.0f;
    st.GrabMinSize   = 12.0f;
    st.WindowMinSize = ImVec2(200.0f, 120.0f);

    // --- colors ---
    st.Colors[ImGuiCol_WindowBg]         = ImVec4(0.03f, 0.03f, 0.04f, 0.92f);
    st.Colors[ImGuiCol_ChildBg]          = ImVec4(kBgR, kBgG, kBgB, 1.0f);
    st.Colors[ImGuiCol_PopupBg]          = ImVec4(0.04f, 0.04f, 0.05f, 0.98f);

    st.Colors[ImGuiCol_Text]             = ImVec4(0.85f, 0.85f, 0.87f, 1.0f);
    st.Colors[ImGuiCol_TextDisabled]    = ImVec4(0.35f, 0.35f, 0.40f, 1.0f);
    st.Colors[ImGuiCol_TextSelectedBg]  = ImVec4(kAccentR, kAccentG, kAccentB, 0.5f);

    st.Colors[ImGuiCol_Border]          = ImVec4(0.12f, 0.12f, 0.15f, 1.0f);
    st.Colors[ImGuiCol_BorderShadow]    = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    st.Colors[ImGuiCol_Separator]       = ImVec4(0.15f, 0.15f, 0.18f, 1.0f);
    st.Colors[ImGuiCol_SeparatorHovered] = ImVec4(kAccentR, kAccentG, kAccentB, 0.7f);
    st.Colors[ImGuiCol_SeparatorActive]  = ImVec4(kAccentR, kAccentG, kAccentB, 1.0f);

    st.Colors[ImGuiCol_FrameBg]         = ImVec4(0.08f, 0.08f, 0.10f, 1.0f);
    st.Colors[ImGuiCol_FrameBgHovered]  = ImVec4(0.12f, 0.12f, 0.15f, 1.0f);
    st.Colors[ImGuiCol_FrameBgActive]   = ImVec4(0.14f, 0.14f, 0.18f, 1.0f);

    st.Colors[ImGuiCol_TitleBg]         = ImVec4(kBgR, kBgG, kBgB, 1.0f);
    st.Colors[ImGuiCol_TitleBgActive]   = ImVec4(0.08f, 0.08f, 0.10f, 1.0f);
    st.Colors[ImGuiCol_TitleBgCollapsed] = ImVec4(kBgR, kBgG, kBgB, 0.8f);
    st.Colors[ImGuiCol_Tab]            = ImVec4(0.06f, 0.06f, 0.08f, 1.0f);
    st.Colors[ImGuiCol_TabHovered]     = ImVec4(kAccentR, kAccentG, kAccentB, 0.3f);
    st.Colors[ImGuiCol_TabActive]      = ImVec4(0.10f, 0.10f, 0.13f, 1.0f);
    st.Colors[ImGuiCol_TabUnfocused]   = ImVec4(0.06f, 0.06f, 0.08f, 1.0f);
    st.Colors[ImGuiCol_TabUnfocusedActive] = ImVec4(0.08f, 0.08f, 0.10f, 1.0f);

    // Widgets — crimson accent
    st.Colors[ImGuiCol_CheckMark]      = ImVec4(kAccentR, kAccentG, kAccentB, 1.0f);
    st.Colors[ImGuiCol_SliderGrab]    = ImVec4(kAccentR, kAccentG, kAccentB, 1.0f);
    st.Colors[ImGuiCol_SliderGrabActive] = ImVec4(0.75f, 0.18f, 0.22f, 1.0f);
    st.Colors[ImGuiCol_Button]         = ImVec4(0.10f, 0.10f, 0.13f, 1.0f);
    st.Colors[ImGuiCol_ButtonHovered]  = ImVec4(kAccentR, kAccentG, kAccentB, 0.6f);
    st.Colors[ImGuiCol_ButtonActive]   = ImVec4(0.75f, 0.18f, 0.22f, 1.0f);
    st.Colors[ImGuiCol_Header]         = ImVec4(kAccentR, kAccentG, kAccentB, 0.25f);
    st.Colors[ImGuiCol_HeaderHovered]  = ImVec4(kAccentR, kAccentG, kAccentB, 0.5f);
    st.Colors[ImGuiCol_HeaderActive]   = ImVec4(0.75f, 0.18f, 0.22f, 1.0f);

    st.Colors[ImGuiCol_ScrollbarBg]    = ImVec4(0.04f, 0.04f, 0.05f, 1.0f);
    st.Colors[ImGuiCol_ScrollbarGrab]  = ImVec4(0.20f, 0.20f, 0.24f, 1.0f);
    st.Colors[ImGuiCol_ScrollbarGrabHovered] = ImVec4(kAccentR, kAccentG, kAccentB, 0.6f);
    st.Colors[ImGuiCol_ScrollbarGrabActive]  = ImVec4(kAccentR, kAccentG, kAccentB, 1.0f);

    st.Colors[ImGuiCol_ResizeGrip]      = ImVec4(kAccentR, kAccentG, kAccentB, 0.3f);
    st.Colors[ImGuiCol_ResizeGripHovered] = ImVec4(kAccentR, kAccentG, kAccentB, 0.7f);
    st.Colors[ImGuiCol_ResizeGripActive]  = ImVec4(kAccentR, kAccentG, kAccentB, 1.0f);
    st.Colors[ImGuiCol_PlotLines]        = ImVec4(0.6f, 0.6f, 0.65f, 1.0f);
    st.Colors[ImGuiCol_PlotLinesHovered] = ImVec4(kAccentR, kAccentG, kAccentB, 1.0f);
    st.Colors[ImGuiCol_PlotHistogram]    = ImVec4(kAccentR, kAccentG, kAccentB, 0.8f);
    st.Colors[ImGuiCol_NavHighlight]     = ImVec4(kAccentR, kAccentG, kAccentB, 1.0f);
}

} // namespace hvh::menu
