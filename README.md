# hvh-omarchy — CS2 HvH cheat for Omarchy Linux

A two-part hybrid: a **C++ internal shared lib** (`libhvh.so`) that gets
`dlopen`'d into the running cs2 process and hooks the usercmd
consumer + the Vulkan present path, and a **Rust external** (`hvh-external`)
that reads cs2's memory out-of-process via `process_vm_readv` and
publishes a fixed-layout frame to `/dev/shm/hvh_bridge`.

```
┌────────────────────┐  /dev/shm/hvh_bridge  ┌────────────────────┐
│  hvh-external      │ ─────────────────────▶ │  cs2 (libcs2.so)   │
│  (Rust, reads     │   (single writer →     │  + libhvh.so       │
│   cs2 memory)     │    single reader)      │  (internal hooks)  │
└────────────────────┘                       └────────────────────┘
```

The internal never reads cs2 memory itself for the enemy feed — that
work is the external's job (clean process boundary, no kernel-module
surface). The internal owns the per-tick decision pipeline (resolver →
ragebot → antiaim → exploits → trigger) and the rendering (menu + ESP
on the game's own swapchain, so Hyprland never sees a second window).

## Layout

```
hvh-omarchy/
├─ Cargo.toml / CMakeLists.txt     build defs
├─ shared/                         cross-language bridge + config types
├─ external/                       Rust external reader (main loop)
├─ internal/
│  ├─ include/                    headers
│  │  ├─ bridge.hpp              C++ mirror of the Rust bridge (byte-exact)
│  │  ├─ offsets.hpp             offset / signature table
│  │  ├─ usercmd_ref.hpp        UserCmdRef + silent-aim writer
│  │  ├─ logger.hpp / menu.hpp
│  │  ├─ core/                   settings, config, math, style
│  │  └─ features/               ragebot, antiaim, resolver, exploits,
│  │                             esp, trigger
│  └─ src/
│     ├─ core/                   main (lib entry), bridge, logger,
│     │                          offsets, settings, config
│     ├─ hooks/                  funchook install (createmove, vulkan)
│     ├─ features/               the HvH feature implementations
│     └─ menu/                   Dear ImGui menu + style
├─ third_party/                    vendored imgui + funchook + distorm
├─ tools/hvh-inject.c             ptrace + dlopen injector
├─ inject.sh / refresh_offsets.sh
└─ offsets/offsets.json           offset fallback table
```

## Prereqs (Omarchy / Arch)

Fast path — one-shot bootstrap (installs deps, builds everything, prints
the runbook):

```
./setup.sh
```

Manual path:

```
sudo pacman -S base-devel cmake vulkan-headers vulkan-icd-loader \
    sdl3 rustup gdb git
```

- **Vulkan loader + an ICD** (mesa or nvidia) — the internal creates a
  fake instance/device to look up the driver's device-proc addresses,
  then hooks the game's `vkQueuePresentKHR`.
- **SDL3** — the menu's input backend.
- `third_party/` is vendored in-tree (imgui, funchook, distorm) so the
  build has no network step. CMake globs `third_party/**/*.c/.cpp`.

## Build

```
# external (Rust)
cargo build --release            # → target/release/hvh-external

# internal (C++)
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel   # → build/libhvh.so + build/hvh-inject
```

(Or `./setup.sh` to do both + the dependency install in one shot.)

Re-glob note: CMake only re-globs sources when CMake re-runs. Adding a
new `.cpp` under `internal/src/` without touching CMakeLists requires a
`cmake -S . -B build` first.

## Menu preview (no game needed)

Want to see the menu before the first inject? There's a standalone target
that renders the real `menu.cpp` + `style.cpp` in its own SDL3+Vulkan
window against a fake bridge (3 animated enemies, drifting AA yaws) —
same controls, same look, no cs2, no shm file:

```
cmake --build build --target menu-preview
./build/menu-preview
```

INSERT toggles the menu, F9 panic-off, B anti-aim, TAB walks the tabs.
Needs a Vulkan ICD + SDL3 (already in the prereq list above).

## Offsets

CS2 updates shift the build-gated signatures. Two independent tables:

1. **External's** — `offsets/offsets.json` (the schema-walk fallback
   table) + a live schema walk in `external/src/offsets.rs`. Re-dump
   with `refresh_offsets.sh` when the schema walk stops landing.
2. **Internal's** — the GlobalVars / usercmd-consumer signatures in
   `internal/src/core/offsets.cpp`. When the pattern is stale,
   `offsets::resolve()` returns false and the lib runs in **degraded
   mode**: the bridge still works, the hooks just don't install. Log
   line: `offsets: GlobalVars pattern not found`.

## Run

```
# 1. external (publishes the bridge)
./target/release/hvh-external &

# 2. start cs2 normally

# 3. inject the internal (as the cs2 user, or root)
sudo ./build/hvh-inject <cs2-pid> ./build/libhvh.so

# ...or the one-shot orchestrator:
./inject.sh            # starts the external if needed, waits for the
                      # bridge, then injects via the ptrace path
./inject.sh --gdb     # gdb fallback if the trampoline won't land
```

`hvh-inject` attaches via `PTRACE_ATTACH`, writes a 28-byte x86-64
thunk + the `.so` path into the target's rwx scratch page, redirects RIP
to the thunk, resumes, and detaches. The thunk `call`s the target's own
`dlopen` — the `.so`'s `__attribute__((constructor))` runs in the
target and does the real init. TracerPid clears on detach.

## Keybinds (defaults, rebindable in Misc)

| key | action |
| --- | ------ |
| `INSERT` | toggle the menu |
| `F9`     | panic-safe-off (rage / AA / resolver / exploits off; ESP + trigger stay up) |
| `B`      | anti-aim on/off |

## Config

`$XDG_CONFIG_HOME/hvh/configs/<name>.json` (or `~/.config/hvh/configs/`).
The JSON is flat and shared by both sides: the C++ menu saves/loads it
(`config::save/load`), the Rust external reads it. The last-saved name
is tracked in a `last` pointer file; `config::load_last()` runs at lib
startup.

## Bridge layout (byte-exact across C++/Rust)

`HvHvBridge` = `0x38 + 64*0x98 + 8*3 + 12 + 8*16` = **9952 bytes**,
`EnemyEntry` = **0x98**, 8-aligned. Both sides use **natural C
alignment** (Rust `#[repr(C)]`, C++ plain struct — *not* `packed`).
The Rust side ships a layout test (`shared/src/bridge.rs`) that
`cargo test` enforces; a C++ mirror is verified by the standalone
`sz2` check in the build notes. `BRIDGE_MAGIC = 0x48564831` ('HVH1'),
`BRIDGE_VERSION = 1` on both sides.

## What runs where, per tick

The usercmd consumer (hooked by funchook) drives this pipeline, in
order, on the game's usercmd thread:

```
resolver::run   → pick each enemy's real yaw (parity / brute / shot)
ragebot::run    → pick a target, write silent-aim angles
antiaim::run    → write the fake wire angle (desync) or hold real on-shot
exploits::run   → tickbase claim (double-tap / backtrack / quick-peek)
trigger::run    → crosshair fire
apply_silent_aim→ publish the silent-aim wire angles only when a shot
```

The Vulkan present hook (on the render thread) drives:

```
menu::render    → ImGui menu (keybinds, tabs, AA visualizer, config)
esp::render     → enemy boxes on the game's swapchain
```

## Notes

- The ESP world→screen is an approximation (local viewangles + a fixed
  90° FOV); the upgrade path is feeding a real view-proj matrix from the
  SDK.
- The ragebot's autowall is a coarse visible-gate, not a full bullet
  tracer; the triggerbot's radius is a yaw + pitch cone.
- The double-tap claim arithmetic is simplified to the bridge's
  `local_tickbase`; the full input-history protobuf claim is not carried
  across the shared-memory bridge.
