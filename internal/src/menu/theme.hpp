#pragma once

// theme.hpp — shared palette + geometry constants for the dark-navy menu.
// style.cpp (ImGui global style) and widgets.cpp (hand-drawn primitives)
// both pull from here so the two can never drift apart.

#include "imgui.h"

namespace hvh::menu::theme {

// Encode an 0..1 float quad into an ImU32 ARGB (the IM_COL32 convention).
constexpr ImU32 rgba(float r, float g, float b, float a) {
    auto u = [](float f) { return ImU32(f * 255.0f + 0.5f); };
    return (u(a) << 24) | (u(b) << 16) | (u(g) << 8) | u(r);
}

// Decode an IM_COL32-packed ImU32 into a 0..1 ImVec4.
// (ImVec4 has no ImU32 ctor in this ImGui version, so unpack by hand.)
constexpr ImVec4 rgba4(ImU32 c) {
    return ImVec4(((c >> IM_COL32_R_SHIFT) & 0xFF) / 255.0f,
                  ((c >> IM_COL32_G_SHIFT) & 0xFF) / 255.0f,
                  ((c >> IM_COL32_B_SHIFT) & 0xFF) / 255.0f,
                  ((c >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f);
}

// Core palette.
constexpr ImU32 WINDOW_BG = rgba(0.039f, 0.047f, 0.059f, 0.97f);   // deep navy
constexpr ImU32 POPUP_BG  = rgba(0.047f, 0.055f, 0.067f, 0.98f);
constexpr ImU32 TEXT      = rgba(0.914f, 0.933f, 0.961f, 1.0f);
constexpr ImU32 TEXT_DIS  = rgba(0.420f, 0.475f, 0.553f, 1.0f);   // muted gray-blue
constexpr ImU32 BORDER    = rgba(0.110f, 0.137f, 0.180f, 0.9f);
constexpr ImU32 FRAME_BG   = rgba(0.071f, 0.086f, 0.106f, 1.0f);
constexpr ImU32 SEPARATOR  = rgba(0.118f, 0.145f, 0.188f, 1.0f);

// Electric-blue accent and its tints.
constexpr ImU32 ACCENT          = rgba(0.227f, 0.580f, 0.945f, 1.0f);
constexpr ImU32 ACCENT_HOVERED  = rgba(0.227f, 0.580f, 0.945f, 0.55f);
constexpr ImU32 ACCENT_ACTIVE   = rgba(0.227f, 0.580f, 0.945f, 0.85f);
constexpr ImU32 SCROLL_GRAB     = rgba(0.165f, 0.196f, 0.243f, 1.0f);
constexpr ImU32 SCROLL_GRAB_HOV = rgba(0.227f, 0.580f, 0.945f, 0.55f);
constexpr ImU32 SCROLL_GRAB_ACT = rgba(0.227f, 0.580f, 0.945f, 0.85f);

// Widget-layer shades (drawn manually by widgets.cpp, not the ImGui style).
constexpr ImU32 CARD_BG          = rgba(0.059f, 0.071f, 0.086f, 1.0f);
constexpr ImU32 CARD_BORDER     = BORDER;
constexpr ImU32 RAIL_BG         = rgba(0.051f, 0.063f, 0.082f, 1.0f);
constexpr ImU32 FOOTER_BG       = rgba(0.031f, 0.039f, 0.051f, 1.0f);
constexpr ImU32 NAV_ACTIVE_BG   = rgba(0.090f, 0.115f, 0.155f, 1.0f);
constexpr ImU32 NAV_HOVER_BG    = rgba(0.065f, 0.080f, 0.105f, 1.0f);
constexpr ImU32 LABEL_SOFT      = rgba(0.780f, 0.820f, 0.880f, 1.0f);
constexpr ImU32 TOGGLE_ON_TRACK = ACCENT;
constexpr ImU32 TOGGLE_OFF_TRACK = rgba(0.130f, 0.150f, 0.190f, 1.0f);
constexpr ImU32 TOGGLE_KNOB_ON   = rgba(0.950f, 0.960f, 0.980f, 1.0f);
constexpr ImU32 TOGGLE_KNOB_OFF  = rgba(0.550f, 0.580f, 0.640f, 1.0f);
constexpr ImU32 NAV_LABEL_ACTIVE = rgba(0.950f, 0.970f, 1.000f, 1.0f);
constexpr ImU32 NAV_LABEL_IDLE   = rgba(0.720f, 0.760f, 0.830f, 1.0f);
constexpr ImU32 GLYPH_ACTIVE    = ACCENT;
constexpr ImU32 GLYPH_IDLE      = TEXT_DIS;

// Rounding radii shared between the style and the hand-drawn shapes.
constexpr float R_WINDOW = 8.0f;
constexpr float R_CHILD  = 8.0f;
constexpr float R_POPUP  = 6.0f;
constexpr float R_FRAME  = 4.0f;
constexpr float R_GRAB   = 3.0f;
constexpr float R_TAB    = 4.0f;
constexpr float R_SCROLL = 4.0f;
constexpr float R_ROW    = 6.0f;   // nav rows / pill halves
constexpr float R_CARD   = 8.0f;

} // namespace hvh::menu::theme
