//! /dev/shm/hvh_bridge create/open/publish.
//!
//! The external process is the single writer. publish() does one memcpy of
//! the whole fixed-size struct into the shared mapping — atomic enough for
//! a 100 Hz writer/reader pair because the reader (libhvh.so) copies the
//! struct into a local snapshot before consuming it and validates magic.

use crate::log::{Throttle, error, info};
use memmap2::MmapMut;
use shared::{BRIDGE_MAGIC, BRIDGE_SHM_NAME, BRIDGE_VERSION, HvHvBridge, MAX_ENEMIES};
use std::fs::OpenOptions;
use std::sync::atomic::{AtomicBool, Ordering};
use thiserror::Error;

thread_local! {
    static BRIDGE_READY_LOGGED: std::cell::Cell<bool> = std::cell::Cell::new(false);
    static BRIDGE_MAGIC_LOGGED: std::cell::Cell<bool> = std::cell::Cell::new(false);
    static BRIDGE_MAGIC_WARN_THROTTLE: Throttle = Throttle::new();
}

#[derive(Error, Debug)]
pub enum BridgeError {
    #[error("shm open failed: {0}")]
    Io(#[from] std::io::Error),
}

/// Open or create the bridge file, mapped read-write.
pub fn open_bridge() -> Result<MmapMut, BridgeError> {
    let len = std::mem::size_of::<HvHvBridge>();
    let f = OpenOptions::new()
        .read(true)
        .write(true)
        .create(true)
        .truncate(false)
        .open(BRIDGE_SHM_NAME)?;
    f.set_len(len as u64)?;

    let mut map = unsafe { MmapMut::map_mut(&f)? };

    // Log inode and size when the bridge is created/mapped.
    if let Ok(md) = f.metadata() {
        #[cfg(unix)]
        {
            use std::os::unix::fs::MetadataExt;
            info(&format!(
                "bridge: created {} (inode {}) size {} bytes",
                BRIDGE_SHM_NAME, md.ino(), md.len()
            ));
        }
        #[cfg(not(unix))]
        {
            let _ = md;
            info(&format!(
                "bridge: created {} size {} bytes",
                BRIDGE_SHM_NAME, len
            ));
        }
    }

    // Only touch magic/version when the slot is fresh so we don't race a
    // second external instance that is mid-publish.
    unsafe {
        let base = map.as_mut_ptr() as *mut HvHvBridge;
        if (*base).magic != BRIDGE_MAGIC {
            let fresh = HvHvBridge::new();
            std::ptr::write(base, fresh);
            info(&format!(
                "bridge: slot was stale (magic {:#X}), reset to fresh frame (magic {:#X})",
                (*base).magic, BRIDGE_MAGIC
            ));
        }
    }
    Ok(map)
}

/// Remove the bridge file (called on SIGINT/SIGTERM).
pub fn remove_bridge() {
    let _ = std::fs::remove_file(BRIDGE_SHM_NAME);
    info(&format!("bridge: removed {}", BRIDGE_SHM_NAME));
}

/// Copy a full bridge frame into the mapping. `b` is a stack-allocated frame
/// built up for this tick; the memcpy is the publish boundary.
pub fn publish(map: &mut MmapMut, b: &HvHvBridge) {
    assert_eq!(
        map.len(),
        std::mem::size_of::<HvHvBridge>(),
        "bridge mapping size mismatch"
    );
    unsafe {
        let base = map.as_mut_ptr() as *mut HvHvBridge;

        // Log ready 0 -> 1 transition once.
        if b.ready != 0 && (*base).ready == 0 {
            BRIDGE_READY_LOGGED.with(|r| {
                if !r.get() {
                    info(&format!(
                        "bridge: ready transition 0 -> {}",
                        b.ready
                    ));
                    r.set(true);
                }
            });
        }

        // Log magic/version mismatch after first write (throttled).
        if (*base).magic != BRIDGE_MAGIC || (*base).version != BRIDGE_VERSION {
            BRIDGE_MAGIC_WARN_THROTTLE.with(|t| {
                if t.allow(5) {
                    error(&format!(
                        "bridge: magic/version mismatch after first write — magic {:#X} (expected {:#X}), version {} (expected {})",
                        (*base).magic, BRIDGE_MAGIC, (*base).version, BRIDGE_VERSION
                    ));
                }
            });
        }

        std::ptr::copy_nonoverlapping(
            b as *const HvHvBridge,
            base,
            1,
        );
    }
}

/// Fill a fresh bridge frame from a Players read. Local fields come from
/// `players.local`; enemies are copied into the fixed MAX_ENEMIES array
/// (extras are dropped, the reader only trusts enemy_count).
pub fn build_frame(players: &crate::player::Players, prev: &HvHvBridge) -> HvHvBridge {
    let mut b = HvHvBridge::new();

    b.local_pos = players.local.pos;
    b.local_health = players.local.health;
    b.local_armor = players.local.armor;
    b.local_controller = players.local.controller as u64;
    b.local_pawn = players.local.pawn as u64;
    b.local_animgraph = players.local.animgraph as u64;
    b.local_viewangles = players.local.viewangles;
    b.local_tickbase = players.local.tickbase;

    b.team_count = 2; // T + CT

    // Carry the resolver-owned scratch fields forward from the previous
    // frame when the same slot is still live — real_yaw / anim_parity /
    // anim_start_time / resolved_yaw are the resolver's inputs and
    // outputs; zeroing them every frame makes the flip-detection state
    // (parity) and the settling window (anim_start_time) degenerate.
    // New slots (i not in the previous frame) stay zeroed via the
    // fresh-bridge init.
    for i in 0..MAX_ENEMIES {
        if i < players.enemies.len() {
            let e = &players.enemies[i];
            let prev = &prev.enemies[i];
            let prev_same = prev.slot == e.slot;
            b.enemies[i] = shared::EnemyEntry {
                slot: e.slot,
                controller: e.controller as u64,
                pawn: e.pawn as u64,
                animgraph: e.animgraph as u64,
                team: e.team,
                health: e.health,
                armor: e.armor,
                alive: e.alive,
                name: e.name,
                pos: e.pos,
                vel: e.vel,
                yaw: e.yaw,
                pitch: e.pitch,
                real_yaw: if prev_same { prev.real_yaw } else { 0.0 },
                anim_parity: if prev_same { prev.anim_parity } else { 0 },
                anim_start_time: if prev_same { prev.anim_start_time } else { 0.0 },
                weapon: e.weapon,
                visible: e.visible,
                resolved_yaw: if prev_same { prev.resolved_yaw } else { 0.0 },
                resolver_mode: if prev_same { prev.resolver_mode } else { 0 },
                resolver_locked: if prev_same { prev.resolver_locked } else { 0 },
                pad: 0,
            };
        }
    }
    b.enemy_count = players.enemies.len().min(MAX_ENEMIES) as u32;
    b.tick = prev.tick.wrapping_add(1);
    b
}

static SHUTDOWN: AtomicBool = AtomicBool::new(false);

/// Install SIGINT/SIGTERM handlers that flag shutdown and remove the bridge
/// file. Returns true if handlers were installed.
///
/// Uses libc directly rather than nix's sigaction wrapper: the handler only
/// sets an async-signal-safe AtomicBool (no std::fs in the handler — that's
/// async-signal-unsafe), so raw libc is the laziest correct path and avoids
/// nix API drift.
#[cfg(unix)]
pub fn install_signal_handlers() -> bool {
    extern "C" fn handler(_sig: libc::c_int) {
        SHUTDOWN.store(true, Ordering::SeqCst);
    }

    unsafe {
        let prev_int: libc::sigaction = std::mem::zeroed();
        let prev_term: libc::sigaction = std::mem::zeroed();
        let mut act: libc::sigaction = std::mem::zeroed();
        act.sa_sigaction = handler as libc::sighandler_t;

        let r_int = libc::sigaction(libc::SIGINT, &act, std::ptr::null_mut());
        let r_term = libc::sigaction(libc::SIGTERM, &act, std::ptr::null_mut());
        let _ = (prev_int, prev_term);
        r_int == 0 && r_term == 0
    }
}

#[cfg(not(unix))]
pub fn install_signal_handlers() -> bool {
    false
}

pub fn should_shutdown() -> bool {
    SHUTDOWN.load(Ordering::SeqCst)
}
