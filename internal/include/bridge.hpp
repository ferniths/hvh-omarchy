#pragma once
#include <cstdint>

// C++ mirror of the external Rust bridge struct (shared/src/bridge.rs).
//
// EXACT layout match with the Rust `#[repr(C)]` definition: natural C
// alignment, no packed attribute. EnemyEntry = 0x98, HvHvBridge = 0x38 +
// 64*0x98 + 8*3 + 12 + 8*16 = 9952 bytes. Do NOT add __attribute__((packed))
// — packed shrinks the entries to 0x90 and desyncs the whole bridge.

namespace hvh {

// Self-contained type aliases so this header never depends on settings.hpp
// being included first. Redefinitions elsewhere (settings.hpp) are the
// same underlying type, so they coexist legally. f32/f64 alias the native
// float/double (std::float32_t is C++23-only; not worth the gate).
using u8  = std::uint8_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using i32 = std::int32_t;
using f32 = float;

static constexpr u32 BRIDGE_MAGIC   = 0x48564831; // 'HVH1' — must equal shared/src/bridge.rs
static constexpr u32 BRIDGE_VERSION = 0x00000001;  // = Rust BRIDGE_VERSION
static constexpr u32 BRIDGE_MAX_ENEMIES = 64;

struct EnemyEntry {
    u32 slot;
    u64 controller;
    u64 pawn;
    u64 animgraph;
    u32 team;
    u32 health;
    u32 armor;
    u32 alive;
    u8  name[32];
    f32 pos[3];
    f32 vel[3];
    f32 yaw;
    f32 pitch;
    f32 real_yaw;
    u32 anim_parity;
    f32 anim_start_time;
    u32 weapon;
    u32 visible;
    f32 resolved_yaw;
    u32 resolver_mode;
    u32 resolver_locked;
    u32 pad;
};
// 0x98 bytes, 8-aligned — natural C alignment, matching Rust #[repr(C)].

struct HvHvBridge {
    u32 magic;
    u32 version;
    u32 offsets_valid;
    u32 ready;
    u32 tick;
    u32 local_tickbase;
    u32 reserved;
    f32 local_pos[3];
    u32 local_health;
    u32 local_armor;
    u32 team_count;
    u32 enemy_count;
    EnemyEntry enemies[64];
    u64 local_controller;
    u64 local_pawn;
    u64 local_animgraph;
    f32 local_viewangles[3];
    u32 schema_ready;
    u64 reserved2[16];
};

struct BridgeSnapshot {
    u32 magic;
    u32 version;
    u32 ready;
    u32 tick;
    u32 local_tickbase;
    u32 local_health;
    u32 local_armor;
    u32 team_count;
    u32 enemy_count;
    f32 local_pos[3];
    f32 local_viewangles[3];
    u64 local_controller;
    u64 local_pawn;
    u64 local_animgraph;
    EnemyEntry enemies[64];
};

// Copies a tear-free snapshot of the bridge into `out`. The external is the
// single writer, so a full struct copy is the tear-window guard.
void read_bridge(BridgeSnapshot& out);

// Opens /dev/shm/hvh_bridge and mmaps it. On first call, if the file does
// not exist yet, returns a zeroed static fallback so the lib never crashes.
// Subsequent calls after the external creates the file will re-mmap.
HvHvBridge* open_bridge();

// True when the live bridge has magic + ready set (external online).
bool bridge_ready();

} // namespace hvh
