//! Process memory access for the external reader.
//!
//! Fast path: process_vm_readv (kernel copies in one step, no /proc/mem
//! page-cache traffic). Fallback: read_at on an open /proc/<pid>/mem fd,
//! used for module dumps (large sequential reads) where readv has no edge.
//!
//! Adapted from deadlocked's cheat/src/os/process.rs.

use crate::log::{GlobalThrottles, warn};
use bytemuck::Pod;
use std::fs::{File, OpenOptions, read_dir};
use std::io::{BufRead, BufReader};
use std::path::PathBuf;

thread_local! {
    static READ_FAILURE_THROTTLES: GlobalThrottles = GlobalThrottles::new();
}

/// Libraries whose combined ranges define the "valid data window". Reads
/// outside it are treated as corrupt — the caller must sanity-check.
const CS2_LIBS: &[&str] = &[
    "libclient.so",
    "libengine2.so",
    "libtier0.so",
    "libinputsystem.so",
    "libSDL3.so.0",
    "libschemasystem.so",
    "libvphysics2.so",
];

fn log_read_failure(throttle_key: u32, address: usize, length: usize, done: usize, r: libc::ssize_t) {
    let err = std::io::Error::last_os_error();
    let msg = format!(
        "process_vm_readv failed pid={} key={} addr={:#x} len={} done={} ret={} errno={} ({})",
        std::process::id(),
        throttle_key,
        address,
        length,
        done,
        r,
        err.raw_os_error().unwrap_or(-1),
        err
    );
    READ_FAILURE_THROTTLES.with(|t| {
        if t.allow(throttle_key, 2) {
            warn(&msg);
        }
    });
}

pub struct Process {
    pub pid: i32,
    file: File,
    pub path: PathBuf,
    pub data_range: (usize, usize), // (lo, hi) inclusive
    pub mem_error: Option<String>,
}

impl Process {
    pub fn new(pid: i32) -> Self {
        let mut mem_error = None;
        let file = OpenOptions::new()
            .read(true)
            .open(format!("/proc/{pid}/mem"))
            .unwrap_or_else(|e| {
                eprintln!("[hvh] failed to open /proc/{pid}/mem: {e}");
                mem_error = Some(e.to_string());
                OpenOptions::new().read(true).open("/dev/null").unwrap()
            });

        let mut ret = Self {
            pid,
            path: PathBuf::from(format!("/proc/{pid}")),
            file,
            data_range: (0, 0),
            mem_error,
        };

        // ponytail: 1MB guard band around each module covers RELRO/data
        // segments that live just outside the main mapping. Upgrade to
        // per-VMA ranges if you start reading heap-allocated data.
        let mut lo = usize::MAX;
        let mut hi = 0usize;
        for lib in CS2_LIBS {
            if let Some(base) = ret.module_base(lib) {
                let size = ret.module_size(base);
                lo = lo.min(base.saturating_sub(1_000_000));
                hi = hi.max(base + size + 1_000_000);
            }
        }
        ret.data_range = (lo, hi);
        ret
    }

    pub fn mem_error(&self) -> Option<&str> {
        self.mem_error.as_deref()
    }

    pub fn is_valid(&self) -> bool {
        self.path.exists() && self.pid > 0
    }

    /// Read one aligned value via process_vm_readv.
    #[cfg(unix)]
    pub fn read<T: Pod + Default>(&self, address: usize) -> T {
        let mut t = T::default();
        let buf = bytemuck::bytes_of_mut(&mut t);

        let mut done = 0usize;
        while done < buf.len() {
            // Advance both iovec pointers past what we've already copied so a
            // short read resumes at `done` instead of re-reading from 0.
            let local = libc::iovec {
                iov_base: buf[done..].as_mut_ptr() as *mut libc::c_void,
                iov_len: buf.len() - done,
            };
            let remote = libc::iovec {
                iov_base: (address + done) as *mut libc::c_void,
                iov_len: buf.len() - done,
            };
            let r = unsafe {
                libc::process_vm_readv(self.pid, &local, 1, &remote, 1, 0)
            };
            if r <= 0 {
                log_read_failure(
                    0,
                    address + done,
                    buf.len() - done,
                    done,
                    r,
                );
                break;
            }
            done += r as usize;
        }
        t
    }

    #[cfg(not(unix))]
    pub fn read<T: Pod + Default>(&self, address: usize) -> T {
        let _ = address;
        T::default()
    }

    #[cfg(unix)]
    pub fn read_vec(&self, address: usize, length: usize) -> Vec<u8> {
        let mut buf = vec![0u8; length];

        let mut done = 0usize;
        while done < buf.len() {
            let local = libc::iovec {
                iov_base: buf[done..].as_mut_ptr() as *mut libc::c_void,
                iov_len: buf.len() - done,
            };
            let remote = libc::iovec {
                iov_base: (address + done) as *mut libc::c_void,
                iov_len: buf.len() - done,
            };
            let r = unsafe {
                libc::process_vm_readv(self.pid, &local, 1, &remote, 1, 0)
            };
            if r <= 0 {
                log_read_failure(
                    1,
                    address + done,
                    buf.len() - done,
                    done,
                    r,
                );
                break;
            }
            done += r as usize;
        }
        buf
    }

    #[cfg(not(unix))]
    pub fn read_vec(&self, address: usize, length: usize) -> Vec<u8> {
        let _ = (address, length);
        vec![0u8; length]
    }

    /// Read a NUL-terminated string of at most `max` bytes.
    pub fn read_cstr(&self, address: usize, max: usize) -> String {
        let chunk = self.read_vec(address, max.min(1024));
        let len = chunk.iter().position(|&b| b == 0).unwrap_or(chunk.len());
        String::from_utf8(chunk[..len].to_vec()).unwrap_or_default()
    }

    /// Read a whole module's .text via the mem fd (sequential, large).
    #[cfg(unix)]
    pub fn dump_module(&self, address: usize) -> Vec<u8> {
        use std::os::unix::fs::AsRawFd;
        let size = self.module_size(address);
        let mut buf = vec![0u8; size];
        let got = unsafe {
            libc::pread(
                self.file.as_raw_fd(),
                buf.as_mut_ptr() as *mut libc::c_void,
                buf.len(),
                address as libc::off_t,
            )
        };
        if got > 0 {
            buf.truncate(got as usize);
        } else {
            buf.clear();
        }
        buf
    }

    #[cfg(not(unix))]
    pub fn dump_module(&self, address: usize) -> Vec<u8> {
        let _ = address;
        Vec::new()
    }

    /// Lowest r-* mapping of `name` in /proc/<pid>/maps.
    pub fn module_base(&self, module_name: &str) -> Option<usize> {
        let Ok(maps) = File::open(format!("/proc/{}/maps", self.pid)) else {
            return None;
        };
        for line in BufReader::new(maps).lines() {
            let Ok(line) = line else { continue };
            if !line.contains(module_name) {
                continue;
            }
            let Some((addr_range, rest)) = line.split_once(' ') else {
                continue;
            };
            let perms = rest.get(..3).unwrap_or("");
            if !perms.starts_with('r') {
                continue;
            }
            let Some((start, _end)) = addr_range.split_once('-') else {
                continue;
            };
            let Ok(address) = usize::from_str_radix(start, 16) else {
                continue;
            };
            eprintln!("[hvh] module {module_name} at {address:#X}");
            return Some(address);
        }
        None
    }

    /// Module file size from the ELF section-header table.
    pub fn module_size(&self, address: usize) -> usize {
        const SECTION_HEADER_OFFSET: usize = 0x28;
        const SECTION_HEADER_ENTRY_SIZE: usize = 0x3A;
        const SECTION_HEADER_NUM_ENTRIES: usize = 0x3C;

        let e_shoff = self.read::<usize>(address + SECTION_HEADER_OFFSET);
        let e_shentsize = self.read::<u16>(address + SECTION_HEADER_ENTRY_SIZE) as usize;
        let e_shnum = self.read::<u16>(address + SECTION_HEADER_NUM_ENTRIES) as usize;
        e_shoff + e_shentsize * e_shnum
    }

    /// Pattern scan inside a dumped module. Pattern = space-separated
    /// hex byte / '?' wildcard tokens.
    pub fn scan(&self, pattern: &str, base_address: usize) -> Option<usize> {
        let mut bytes: Vec<u8> = Vec::new();
        let mut mask: Vec<u8> = Vec::new();

        for token in pattern.split_whitespace() {
            if token == "?" || token == "??" {
                bytes.push(0);
                mask.push(0);
            } else if let Ok(b) = u8::from_str_radix(token, 16) {
                bytes.push(b);
                mask.push(0xFF);
            } else {
                eprintln!("[hvh] bad pattern token \"{token}\"");
            }
        }

        let module = self.dump_module(base_address);
        if module.len() < 500 || bytes.is_empty() {
            return None;
        }

        let pat = bytes.len();
        let stop = module.len() - pat;
        let mut i = 0usize;
        while i < stop {
            if module[i] != bytes[0] {
                i += 1;
                continue;
            }
            let mut j = 1;
            while j < pat && mask[j] == 0xFF && module[i + j] == bytes[j] {
                j += 1;
            }
            if j == pat {
                return Some(base_address + i);
            }
            i += 1;
        }
        None
    }

    /// Resolve a RIP-relative operand: *instr reads a 4-byte rel32 at
    /// `instr + offset`, returns instr + (insn_size) + rel32.
    pub fn get_relative_address(
        &self,
        instruction: usize,
        offset: usize,
        instruction_size: usize,
    ) -> usize {
        let rel: i32 = self.read(instruction + offset);
        instruction
            .wrapping_add(instruction_size)
            .wrapping_add(rel as usize)
    }

    /// Read a u32 from the dynamic section (DT_STRTAB=5 / DT_SYMTAB=6 /
    /// DT_DEBUG / DT_PLTRELSZ …) for a module.
    pub fn get_address_from_dynamic_section(
        &self,
        base_address: usize,
        tag: usize,
    ) -> Option<usize> {
        // Find the PT_DYNAMIC program header (p_type == 2).
        const PROGRAM_HEADER_OFFSET: usize = 0x20;
        const PROGRAM_HEADER_ENTRY_SIZE: usize = 0x36;
        const PROGRAM_HEADER_NUM_ENTRIES: usize = 0x38;

        let first_entry =
            self.read::<usize>(base_address + PROGRAM_HEADER_OFFSET) + base_address;
        let entry_size = self.read::<u16>(base_address + PROGRAM_HEADER_ENTRY_SIZE) as usize;
        let num = self.read::<u16>(base_address + PROGRAM_HEADER_NUM_ENTRIES) as usize;

        let mut dynamic_vaddr = 0usize;
        for i in 0..num {
            let entry = first_entry + i * entry_size;
            if self.read::<u32>(entry) as usize == 2 {
                // p_offset at +0x08
                dynamic_vaddr = self.read::<usize>(entry + 0x08);
                break;
            }
        }
        if dynamic_vaddr == 0 {
            return None;
        }
        // vaddr is file-virtual; add base for the runtime address.
        let dyn_vaddr = dynamic_vaddr + base_address;

        let reg = 8usize;
        let mut address = self.read::<usize>(dyn_vaddr + reg) + base_address;
        loop {
            let tag_value = self.read::<usize>(address);
            if tag_value == 0 {
                break;
            }
            if tag_value == tag {
                return Some(self.read(address + reg));
            }
            address += reg * 2;
        }
        None
    }

    /// Find an exported symbol in a module's dynamic symbol table.
    pub fn get_module_export(&self, base_address: usize, export_name: &str) -> Option<usize> {
        let string_table = self.get_address_from_dynamic_section(base_address, 5)?;
        let mut symbol_table = self.get_address_from_dynamic_section(base_address, 6)?;
        symbol_table += 0x18; // skip dynsym[0] (null)

        loop {
            let st_name = self.read::<u32>(symbol_table);
            if st_name == 0 {
                break;
            }
            let name = self.read_cstr(string_table + st_name as usize, 256);
            if name == export_name {
                return Some(self.read::<usize>(symbol_table + 0x08) + base_address);
            }
            symbol_table += 0x18;
        }
        None
    }

    #[cfg(unix)]
    pub fn is_alive(&self) -> bool {
        unsafe { libc::kill(self.pid, 0) == 0 }
    }

    #[cfg(not(unix))]
    pub fn is_alive(&self) -> bool {
        true
    }

    /// Scan /proc for a process whose comm matches `name`.
    pub fn find_pid(name: &str) -> Option<i32> {
        let Ok(dir) = read_dir("/proc") else {
            return None;
        };
        for entry in dir.flatten() {
            let pid_str = entry.file_name().to_string_lossy().to_string();
            if !pid_str.chars().all(|c| c.is_ascii_digit()) {
                continue;
            }
            let Ok(comm) = std::fs::read_to_string(format!("/proc/{pid_str}/comm")) else {
                continue;
            };
            let comm = comm.trim();
            if comm == name || comm.ends_with(&format!("/{name}")) {
                return pid_str.parse().ok();
            }
        }
        None
    }
}
