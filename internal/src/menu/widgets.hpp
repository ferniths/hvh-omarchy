#pragma once

// widgets.hpp — hand-rolled ImGui primitives for the HvH menu redesign.
//
// These give the menu a clean, card-based, animated look without an icon
// font. All drawing is ImDrawList-based so it stays cheap on the present
// path. Every function is public and stable: menu.cpp and the preview
// both link against these.
//
// Geometry and color decisions live in style.cpp; this header only names
// the API.
//
// The API is deliberately small:
//   - ToggleSwitch:  pill-shaped animated on/off switch
//   - CardBegin/CardEnd: rounded section container with a header row
//   - RowLabel:      a left-aligned label that reserves space for a
//                   trailing control on the right
//   - NavItem:       a left-rail row with optional hover/active states
//   - StatusDot:     a pulsing status indicator for the bridge footer
//
// Animation is time-based: each animated widget keeps its own easing state
// keyed by a stable ID string so multiple instances coexist.

#include "imgui.h"

namespace hvh::menu::widgets {

// --- Pill toggle -----------------------------------------------------------
//
// Draws a rounded-rect track + a sliding knob. The knob eases toward the
// target position over ~150 ms using a smoothstep curve. Colors:
//   on-track  = accent (blue)
//   off-track = muted gray
//   knob      = white when on, light gray when off
//
// `id` must be a stable string so the animation state survives across
// frames and instances. Returns true if the switch was toggled this frame.
bool ToggleSwitch(const char* id, bool* value);

// --- Section card ----------------------------------------------------------
//
// Begins a rounded card panel with an optional centered header row.
// The header is drawn as small-caps text with a subtle divider line under
// it. The card background is slightly lighter than the window bg and has
// a 1px border with rounded corners.
//
// Returns true while the caller should emit its contents; the card tracks
// its own auto-height and closes with CardEnd.
void CardBegin(const char* title);
void CardEnd();

// --- Row label -------------------------------------------------------------
//
// Emits a left-aligned label and reserves a fixed-width trailing column on
// the right for a control (toggle / slider / combo). The caller should
// place the control immediately after this returns; use ImGui::SameLine()
// semantics internally.
//
// `label_width` is the width of the label column in pixels; pass 0 to let
// the function auto-size based on the available space.
void RowLabel(const char* label, float label_width = 0.0f);

// Place the cursor at the right edge of the current row, leaving `w`
// pixels for the control that follows. Use after a RowLabel to right-align
// a single control (toggle / slider / combo) on the label's row.
void RowRight(float w);

// Advance the cursor to the next pair in a two-per-row flow: `gap` pixels
// after the previous control. Use between (label, control) pairs on the
// same visual row.
void RowGap(float gap);

// --- Left-rail nav item ----------------------------------------------------
//
// A single row in the left nav rail. Draws:
//   - a small geometric icon glyph (12x12) — picked from a tiny set:
//       kGlyphRage, kGlyphAntiAim, kGlyphResolver, kGlyphExploit,
//       kGlyphVisual, kGlyphMisc, kGlyphConfig
//   - a text label to the right of the glyph
//   - an accent bar on the left edge when active
//   - a hover background when ImGui has pointer-over
//
// `glyph` selects which icon to draw. `active` highlights the row.
// Returns true if the item was clicked this frame.
bool NavItem(const char* id, const char* label, int glyph, bool active);

// Glyph IDs — keep in sync with the draw code in widgets.cpp.
enum GlyphId : int {
    GlyphRage = 0,
    GlyphAntiAim,
    GlyphResolver,
    GlyphExploit,
    GlyphVisual,
    GlyphMisc,
    GlyphConfig,
    GlyphCount,
};

// --- Pulsing status dot ----------------------------------------------------
//
// Draws a small filled circle that eases between two alphas (a "breathing"
// pulse) over a ~1.2 s period. `color` is the base color; the alpha is
// modulated by a smooth sine. Use this for the "bridge ready" footer.
//
// `id` must be a stable string so the phase survives across frames.
void StatusDot(const char* id, ImU32 color);

// --- Fade-in container -----------------------------------------------------
//
// Wraps content in an alpha-easing container that fades from 0 to 1 over
// ~200 ms when the tab is switched. Call FadeInBegin at the top of each
// tab body, FadeInEnd at the bottom. The container captures its own child
// window and applies a global alpha multiplier to everything drawn inside
// it.
void FadeInBegin(const char* id);
void FadeInEnd();

} // namespace hvh::menu::widgets
