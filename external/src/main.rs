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
mod log;
mod memory;
mod offsets;
mod player;

use memory::Process;
use offsets::OffsetsTable;
use std::path::{Path, PathBuf};
use std::thread;
use std::time::{Duration, Instant};
use thiserror::Error;

const PROCESS_NAME: &str = "cs2";

/// The canonical offsets table lives at <repo>/offsets/offsets.json. Resolve
/// it from the executable's location (target/release/hvh-external -> repo
/// root) rather than the caller's CWD, so ./inject.sh and
/// ./refresh_offsets.sh always agree on the same file, no matter which
/// directory they are launched from.
fn repo_offsets_path() -> PathBuf {
    if let Ok(exe) = std::env::current_exe() {
        // .../target/release/hvh-external -> .../target/release -> .../target -> repo
        if let Some(root) = exe.ancestors().nth(3) {
            let p = root.join("offsets").join("offsets.json");
            if p.is_file() {
                return p;
            }
        }
    }
    Path::new("offsets").join("offsets.json").into()
}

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
    log::init();

    let args: Vec<String> = std::env::args().skip(1).collect();

    // Hidden maintenance flag: resolve offsets against a running pid and
    // print the table as JSON to stdout. Used by refresh_offsets.sh.
    if args.iter().any(|a| a == "--dump-offsets") {
        let pid_str = args
            .iter()
            .find(|a| *a != "--dump-offsets" && a.chars().all(|c| c.is_ascii_digit()))
            .map(|s| s.clone())
            .unwrap_or_else(|| {
                match Process::find_pid(PROCESS_NAME) {
                    Some(p) => p.to_string(),
                    None => {
                        eprintln!("no cs2 pid given and none running");
                        std::process::exit(1);
                    }
                }
            });
        let pid: i32 = pid_str
            .parse()
            .map_err(|_| Fatal::Offsets("bad pid".into()))?;
        let proc = Process::new(pid);
        let off = offsets::resolve(&proc, repo_offsets_path().to_str().unwrap_or("offsets/offsets.json"))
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

    log::info(&format!("hvh-external starting, config dir: {:?}", config_dir.display()));

    // Wait for cs2 to appear.
    let pid = wait_for_process(PROCESS_NAME, 30);
    let Some(pid) = pid else {
        log::error(&format!("{PROCESS_NAME} not found; aborting"));
        return Err(Fatal::NoProcess);
    };
    log::info(&format!("attached pid {pid}"));

    let mut proc = Process::new(pid);
    if proc.mem_error().is_some() {
        return Err(Fatal::Offsets(
            proc.mem_error().unwrap_or("mem access error").into(),
        ));
    }

    log::info(&format!("shm path: {}", shared::BRIDGE_SHM_NAME));
    log::info(&format!("bridge size: {} bytes", std::mem::size_of::<shared::HvHvBridge>()));

    let offsets_json = repo_offsets_path();
    let last_json = config_dir.join("last.json");
    let mut off = resolve_with_fallback(&proc, &offsets_json, &last_json)?;
    log::info(&format!("offsets resolved (version {})", off.version));

    // Persist the working table so the next run can fall back to it.
    if let Ok(json) = serde_json::to_string_pretty(&off) {
        let _ = std::fs::write(&last_json, json);
    }

    let mut map = bridge::open_bridge()?;
    log::info(&format!("bridge ready at {}", shared::BRIDGE_SHM_NAME));

    let mut bridge = shared::HvHvBridge::new();
    bridge.ready = 1;
    bridge.offsets_valid = 1;
    bridge.schema_ready = 1;

    let mut last_tick = Instant::now();
    let mut last_heartbeat = Instant::now();
    let mut tick_count = 0u32;
    let mut last_local_tickbase = 0u32;
    let mut last_enemy_count = 0u32;
    let mut last_readv_batch_ms = 0u64;

    while !bridge::should_shutdown() {
        // ~100 Hz
        if last_tick.elapsed() < Duration::from_millis(10) {
            thread::sleep(Duration::from_millis(1));
            continue;
        }
        last_tick = Instant::now();
        tick_count += 1;

        if !proc.is_alive() {
            log::warn("cs2 died; re-attaching");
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

        let read_start = Instant::now();
        let players = player::read_players(&proc, &off);
        let read_ms = read_start.elapsed().as_millis() as u64;
        last_readv_batch_ms = read_ms;

        bridge = bridge::build_frame(&players, &bridge);
        last_local_tickbase = bridge.local_tickbase;
        last_enemy_count = bridge.enemy_count;

        // Heartbeat every 30s: tick count, enemy_count, last local_tickbase,
        // ms since last successful readv batch.
        if last_heartbeat.elapsed() >= Duration::from_secs(30) {
            log::info(&format!(
                "heartbeat: tick={} enemy_count={} local_tickbase={} last_readv_batch_ms={}",
                tick_count, last_enemy_count, last_local_tickbase, last_readv_batch_ms
            ));
            last_heartbeat = Instant::now();
        }

        bridge::publish(&mut map, &bridge);
    }

    bridge::remove_bridge();
    log::info("bye");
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
            log::error(&format!("offset resolution failed: {e}"));
            log::info(&format!(
                "falling back to last known-good {}",
                last_json.display()
            ));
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
