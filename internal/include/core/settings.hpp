#pragma once
#include <cstdint>
#include <string>

// Settings for the HvH internal lib.
//
// Field names + layout match the Rust `HvHvConfig` in shared/ (same JSON
// field names on save), so the external and internal share config files.
// The external only reads; the internal owns + writes this struct.
namespace hvh {

// Integer aliases. Identical redefinition is legal if the rest of the
// project already declares these, so this is safe to keep for standalone
// compilation of this header.
using u8  = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using i8  = std::int8_t;
using i32 = std::int32_t;
using f32 = float;
using f64 = double;

namespace cfg {

struct Ragebot {
    bool enabled = false;
    f32  fov = 45.0f;
    f32  min_dmg = 10.0f;
    u32  pen_depth = 0;
    u32  hitbox = 0;          // 0=head 1=neck 2=chest 3=stomach 4=pelvis 5=limbs
    bool use_resolver = false;
    bool auto_stop = true;
    bool nospread = false;
    bool silent_aim = true;
    bool autofire = false;
    bool autowall = false;
};

struct AntiAim {
    bool enabled = false;
    u32  mode = 0;            // 0=jitter 1=spin 2=desync 3=fakelag 4=quickpeek 5=aa_ons_shot
    f32  jitter_range = 30.0f;
    f32  spin_speed = 1.0f;
    u32  pitch_mode = 0;      // 0=down 1=up 2=zero 3=shot
    u32  fakelag_chokes = 0;
    bool on_shot = false;
    // velocity refinements
    bool correct_movement = true;   // re-project movement intent into the rotated frame
    bool backstab_avoid   = true;   // face the nearest knife enemy within 350u
};

struct Resolver {
    bool enabled = false;
    u32  mode = 0;            // 0=default 1=brute 2=animation 3=shot_based
    u32  brute = 8;           // brute force window size
};

struct Exploits {
    bool enabled = false;
    bool double_tap = false;
    bool backtrack = false;
    u32  backtrack_ticks = 16;
    bool quick_peek = false;
    bool tickbase = false;
};

struct Esp {
    bool enabled = false;
    bool box = true;
    bool health = true;
    bool armor = true;
    bool name = true;
    bool distance = false;
    bool weapon = false;
    bool box_fill = false;
    u8   colors[4] = { 200, 30, 30, 255 }; // RGBA, the [u8;4] field the menu edits
};

struct Triggerbot {
    bool enabled = false;
    u32  probability = 100;
    u32  delay = 0;
    f32  crosshair_radius = 8.0f;
    bool nospread = false;
};

struct Rcs {
    bool enabled = false;
    f32  smooth = 0.5f;
};

struct NoFlash {
    bool enabled = false;
};

struct FovChanger {
    bool enabled = false;
    u32  value = 0;
};

struct SilentAim {
    bool enabled = false;
};

struct Autowall {
    bool enabled = false;
};

struct Movement {
    bool auto_strafe = false;
    bool jump_bug = false;
    bool edge_bug = false;
};

struct Debug {
    bool enabled = false;
};

struct Keybinds {
    // SDL3 key codes (SDL_KEYCODE_*). Defaults:
    //   menu_key    = INSERT (0x70025)
    //   panic_key   = F9     (0x70008)
    //   antiaim_key = B      (0x0042)
    u32 menu_key = 0x70025;      // INSERT
    u32 panic_key = 0x70008;     // F9
    u32 antiaim_key = 0x0042;    // B
};

} // namespace cfg

struct Settings {
    cfg::Ragebot    ragebot;
    cfg::AntiAim    antiaim;
    cfg::Resolver   resolver;
    cfg::Exploits   exploits;
    cfg::Esp        esp;
    cfg::Triggerbot triggerbot;
    cfg::Rcs        rcs;
    cfg::NoFlash    no_flash;
    cfg::FovChanger fov_changer;
    cfg::SilentAim  silent_aim;
    cfg::Autowall   autowall;
    cfg::Movement   movement;
    cfg::Debug      debug;
    cfg::Keybinds   keybinds;
};

// Global settings instance. Every feature + the menu reads/writes this.
// config::save/load serialize the full struct.
Settings& settings();

} // namespace hvh
