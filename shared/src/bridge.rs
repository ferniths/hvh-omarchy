//! Cross-language shared-memory bridge layout.
//!
//! The external Rust process is the single writer; the internal C++ lib
//! (libhvh.so) is the single reader. Both sides define this exact layout as
//! a #[repr(C)] / packed struct. Field order, sizes and padding must stay
//! identical on both sides — do not reorder.

use bytemuck::{Pod, Zeroable};

/// Name of the /dev/shm file backing the bridge.
pub const BRIDGE_SHM_NAME: &str = "/dev/shm/hvh_bridge";

/// Magic written into `magic` on publish. Reader validates this before use.
pub const BRIDGE_MAGIC: u32 = 0x48564831; // 'HVH1'

/// Bridge format version. Bump on layout change.
pub const BRIDGE_VERSION: u32 = 1;

/// Max enemies mirrored in one bridge frame.
pub const MAX_ENEMIES: usize = 64;

/// 0x98 bytes, 8-aligned. Mirrors EnemyEntry in internal/include/bridge.hpp.
///
/// Natural C alignment (no #[repr(packed)]). The C++ mirror uses plain
/// struct alignment — adding __attribute__((packed)) on the C++ side would
/// shrink the entry to 0x90 and desync the whole bridge.
#[repr(C)]
#[derive(Clone, Copy, Debug, Pod, Zeroable)]
pub struct EnemyEntry {
    pub slot: u32,
    pub controller: u64,
    pub pawn: u64,
    pub animgraph: u64,
    pub team: u32,
    pub health: u32,
    pub armor: u32,
    pub alive: u32,
    pub name: [u8; 32],
    pub pos: [f32; 3],
    pub vel: [f32; 3],
    pub yaw: f32,
    pub pitch: f32,
    pub real_yaw: f32,
    pub anim_parity: u32,
    pub anim_start_time: f32,
    pub weapon: u32,
    pub visible: u32,
    pub resolved_yaw: f32,
    pub resolver_mode: u32,
    pub resolver_locked: u32,
    pub pad: u32,
}

/// Fixed-size frame published to /dev/shm/hvh_bridge.
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct HvHvBridge {
    pub magic: u32,
    pub version: u32,
    pub offsets_valid: u32,
    pub ready: u32,
    pub tick: u32,
    pub local_tickbase: u32,
    pub reserved: u32,
    pub local_pos: [f32; 3],
    pub local_health: u32,
    pub local_armor: u32,
    pub team_count: u32,
    pub enemy_count: u32,
    pub enemies: [EnemyEntry; MAX_ENEMIES],
    pub local_controller: u64,
    pub local_pawn: u64,
    pub local_animgraph: u64,
    pub local_viewangles: [f32; 3],
    pub schema_ready: u32,
    pub reserved2: [u64; 16],
}

impl HvHvBridge {
    /// Fresh frame with magic+version set; everything else zeroed.
    pub fn new() -> Self {
        let mut enemies = [EnemyEntry::zeroed(); MAX_ENEMIES];
        Self {
            magic: BRIDGE_MAGIC,
            version: BRIDGE_VERSION,
            offsets_valid: 0,
            ready: 0,
            tick: 0,
            local_tickbase: 0,
            reserved: 0,
            local_pos: [0.0; 3],
            local_health: 0,
            local_armor: 0,
            team_count: 0,
            enemy_count: 0,
            enemies,
            local_controller: 0,
            local_pawn: 0,
            local_animgraph: 0,
            local_viewangles: [0.0; 3],
            schema_ready: 0,
            reserved2: [0; 16],
        }
    }

    /// Insert one enemy at `slot` (no-op if slot >= MAX_ENEMIES).
    pub fn set_enemy(&mut self, slot: usize, e: EnemyEntry) {
        if slot < MAX_ENEMIES {
            self.enemies[slot] = e;
            if (slot as u32) + 1 > self.enemy_count {
                self.enemy_count = (slot as u32) + 1;
            }
        }
    }

    /// Begin a new frame: zero everything except magic/version.
    pub fn begin_frame(&mut self) {
        *self = Self::new();
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn layout_matches_cpp_struct() {
        // C++ side uses natural alignment (no packed attribute) on both
        // structs, matching this #[repr(C)] definition exactly.
        assert_eq!(std::mem::size_of::<EnemyEntry>(), 0x98);
        assert_eq!(std::mem::align_of::<EnemyEntry>(), 8);
        // HvHvBridge = 0x38 header + 64*0x98 enemies + 3*8 u64 ptrs +
        // 12 bytes f32 viewangles + 4 schema_ready + 4 align-pad +
        // 16*8 reserved2 = 9952 (0x26E0). The 4 bytes of pad between
        // schema_ready (u32) and reserved2 ([u64;16], 8-aligned) is
        // real repr(C) alignment, so the naive sum undercounts by 4.
        assert_eq!(std::mem::size_of::<HvHvBridge>(), 9952);
        assert_eq!(std::mem::align_of::<HvHvBridge>(), 8);
        // enemies start at 0x38, so local_controller is at 0x38 + 0x98*64.
        let base = 0x38usize;
        assert_eq!(
            std::mem::offset_of!(HvHvBridge, local_controller),
            base + 64 * 0x98
        );
    }
}
