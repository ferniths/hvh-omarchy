//! Entity-list walk: read the local controller + all live enemy pawns for
//! one tick. Consumes the OffsetsTable; degrades to an empty enemy list when
//! the table has no entity-list global.

use crate::log::{Throttle, info, warn};
use crate::memory::Process;
use crate::offsets::OffsetsTable;

thread_local! {
    static FIRST_ENEMY_SEEN: std::cell::Cell<bool> = std::cell::Cell::new(false);
    static ENEMY_WARN_THROTTLE: Throttle = Throttle::new();
}

/// Result of one entity-list walk. `local` is the player we control;
/// `enemies` are alive, non-local-team pawns.
pub struct Players {
    pub local: Local,
    pub enemies: Vec<Enemy>,
}

#[derive(Debug, Clone, Default)]
pub struct Local {
    pub controller: u32,
    pub pawn: u32,
    pub animgraph: u32,
    pub pos: [f32; 3],
    pub viewangles: [f32; 3],
    pub health: u32,
    pub armor: u32,
    pub tickbase: u32,
}

#[derive(Debug, Clone, Default)]
pub struct Enemy {
    pub slot: u32,
    pub controller: u32,
    pub pawn: u32,
    pub animgraph: u32,
    pub team: u32,
    pub health: u32,
    pub armor: u32,
    pub alive: u32,
    pub name: [u8; 32],
    pub pos: [f32; 3],
    pub vel: [f32; 3],
    pub yaw: f32,
    pub pitch: f32,
    pub weapon: u32,
    pub visible: u32,
}

/// Walk the game entity list and classify every live pawn.
///
/// ponytail: the entity-list walk needs the real CGameEntitySystem2 global
/// plus the pawn/controller cross-links, which are the build-specific bits
/// that offsets.json carries. The reader degrades gracefully when any of
/// them is zero: it still publishes the bridge frame (local data via the
/// controller global when known) and reports enemy_count = 0.
pub fn read_players(p: &Process, off: &OffsetsTable) -> Players {
    let mut out = Players {
        local: Local::default(),
        enemies: Vec::new(),
    };

    let local_ctl = p.read::<u32>(off.local_player_controller as usize);
    if local_ctl != 0 {
        out.local.controller = local_ctl;
        out.local.health = p.read::<u32>(local_ctl as usize + off.health as usize);
        out.local.armor = p.read::<u32>(local_ctl as usize + off.armor as usize);
    }

    // Enemy walk needs the entity list; skip it when unresolved so we never
    // dereference a garbage global.
    if off.entity_list == 0 {
        return out;
    }

    // ponytail: entity slots are a fixed-size array of CEntityInstance with
    // a 0x0C stride. The controller is the first pointer in the instance.
    // When the JSON table has entity_list filled this produces real enemy
    // data; when it is 0 we already returned above.
    let base = off.entity_list as usize;
    for slot in 0..512u32 {
        let inst = p.read::<u32>(base + slot as usize * 0x0C);
        if inst == 0 {
            continue;
        }
        let ctl = p.read::<u32>(inst as usize);
        if ctl == 0 {
            continue;
        }
        let life = p.read::<u32>(ctl as usize + off.life_state as usize);
        if life & 1 == 0 {
            continue;
        }
        let team = p.read::<u32>(ctl as usize + off.team_num as usize);
        if team != 2 && team != 3 {
            continue;
        }
        let pawn = p.read::<u32>(ctl as usize + off.player_pawn as usize);
        // Position: prefer the table's own `origin` (pawn-relative, per the
        // JSON contract); fall back to the CGameSceneNode world matrix
        // (abs origin at +0x0C/0x10/0x14 of the scene node).
        let pos = if off.origin != 0 && pawn != 0 {
            [
                p.read::<f32>(pawn as usize + off.origin as usize),
                p.read::<f32>(pawn as usize + off.origin as usize + 4),
                p.read::<f32>(pawn as usize + off.origin as usize + 8),
            ]
        } else if off.scene_node != 0 && pawn != 0 {
            let sn = p.read::<u32>(pawn as usize + off.scene_node as usize);
            [
                p.read::<f32>(sn as usize + 0x0C),
                p.read::<f32>(sn as usize + 0x10),
                p.read::<f32>(sn as usize + 0x14),
            ]
        } else {
            [0.0; 3]
        };
        let e = Enemy {
            slot,
            controller: ctl,
            team,
            pawn,
            health: p.read::<u32>(ctl as usize + off.health as usize),
            armor: p.read::<u32>(ctl as usize + off.armor as usize),
            alive: 1,
            pos,
            yaw: p.read::<f32>(pawn as usize + off.yaw as usize),
            weapon: p.read::<u32>(pawn as usize + off.weapon as usize),
            ..Default::default()
        };
        out.enemies.push(e);

        // Log first enemy seen exactly once.
        FIRST_ENEMY_SEEN.with(|f| {
            if !f.get() && !out.enemies.is_empty() {
                let first = out.enemies.first().unwrap();
                info(&format!(
                    "player: first enemy seen (slot {}, team {}, hp {})",
                    first.slot, first.team, first.health
                ));
                f.set(true);
            }
        });

        // Warn when pos/vel are zero but health is nonzero (documented gap).
        let e = out.enemies.last().unwrap();
        if e.health > 0
            && e.pos == [0.0; 3]
            && e.vel == [0.0; 3]
        {
            ENEMY_WARN_THROTTLE.with(|t| {
                if t.allow(5) {
                    warn(&format!(
                        "player: enemy slot {} has pos/vel zero but health {} — bridge is half-fed",
                        e.slot, e.health
                    ));
                }
            });
        }

        if out.enemies.len() >= 64 {
            break;
        }
    }
    out
}
