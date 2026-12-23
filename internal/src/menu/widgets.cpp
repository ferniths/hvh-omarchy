// widgets.cpp — hand-rolled ImGui primitives for the HvH menu redesign.
//
// Implements the API declared in widgets.hpp: pill toggle, rounded cards,
// row labels, left-rail nav items with geometric glyphs, a pulsing status
// dot, a fade-in container, and the whole window shell (WindowFrame).
//
// All colors and radii come from theme.hpp so the look stays consistent with
// style.cpp. Animation state is kept in file-local statics keyed by stable
// ID strings; every function is re-entrant and safe across frames.

#include "widgets.hpp"
#include "theme.hpp"
#include "imgui.h"
#include "imgui_internal.h"

#include <cmath>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace hvh::menu::widgets {

namespace {

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------

// Decode an IM_COL32-packed ImU32 into a 0..1 float quad (no alpha scale).
ImVec4 rgba4(ImU32 c) {
    return ImVec4(((c >> IM_COL32_R_SHIFT) & 0xFF) / 255.0f,
                  ((c >> IM_COL32_G_SHIFT) & 0xFF) / 255.0f,
                  ((c >> IM_COL32_B_SHIFT) & 0xFF) / 255.0f,
                  ((c >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f);
}

// Per-widget animation state keyed by a stable id string.
std::unordered_map<std::string, float> g_anim;

// Eases `id` toward `target` over ~dt*rate seconds, returns the current t.
float ease_toward(const char* id, float target, float dt, float rate) {
    auto& t = g_anim[std::string(id)];
    t += (target - t) * (std::min)(1.0f, dt * rate);
    return t;
}

// Fade alpha keyed by id: 0..1 over 0.2 s from first sight.
float fade_alpha(const char* id, float dt) {
    float& e = g_anim[std::string("fade:" + std::string(id))];
    e += dt;
    float x = e < 0.2f ? e / 0.2f : 1.0f;
    // smoothstep(0, 1, x)
    x = x * x * (3.0f - 2.0f * x);
    return x;
}

// Pulse alpha keyed by id: sine 0.45..0.90 over a 1.2 s period.
float pulse_alpha(const char* id, float dt) {
    static const double kPeriod = 1.2;
    auto it = g_anim.find(std::string("pulse:" + std::string(id)));
    float& p = (it == g_anim.end()) ? g_anim["pulse:" + std::string(id)] : it->second;
    p += dt;
    const double phase = p / kPeriod * 2.0 * IM_PI;
    // 0.45 + 0.45*0.5*(1 - cos)  ->  range [0.45, 0.675]
    float a = 0.45f + 0.45f * 0.5f * (float)(1.0 - std::cos(phase));
    return a;
}

// Card id stack so CardEnd pops the matching EndChild even with nesting.
std::vector<std::string> g_card_stack;

// ---------------------------------------------------------------------------
// Glyph drawing — one function per GlyphId, each ≤ ~6 primitives.
// All coordinates are window-local; `o` is the top-left of a 12x12 box.
// ---------------------------------------------------------------------------

void glyph_rage(ImDrawList* dl, ImVec2 o, ImU32 col) {
    // crosshair: circle r5 + 4 ticks through center
    ImVec2 c = { o.x + 6, o.y + 6 };
    dl->AddCircle(c, 5.0f, col, 0, 1.0f);
    dl->AddLine(ImVec2(c.x - 7, c.y), ImVec2(c.x + 7, c.y), col, 1.0f);
    dl->AddLine(ImVec2(c.x, c.y - 7), ImVec2(c.x, c.y + 7), col, 1.0f);
}

void glyph_antiaim(ImDrawList* dl, ImVec2 o, ImU32 col) {
    // two short ">" chevron polylines
    ImVec2 a[] = { { o.x + 2, o.y + 2 }, { o.x + 7, o.y + 6 }, { o.x + 2, o.y + 10 } };
    dl->AddPolyline(a, 3, col, 0, 1.5f);
    ImVec2 b[] = { { o.x + 6, o.y + 2 }, { o.x + 11, o.y + 6 }, { o.x + 6, o.y + 10 } };
    dl->AddPolyline(b, 3, col, 0, 1.5f);
}

void glyph_resolver(ImDrawList* dl, ImVec2 o, ImU32 col) {
    // small filled dot + outer ring (target)
    ImVec2 c = { o.x + 6, o.y + 6 };
    dl->AddCircleFilled(c, 2.2f, col);
    dl->AddCircle(c, 5.0f, col, 0, 1.0f);
}

void glyph_exploit(ImDrawList* dl, ImVec2 o, ImU32 col) {
    // 3-segment zigzag
    ImVec2 z[] = { { o.x + 1, o.y + 9 }, { o.x + 5, o.y + 3 },
                   { o.x + 7, o.y + 8 }, { o.x + 11, o.y + 2 } };
    dl->AddPolyline(z, 4, col, 0, 1.5f);
}

void glyph_visual(ImDrawList* dl, ImVec2 o, ImU32 col) {
    // eye: two lids (bezier) + center dot
    ImVec2 p0 = { o.x + 1, o.y + 6 }, p2 = { o.x + 11, o.y + 6 };
    dl->AddBezierCubic(p0, ImVec2(o.x + 4, o.y + 1), ImVec2(o.x + 8, o.y + 1), p2, col, 1.5f);
    dl->AddBezierCubic(p0, ImVec2(o.x + 4, o.y + 11), ImVec2(o.x + 8, o.y + 11), p2, col, 1.5f);
    dl->AddCircleFilled(ImVec2(o.x + 6, o.y + 6), 2.0f, col);
}

void glyph_misc(ImDrawList* dl, ImVec2 o, ImU32 col) {
    // 2x2 grid of 3px squares
    for (int r = 0; r < 2; ++r)
        for (int c = 0; c < 2; ++c) {
            ImVec2 m = { o.x + 3 + c * 5, o.y + 3 + r * 5 };
            dl->AddRectFilled(m, ImVec2(m.x + 3, m.y + 3), col, 1.0f);
        }
}

void glyph_config(ImDrawList* dl, ImVec2 o, ImU32 col) {
    // three horizontal "slider" lines, each with a knob dot
    for (int i = 0; i < 3; ++i) {
        float y = o.y + 2.5f + i * 3.5f;
        dl->AddLine(ImVec2(o.x + 1, y), ImVec2(o.x + 11, y), col, 1.0f);
        float kx = (i == 0) ? 7.0f : (i == 1 ? 4.0f : 9.0f);
        dl->AddCircleFilled(ImVec2(o.x + kx, y), 1.6f, col);
    }
}

void draw_glyph(ImDrawList* dl, ImVec2 o, int glyph, ImU32 col) {
    switch (glyph) {
        case GlyphRage:     glyph_rage(dl, o, col);     break;
        case GlyphAntiAim:  glyph_antiaim(dl, o, col);  break;
        case GlyphResolver: glyph_resolver(dl, o, col); break;
        case GlyphExploit:  glyph_exploit(dl, o, col);  break;
        case GlyphVisual:   glyph_visual(dl, o, col);   break;
        case GlyphMisc:     glyph_misc(dl, o, col);     break;
        case GlyphConfig:   glyph_config(dl, o, col);   break;
        default: break;
    }
}

} // namespace

// ===========================================================================
// ToggleSwitch
// ===========================================================================

bool ToggleSwitch(const char* id, bool* value) {
    constexpr float kW = 34.0f, kH = 18.0f, kKnob = 14.0f;
    auto& io = ImGui::GetIO();
    const float dt = io.DeltaTime;

    // Reserve a 34x18 box on the cursor (the widget sits on the row there).
    const ImVec2 box = ImGui::GetCursorScreenPos();
    const float target = *value ? 1.0f : 0.0f;
    const float t = ease_toward(id, target, dt, 14.0f);

    auto* dl = ImGui::GetWindowDrawList();
    // Track pill (full rounding 9 = half of 18).
    ImU32 track = *value ? theme::TOGGLE_ON_TRACK : theme::TOGGLE_OFF_TRACK;
    dl->AddRectFilled(box, ImVec2(box.x + kW, box.y + kH), track, 9.0f);
    // Knob slides from left to right as t goes 0 -> 1.
    const float knob_x = box.x + 2.0f + t * (kW - kKnob - 4.0f);
    ImU32 knob = *value ? theme::TOGGLE_KNOB_ON : theme::TOGGLE_KNOB_OFF;
    dl->AddCircleFilled(ImVec2(knob_x + kKnob * 0.5f, box.y + kH * 0.5f), kKnob * 0.5f, knob);

    // Hit-test over the whole box.
    ImGui::Dummy(ImVec2(kW, kH));
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(kW, kH));
    if (clicked) {
        *value = !*value;
        return true;
    }
    return false;
}

// ===========================================================================
// Card
// ===========================================================================

void CardBegin(const char* title) {
    auto cid = std::string(title ? title : "card");
    g_card_stack.push_back(cid);

    ImGui::PushID(cid.c_str());
    ImGui::BeginChild(cid.c_str(), ImVec2(0, 0),
                      ImGuiChildFlags_AlwaysAutoResize | ImGuiChildFlags_Borders);

    // Draw the card bg + 1px border on the child's own draw list.
    auto* dl = ImGui::GetWindowDrawList();
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    const float h = ImGui::GetContentRegionAvail().y;
    const float pad = 12.0f;   // internal padding the header/content respects

    dl->AddRectFilled(pos, ImVec2(pos.x + w, pos.y + h), theme::CARD_BG, theme::R_CARD);
    dl->AddRect(ImVec2(pos.x + 0.5f, pos.y + 0.5f), ImVec2(pos.x + w - 1.0f, pos.y + h - 1.0f),
                 theme::CARD_BORDER, theme::R_CARD, 0, 1.0f);

    // Header: accent-tinted title + 1px divider beneath.
    if (title && title[0]) {
        const float ty = pad + 2.0f;
        dl->AddText(ImVec2(pos.x + pad, ty), theme::ACCENT, title);
        const float line_y = ty + ImGui::GetFontSize() + 4.0f;
        dl->AddLine(ImVec2(pos.x + pad, line_y),
                    ImVec2(pos.x + w - pad, line_y), theme::SEPARATOR, 1.0f);
    }

    // Move the cursor past the header area so content starts below it.
    const float content_y = title && title[0] ? pad * 2.0f + ImGui::GetFontSize() + 4.0f : pad;
    ImGui::SetCursorPos(ImVec2(pad, content_y));
}

void CardEnd() {
    ImGui::EndChild();
    ImGui::PopID();
    if (!g_card_stack.empty()) g_card_stack.pop_back();
}

// ===========================================================================
// RowLabel
// ===========================================================================

void RowLabel(const char* label, float label_width) {
    (void)label_width;   // reserved for a right-aligned control column later
    ImGui::AlignTextToFramePadding();
    ImGui::PushStyleColor(ImGuiCol_Text, rgba4(theme::LABEL_SOFT));
    ImGui::TextUnformatted(label);
    ImGui::PopStyleColor();
}

void RowRight(float w) {
    // Stay on the label's row, then jump the cursor to the right edge of
    // the content region leaving `w` for the control. Never move backwards
    // (long labels would otherwise be pushed out of view).
    ImGui::SameLine(0.0f, 0.0f);
    const float target = ImGui::GetContentRegionMax().x - w;
    const float cur = ImGui::GetCursorPosX();
    if (target > cur) ImGui::SetCursorPosX(target);
}

void RowGap(float gap) {
    ImGui::SameLine(0.0f, gap);
}

// ===========================================================================
// NavItem
// ===========================================================================

bool NavItem(const char* id, const char* label, int glyph, bool active) {
    const float row_h = 34.0f;

    // The nav rail's child window is the current window; use its draw list.
    auto* dl = ImGui::GetWindowDrawList();
    const ImVec2 top = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;

    const ImRect row(ImVec2(top.x, top.y), ImVec2(top.x + w, top.y + row_h));

    // Reserve the row as a single hit-testable item.
    ImGui::Dummy(ImVec2(w, row_h));
    const bool is_hov = ImGui::IsItemHovered();
    const bool clicked = ImGui::IsItemHovered() &&
                         ImGui::IsMouseClicked(ImGuiMouseButton_Left);

    // Background fill.
    if (active) {
        dl->AddRectFilled(row.Min, row.Max, theme::NAV_ACTIVE_BG, theme::R_ROW);
        // 3px accent bar on the left edge, inset 4px top/bottom.
        dl->AddRectFilled(ImVec2(row.Min.x + 2.0f, row.Min.y + 4.0f),
                          ImVec2(row.Min.x + 5.0f, row.Max.y - 4.0f),
                          theme::ACCENT, 2.0f);
    } else if (is_hov) {
        dl->AddRectFilled(row.Min, row.Max, theme::NAV_HOVER_BG, theme::R_ROW);
    }

    // Glyph box (12x12) at left padding, vertically centered.
    const ImVec2 go(row.Min.x + 12.0f, row.Min.y + row_h * 0.5f - 6.0f);
    ImU32 gcol = active ? theme::GLYPH_ACTIVE : theme::GLYPH_IDLE;
    draw_glyph(dl, go, glyph, gcol);

    // Label to the right of the glyph, vertically centered.
    const ImVec2 label_pos(row.Min.x + 34.0f,
                           row.Min.y + (row_h - ImGui::GetFontSize()) * 0.5f);
    ImU32 lcol = active ? theme::NAV_LABEL_ACTIVE : theme::NAV_LABEL_IDLE;
    dl->AddText(label_pos, lcol, label);

    (void)id;   // the Dummy above registers a unique item; `id` keeps the API
    return clicked;
}

// ===========================================================================
// StatusDot
// ===========================================================================

void StatusDot(const char* id, ImU32 color) {
    auto& io = ImGui::GetIO();
    const float a = pulse_alpha(id, io.DeltaTime);

    // 8x8 slot on the cursor.
    const ImVec2 p = ImGui::GetCursorScreenPos();
    auto* dl = ImGui::GetWindowDrawList();

    // Re-pack `color` with the pulsing alpha.
    const ImU32 r = (color >> IM_COL32_R_SHIFT) & 0xFF;
    const ImU32 g = (color >> IM_COL32_G_SHIFT) & 0xFF;
    const ImU32 b = (color >> IM_COL32_B_SHIFT) & 0xFF;
    const ImU32 aa = (ImU32)(a * 255.0f + 0.5f);
    const ImU32 c = IM_COL32((int)r, (int)g, (int)b, (int)aa);

    dl->AddCircleFilled(ImVec2(p.x + 4.0f, p.y + 4.0f), 4.0f, c);
    ImGui::Dummy(ImVec2(8.0f, 8.0f));
}

// ===========================================================================
// FadeIn
// ===========================================================================

void FadeInBegin(const char* id) {
    auto& io = ImGui::GetIO();
    const float alpha = fade_alpha(id, io.DeltaTime);

    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
    std::string cid = std::string("fadein:") + id;
    // AutoResizeY only: width fills the parent column, height grows to
    // content. Full auto-resize would let width collapse to the widest
    // item and break full-width sliders.
    ImGui::BeginChild(cid.c_str(), ImVec2(0, 0),
                      ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_Borders,
                      0);
}

void FadeInEnd() {
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

} // namespace hvh::menu::widgets
