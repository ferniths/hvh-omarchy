//! hvh-external — CS2 HvH external reader for Omarchy Linux.
//!
//! Runs alongside cs2 (XWayland or native Wayland). Reads the process's
//! memory via process_vm_readv, resolves offsets, and publishes a fixed-
//! sized HvHvBridge frame into /dev/shm/hvh_bridge at ~100 Hz. The
//! internal lib (libhvh.so) mmaps the same file and consumes the frames
//! from its CreateMove / Vulkan hooks.
//!
//! Usage:
//!   hvh-external [config_dir]
//!
//! config_dir defaults to $XDG_CONFIG_HOME/hvh/configs or ~/.config/hvh/configs.
//! On SIGINT/SIGTERM the bridge file is removed.

mod bridge;
mod memory;
mod offsets;
mod player;

use memory::Process;
use offsets::OffsetsTable;
use std::path::PathBuf;
use std::thread;
use std::time::{Duration, Instant};
use thiserror::Error;

const PROCESS_NAME: &str = "cs2";

#[derive(Error, Debug)]
enum Fatal {
    #[error("cs2 process not found")]
    NoProcess,
    #[error("offset resolution failed: {0}")]
    Offsets(String),
    #[error("bridge open failed: {0}")]
    Bridge(#[from] bridge::BridgeError),
}

fn default_config_dir() -> PathBuf {
    if let Ok(xdg) = std::env::var("XDG_CONFIG_HOME") {
        if !xdg.is_empty() {
            return PathBuf::from(xdg).join("hvh").join("configs");
        }
    }
    let home = std::env::var("HOME").unwrap_or_else(|_| ".".into());
    PathBuf::from(home).join(".config").join("hvh").join("configs")
}

fn main() -> Result<(), Fatal> {
    let args: Vec<String> = std::env::args().skip(1).collect();

    // Hidden maintenance flag: resolve offsets against a running pid and
    // print the table as JSON to stdout. Used by refresh_offsets.sh.
    if args.iter().any(|a| a == "--dump-offsets") {
        let pid_str = args
            .iter()
            .find(|a| a != "--dump-offsets" && a.chars().all(|c| c.is_ascii_digit()))
            .map(|s| s.clone())
            .unwrap_or_else(|| {
                let p = Process::find_pid(PROCESS_NAME)
                    .ok_or_else(|| "no cs2 pid given and none running")?;
                p.to_string()
            });
        let pid: i32 = pid_str
            .parse()
            .map_err(|_| Fatal::Offsets("bad pid".into()))?;
        let proc = Process::new(pid);
        let off = offsets::resolve(&proc, "offsets/offsets.json")
            .map_err(|e| Fatal::Offsets(e))?;
        println!("{}", serde_json::to_string_pretty(&off).unwrap_or_default());
        return Ok(());
    }

    let config_dir = if args.iter().any(|a| a.starts_with('-')) {
        return Err(Fatal::Offsets(format!("unknown flag: {args:?}")));
    } else if let Some(dir) = args.first() {
        PathBuf::from(dir)
    } else {
        default_config_dir()
    };
    let _ = std::fs::create_dir_all(&config_dir);

    // Signal handling: flag + main-loop check, then clean up the shm file.
    bridge::install_signal_handlers();

    eprintln!("[hvh-external] config dir: {:?}", config_dir.display());

    // Wait for cs2 to appear.
    let pid = wait_for_process(PROCESS_NAME, 30);
    let Some(pid) = pid else {
        eprintln!("[hvh-external] {PROCESS_NAME} not found; aborting");
        return Err(Fatal::NoProcess);
    };
    eprintln!("[hvh-external] attached pid {pid}");

    let proc = Process::new(pid);
    if proc.mem_error().is_some() {
        return Err(Fatal::Offsets(
            proc.mem_error().unwrap_or("mem access error").into(),
        ));
    }

    let offsets_json = config_dir.parent().unwrap_or(PathBuf::from(".")).join("offsets.json");
    let last_json = config_dir.join("last.json");
    let off = resolve_with_fallback(&proc, &offsets_json, &last_json)?;
    eprintln!(
        "[hvh-external] offsets resolved (version {})",
        off.version
    );

    // Persist the working table so the next run can fall back to it.
    if let Ok(json) = serde_json::to_string_pretty(&off) {
        let _ = std::fs::write(&last_json, json);
    }

    let mut map = bridge::open_bridge()?;
    eprintln!(
        "[hvh-external] bridge ready at {}",
        shared::BRIDGE_SHM_NAME
    );

    let mut bridge = shared::HvHvBridge::new();
    bridge.ready = 1;
    bridge.offsets_valid = 1;
    bridge.schema_ready = 1;

    let mut last_tick = Instant::now();

    while !bridge::should_shutdown() {
        // ~100 Hz
        if last_tick.elapsed() < Duration::from_millis(10) {
            thread::sleep(Duration::from_millis(1));
            continue;
        }
        last_tick = Instant::now();

        if !proc.is_alive() {
            eprintln!("[hvh-external] cs2 died; re-attaching");
            let pid = match wait_for_process(PROCESS_NAME, 10) {
                Some(p) => p,
                None => {
                    thread::sleep(Duration::from_secs(2));
                    continue;
                }
            };
            proc = Process::new(pid);
            off = resolve_with_fallback(&proc, &offsets_json, &last_json)?;
            bridge.offsets_valid = 1;
            continue;
        }

        let players = player::read_players(&proc, &off);
        bridge = bridge::build_frame(&players, &bridge);

        if bridge.tick % 50 == 0 {
            eprintln!(
                "[hvh-external] tick {} local_hp {} enemies {}",
                bridge.tick, bridge.local_health, bridge.enemy_count
            );
        }

        bridge::publish(&map, &bridge);
    }

    bridge::remove_bridge();
    eprintln!("[hvh-external] bye");
    Ok(())
}

fn resolve_with_fallback(
    proc: &Process,
    offsets_json: &std::path::Path,
    last_json: &std::path::Path,
) -> Result<OffsetsTable, Fatal> {
    match offsets::resolve(proc, offsets_json.to_str().unwrap_or("offsets.json")) {
        Ok(t) => Ok(t),
        Err(e) => {
            eprintln!("[hvh-external] offset resolution failed: {e}");
            eprintln!(
                "[hvh-external] falling back to last known-good {}",
                last_json.display()
            );
            if !last_json.exists() {
                return Err(Fatal::Offsets(e));
            }
            let text = std::fs::read_to_string(last_json)
                .map_err(|_| Fatal::Offsets("no fallback offsets.json".into()))?;
            serde_json::from_str::<OffsetsTable>(&text)
                .map_err(|_| Fatal::Offsets("corrupt fallback offsets.json".into()))
        }
    }
}

fn wait_for_process(name: &str, secs: u64) -> Option<i32> {
    let start = Instant::now();
    while start.elapsed() < Duration::from_secs(secs) {
        if let Some(p) = Process::find_pid(name) {
            return Some(p);
        }
        thread::sleep(Duration::from_secs(1));
    }
    None
}
