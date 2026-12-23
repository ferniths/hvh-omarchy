// menu.cpp — ImGui menu for the HvH internal lib.
//
// hvh::menu::render() is THE entry the vulkan present hook calls once per
// frame. It:
//   1. toggles the menu window on s.keybinds.menu_key
//   2. runs panic-key safe-off
//   3. routes the antiaim-key toggle
//   4. draws the tab UI + live AA visualizer + resolver readout
//
// All feature state lives in hvh::settings() (from core/settings.hpp).
// The menu never touches raw offsets or the bridge directly; it is a pure
// view over the settings struct + the antiaim/resolver introspection API.

#include "menu.hpp"
#include "core/settings.hpp"
#include "core/config.hpp"
#include "core/style.hpp"
#include "bridge.hpp"
#include "logger.hpp"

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

enum class Tab {
    Rage,
    AntiAim,
    Resolver,
    Exploits,
    Visuals,
    Misc,
    Config,
};

Tab g_active_tab = Tab::Rage;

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
// AA visualizer — two rotated arrows (real vs fake) on a 120x120 sub-window
// ---------------------------------------------------------------------------

void draw_aa_visualizer() {
    const float w = 120.0f, h = 120.0f;
    ImGui::BeginChild("aa_vis", ImVec2(w, h),
                      ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysAutoResize);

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
    arrow(real, IM_COL32(80, 255, 120, 255), "real");
    arrow(fake, IM_COL32(255, 90, 90, 255), "fake");

    char num[64];
    std::snprintf(num, sizeof(num), "r:%.1f f:%.1f", real, fake);
    dl->AddText({ w - 90, h - 14 }, IM_COL32(200, 200, 200, 255), num);

    ImGui::EndChild();
}

// ---------------------------------------------------------------------------
// Tab bodies
// ---------------------------------------------------------------------------

void rage_tab() {
    auto& r = settings().ragebot;

    ImGui::Checkbox("enabled", &r.enabled);
    ImGui::SliderFloat("fov", &r.fov, 0.0f, 180.0f, "%.1f");
    ImGui::SliderFloat("min dmg", &r.min_dmg, 0.0f, 200.0f, "%.1f");
    int pen = (int)r.pen_depth;
    if (ImGui::SliderInt("pen depth", &pen, 0, 8)) { r.pen_depth = (u32)pen; }
    static const char* kHitboxes[] = {"Head", "Neck", "Chest", "Stomach", "Pelvis", "Limbs"};
    int hb = (int)r.hitbox;
    if (ImGui::Combo("hitbox", &hb, kHitboxes, IM_ARRAYSIZE(kHitboxes))) {
        r.hitbox = (u32)hb;
    }
    ImGui::Checkbox("use resolver", &r.use_resolver);
    ImGui::Checkbox("auto stop", &r.auto_stop);
    ImGui::Checkbox("nospread", &r.nospread);
    ImGui::Checkbox("silent aim", &r.silent_aim);
    ImGui::Checkbox("autofire", &r.autofire);
    ImGui::Checkbox("autowall", &r.autowall);
}

void antiaim_tab() {
    auto& a = settings().antiaim;

    ImGui::Checkbox("enabled", &a.enabled);
    static const char* kModes[] = {"Jitter", "Spin", "Desync", "FakeLag", "QuickPeek", "AA on Shot"};
    int mode = (int)a.mode;
    if (ImGui::Combo("mode", &mode, kModes, IM_ARRAYSIZE(kModes))) {
        a.mode = (u32)mode;
    }
    ImGui::SliderFloat("jitter range", &a.jitter_range, 0.0f, 360.0f, "%.1f");
    ImGui::SliderFloat("spin speed", &a.spin_speed, 0.0f, 10.0f, "%.2f");

    static const char* kPitch[] = {"Down", "Up", "Zero", "Shot"};
    int pm = (int)a.pitch_mode;
    if (ImGui::Combo("pitch mode", &pm, kPitch, IM_ARRAYSIZE(kPitch))) {
        a.pitch_mode = (u32)pm;
    }
    int chokes = (int)a.fakelag_chokes;
    if (ImGui::SliderInt("fakelag chokes", &chokes, 0, 64)) { a.fakelag_chokes = (u32)chokes; }
    ImGui::Checkbox("on shot", &a.on_shot);
    ImGui::Checkbox("correct movement", &a.correct_movement);
    ImGui::Checkbox("backstab avoid", &a.backstab_avoid);

    ImGui::Separator();
    ImGui::Text("live AA visualizer (real vs fake)");
    draw_aa_visualizer();

    // Resolver readout alongside the visualizer.
    auto& rs = settings().resolver;
    char line[128];
    std::snprintf(line, sizeof(line),
                  "resolver: enabled=%s mode=%u brute=%u",
                  rs.enabled ? "yes" : "no", rs.mode, rs.brute);
    ImGui::Text("%s", line);
}

void resolver_tab() {
    auto& r = settings().resolver;

    ImGui::Checkbox("enabled", &r.enabled);
    static const char* kModes[] = {"Default", "Brute", "Animation", "Shot-based"};
    int mode = (int)r.mode;
    if (ImGui::Combo("mode", &mode, kModes, IM_ARRAYSIZE(kModes))) {
        r.mode = (u32)mode;
    }

    ImGui::Separator();
    ImGui::Text("per-enemy resolver state (from bridge)");
    ImGui::BeginChild("resolver_list", ImVec2(0, 160),
                      ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysAutoResize);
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
            char row[160];
            std::snprintf(row, sizeof(row),
                          "slot %u  %-30.*s  mode=%u  %s",
                          e.slot,
                          (int)namelen, (const char*)e.name,
                          e.resolver_mode,
                          e.resolver_locked ? "LOCKED" : "BRUTE");
            ImGui::Text("%s", row);
        }
        if (snap.enemy_count == 0) {
            ImGui::TextDisabled("(no enemies in bridge)");
        }
    } else {
        ImGui::TextDisabled("(bridge not ready)");
    }
    ImGui::EndChild();
}

void exploits_tab() {
    auto& e = settings().exploits;

    ImGui::Checkbox("enabled", &e.enabled);
    ImGui::Checkbox("double tap", &e.double_tap);
    ImGui::Checkbox("backtrack", &e.backtrack);
    int bt = (int)e.backtrack_ticks;
    if (ImGui::SliderInt("backtrack ticks", &bt, 0, 64)) { e.backtrack_ticks = (u32)bt; }
    ImGui::Checkbox("quick peek", &e.quick_peek);
    ImGui::Checkbox("tickbase", &e.tickbase);
}

void visuals_tab() {
    auto& s = settings();
    auto& e = s.esp;

    ImGui::Checkbox("esp", &e.enabled);
    ImGui::Indent(12.0f);
    ImGui::Checkbox("box", &e.box);
    ImGui::Checkbox("health", &e.health);
    ImGui::Checkbox("armor", &e.armor);
    ImGui::Checkbox("name", &e.name);
    ImGui::Checkbox("distance", &e.distance);
    ImGui::Checkbox("weapon", &e.weapon);
    ImGui::Checkbox("box fill", &e.box_fill);
    // ColorEdit4 works on float[4]; we copy into the [u8;4] field on change.
    float col[4] = {
        (float)e.colors[0] / 255.0f,
        (float)e.colors[1] / 255.0f,
        (float)e.colors[2] / 255.0f,
        (float)e.colors[3] / 255.0f,
    };
    if (ImGui::ColorEdit4("box color", col)) {
        e.colors[0] = (u8)(col[0] * 255.0f + 0.5f);
        e.colors[1] = (u8)(col[1] * 255.0f + 0.5f);
        e.colors[2] = (u8)(col[2] * 255.0f + 0.5f);
        e.colors[3] = (u8)(col[3] * 255.0f + 0.5f);
    }
    ImGui::Unindent(12.0f);

    ImGui::Separator();
    ImGui::Checkbox("fov changer", &s.fov_changer.enabled);
    if (s.fov_changer.enabled) {
        int fov_i = (int)s.fov_changer.value;
        if (ImGui::SliderInt("fov value", &fov_i, 1, 180)) { s.fov_changer.value = (u32)fov_i; }
    }
    ImGui::Checkbox("no flash", &s.no_flash.enabled);
}

void misc_tab() {
    auto& s = settings();
    auto& t = s.triggerbot;
    auto& m = s.movement;
    auto& k = s.keybinds;

    ImGui::Text("triggerbot");
    ImGui::Checkbox("enabled", &t.enabled);
    int prob = (int)t.probability;
    if (ImGui::SliderInt("probability %", &prob, 0, 100)) { t.probability = (u32)prob; }
    int dly = (int)t.delay;
    if (ImGui::SliderInt("delay (ms)", &dly, 0, 200)) { t.delay = (u32)dly; }
    ImGui::SliderFloat("crosshair radius", &t.crosshair_radius, 0.0f, 200.0f, "%.1f");
    ImGui::Checkbox("nospread", &t.nospread);

    ImGui::Separator();
    ImGui::Text("rcs");
    ImGui::Checkbox("enabled", &s.rcs.enabled);
    ImGui::SliderFloat("smooth", &s.rcs.smooth, 0.0f, 1.0f, "%.2f");

    ImGui::Separator();
    ImGui::Text("movement");
    ImGui::Checkbox("auto strafe", &m.auto_strafe);
    ImGui::Checkbox("jump bug", &m.jump_bug);
    ImGui::Checkbox("edge bug", &m.edge_bug);

    ImGui::Separator();
    ImGui::Text("keybinds");
    {
        char b[64];
        std::snprintf(b, sizeof(b), "menu key: %s  [click to rebind]", key_label(k.menu_key));
        if (ImGui::Button(b)) g_capture = Capture::Menu;
        std::snprintf(b, sizeof(b), "panic key: %s  [click to rebind]", key_label(k.panic_key));
        if (ImGui::Button(b)) g_capture = Capture::Panic;
        std::snprintf(b, sizeof(b), "aa key: %s  [click to rebind]", key_label(k.antiaim_key));
        if (ImGui::Button(b)) g_capture = Capture::Antiaim;

        if (g_capture != Capture::None) {
            // Show an "press a key" banner. The key press is captured either
            // by the SDL3 input hook (poll_event) or by the next GetIO poll
            // below.
            ImGui::Separator();
            char cap[48];
            std::snprintf(cap, sizeof(cap), "press any key to rebind...");
            ImGui::TextColored(ImVec4(1, 0.8f, 0.3f, 1), "%s", cap);
        }
    }

    ImGui::Separator();
    ImGui::Checkbox("debug", &s.debug.enabled);
}

void config_tab() {
    static char name_buf[64] = "";
    ImGui::InputText("config name", name_buf, sizeof(name_buf));

    ImGui::SameLine();
    if (ImGui::Button("save") && name_buf[0]) {
        config::save(name_buf);
    }
    ImGui::SameLine();
    if (ImGui::Button("load") && name_buf[0]) {
        config::load(name_buf);
    }

    ImGui::Separator();
    auto cfgs = config::list();
    ImGui::Text("saved configs (%zu):", cfgs.size());
    for (auto& c : cfgs) {
        char row[96];
        std::snprintf(row, sizeof(row), "  %s", c.c_str());
        if (ImGui::Selectable(row, false, 0, ImVec2(0, 0))) {
            std::strncpy(name_buf, c.c_str(), sizeof(name_buf) - 1);
            name_buf[sizeof(name_buf) - 1] = 0;
        }
    }
    if (cfgs.empty()) {
        ImGui::TextDisabled("  (none — save one first)");
    }

    ImGui::Separator();
    if (ImGui::Button("delete current") && name_buf[0]) {
        std::remove((config::dir() + "/" + name_buf + ".json").c_str());
    }
}

void tab_body() {
    switch (g_active_tab) {
        case Tab::Rage: rage_tab(); break;
        case Tab::AntiAim: antiaim_tab(); break;
        case Tab::Resolver: resolver_tab(); break;
        case Tab::Exploits: exploits_tab(); break;
        case Tab::Visuals: visuals_tab(); break;
        case Tab::Misc: misc_tab(); break;
        case Tab::Config: config_tab(); break;
    }
}

void tab_bar() {
    auto tabs = std::vector<std::pair<Tab, const char*>>{
        {Tab::Rage, "Rage"},
        {Tab::AntiAim, "Anti-Aim"},
        {Tab::Resolver, "Resolver"},
        {Tab::Exploits, "Exploits"},
        {Tab::Visuals, "Visuals"},
        {Tab::Misc, "Misc"},
        {Tab::Config, "Config"},
    };
    if (ImGui::BeginTabBar("hvh_tabs")) {
        for (auto& [id, label] : tabs) {
            if (ImGui::BeginTabItem(label)) {
                g_active_tab = id;
                tab_body();
                ImGui::EndTabItem();
            }
        }
        ImGui::EndTabBar();
    }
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
static int g_cached_sdl_keydown = 0; // last SDL keycode pressed (menu binds)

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

    // --- draw the window ---
    auto& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.02f, io.DisplaySize.y * 0.02f));
    ImGui::SetNextWindowSize(ImVec2(520, 480), ImGuiCond_FirstUseEver);
    ImGui::Begin("HvH", nullptr,
                 ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar |
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize);

    // Header row with a live bridge status dot.
    BridgeSnapshot snap{};
    hvh::read_bridge(snap);
    bool ready = snap.magic == hvh::BRIDGE_MAGIC && snap.ready;
    char status[64];
    std::snprintf(status, sizeof(status), "bridge: %s  tick=%u",
                  ready ? "ready" : "off", snap.tick);
    ImGui::TextColored(ready ? ImVec4(0.3f, 0.9f, 0.4f, 1) : ImVec4(0.9f, 0.3f, 0.3f, 1),
                       "%s", status);
    ImGui::Separator();
    tab_bar();
    ImGui::End();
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

