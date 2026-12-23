#!/usr/bin/env bash
# inject.sh — orchestration for the HvH internal injection.
#
# Steps:
#   1. Ensure the Rust external is running (starts it with nohup if absent).
#   2. Wait for /dev/shm/hvh_bridge to appear (the external creates it).
#   3. Inject libhvh.so into cs2. Two paths:
#        Path A (default): ptrace dlopen via tools/hvh-inject
#        Path B (--gdb):   gdb -batch dlopen, leaves TracerPid visible
#                          during the call
#
# Usage:
#   ./inject.sh            # default: ptrace injector
#   ./inject.sh --gdb      # gdb fallback
#   ./inject.sh --no-external   # don't start the external, assume it's up
#
# Keybinds (defaults, rebindable in the menu's Misc tab):
#   menu key = INSERT   panic key = F9   antiaim toggle = B
#
# Prereqs:
#   - built libhvh.so at build/libhvh.so
#   - built hvh-inject at build/hvh-inject
#   - the cs2 process running as the invoking user (or use sudo)

set -euo pipefail

REPO="$(cd "$(dirname "$0")" && pwd)"
LIB="$REPO/build/libhvh.so"
INJECTOR="$REPO/build/hvh-inject"
EXTERNAL_BIN="$REPO/target/release/hvh-external"

USE_GDB=0
SKIP_EXTERNAL=0

for arg in "$@"; do
    case "$arg" in
        --gdb) USE_GDB=1 ;;
        --no-external) SKIP_EXTERNAL=1 ;;
        *) echo "unknown flag: $arg" >&2; exit 2 ;;
    esac
done

# --- preflight -----------------------------------------------------------
if [[ ! -f "$LIB" ]]; then
    echo "missing $LIB — build the internal first (cmake --build build)" >&2
    exit 1
fi

if [[ $USE_GDB -eq 0 && ! -x "$INJECTOR" ]]; then
    echo "missing $INJECTOR — build the injector (cmake --build build)" >&2
    echo "or pass --gdb to use the gdb fallback" >&2
    exit 1
fi

# --- external -------------------------------------------------------------
if [[ $SKIP_EXTERNAL -eq 0 ]]; then
    if pgrep -f 'hvh-external' > /dev/null 2>&1; then
        echo "external already running (pid $(pidof hvh-external | head -n1))"
    else
        if [[ ! -x "$EXTERNAL_BIN" ]]; then
            echo "missing $EXTERNAL_BIN — build the external (cargo build --release)" >&2
            exit 1
        fi
        echo "starting hvh-external in background..."
        # No positional arg: main.rs treats it as config_dir, and PROCESS_NAME
        # is already the const "cs2" inside the binary. Passing it here would
        # create a stray ./cs2/ directory and park last.json in the wrong place.
        nohup "$EXTERNAL_BIN" >/tmp/hvh-external.log 2>&1 &
        sleep 0.5
    fi
fi

# --- wait for the bridge --------------------------------------------------
echo "waiting for /dev/shm/hvh_bridge..."
for i in $(seq 1 100); do
    if [[ -e /dev/shm/hvh_bridge ]]; then
        echo "bridge up after ${i}00 ms"
        break
    fi
    sleep 0.1
    if [[ $i -eq 100 ]]; then
        echo "bridge never appeared — is the external alive?" >&2
        exit 1
    fi
done

# --- locate cs2 -------------------------------------------------------------
CS2_PID="$(pidof cs2 || true)"
if [[ -z "$CS2_PID" ]]; then
    echo "no cs2 process found (pidof cs2 returned nothing)" >&2
    exit 1
fi
echo "target: cs2 pid=$CS2_PID"

# --- inject -----------------------------------------------------------------
if [[ $USE_GDB -eq 1 ]]; then
    # GDB fallback: dlopen via a single gdb -batch. TracerPid is visible in
    # /proc/<pid>/status during the call; the game sees it.
    echo "gdb injecting..."
    rc=0
    sudo gdb -batch-silent -p "$CS2_PID" \
        -ex "call (void*)dlopen(\"$LIB\", 2)" \
        -ex detach \
        -ex quit || rc=$?
else
    # Default: ptrace injector.
    echo "injecting via hvh-inject..."
    # Run the injector as the cs2 owner. If we are root, that's the user;
    # otherwise sudo is required. `|| rc=$?` because set -e would otherwise
    # exit here and the failure report below would never print.
    rc=0
    if [[ $EUID -eq 0 ]]; then
        "$INJECTOR" "$CS2_PID" "$LIB" || rc=$?
    else
        sudo "$INJECTOR" "$CS2_PID" "$LIB" || rc=$?
    fi
fi

if [[ $rc -eq 0 ]]; then
    echo "injection complete. libhvh.so is running inside cs2."
    echo "menu key: INSERT  |  panic key: F9  |  antiaim key: B"
else
    echo "injection failed (rc=$rc)" >&2
fi
exit $rc
