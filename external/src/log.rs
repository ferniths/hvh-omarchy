//! Minimal file-backed logger for beta instrumentation.
//!
//! Writes `[HH:MM:SS.mmm] <LEVEL> <msg>` lines to
//! $XDG_CONFIG_HOME/hvh/hvh_external.log (dirs created). One Mutex<File>,
//! one write+flush per line. A failed write is swallowed — the game
//! must never die because the log is full.

use std::cell::RefCell;
use std::fs;
use std::io::Write;
use std::path::PathBuf;
use std::sync::Mutex;
use std::time::{Duration, Instant, SystemTime};

static LOG: Mutex<Option<std::fs::File>> = Mutex::new(None);

fn log_path() -> PathBuf {
    if let Ok(xdg) = std::env::var("XDG_CONFIG_HOME") {
        if !xdg.is_empty() {
            return PathBuf::from(xdg).join("hvh").join("hvh_external.log");
        }
    }
    PathBuf::from(std::env::var("HOME").unwrap_or_else(|_| ".".into()))
        .join(".config")
        .join("hvh")
        .join("hvh_external.log")
}

/// Initialize (or re-open) the log file. Idempotent; safe to call once at
/// startup. The file handle is held for the process lifetime.
pub fn init() {
    let mut guard = LOG.lock().unwrap_or_else(|e| e.into_inner());
    if guard.is_some() {
        return;
    }
    let path = log_path();
    if let Some(parent) = path.parent() {
        let _ = fs::create_dir_all(parent);
    }
    match fs::OpenOptions::new().create(true).append(true).open(&path) {
        Ok(f) => {
            *guard = Some(f);
            if let Some(f) = guard.as_mut() {
                let _ = writeln!(f, "[hvh-external] log opened at {}", path.display());
                let _ = f.flush();
            }
        }
        Err(e) => {
            eprintln!("[hvh-external] could not open log {path:?}: {e}");
        }
    }
}

fn now_stamp() -> String {
    let secs = SystemTime::now()
        .duration_since(SystemTime::UNIX_EPOCH)
        .map(|d| d.as_secs())
        .unwrap_or(0);
    let ms = SystemTime::now()
        .duration_since(SystemTime::UNIX_EPOCH)
        .map(|d| d.subsec_millis())
        .unwrap_or(0);
    format!(
        "{:02}:{:02}:{:02}.{:03}",
        (secs % 86_400) / 3600,
        (secs % 3600) / 60,
        secs % 60,
        ms
    )
}

/// Write one log line. Never panics; a failed write is dropped.
pub fn log(level: &str, msg: &str) {
    let mut guard = match LOG.lock() {
        Ok(g) => g,
        Err(e) => {
            let _ = e;
            return;
        }
    };
    let Some(f) = guard.as_mut() else {
        return;
    };
    let _ = writeln!(f, "[{}] {} {}", now_stamp(), level, msg);
    let _ = f.flush();
}

pub fn info(msg: &str) {
    log("INFO", msg)
}

pub fn warn(msg: &str) {
    log("WARN", msg)
}

pub fn error(msg: &str) {
    log("ERROR", msg)
}

/// Call-site throttle: allows a log line at most once per `secs`.
/// Kept as plain per-call-site state (a `Throttle` instance) so no
/// global mutable state is needed on the hot path.
pub struct Throttle {
    last: RefCell<Option<Instant>>,
}

impl Throttle {
    pub const fn new() -> Self {
        Self { last: RefCell::new(None) }
    }

    /// Returns true if at least `secs` seconds have passed since the last
    /// allowed hit (or this is the first hit).
    pub fn allow(&self, secs: u64) -> bool {
        let now = Instant::now();
        match *self.last.borrow() {
            Some(last) => {
                let ok = now.duration_since(last) >= Duration::from_secs(secs);
                if ok {
                    *self.last.borrow_mut() = Some(now);
                }
                ok
            }
            None => {
                *self.last.borrow_mut() = Some(now);
                true
            }
        }
    }
}

impl Default for Throttle {
    fn default() -> Self {
        Self::new()
    }
}

/// Static-keyed throttle table for call sites that can't own long-lived
/// state (e.g. inside free functions in memory.rs). Keys are 0-31.
pub struct GlobalThrottles {
    times: RefCell<[Option<Instant>; 32]>,
}

impl GlobalThrottles {
    pub fn new() -> Self {
        Self {
            times: RefCell::new(std::array::from_fn(|_| None)),
        }
    }

    pub fn allow(&self, key: u32, secs: u64) -> bool {
        if key >= 32 {
            return true;
        }
        let now = Instant::now();
        let mut times = self.times.borrow_mut();
        match times[key as usize] {
            Some(last) => {
                let ok = now.duration_since(last) >= Duration::from_secs(secs);
                if ok {
                    times[key as usize] = Some(now);
                }
                ok
            }
            None => {
                times[key as usize] = Some(now);
                true
            }
        }
    }
}

impl Default for GlobalThrottles {
    fn default() -> Self {
        Self::new()
    }
}
