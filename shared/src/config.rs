//! Per-feature settings, serialized to JSON at
//! $XDG_CONFIG_HOME/hvh/configs/config.json (fallback ~/.config/hvh/configs).
//!
//! Field names mirror the C++ HvHvConfig in internal/include/core/settings.hpp
//! so both sides can load the same file. The internal lib is the owner of
//! these values (menu edits them); the external only reads a few.

use serde::{Deserialize, Serialize};
use std::path::Path;

#[derive(Clone, Copy, Debug, Serialize, Deserialize)]
pub struct HvHvConfig {
    // ---- rage ----
    #[serde(default = "d_true")]
    pub rage_enabled: bool,
    #[serde(default = "f32_120")]
    pub rage_fov: f32,
    #[serde(default = "f32_45")]
    pub rage_min_dmg: f32,
    #[serde(default = "u32_4")]
    pub rage_pen_depth: u32,
    #[serde(default)]
    pub rage_hitbox: u32,
    #[serde(default = "d_true")]
    pub rage_use_resolver: bool,
    #[serde(default = "d_true")]
    pub rage_auto_stop: bool,
    #[serde(default = "d_true")]
    pub rage_nospread: bool,
    #[serde(default = "d_true")]
    pub rage_silent_aim: bool,
    #[serde(default = "d_true")]
    pub rage_autofire: bool,
    #[serde(default)]
    pub rage_autowall: bool,

    // ---- antiaim ----
    #[serde(default = "d_true")]
    pub antiaim_enabled: bool,
    #[serde(default)]
    pub antiaim_mode: u32,
    #[serde(default = "f32_35")]
    pub antiaim_jitter_range: f32,
    #[serde(default = "f32_4")]
    pub antiaim_spin_speed: f32,
    #[serde(default)]
    pub antiaim_pitch_mode: u32,
    #[serde(default = "u32_8")]
    pub antiaim_fakelag_chokes: u32,
    #[serde(default = "d_true")]
    pub antiaim_on_shot: bool,
    #[serde(default = "d_true")]
    pub antiaim_correct_movement: bool,
    #[serde(default = "d_true")]
    pub antiaim_backstab_avoid: bool,

    // ---- resolver ----
    #[serde(default)]
    pub resolver_mode: u32,
    #[serde(default = "u32_1")]
    pub resolver_brute: u32,
    #[serde(default = "d_true")]
    pub resolver_enabled: bool,

    // ---- exploits ----
    #[serde(default)]
    pub exp_double_tap: bool,
    #[serde(default)]
    pub exp_backtrack: bool,
    #[serde(default = "u32_2")]
    pub exp_backtrack_ticks: u32,
    #[serde(default)]
    pub exp_quick_peek: bool,
    #[serde(default)]
    pub exp_tickbase: bool,
    #[serde(default)]
    pub exp_enabled: bool,

    // ---- visuals ----
    #[serde(default = "d_true")]
    pub esp_enabled: bool,
    #[serde(default = "d_true")]
    pub esp_box: bool,
    #[serde(default = "d_true")]
    pub esp_health: bool,
    #[serde(default = "d_true")]
    pub esp_armor: bool,
    #[serde(default = "d_true")]
    pub esp_name: bool,
    #[serde(default = "d_true")]
    pub esp_distance: bool,
    #[serde(default = "d_true")]
    pub esp_weapon: bool,
    #[serde(default = "d_true")]
    pub esp_box_fill: bool,
    #[serde(default = "esp_colors")]
    pub esp_colors: [u8; 4],
    #[serde(default)]
    pub fov_changer: bool,
    #[serde(default = "u32_120")]
    pub fov_value: u32,
    #[serde(default = "d_true")]
    pub no_flash: bool,

    // ---- triggerbot / rcs / movement / misc ----
    #[serde(default)]
    pub trigger_enabled: bool,
    #[serde(default)]
    pub trigger_delay: u32,
    #[serde(default = "u32_100")]
    pub trigger_chance: u32,
    #[serde(default = "f32_8")]
    pub trigger_crosshair_radius: f32,
    #[serde(default = "d_true")]
    pub trigger_nospread: bool,

    #[serde(default)]
    pub rcs_enabled: bool,
    #[serde(default = "f32_0p5")]
    pub rcs_smooth: f32,

    #[serde(default)]
    pub movement_auto_strafe: bool,
    #[serde(default)]
    pub movement_jump_bug: bool,
    #[serde(default)]
    pub movement_edge_bug: bool,

    #[serde(default)]
    pub debug: bool,

    // ---- keybinds ----
    #[serde(default = "menu_key")]
    pub menu_key: u32,
    #[serde(default)]
    pub panic_key: u32,
    #[serde(default)]
    pub antiaim_key: u32,

    // named configs
    #[serde(default)]
    pub configs: Vec<String>,
}

// serde defaults
fn d_true() -> bool { true }
fn f32_120() -> f32 { 120.0 }
fn f32_45() -> f32 { 45.0 }
fn u32_4() -> u32 { 4 }
fn u32_8() -> u32 { 8 }
fn f32_35() -> f32 { 35.0 }
fn f32_4() -> f32 { 4.0 }
fn u32_2() -> u32 { 2 }
fn u32_120() -> u32 { 120 }
fn u32_100() -> u32 { 100 }
fn f32_8() -> f32 { 8.0 }
fn f32_0p5() -> f32 { 0.5 }
fn u32_1() -> u32 { 1 }
fn esp_colors() -> [u8; 4] { [255, 40, 40, 255] }
fn menu_key() -> u32 { 0x2D } // INSERT

impl Default for HvHvConfig {
    fn default() -> Self {
        Self {
            rage_enabled: true,
            rage_fov: 120.0,
            rage_min_dmg: 45.0,
            rage_pen_depth: 4,
            rage_hitbox: 0,
            rage_use_resolver: true,
            rage_auto_stop: true,
            rage_nospread: true,
            rage_silent_aim: true,
            rage_autofire: true,
            rage_autowall: false,

            antiaim_enabled: true,
            antiaim_mode: 0,
            antiaim_jitter_range: 35.0,
            antiaim_spin_speed: 4.0,
            antiaim_pitch_mode: 0,
            antiaim_fakelag_chokes: 8,
            antiaim_on_shot: true,
            antiaim_correct_movement: true,
            antiaim_backstab_avoid: true,

            resolver_mode: 0,
            resolver_brute: 1,
            resolver_enabled: true,

            exp_double_tap: false,
            exp_backtrack: false,
            exp_backtrack_ticks: 2,
            exp_quick_peek: false,
            exp_tickbase: false,
            exp_enabled: false,

            esp_enabled: true,
            esp_box: true,
            esp_health: true,
            esp_armor: true,
            esp_name: true,
            esp_distance: true,
            esp_weapon: true,
            esp_box_fill: true,
            esp_colors: [255, 40, 40, 255],
            fov_changer: false,
            fov_value: 120,
            no_flash: true,

            trigger_enabled: false,
            trigger_delay: 0,
            trigger_chance: 100,
            trigger_crosshair_radius: 8.0,
            trigger_nospread: true,

            rcs_enabled: false,
            rcs_smooth: 0.5,

            movement_auto_strafe: false,
            movement_jump_bug: false,
            movement_edge_bug: false,

            debug: false,

            menu_key: 0x2D,
            panic_key: 0,
            antiaim_key: 0,

            configs: Vec::new(),
        }
    }
}

impl HvHvConfig {
    pub fn dir() -> std::path::PathBuf {
        if let Ok(xdg) = std::env::var("XDG_CONFIG_HOME") {
            if !xdg.is_empty() {
                return Path::new(&xdg).join("hvh").join("configs");
            }
        }
        let home = std::env::var("HOME").unwrap_or_else(|_| ".".into());
        Path::new(&home).join(".config").join("hvh").join("configs")
    }

    pub fn path(&self, name: &str) -> std::path::PathBuf {
        Self::dir().join(format!("{name}.json"))
    }

    pub fn load_default(&self) {
        let _ = self; // kept for symmetry; menu loads via config::load
    }

    /// Load `name` from the config dir into `*self` (field-by-field on
    /// success; missing file keeps current values).
    pub fn load_file(&mut self, name: &str) -> bool {
        let p = self.path(name);
        let Ok(text) = std::fs::read_to_string(p) else {
            return false;
        };
        let Ok(parsed) = serde_json::from_str::<Self>(&text) else {
            return false;
        };
        *self = parsed;
        true
    }

    pub fn save_file(&self, name: &str) -> std::io::Result<()> {
        let dir = Self::dir();
        std::fs::create_dir_all(&dir)?;
        let p = dir.join(format!("{name}.json"));
        let json = serde_json::to_string_pretty(self).map_err(|e| {
            std::io::Error::new(std::io::ErrorKind::InvalidData, e.to_string())
        })?;
        std::fs::write(p, json)
    }

    pub fn list() -> Vec<String> {
        let dir = Self::dir();
        let Ok(rd) = std::fs::read_dir(dir) else {
            return Vec::new();
        };
        rd.filter_map(|e| e.ok())
            .filter(|e| {
                e.path()
                    .extension()
                    .map(|ext| ext == "json")
                    .unwrap_or(false)
            })
            .filter_map(|e| {
                e.file_name()
                    .to_str()
                    .map(|s| s.strip_suffix(".json").unwrap_or(s).to_string())
            })
            .collect()
    }
}
