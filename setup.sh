#!/usr/bin/env bash
# setup.sh — one-shot bootstrap for a fresh Omarchy/Arch box.
#
# What it does, in order:
#   1. Installs build dependencies (pacman; prompts for sudo once).
#   2. Builds the Rust external (cargo build --release).
#   3. Builds the internal lib + injector (cmake + make).
#   4. Verifies every artifact landed where inject.sh expects it.
#   5. Prints the exact next-steps runbook.
#
# Usage:
#   ./setup.sh              # full bootstrap
#   ./setup.sh --no-deps    # skip pacman (deps already installed)
#
# After setup, the loop is:
#   1. start cs2
#   2. ./refresh_offsets.sh     # once per game update, needs cs2 running
#   3. ./inject.sh              # injects libhvh.so, starts the external
#   4. INSERT opens the menu, F9 panics (kills all cheats), B toggles AA

set -euo pipefail

REPO="$(cd "$(dirname "$0")" && pwd)"
cd "$REPO"

SKIP_DEPS=0
for arg in "$@"; do
    case "$arg" in
        --no-deps) SKIP_DEPS=1 ;;
        *) echo "unknown flag: $arg" >&2; exit 2 ;;
    esac
done

banner() { printf '\n\033[1m== %s ==\033[0m\n' "$1"; }
ok()     { printf '  \033[32mok\033[0m  %s\n' "$1"; }
die()    { printf '  \033[31mfail\033[0m %s\n' "$1" >&2; exit 1; }

# --- 1. dependencies ------------------------------------------------------
if [[ $SKIP_DEPS -eq 0 ]]; then
    banner "1/4 installing build dependencies (pacman)"
    # sdl3: the menu input backend; vulkan-headers + vulkan-icd-loader: the
    # overlay hook (Arch names the loader package vulkan-icd-loader, not
    # vulkan-loader — the latter doesn't exist in any Arch repo);
    # the rest is the standard toolchain + rust.
    sudo pacman -S --needed --noconfirm \
        base-devel cmake rustup vulkan-headers vulkan-icd-loader sdl3 gdb || \
        die "pacman failed — install manually: base-devel cmake rustup vulkan-headers vulkan-icd-loader sdl3 gdb"
    # rustup ships without a default toolchain on some setups.
    if ! command -v cargo >/dev/null 2>&1; then
        rustup toolchain install stable >/dev/null
        rustup default stable >/dev/null
    fi
    ok "dependencies present"
else
    banner "1/4 skipping dependency install (--no-deps)"
fi

for tool in cargo cmake g++ gcc; do
    command -v "$tool" >/dev/null 2>&1 || die "missing $tool"
done
ok "toolchain verified"

# --- 2. external ----------------------------------------------------------
banner "2/4 building hvh-external (rust)"
cargo build --release
[[ -x target/release/hvh-external ]] || die "cargo did not produce target/release/hvh-external"
ok "external: target/release/hvh-external"

# --- 3. internal + injector ------------------------------------------------
banner "3/4 building libhvh.so + hvh-inject (cmake)"
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build build --parallel
[[ -f build/libhvh.so ]] || die "cmake did not produce build/libhvh.so"
ok "internal: build/libhvh.so"
[[ -x build/hvh-inject ]] || die "cmake did not produce build/hvh-inject"
ok "injector: build/hvh-inject"

# --- 4. verify ------------------------------------------------------------
banner "4/4 verifying layout"
missing=0
for f in inject.sh refresh_offsets.sh offsets/offsets.json build/libhvh.so build/hvh-inject target/release/hvh-external; do
    if [[ -e "$f" ]]; then ok "$f"; else echo "  !! missing $f"; missing=1; fi
done
[[ $missing -eq 0 ]] || die "some artifacts are missing — see above"

# --- 5. runbook -----------------------------------------------------------
banner "setup complete — runbook"
cat <<'EOF'

  1. start cs2 (leave it running)

  2. refresh offsets — once per game update:
       ./refresh_offsets.sh
     (resolves live schema against the running game, writes
      offsets/offsets.json — without this the external runs on
      placeholder offsets and enemy data is zero)

  3. inject:
       ./inject.sh
     (starts the external if it isn't up, waits for /dev/shm/hvh_bridge,
      injects libhvh.so into cs2 via ptrace — no gdb, no TracerPid after)

  4. in-game keys (defaults, rebindable in the menu):
       INSERT  open/close the menu
       F9      panic — instantly disable everything
       B       toggle anti-aim

  5. logs after a session (if anything looks wrong):
       grep -E '\[E\]|\[\!\]' ~/.config/hvh/hvh_internal.log
       grep -E '\[E\]|\[\!\]' ~/.config/hvh/hvh_external.log
     full runbook: docs/beta-test-logging.md

  6. if injection fails: ./inject.sh --gdb   (gdb fallback)

EOF
