// config.cpp — JSON config persistence.
//
// No external JSON library: hand-rolled writer + parser, both scoped to the
// exact HvHvConfig field set. The JSON on disk uses the FLAT field names
// that the Rust side (shared/src/config.rs, HvHvConfig) also reads, so a
// config file saved by the C++ menu is directly loadable by the Rust external
// and vice-versa. Missing keys keep their current (default) values.
//
// All public functions operate on the global settings() singleton — the
// header signatures (config.hpp) are parameter-less for exactly that reason.
//
// Storage location:
//   $XDG_CONFIG_HOME/hvh/configs/   (preferred, Hyprland/Arch default)
//   ~/.config/hvh/configs/         (fallback)
//
// Named configs: "<name>.json"  +  a "last" pointer file ("last" is just a
// plain text file containing the last saved name, no JSON wrapper).

#include "core/config.hpp"
#include "core/settings.hpp"
#include "logger.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <charconv>
#include <cmath>
#include <string>
#include <vector>

namespace hvh::config {

namespace {

constexpr const char* kDirEnv = "XDG_CONFIG_HOME";
constexpr const char* kSubdir = "hvh/configs";

// ponytail: config_dir() is computed on every call rather than memoized.
// The env vars don't change mid-session; upgrade to a function-static
// cached copy if profiling ever shows the getenv calls matter.
std::string config_dir() {
    const char* xdg = std::getenv(kDirEnv);
    std::string base;
    if (xdg && *xdg) {
        base = xdg;
    } else {
        const char* home = std::getenv("HOME");
        base = (home && *home) ? std::string(home) + "/.config" : std::string("/tmp");
    }
    base += '/';
    base += kSubdir;
    return base;
}

std::string path_for(const std::string& name) {
    std::string p = config_dir();
    p += '/';
    p += name;
    p += ".json";
    return p;
}

std::string last_ptr_path() {
    return config_dir() + "/last";
}

// ponytail: shell out to mkdir -p for dir creation. Assumes /bin/sh is
// available (true on every Linux distro this ever runs on). The upgrade
// path is sys/stat.h mkdir(2) with EEXIST handling for the 2-level case.
int make_dirs() {
    std::string d = config_dir();
    int rc = std::system(("mkdir -p '" + d + "' 2>/dev/null").c_str());
    return rc == 0 ? 0 : -1;
}

// ---- writer (emits FLAT field names matching Rust HvHvConfig) ----

void emit_json(const Settings& s, std::string& out) {
    out += "{\n";

    auto q = [&](const char* v) {
        out += '"';
        out += v;
        out += '"';
    };
    auto kvb = [&](const char* k, bool v) {
        out += "  "; q(k); out += ": ";
        out += v ? "true" : "false";
        out += ",\n";
    };
    auto kvi = [&](const char* k, unsigned long v) {
        out += "  "; q(k); out += ": ";
        out += std::to_string(v);
        out += ",\n";
    };
    auto kvf = [&](const char* k, double v) {
        out += "  "; q(k); out += ": ";
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%g", v);
        out += buf;
        out += ",\n";
    };

    // rage (flat, matching HvHvConfig field names)
    kvb("rage_enabled", s.ragebot.enabled);
    kvf("rage_fov", s.ragebot.fov);
    kvf("rage_min_dmg", s.ragebot.min_dmg);
    kvi("rage_pen_depth", s.ragebot.pen_depth);
    kvi("rage_hitbox", s.ragebot.hitbox);
    kvb("rage_use_resolver", s.ragebot.use_resolver);
    kvb("rage_auto_stop", s.ragebot.auto_stop);
    kvb("rage_nospread", s.ragebot.nospread);
    kvb("rage_silent_aim", s.ragebot.silent_aim);
    kvb("rage_autofire", s.ragebot.autofire);
    kvb("rage_autowall", s.ragebot.autowall);

    // antiaim
    kvb("antiaim_enabled", s.antiaim.enabled);
    kvi("antiaim_mode", s.antiaim.mode);
    kvf("antiaim_jitter_range", s.antiaim.jitter_range);
    kvf("antiaim_spin_speed", s.antiaim.spin_speed);
    kvi("antiaim_pitch_mode", s.antiaim.pitch_mode);
    kvi("antiaim_fakelag_chokes", s.antiaim.fakelag_chokes);
    kvb("antiaim_on_shot", s.antiaim.on_shot);
    kvb("antiaim_correct_movement", s.antiaim.correct_movement);
    kvb("antiaim_backstab_avoid", s.antiaim.backstab_avoid);

    // resolver
    kvi("resolver_mode", s.resolver.mode);
    kvi("resolver_brute", s.resolver.brute);
    kvb("resolver_enabled", s.resolver.enabled);

    // exploits
    kvb("exp_double_tap", s.exploits.double_tap);
    kvb("exp_backtrack", s.exploits.backtrack);
    kvi("exp_backtrack_ticks", s.exploits.backtrack_ticks);
    kvb("exp_quick_peek", s.exploits.quick_peek);
    kvb("exp_tickbase", s.exploits.tickbase);
    kvb("exp_enabled", s.exploits.enabled);

    // esp / visuals
    kvb("esp_enabled", s.esp.enabled);
    kvb("esp_box", s.esp.box);
    kvb("esp_health", s.esp.health);
    kvb("esp_armor", s.esp.armor);
    kvb("esp_name", s.esp.name);
    kvb("esp_distance", s.esp.distance);
    kvb("esp_weapon", s.esp.weapon);
    kvb("esp_box_fill", s.esp.box_fill);
    {
        out += "  \"esp_colors\": [";
        out += std::to_string(s.esp.colors[0]);
        out += ", " + std::to_string(s.esp.colors[1]);
        out += ", " + std::to_string(s.esp.colors[2]);
        out += ", " + std::to_string(s.esp.colors[3]);
        out += "],\n";
    }
    kvb("fov_changer", s.fov_changer.enabled);
    kvi("fov_value", s.fov_changer.value);
    kvb("no_flash", s.no_flash.enabled);

    // trigger
    kvb("trigger_enabled", s.triggerbot.enabled);
    kvi("trigger_delay", s.triggerbot.delay);
    kvi("trigger_chance", s.triggerbot.probability);
    kvf("trigger_crosshair_radius", s.triggerbot.crosshair_radius);
    kvb("trigger_nospread", s.triggerbot.nospread);

    // rcs
    kvb("rcs_enabled", s.rcs.enabled);
    kvf("rcs_smooth", s.rcs.smooth);

    // movement
    kvb("movement_auto_strafe", s.movement.auto_strafe);
    kvb("movement_jump_bug", s.movement.jump_bug);
    kvb("movement_edge_bug", s.movement.edge_bug);

    // misc
    kvb("debug", s.debug.enabled);

    // keybinds
    kvi("menu_key", s.keybinds.menu_key);
    kvi("panic_key", s.keybinds.panic_key);
    kvi("antiaim_key", s.keybinds.antiaim_key);

    // The Rust HvHvConfig also carries a `configs` name list; we emit it
    // as an empty array. The C++ Settings has no such member — the list of
    // named configs is discovered from the configs dir, not stored here.
    // The final top-level key carries no trailing comma, so nothing to
    // strip before the closing brace.
    out += "  \"configs\": []";
    out += "\n}\n";
}

// ---- reader (flat field names; unknown keys are ignored, so missing keys
// keep their current values — the required behaviour for partial configs) ----

struct Scanner {
    const std::string& s;
    size_t i = 0;
    Scanner(const std::string& str) : s(str) {}
    char peek() { return i < s.size() ? s[i] : 0; }
    char next() { return i < s.size() ? s[i++] : 0; }
    void skip_ws() {
        while (i < s.size() && (s[i]==' '||s[i]=='\t'||s[i]=='\n'||s[i]=='\r')) ++i;
    }
    // Read a JSON string value. Returns false if the next token is not a
    // string. Advances i past the closing quote on success.
    bool read_string(std::string& out) {
        skip_ws();
        if (peek() != '"') return false;
        ++i;
        out.clear();
        while (i < s.size()) {
            char c = next();
            if (c == '"') return true;
            if (c == '\\' && i < s.size()) { char e = next(); out += e; }
            else out += c;
        }
        return false;
    }
    // Parse a scalar number into a double. Advances i past the number.
    bool read_num(double& out) {
        skip_ws();
        size_t start = i;
        while (i < s.size() &&
               (s[i]=='-'||s[i]=='+'||s[i]=='.'||(s[i]>='0'&&s[i]<='9'))) ++i;
        if (i == start) return false;
        std::string tok = s.substr(start, i - start);
        auto [ptr, ec] = std::from_chars(tok.data(), tok.data()+tok.size(), out);
        return ec == std::errc();
    }
    // Skip one JSON value of any kind, leaving i just past it.
    void skip_value() {
        skip_ws();
        char c = peek();
        if (c == '{' || c == '[') {
            char open  = c;
            char close = (c=='{') ? '}' : ']';
            int depth = 0;
            bool in_str = false;
            while (i < s.size()) {
                char ch = next();
                if (in_str) { if (ch == '"') in_str = false; continue; }
                if (ch == '"') { in_str = true; continue; }
                if (ch == open) ++depth;
                else if (ch == close) { --depth; if (depth == 0) return; }
            }
            return;
        }
        if (c == '"') { std::string tmp; read_string(tmp); return; }
        // number / true / false / null
        while (i < s.size()) {
            char ch = s[i];
            if (ch==','||ch=='}'||ch==']') break;
            ++i;
        }
    }
};

void apply_flat(Settings& s, const std::string& text) {
    Scanner sc(text);
    std::string key;
    double num = 0;

    // Top-level object: iterate "key" : value pairs. Nested objects that
    // aren't part of the flat schema are skipped wholesale (legacy nested
    // files still parse without corrupting state).
    sc.skip_ws();
    if (sc.next() != '{') return; // not a JSON object: leave defaults alone

    while (sc.read_string(key)) {
        sc.skip_ws();
        if (sc.next() != ':') continue;
        sc.skip_ws();
        char c = sc.peek();

        if (c == '[') { // array
            if (key == "esp_colors") {
                sc.next(); // consume [
                int idx = 0;
                while (true) {
                    sc.skip_ws();
                    if (sc.peek() == ']') { sc.next(); break; }
                    if (!sc.read_num(num)) break;
                    if (idx < 4) s.esp.colors[idx++] = (u8)std::lround(num);
                    sc.skip_ws();
                    char n = sc.peek();
                    if (n == ',') { sc.next(); continue; }
                    if (n == ']') { sc.next(); }
                    break;
                }
            } else {
                // Unknown / Rust-only array (e.g. `configs`): skip it.
                sc.skip_value();
            }
            continue;
        }
        if (c == '{') {
            // Legacy nested object for a key we don't track: skip the whole
            // value so the next top-level key is found intact.
            sc.skip_value();
            continue;
        }
        if (c == 't' || c == 'f') {
            bool v = (c == 't');
            sc.skip_value();
            num = v ? 1.0 : 0.0;
        } else {
            if (!sc.read_num(num)) continue;
        }

        // Dispatch by flat key. bools were coerced to 0/1 in `num`.
        if      (key == "rage_enabled")                s.ragebot.enabled = num != 0;
        else if (key == "rage_fov")                    s.ragebot.fov = (f32)num;
        else if (key == "rage_min_dmg")                s.ragebot.min_dmg = (f32)num;
        else if (key == "rage_pen_depth")              s.ragebot.pen_depth = (u32)std::lround(num);
        else if (key == "rage_hitbox")                 s.ragebot.hitbox = (u32)std::lround(num);
        else if (key == "rage_use_resolver")           s.ragebot.use_resolver = num != 0;
        else if (key == "rage_auto_stop")              s.ragebot.auto_stop = num != 0;
        else if (key == "rage_nospread")               s.ragebot.nospread = num != 0;
        else if (key == "rage_silent_aim")             s.ragebot.silent_aim = num != 0;
        else if (key == "rage_autofire")               s.ragebot.autofire = num != 0;
        else if (key == "rage_autowall")               s.ragebot.autowall = num != 0;

        else if (key == "antiaim_enabled")             s.antiaim.enabled = num != 0;
        else if (key == "antiaim_mode")                s.antiaim.mode = (u32)std::lround(num);
        else if (key == "antiaim_jitter_range")         s.antiaim.jitter_range = (f32)num;
        else if (key == "antiaim_spin_speed")           s.antiaim.spin_speed = (f32)num;
        else if (key == "antiaim_pitch_mode")           s.antiaim.pitch_mode = (u32)std::lround(num);
        else if (key == "antiaim_fakelag_chokes")       s.antiaim.fakelag_chokes = (u32)std::lround(num);
        else if (key == "antiaim_on_shot")              s.antiaim.on_shot = num != 0;
        else if (key == "antiaim_correct_movement")     s.antiaim.correct_movement = num != 0;
        else if (key == "antiaim_backstab_avoid")       s.antiaim.backstab_avoid = num != 0;

        else if (key == "resolver_mode")               s.resolver.mode = (u32)std::lround(num);
        else if (key == "resolver_brute")              s.resolver.brute = (u32)std::lround(num);
        else if (key == "resolver_enabled")            s.resolver.enabled = num != 0;

        else if (key == "exp_double_tap")              s.exploits.double_tap = num != 0;
        else if (key == "exp_backtrack")               s.exploits.backtrack = num != 0;
        else if (key == "exp_backtrack_ticks")         s.exploits.backtrack_ticks = (u32)std::lround(num);
        else if (key == "exp_quick_peek")              s.exploits.quick_peek = num != 0;
        else if (key == "exp_tickbase")                s.exploits.tickbase = num != 0;
        else if (key == "exp_enabled")                 s.exploits.enabled = num != 0;

        else if (key == "esp_enabled")                 s.esp.enabled = num != 0;
        else if (key == "esp_box")                     s.esp.box = num != 0;
        else if (key == "esp_health")                  s.esp.health = num != 0;
        else if (key == "esp_armor")                   s.esp.armor = num != 0;
        else if (key == "esp_name")                    s.esp.name = num != 0;
        else if (key == "esp_distance")                s.esp.distance = num != 0;
        else if (key == "esp_weapon")                  s.esp.weapon = num != 0;
        else if (key == "esp_box_fill")                s.esp.box_fill = num != 0;
        else if (key == "fov_changer")                 s.fov_changer.enabled = num != 0;
        else if (key == "fov_value")                   s.fov_changer.value = (u32)std::lround(num);
        else if (key == "no_flash")                    s.no_flash.enabled = num != 0;

        else if (key == "trigger_enabled")             s.triggerbot.enabled = num != 0;
        else if (key == "trigger_delay")               s.triggerbot.delay = (u32)std::lround(num);
        else if (key == "trigger_chance")              s.triggerbot.probability = (u32)std::lround(num);
        else if (key == "trigger_crosshair_radius")     s.triggerbot.crosshair_radius = (f32)num;
        else if (key == "trigger_nospread")            s.triggerbot.nospread = num != 0;

        else if (key == "rcs_enabled")                 s.rcs.enabled = num != 0;
        else if (key == "rcs_smooth")                  s.rcs.smooth = (f32)num;

        else if (key == "movement_auto_strafe")        s.movement.auto_strafe = num != 0;
        else if (key == "movement_jump_bug")           s.movement.jump_bug = num != 0;
        else if (key == "movement_edge_bug")           s.movement.edge_bug = num != 0;

        else if (key == "debug")                       s.debug.enabled = num != 0;

        else if (key == "menu_key")                    s.keybinds.menu_key = (u32)std::lround(num);
        else if (key == "panic_key")                   s.keybinds.panic_key = (u32)std::lround(num);
        else if (key == "antiaim_key")                 s.keybinds.antiaim_key = (u32)std::lround(num);
        // Unknown keys (future fields, Rust-only like `configs`-as-array
        // already handled above): ignored on purpose — a config file must
        // be forward-compatible.
    }
}

} // namespace

// ---- public API (operates on the global settings() singleton) ----

const std::string& dir() {
    // ponytail: returning a reference to a function-local requires it to
    // live past the call; a function-static keeps it stable for the
    // process lifetime.
    static std::string d = config_dir();
    return d;
}

bool save(const std::string& name) {
    if (name.empty()) return false;
    std::string json;
    emit_json(settings(), json);
    make_dirs();
    std::string p = path_for(name);
    FILE* f = std::fopen(p.c_str(), "w");
    if (!f) { LOG("config: cannot write %s", p.c_str()); return false; }
    std::fputs(json.c_str(), f);
    std::fclose(f);
    // Update the "last" pointer so a fresh load_last() at next launch
    // lands on this config.
    std::string lp = last_ptr_path();
    FILE* lf = std::fopen(lp.c_str(), "w");
    if (lf) { std::fputs(name.c_str(), lf); std::fclose(lf); }
    LOG("config: saved %s", name.c_str());
    return true;
}

bool load(const std::string& name) {
    if (name.empty()) return false;
    std::string p = path_for(name);
    FILE* f = std::fopen(p.c_str(), "r");
    if (!f) { LOG("config: no such config '%s'", name.c_str()); return false; }
    std::string text;
    char buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) text.append(buf, n);
    std::fclose(f);
    apply_flat(settings(), text);
    LOG("config: loaded %s", name.c_str());
    return true;
}

bool load_last() {
    std::string lp = last_ptr_path();
    FILE* f = std::fopen(lp.c_str(), "r");
    if (!f) { LOG("config: no last pointer; using defaults"); return false; }
    char name[128] = {0};
    std::fgets(name, sizeof(name), f);
    std::fclose(f);
    name[strcspn(name, "\r\n")] = 0;
    if (!*name) { LOG("config: last pointer empty"); return false; }
    return load(name);
}

std::vector<std::string> list() {
    std::vector<std::string> out;
    std::string d = config_dir();
    // ponytail: ls -1 over a shell pipe. Replaces std::filesystem::directory_iterator
    // (needs a C++17 <filesystem> include + link) with the simplest thing that
    // works on Linux. If the dir has >256 configs or a single-quote path, this
    // breaks — not a realistic config count.
    std::string cmd = "ls -1 '" + d + "' 2>/dev/null";
    // POSIX popen/pclose are global (from <stdio.h>), not std:: members.
    FILE* pipe = popen(cmd.c_str(), "r");
    if (!pipe) return out;
    char line[256];
    while (std::fgets(line, sizeof(line), pipe)) {
        std::string s = line;
        s.resize(strcspn(s.c_str(), "\r\n"));
        if (s.size() > 5 && s.compare(s.size()-5, 5, ".json") == 0) {
            out.push_back(s.substr(0, s.size()-5));
        }
    }
    pclose(pipe);
    return out;
}

} // namespace hvh::config
