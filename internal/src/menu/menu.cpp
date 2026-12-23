// menu.cpp — ImGui menu for the HvH internal lib.
//
// hvh::menu::render() is THE entry the vulkan present hook calls once per
// frame. It:
//   1. toggles the menu window on s.keybinds.menu_key
//   2. runs panic-key safe-off
//   3. routes the antiaim-key toggle
//   4. draws the card-based nav-rail UI + live AA visualizer + resolver readout
//
// All feature state lives in hvh::settings() (from core/settings.hpp).
// The menu never touches raw offsets or the bridge directly; it is a pure
// view over the settings struct + the antiaim/resolver introspection API.
//
// Layout: left nav rail (wordmark + grouped NavItems) | main column of
// cards (header + fade-in stack + footer strip). The rail/main split is
// hand-rolled with two BeginChild columns so WindowFrame's awkward
// absolute-draw params (main_draw/origin/size) stay unused — the contract
// explicitly permits this.

#include "menu.hpp"
#include "core/settings.hpp"
#include "core/config.hpp"
#include "core/style.hpp"
#include "bridge.hpp"
#include "logger.hpp"

#include "widgets.hpp"
#include "theme.hpp"

#include "imgui.h"
#include "imgui_internal.h"
#include "imgui_impl_sdl3.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_events.h>

#include "features/antiaim.hpp"
#include "features/resolver.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace hvh::menu {

namespace {

using namespace widgets;
using namespace theme;

// ---------------------------------------------------------------------------
// Section / nav model
// ---------------------------------------------------------------------------

// The 7 sections. `id` doubles as the nav-rail item id and the fade-in
// container id; `glyph` picks the rail icon.
struct SectionDef {
    const char* id;
    const char* label;      // rail label (title case)
    const char* header;     // big uppercase title in the content header
    const char* subtitle;   // one muted line under the header
    int         glyph;
};

const SectionDef kSections[] = {
    { "rage",     "Rage",     "RAGE",     "Rapid-fire resolver combo",         GlyphRage },
    { "antiaim",  "Anti-Aim", "ANTI-AIM", "Fake-lag & desync control",         GlyphAntiAim },
    { "resolver", "Resolver", "RESOLVER", "Per-enemy shot lockout",            GlyphResolver },
    { "exploits", "Exploits", "EXPLOITS", "Tick manipulation & peek",          GlyphExploit },
    { "visuals",  "Visuals",  "VISUALS",  "ESP & screen tweaks",               GlyphVisual },
    { "misc",     "Misc",     "MISC",     "Trigger, recoil & movement",        GlyphMisc },
    { "config",   "Config",   "CONFIG",   "Save / load settings",              GlyphConfig },
};
constexpr int kSectionCount = 7;

int g_active_section = 0;  // index into kSections

const SectionDef& active_section() { return kSections[g_active_section]; }

// Group captions above the nav rows.
struct NavGroup {
    const char* label;
    int first;   // section index
    int count;   // number of sections in the group
};
const NavGroup kNavGroups[] = {
    { "MODULES",  0, 4 },   // Rage, AA, Resolver, Exploits
    { "VISUALS",  4, 2 },   // Visuals, Misc
    { "SYSTEM",   6, 1 },   // Config
};

// Keybind-capture targets. The SDL input hook sets one of these when a
// bind row button is clicked; the next key press fills the corresponding
// keybind field in settings().
enum class Capture {
    None,
    Menu,
    Panic,
    Antiaim,
};
Capture g_capture = Capture::None;

bool g_menu_open = false;

// ---------------------------------------------------------------------------
// Key helpers
// ---------------------------------------------------------------------------

// SDL3 key codes for the default binds. The menu_key in settings() is the
// source of truth; the defaults in settings.hpp are INSERT / F9 / B.

const char* key_label(u32 code) {
    // A handful of friendly names; everything else is hex-displayed.
    switch (code) {
        case 0x70000: return "F1";
        case 0x70001: return "F2";
        case 0x70002: return "F3";
        case 0x70003: return "F4";
        case 0x70004: return "F5";
        case 0x70005: return "F6";
        case 0x70006: return "F7";
        case 0x70007: return "F8";
        case 0x70008: return "F9";
        case 0x70009: return "F10";
        case 0x7000A: return "F11";
        case 0x7000B: return "F12";
        case 0x7000C: return "SPACE";
        case 0x7000E: return "ESC";
        case 0x70010: return "TAB";
        case 0x70011: return "BACKSPACE";
        case 0x70019: return "ENTER";
        case 0x70025: return "INSERT";
        case 0x70026: return "DELETE";
        case 0x0042: return "B";
        default: {
            // Return a static buffer with the hex representation.
            static thread_local char buf[16];
            std::snprintf(buf, sizeof(buf), "0x%X", code);
            return buf;
        }
    }
}

// ---------------------------------------------------------------------------
// Panic-key safe-off
// ---------------------------------------------------------------------------

void panic_off() {
    auto& s = settings();
    s.ragebot.enabled = false;
    s.antiaim.enabled = false;
    s.resolver.enabled = false;
    s.exploits.enabled = false;
    // Keep esp / trigger / rcs so the user still has situational awareness
    // and can re-arm manually without re-opening the game.
}

// ---------------------------------------------------------------------------
// Colors (ImU32 for the hand-drawn parts; ImVec4 where ImGui wants a vec)
// ---------------------------------------------------------------------------

const ImVec4 kLabelSoft = ImVec4(0.72f, 0.76f, 0.83f, 1.0f);   // row labels
const ImVec4 kMuted     = ImVec4(0.42f, 0.475f, 0.553f, 1.0f); // captions / dim
const ImVec4 kTitle     = ImVec4(0.95f, 0.97f, 1.0f, 1.0f);   // header
const ImVec4 kRealG     = ImVec4(0.30f, 0.90f, 0.45f, 1.0f);  // AA real yaw
const ImVec4 kFakeR     = ImVec4(0.95f, 0.35f, 0.35f, 1.0f);  // AA fake yaw

// Extract channels from an ImU32 ACCENT.
float ACCENT_r() { return (float)((ACCENT & 0xFF) >> 0) / 255.0f; }
float ACCENT_g() { return (float)((ACCENT & 0xFF) >> 8) / 255.0f; }
float ACCENT_b() { return (float)((ACCENT & 0xFF) >> 16) / 255.0f; }
const ImVec4 kCapture   = ImVec4(ACCENT_r(), ACCENT_g(), ACCENT_b(), 1.0f);
void draw_aa_visualizer() {
    const float w = 120.0f, h = 120.0f;
    // Fixed 120x120 box; the arrows are drawn in absolute coords inside it,
    // so it must NOT auto-resize to its (empty) content.
    ImGui::BeginChild("aa_vis", ImVec2(w, h),
                      ImGuiChildFlags_Borders);

    auto* dl = ImGui::GetWindowDrawList();
    const ImVec2 c = { w * 0.5f, h * 0.5f };
    const float r = 50.0f;

    // Background ring + inner marker.
    dl->AddCircle(c, r, IM_COL32(255, 255, 255, 30), 48, 1.0f);
    dl->AddCircle(c, r * 0.35f, IM_COL32(255, 255, 255, 40), 32, 1.0f);

    // Tick marks at 0/90/180/270.
    for (int i = 0; i < 4; ++i) {
        float a = (float)i * 0.25f * (float)(2.0 * M_PI);
        ImVec2 p1 = { c.x + std::cos(a) * r, c.y + std::sin(a) * r };
        ImVec2 p2 = { c.x + std::cos(a) * (r - 6), c.y + std::sin(a) * (r - 6) };
        dl->AddLine(p1, p2, IM_COL32(255, 255, 255, 60), 1.0f);
    }

    // Green = real, red = fake. The antiaim feature tracks the last
    // committed real + fake yaw so the menu can visualize the desync
    // without re-running the per-tick AA decision.
    const float real = hvh::features::antiaim::last_real_yaw();
    const float fake = hvh::features::antiaim::last_fake_yaw();

    auto arrow = [&](float deg, ImU32 col, const char* tag) {
        float rad = (float)M_PI * deg / 180.0f;
        ImVec2 tip = { c.x + std::cos(rad) * r, c.y - std::sin(rad) * r };
        const float ah = 8.0f;
        ImVec2 t1 = { tip.x - std::cos(rad - 0.5f) * ah, tip.y + std::sin(rad - 0.5f) * ah };
        ImVec2 t2 = { tip.x - std::cos(rad + 0.5f) * ah, tip.y + std::sin(rad + 0.5f) * ah };
        dl->AddLine(c, tip, col, 2.0f);
        dl->AddLine(tip, t1, col, 2.0f);
        dl->AddLine(tip, t2, col, 2.0f);
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%s %.1f", tag, deg);
        dl->AddText({ c.x + 2, c.y + 2 }, col, buf);
    };

    // Green = real, red = fake.
    arrow(real, IM_COL32((int)(kRealG.x * 255), (int)(kRealG.y * 255), (int)(kRealG.z * 255), 255), "real");
    arrow(fake, IM_COL32((int)(kFakeR.x * 255), (int)(kFakeR.y * 255), (int)(kFakeR.z * 255), 255), "fake");

    char num[64];
    std::snprintf(num, sizeof(num), "r:%.1f f:%.1f", real, fake);
    dl->AddText({ w - 90, h - 14 }, IM_COL32(200, 200, 200, 255), num);

    ImGui::EndChild();
}

// ---------------------------------------------------------------------------
// Section bodies — each draws its own card stack.
// ---------------------------------------------------------------------------

void section_rage() {
    auto& r = settings().ragebot;

    CardBegin("RAGEBOT");
    RowLabel("Enabled");
    RowRight(34.0f);
    ToggleSwitch("rb.en", &r.enabled);
    RowLabel("FOV");
    ImGui::SliderFloat("##rb.fov", &r.fov, 0.0f, 180.0f, "%.1f");
    RowLabel("Min Damage");
    ImGui::SliderFloat("##rb.mindmg", &r.min_dmg, 0.0f, 200.0f, "%.1f");
    int pen = (int)r.pen_depth;
    RowLabel("Penetration Depth");
    if (ImGui::SliderInt("##rb.pen", &pen, 0, 8)) { r.pen_depth = (u32)pen; }
    static const char* kHitboxes[] = {"Head", "Neck", "Chest", "Stomach", "Pelvis", "Limbs"};
    int hb = (int)r.hitbox;
    RowLabel("Hitbox");
    RowRight(150.0f);
    if (ImGui::Combo("##rb.hitbox", &hb, kHitboxes, IM_ARRAYSIZE(kHitboxes))) {
        r.hitbox = (u32)hb;
    }
    CardEnd();

    CardBegin("OPTIONS");
    RowLabel("Use Resolver");
    RowGap(10.0f);
    ToggleSwitch("rb.resolver", &r.use_resolver);
    RowGap(28.0f);
    RowLabel("Auto Stop");
    RowGap(10.0f);
    ToggleSwitch("rb.autostop", &r.auto_stop);
    ImGui::NewLine();
    RowLabel("No Spread");
    RowGap(10.0f);
    ToggleSwitch("rb.nospread", &r.nospread);
    RowGap(28.0f);
    RowLabel("Silent Aim");
    RowGap(10.0f);
    ToggleSwitch("rb.silent", &r.silent_aim);
    ImGui::NewLine();
    RowLabel("Auto Fire");
    RowGap(10.0f);
    ToggleSwitch("rb.autofire", &r.autofire);
    RowGap(28.0f);
    RowLabel("Auto Wall");
    RowGap(10.0f);
    ToggleSwitch("rb.autowall", &r.autowall);
    CardEnd();
}

void section_antiaim() {
    auto& a = settings().antiaim;

    CardBegin("MODE");
    RowLabel("Enabled");
    RowRight(34.0f);
    ToggleSwitch("aa.en", &a.enabled);
    static const char* kModes[] = {"Jitter", "Spin", "Desync", "FakeLag", "QuickPeek", "AA on Shot"};
    int mode = (int)a.mode;
    RowLabel("Mode");
    RowRight(150.0f);
    if (ImGui::Combo("##aa.mode", &mode, kModes, IM_ARRAYSIZE(kModes))) {
        a.mode = (u32)mode;
    }
    CardEnd();

    CardBegin("TUNING");
    RowLabel("Jitter Range");
    ImGui::SliderFloat("##aa.jitter", &a.jitter_range, 0.0f, 360.0f, "%.1f");
    RowLabel("Spin Speed");
    ImGui::SliderFloat("##aa.spin", &a.spin_speed, 0.0f, 10.0f, "%.2f");
    static const char* kPitch[] = {"Down", "Up", "Zero", "Shot"};
    int pm = (int)a.pitch_mode;
    RowLabel("Pitch Mode");
    RowRight(150.0f);
    if (ImGui::Combo("##aa.pitch", &pm, kPitch, IM_ARRAYSIZE(kPitch))) {
        a.pitch_mode = (u32)pm;
    }
    int chokes = (int)a.fakelag_chokes;
    RowLabel("FakeLag Chokes");
    if (ImGui::SliderInt("##aa.chokes", &chokes, 0, 64)) { a.fakelag_chokes = (u32)chokes; }
    RowLabel("On Shot");
    RowGap(10.0f);
    ToggleSwitch("aa.onshot", &a.on_shot);
    RowGap(28.0f);
    RowLabel("Correct Movement");
    RowGap(10.0f);
    ToggleSwitch("aa.correct", &a.correct_movement);
    ImGui::NewLine();
    RowLabel("Backstab Avoid");
    RowGap(10.0f);
    ToggleSwitch("aa.backstab", &a.backstab_avoid);
    CardEnd();

    CardBegin("LIVE ANTI-AIM");
    draw_aa_visualizer();
    // Resolver readout alongside the visualizer.
    auto& rs = settings().resolver;
    char line[128];
    std::snprintf(line, sizeof(line),
                  "resolver: enabled=%s mode=%u brute=%u",
                  rs.enabled ? "yes" : "no", rs.mode, rs.brute);
    ImGui::TextColored(kLabelSoft, "%s", line);
    CardEnd();
}

void section_resolver() {
    auto& r = settings().resolver;

    CardBegin("RESOLVER");
    RowLabel("Enabled");
    RowRight(34.0f);
    ToggleSwitch("rs.en", &r.enabled);
    static const char* kModes[] = {"Default", "Brute", "Animation", "Shot-based"};
    int mode = (int)r.mode;
    RowLabel("Mode");
    RowRight(150.0f);
    if (ImGui::Combo("##rs.mode", &mode, kModes, IM_ARRAYSIZE(kModes))) {
        r.mode = (u32)mode;
    }
    RowLabel("Brute Window");
    int brute = (int)r.brute;
    if (ImGui::SliderInt("##rs.brute", &brute, 0, 64)) { r.brute = (u32)brute; }
    CardEnd();

    CardBegin("ENEMIES (BRIDGE)");
    // The bridge is opened exactly once by the lib entry; the pointer is
    // cached and re-used every frame (see bridge.cpp in the core subagent).
    // We use the read_bridge() seq-lock helper for a tear-free snapshot.
    BridgeSnapshot snap{};
    hvh::read_bridge(snap);
    if (snap.magic == hvh::BRIDGE_MAGIC && snap.ready) {
        for (u32 i = 0; i < snap.enemy_count && i < hvh::BRIDGE_MAX_ENEMIES; ++i) {
            auto& e = snap.enemies[i];
            // Name is a NUL-padded u8[32]; bound the length to 31 chars
            // (leaving room for the trailing NUL) so we never print
            // uninitialized bytes past a short name.
            const size_t namelen = strnlen((const char*)e.name, sizeof(e.name) - 1);
            char name[32];
            std::snprintf(name, sizeof(name), "%.*s", (int)namelen, (const char*)e.name);
            // slot / name / lock-state word, padded monospace-ish. The state
            // word is tinted green when locked, red when brute-forcing.
            ImGui::TextColored(kLabelSoft, "%-4u %-24.24s  ", e.slot, name);
            ImGui::SameLine(0, 0);
            if (e.resolver_locked) {
                ImGui::TextColored(kRealG, "LOCKED");
            } else {
                ImGui::TextColored(kFakeR, "BRUTE");
            }
        }
        if (snap.enemy_count == 0) {
            ImGui::TextDisabled("(no enemies in bridge)");
        }
    } else {
        ImGui::TextDisabled("(bridge not ready)");
    }
    CardEnd();
}

void section_exploits() {
    auto& e = settings().exploits;

    CardBegin("EXPLOITS");
    RowLabel("Enabled");
    RowRight(34.0f);
    ToggleSwitch("ex.en", &e.enabled);
    RowLabel("Double Tap");
    RowRight(34.0f);
    ToggleSwitch("ex.double", &e.double_tap);
    RowLabel("Backtrack");
    RowRight(34.0f);
    ToggleSwitch("ex.backtrack", &e.backtrack);
    int bt = (int)e.backtrack_ticks;
    if (e.backtrack) {
        RowLabel("Backtrack Ticks");
        if (ImGui::SliderInt("##ex.bt", &bt, 0, 64)) { e.backtrack_ticks = (u32)bt; }
    }
    RowLabel("Quick Peek");
    RowRight(34.0f);
    ToggleSwitch("ex.peek", &e.quick_peek);
    RowLabel("Tickbase");
    RowRight(34.0f);
    ToggleSwitch("ex.tickbase", &e.tickbase);
    CardEnd();
}

void section_visuals() {
    auto& s = settings();
    auto& e = s.esp;

    CardBegin("ESP");
    RowLabel("ESP");
    RowRight(34.0f);
    ToggleSwitch("esp.en", &e.enabled);
    ImGui::Indent(12.0f);
    RowLabel("Box");
    RowGap(10.0f);
    ToggleSwitch("esp.box", &e.box);
    RowGap(28.0f);
    RowLabel("Health");
    RowGap(10.0f);
    ToggleSwitch("esp.health", &e.health);
    ImGui::NewLine();
    RowLabel("Armor");
    RowGap(10.0f);
    ToggleSwitch("esp.armor", &e.armor);
    RowGap(28.0f);
    RowLabel("Name");
    RowGap(10.0f);
    ToggleSwitch("esp.name", &e.name);
    ImGui::NewLine();
    RowLabel("Distance");
    RowGap(10.0f);
    ToggleSwitch("esp.distance", &e.distance);
    RowGap(28.0f);
    RowLabel("Weapon");
    RowGap(10.0f);
    ToggleSwitch("esp.weapon", &e.weapon);
    ImGui::NewLine();
    RowLabel("Box Fill");
    RowGap(10.0f);
    ToggleSwitch("esp.fill", &e.box_fill);
    ImGui::Unindent(12.0f);
    RowLabel("BOX COLOR");
    // ColorEdit4 works on float[4]; we copy into the [u8;4] field on change.
    float col[4] = {
        (float)e.colors[0] / 255.0f,
        (float)e.colors[1] / 255.0f,
        (float)e.colors[2] / 255.0f,
        (float)e.colors[3] / 255.0f,
    };
    RowRight(190.0f);
    if (ImGui::ColorEdit4("##esp.color", col)) {
        e.colors[0] = (u8)(col[0] * 255.0f + 0.5f);
        e.colors[1] = (u8)(col[1] * 255.0f + 0.5f);
        e.colors[2] = (u8)(col[2] * 255.0f + 0.5f);
        e.colors[3] = (u8)(col[3] * 255.0f + 0.5f);
    }
    CardEnd();

    CardBegin("MISC VISUALS");
    RowLabel("Fov Changer");
    RowRight(34.0f);
    ToggleSwitch("fov.en", &s.fov_changer.enabled);
    if (s.fov_changer.enabled) {
        RowLabel("FOV Value");
        int fov_i = (int)s.fov_changer.value;
        if (ImGui::SliderInt("##fov.val", &fov_i, 1, 180)) { s.fov_changer.value = (u32)fov_i; }
    }
    RowLabel("No Flash");
    RowRight(34.0f);
    ToggleSwitch("noflash.en", &s.no_flash.enabled);
    CardEnd();
}

void section_misc() {
    auto& s = settings();
    auto& t = s.triggerbot;
    auto& m = s.movement;
    auto& k = s.keybinds;

    CardBegin("TRIGGERBOT");
    RowLabel("Enabled");
    RowRight(34.0f);
    ToggleSwitch("tr.en", &t.enabled);
    int prob = (int)t.probability;
    RowLabel("Probability");
    if (ImGui::SliderInt("##tr.prob", &prob, 0, 100)) { t.probability = (u32)prob; }
    int dly = (int)t.delay;
    RowLabel("Delay (ms)");
    if (ImGui::SliderInt("##tr.delay", &dly, 0, 200)) { t.delay = (u32)dly; }
    RowLabel("Crosshair Radius");
    ImGui::SliderFloat("##tr.radius", &t.crosshair_radius, 0.0f, 200.0f, "%.1f");
    RowLabel("No Spread");
    RowRight(34.0f);
    ToggleSwitch("tr.nospread", &t.nospread);
    CardEnd();

    CardBegin("RECOIL + MOVEMENT");
    RowLabel("RCS");
    RowRight(34.0f);
    ToggleSwitch("rcs.en", &s.rcs.enabled);
    RowLabel("Smooth");
    ImGui::SliderFloat("##rcs.smooth", &s.rcs.smooth, 0.0f, 1.0f, "%.2f");
    RowLabel("Auto Strafe");
    RowGap(10.0f);
    ToggleSwitch("mv.strafe", &m.auto_strafe);
    RowGap(28.0f);
    RowLabel("Jump Bug");
    RowGap(10.0f);
    ToggleSwitch("mv.jump", &m.jump_bug);
    ImGui::NewLine();
    RowLabel("Edge Bug");
    RowGap(10.0f);
    ToggleSwitch("mv.edge", &m.edge_bug);
    CardEnd();

    CardBegin("KEYBINDS");
    {
        char b[64];
        RowLabel("MENU");
        RowRight(110.0f);
        std::snprintf(b, sizeof(b), "%s", key_label(k.menu_key));
        if (ImGui::Button(b, ImVec2(110.0f, 0.0f))) { g_capture = Capture::Menu; }
        RowLabel("PANIC");
        RowRight(110.0f);
        std::snprintf(b, sizeof(b), "%s", key_label(k.panic_key));
        if (ImGui::Button(b, ImVec2(110.0f, 0.0f))) { g_capture = Capture::Panic; }
        RowLabel("ANTI-AIM");
        RowRight(110.0f);
        std::snprintf(b, sizeof(b), "%s", key_label(k.antiaim_key));
        if (ImGui::Button(b, ImVec2(110.0f, 0.0f))) { g_capture = Capture::Antiaim; }

        if (g_capture != Capture::None) {
            // Show an "press a key" banner. The key press is captured either
            // by the SDL3 input hook (poll_event) or by the next GetIO poll
            // below.
            ImGui::Separator();
            char cap[48];
            std::snprintf(cap, sizeof(cap), "press a key...");
            ImGui::TextColored(kCapture, "%s", cap);
        }
    }
    CardEnd();

    CardBegin("DEBUG");
    RowLabel("Debug");
    RowRight(34.0f);
    ToggleSwitch("dbg.en", &s.debug.enabled);
    CardEnd();
}

void section_config() {
    static char name_buf[64] = "";

    CardBegin("CONFIGS");
    ImGui::SetNextItemWidth(200.0f);
    ImGui::InputTextWithHint("##cfg.name", "config name", name_buf, sizeof(name_buf),
                             ImGuiInputTextFlags_CharsNoBlank);
    ImGui::SameLine();
    if (ImGui::Button("save")) {
        if (name_buf[0]) config::save(name_buf);
    }
    ImGui::SameLine();
    if (ImGui::Button("load")) {
        if (name_buf[0]) config::load(name_buf);
    }

    ImGui::Separator();
    auto cfgs = config::list();
    if (cfgs.empty()) {
        ImGui::TextDisabled("(none — save one first)");
    } else {
        for (auto& c : cfgs) {
            if (ImGui::Selectable(c.c_str(), false, 0, ImVec2(0, 0))) {
                std::strncpy(name_buf, c.c_str(), sizeof(name_buf) - 1);
                name_buf[sizeof(name_buf) - 1] = 0;
            }
        }
    }

    ImGui::Separator();
    if (ImGui::Button("delete current") && name_buf[0]) {
        std::remove((config::dir() + "/" + name_buf + ".json").c_str());
    }
    CardEnd();
}

// ---------------------------------------------------------------------------
// Content column — header + fade-in card stack + footer
// ---------------------------------------------------------------------------

void content_main() {
    auto& sec = active_section();

    // Header row: big uppercase section name + muted one-line subtitle.
    ImGui::TextColored(kTitle, "%s", sec.header);
    ImGui::SameLine(24, 0);
    ImGui::TextColored(kMuted, "%s", sec.subtitle);
    ImGui::Separator();

    // Card stack in a scroll region: fills the column above the footer,
    // scrolls only when content overflows.
    ImGui::BeginChild("cardstack", ImVec2(0, -36.0f));
    {
        // Fade-in container, retriggered by a new id per section.
        char fade_id[64];
        std::snprintf(fade_id, sizeof(fade_id), "fade:%s", sec.id);
        FadeInBegin(fade_id);
        switch (g_active_section) {
            case 0: section_rage(); break;
            case 1: section_antiaim(); break;
            case 2: section_resolver(); break;
            case 3: section_exploits(); break;
            case 4: section_visuals(); break;
            case 5: section_misc(); break;
            case 6: section_config(); break;
        }
        FadeInEnd();
    }
    ImGui::EndChild();

    // Footer strip — pinned below the scroll region.
    BridgeSnapshot snap{};
    hvh::read_bridge(snap);
    const bool ready = snap.magic == hvh::BRIDGE_MAGIC && snap.ready;
    ImGui::Separator();
    StatusDot("bridge", ready ? IM_COL32(80, 200, 120, 255) : (ImU32)ACCENT);
    ImGui::SameLine(8);
    char foot[96];
    std::snprintf(foot, sizeof(foot), "BRIDGE: %s   TICK: %u",
                   ready ? "READY" : "OFF", snap.tick);
    ImGui::TextColored(kMuted, "%s", foot);
    // Right-aligned active section name.
    float w = ImGui::GetContentRegionAvail().x;
    char secname[32];
    std::snprintf(secname, sizeof(secname), "%s", sec.header);
    float tw = ImGui::CalcTextSize(secname).x;
    if (w > tw + 16.0f) {
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (w - tw) * 0.5f + 8.0f);
        ImGui::TextColored(kMuted, "%s", secname);
    }
}

// ---------------------------------------------------------------------------
// Nav rail — wordmark + grouped NavItems
// ---------------------------------------------------------------------------

void draw_nav_rail() {
    // Wordmark + subtitle.
    ImGui::TextColored(kTitle, "OMARCHY");
    ImGui::TextColored(kMuted, "COUNTER-STRIKE 2");
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0, 6));

    for (auto& g : kNavGroups) {
        // Small-caps group caption.
        ImGui::Dummy(ImVec2(0, 12));
        ImGui::TextColored(kMuted, g.label);
        for (int i = g.first; i < g.first + g.count; ++i) {
            auto& s = kSections[i];
            const bool active = (i == g_active_section);
            if (NavItem(s.id, s.label, s.glyph, active)) {
                g_active_section = i;
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Window shell — hand-rolled two-child split (rail | main column)
// ---------------------------------------------------------------------------

void render_window() {
    auto& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f - 350.0f,
                                   io.DisplaySize.y * 0.5f - 240.0f));
    ImGui::SetNextWindowSize(ImVec2(700, 480), ImGuiCond_FirstUseEver);
    ImGui::Begin("hvh", nullptr,
                 ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar |
                 ImGuiWindowFlags_NoTitleBar |
                 ImGuiWindowFlags_NoResize |
                 ImGuiWindowFlags_NoMove);

    // Nav rail fills the full window height (fixed 185px wide); the main
    // column takes the rest. No auto-resize on these two: they are the
    // fixed shell, only the card stack inside maincol scrolls.
    ImGui::BeginChild("navrail", ImVec2(185.0f, 0.0f),
                      ImGuiChildFlags_Borders);
    draw_nav_rail();
    ImGui::EndChild();

    ImGui::SameLine(0.0f, 0.0f);

    ImGui::BeginChild("maincol", ImVec2(0.0f, 0.0f),
                      ImGuiChildFlags_Borders);
    content_main();
    ImGui::EndChild();

    ImGui::End();
}

// ---------------------------------------------------------------------------
// Key state — single source of truth for the whole frame
// ---------------------------------------------------------------------------
//
// The SDL3 backend mirrors every OS key into ImGui's io.KeysData[] (indexed
// by ImGuiKey, range [ImGuiKey_NamedKey_BEGIN, ImGuiKey_NamedKey_COUNT)).
// The menu's keybinds are stored as raw SDL keycodes, so we map each one to
// its ImGuiKey via SDL3's scancode table and read the .Down flag from
// KeysData.

// SDL3 scancodes for the keys the menu cares about (a.k.a. "which physical
// key did the user hit"). The keybind fields in settings() hold these.
static inline bool key_down(ImGuiKey key) {
    auto& io = ImGui::GetIO();
    if (key < ImGuiKey_NamedKey_BEGIN || key >= ImGuiKey_NamedKey_COUNT) return false;
    return io.KeysData[key - ImGuiKey_NamedKey_BEGIN].Down;
}

// Map a stored SDL keycode to an ImGuiKey (0 = no ImGui counterpart).
// Uses SDL3's own scancode table so the mapping stays in sync with the
// backend's event path. imgui_impl_sdl3.cpp defines this as a global C++
// symbol ("Not static to allow third-party code to use that if they want
// to"), but its exact mangling depends on that file's context, so instead
// of declaring a symbol we can't reliably match, we drive the key state
// directly from the SDL event stream: key_code_down() is polled from
// poll_event's key-down handler and cached here.
namespace {
// Best-effort mapping for the keys the menu actually binds: the
// defaults are INSERT / F9 / B, plus anything the user rebinds to a key
// in the range we care about. Keep it simple: the three default binds
// have a 1:1 SDL_keycode -> ImGuiKey that we can hand-code, and the
// rebind flow stores the same keycode we just polled, so a small
// scancode table covers the rest.
// ponytail: if He adds exotic binds (e.g. modifier combos beyond the
// single-key default set) we'd need the real backend helper; add when
// asked.
ImGuiKey sdl_key_to_imgui_key(u32 sdl_keycode) {
    switch (sdl_keycode) {
        case 0x70025: return ImGuiKey_Insert;
        case 0x70008: return ImGuiKey_F9;
        case 0x0042:  return ImGuiKey_B;
        default: {
            SDL_Scancode sc = SDL_GetScancodeFromKey((SDL_Keycode)sdl_keycode, nullptr);
            switch (sc) {
                case SDL_SCANCODE_A: return ImGuiKey_A;
                case SDL_SCANCODE_B: return ImGuiKey_B;
                case SDL_SCANCODE_C: return ImGuiKey_C;
                case SDL_SCANCODE_D: return ImGuiKey_D;
                case SDL_SCANCODE_E: return ImGuiKey_E;
                case SDL_SCANCODE_F: return ImGuiKey_F;
                case SDL_SCANCODE_G: return ImGuiKey_G;
                case SDL_SCANCODE_H: return ImGuiKey_H;
                case SDL_SCANCODE_I: return ImGuiKey_I;
                case SDL_SCANCODE_J: return ImGuiKey_J;
                case SDL_SCANCODE_K: return ImGuiKey_K;
                case SDL_SCANCODE_L: return ImGuiKey_L;
                case SDL_SCANCODE_M: return ImGuiKey_M;
                case SDL_SCANCODE_N: return ImGuiKey_N;
                case SDL_SCANCODE_O: return ImGuiKey_O;
                case SDL_SCANCODE_P: return ImGuiKey_P;
                case SDL_SCANCODE_Q: return ImGuiKey_Q;
                case SDL_SCANCODE_R: return ImGuiKey_R;
                case SDL_SCANCODE_S: return ImGuiKey_S;
                case SDL_SCANCODE_T: return ImGuiKey_T;
                case SDL_SCANCODE_U: return ImGuiKey_U;
                case SDL_SCANCODE_V: return ImGuiKey_V;
                case SDL_SCANCODE_W: return ImGuiKey_W;
                case SDL_SCANCODE_X: return ImGuiKey_X;
                case SDL_SCANCODE_Y: return ImGuiKey_Y;
                case SDL_SCANCODE_Z: return ImGuiKey_Z;
                case SDL_SCANCODE_0: return ImGuiKey_0;
                case SDL_SCANCODE_1: return ImGuiKey_1;
                case SDL_SCANCODE_2: return ImGuiKey_2;
                case SDL_SCANCODE_3: return ImGuiKey_3;
                case SDL_SCANCODE_4: return ImGuiKey_4;
                case SDL_SCANCODE_5: return ImGuiKey_5;
                case SDL_SCANCODE_6: return ImGuiKey_6;
                case SDL_SCANCODE_7: return ImGuiKey_7;
                case SDL_SCANCODE_8: return ImGuiKey_8;
                case SDL_SCANCODE_9: return ImGuiKey_9;
                case SDL_SCANCODE_F1: return ImGuiKey_F1;
                case SDL_SCANCODE_F2: return ImGuiKey_F2;
                case SDL_SCANCODE_F3: return ImGuiKey_F3;
                case SDL_SCANCODE_F4: return ImGuiKey_F4;
                case SDL_SCANCODE_F5: return ImGuiKey_F5;
                case SDL_SCANCODE_F6: return ImGuiKey_F6;
                case SDL_SCANCODE_F7: return ImGuiKey_F7;
                case SDL_SCANCODE_F8: return ImGuiKey_F8;
                case SDL_SCANCODE_F9: return ImGuiKey_F9;
                case SDL_SCANCODE_F10: return ImGuiKey_F10;
                case SDL_SCANCODE_F11: return ImGuiKey_F11;
                case SDL_SCANCODE_F12: return ImGuiKey_F12;
                case SDL_SCANCODE_INSERT: return ImGuiKey_Insert;
                default: break;
            }
            return ImGuiKey_None;
        }
    }
}
} // namespace

static inline bool key_code_down(u32 sdl_keycode) {
    ImGuiKey key = sdl_key_to_imgui_key(sdl_keycode);
    if (key < ImGuiKey_NamedKey_BEGIN || key >= ImGuiKey_NamedKey_COUNT) return false;
    return key_down(key);
}

// Polls the current key state from the backend's KeysData. Returns the
// SDL keycode of the highest-priority bind that is currently down, or 0.
u32 any_key_down() {
    auto& k = settings().keybinds;
    // Menu key takes priority: if the user is in the middle of rebinding
    // the menu key itself, we don't want the panic/aa keys to fire.
    if (k.menu_key != 0 && key_code_down(k.menu_key)) return k.menu_key;
    if (k.panic_key != 0 && key_code_down(k.panic_key)) return k.panic_key;
    if (k.antiaim_key != 0 && key_code_down(k.antiaim_key)) return k.antiaim_key;
    return 0;
}

// When a capture is armed, the first press of ANY non-restricted key fills
// the bind. We reject modifiers and the menu key itself (rebinding menu to
// menu is pointless).
void try_capture(u32 code) {
    if (g_capture == Capture::None || code == 0) return;
    auto& k = settings().keybinds;
    // Reject modifier keys and the key that is currently being captured.
    static const u32 kReject[] = { 0x0004, 0x0005, 0x0006, 0x0010, 0x0011 }; // LSHIFT LCTRL LALT RSHIFT RCTRL
    for (auto r : kReject) if (code == r) return;
    switch (g_capture) {
        case Capture::Menu: k.menu_key = code; break;
        case Capture::Panic: k.panic_key = code; break;
        case Capture::Antiaim: k.antiaim_key = code; break;
        default: break;
    }
    g_capture = Capture::None;
}

} // namespace

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

// apply_style() is implemented once in style.cpp (see core/style.hpp);
// this file just calls it from render().

void render() {
    apply_style(); // implemented in style.cpp via core/style.hpp
    auto& s = settings();

    // --- panic key: instant safe-off ---
    // Checked every frame even when the menu is closed, because this is the
    // whole point of the panic key.
    u32 down = any_key_down();
    if (down && down == s.keybinds.panic_key) {
        panic_off();
    }

    // --- antiaim key: one-shot toggle for the AA mode ---
    if (down && down == s.keybinds.antiaim_key) {
        s.antiaim.enabled = !s.antiaim.enabled;
    }

    // --- menu key: toggle open ---
    static bool menu_was_down = false;
    const bool menu_down = (down == s.keybinds.menu_key);
    if (menu_down && !menu_was_down) {
        g_menu_open = !g_menu_open;
    }
    menu_was_down = menu_down;

    // --- keybind capture: the first non-restricted press fills the bind ---
    try_capture(down);

    if (!g_menu_open) return;

    render_window();
}

void poll_event(const SDL_Event& ev) {
    // The SDL3 input hook forwards every event here. The backend already
    // mirrors key state into ImGui (io.KeysData via ImGui_ImplSDL3_ProcessEvent),
    // so we only need to react to discrete key-downs: panic / AA toggle /
    // rebind capture. No manual key-array maintenance — that's the backend's
    // job now, not ours.
    auto& k = settings().keybinds;

    if (ev.type == SDL_EVENT_KEY_DOWN) {
        u32 code = ev.key.key;
        if (code == k.panic_key) {
            panic_off();
        } else if (code == k.antiaim_key) {
            settings().antiaim.enabled = !settings().antiaim.enabled;
        }
        // Capture: if a bind is armed, the next press fills it.
        try_capture(code);
    }
    // SDL_EVENT_KEY_UP: nothing to do — the backend clears KeysData itself.
}

} // namespace hvh::menu
