// style.cpp — dark-navy theme for the HvH menu.
//
// Sets the global ImGui style: deep-navy window bg with slight transparency,
// electric-blue accent on grabs/checks/buttons, 8px card rounding, 1px
// borders on the shells the widget layer does not draw itself.
// Idempotent — safe to call every frame (cheap: it just writes colors into
// the global style struct).

#include "core/style.hpp"
#include "theme.hpp"
#include "imgui.h"

namespace hvh::menu {

void apply_style() {
    // Convenience aliases so the color assignments below stay terse.
    // C() decodes a packed ImU32 into the ImVec4 the style array expects.
    auto C = [](ImU32 c) { return theme::rgba4(c); };

    auto& st = ImGui::GetStyle();

    // --- rounding / borders ---
    st.WindowRounding    = theme::R_WINDOW;
    st.ChildRounding    = theme::R_CHILD;
    st.PopupRounding    = theme::R_POPUP;
    st.FrameRounding    = theme::R_FRAME;
    st.GrabRounding     = theme::R_GRAB;
    st.TabRounding      = theme::R_TAB;
    st.ScrollbarRounding = theme::R_SCROLL;

    st.WindowBorderSize = 0.0f;   // the shell is drawn by the widget layer
    st.ChildBorderSize  = 0.0f;
    st.FrameBorderSize  = 0.0f;
    st.PopupBorderSize  = 1.0f;

    // --- spacing: generous ---
    st.WindowPadding    = ImVec2(16.0f, 14.0f);
    st.FramePadding     = ImVec2(8.0f, 5.0f);
    st.ItemSpacing      = ImVec2(8.0f, 6.0f);
    st.ItemInnerSpacing = ImVec2(6.0f, 5.0f);

    // --- scrollbar / grab sizing ---
    st.ScrollbarSize = 10.0f;
    st.GrabMinSize   = 10.0f;

    // --- colors ---
    st.Colors[ImGuiCol_WindowBg]          = C(theme::WINDOW_BG);
    st.Colors[ImGuiCol_ChildBg]          = C(theme::rgba(0.059f, 0.071f, 0.086f, 0.0f)); // transparent: cards draw their own bg
    st.Colors[ImGuiCol_PopupBg]          = C(theme::POPUP_BG);

    st.Colors[ImGuiCol_Text]              = C(theme::TEXT);
    st.Colors[ImGuiCol_TextDisabled]     = C(theme::TEXT_DIS);
    st.Colors[ImGuiCol_TextSelectedBg]   = C(theme::rgba(0.227f, 0.580f, 0.945f, 0.5f));

    st.Colors[ImGuiCol_Border]            = C(theme::BORDER);
    st.Colors[ImGuiCol_BorderShadow]     = C(theme::rgba(0.0f, 0.0f, 0.0f, 0.0f));
    st.Colors[ImGuiCol_Separator]         = C(theme::SEPARATOR);
    st.Colors[ImGuiCol_SeparatorHovered]  = C(theme::ACCENT_HOVERED);
    st.Colors[ImGuiCol_SeparatorActive]   = C(theme::ACCENT_ACTIVE);

    st.Colors[ImGuiCol_FrameBg]           = C(theme::FRAME_BG);
    st.Colors[ImGuiCol_FrameBgHovered]   = C(theme::rgba(0.090f, 0.110f, 0.135f, 1.0f));
    st.Colors[ImGuiCol_FrameBgActive]    = C(theme::rgba(0.114f, 0.137f, 0.173f, 1.0f));

    st.Colors[ImGuiCol_TitleBg]            = C(theme::WINDOW_BG);
    st.Colors[ImGuiCol_TitleBgActive]     = C(theme::FRAME_BG);
    st.Colors[ImGuiCol_TitleBgCollapsed]  = C(theme::WINDOW_BG);
    st.Colors[ImGuiCol_Tab]               = C(theme::FRAME_BG);
    st.Colors[ImGuiCol_TabHovered]        = C(theme::ACCENT_HOVERED);
    st.Colors[ImGuiCol_TabSelected]       = C(theme::rgba(0.090f, 0.115f, 0.155f, 1.0f));
    st.Colors[ImGuiCol_TabDimmed]         = C(theme::FRAME_BG);
    st.Colors[ImGuiCol_TabDimmedSelected] = C(theme::rgba(0.090f, 0.115f, 0.155f, 1.0f));

    // Widgets — electric-blue accent.
    st.Colors[ImGuiCol_CheckMark]          = C(theme::ACCENT);
    st.Colors[ImGuiCol_SliderGrab]        = C(theme::ACCENT);
    st.Colors[ImGuiCol_SliderGrabActive]  = C(theme::ACCENT_ACTIVE);
    st.Colors[ImGuiCol_Button]            = C(theme::FRAME_BG);
    st.Colors[ImGuiCol_ButtonHovered]     = C(theme::ACCENT_HOVERED);
    st.Colors[ImGuiCol_ButtonActive]      = C(theme::ACCENT_ACTIVE);
    st.Colors[ImGuiCol_Header]            = C(theme::rgba(0.227f, 0.580f, 0.945f, 0.25f));
    st.Colors[ImGuiCol_HeaderHovered]     = C(theme::rgba(0.227f, 0.580f, 0.945f, 0.5f));
    st.Colors[ImGuiCol_HeaderActive]      = C(theme::ACCENT_ACTIVE);

    st.Colors[ImGuiCol_ScrollbarBg]          = C(theme::rgba(0.035f, 0.043f, 0.055f, 1.0f));
    st.Colors[ImGuiCol_ScrollbarGrab]       = C(theme::SCROLL_GRAB);
    st.Colors[ImGuiCol_ScrollbarGrabHovered] = C(theme::SCROLL_GRAB_HOV);
    st.Colors[ImGuiCol_ScrollbarGrabActive]  = C(theme::SCROLL_GRAB_ACT);

    st.Colors[ImGuiCol_ResizeGrip]          = C(theme::rgba(0.227f, 0.580f, 0.945f, 0.3f));
    st.Colors[ImGuiCol_ResizeGripHovered]   = C(theme::ACCENT_HOVERED);
    st.Colors[ImGuiCol_ResizeGripActive]    = C(theme::ACCENT_ACTIVE);
    st.Colors[ImGuiCol_PlotLines]           = C(theme::rgba(0.6f, 0.6f, 0.65f, 1.0f));
    st.Colors[ImGuiCol_PlotLinesHovered]    = C(theme::ACCENT);
    st.Colors[ImGuiCol_PlotHistogram]       = C(theme::rgba(0.227f, 0.580f, 0.945f, 0.8f));
    st.Colors[ImGuiCol_NavCursor]           = C(theme::ACCENT);
}

} // namespace hvh::menu
