#!/usr/bin/env bash
# refresh_offsets.sh — re-resolve cs2 offsets and rewrite the fallback table.
#
# What it does:
#   1. Invokes the Rust external in --dump-offsets mode, which resolves the
#      live schema against the running cs2 and prints a JSON Offsets table.
#   2. Pipes that JSON into offsets/offsets.json (the bundled fallback the
#      external falls back to when a live resolve fails after a game update).
#
# The external's flag:
#   hvh-external --dump-offsets [json-out]
# prints the resolved Offsets (the same struct the external's offsets.rs
# fills) as a JSON document, keyed exactly the way the fallback table
# expects. This script just captures stdout.
#
# Usage:
#   ./refresh_offsets.sh            # dump against running cs2, write offsets/offsets.json
#   ./refresh_offsets.sh -o /tmp/o.json
#
# Prereq: cs2 is running and the external can read it (same user or root).
set -euo pipefail

REPO="$(cd "$(dirname "$0")" && pwd)"
EXTERNAL="$REPO/target/release/hvh-external"
OUT="$REPO/offsets/offsets.json"

while getopts "o:" c; do
    case "$c" in
        o) OUT="$OPTARG" ;;
        *) echo "usage: $0 [-o out.json]" >&2; exit 2 ;;
    esac
done

if [[ ! -x "$EXTERNAL" ]]; then
    echo "missing $EXTERNAL — build the external first (cargo build --release)" >&2
    exit 1
fi

if ! pidof cs2 > /dev/null 2>&1; then
    echo "cs2 is not running; cannot resolve live offsets." >&2
    exit 1
fi

echo "resolving offsets against cs2 pid=$(pidof cs2 | head -n1)..."
# --dump-offsets prints the JSON to stdout; redirect it into a temp file,
# validate it is non-empty, then atomically replace the bundled table.
TMP="$(mktemp)"
if ! "$EXTERNAL" cs2 --dump-offsets > "$TMP"; then
    echo "external failed to resolve offsets (game updated? build mismatch?)" >&2
    rm -f "$TMP"
    exit 1
fi

if [[ ! -s "$TMP" ]]; then
    echo "external produced no output; nothing to write." >&2
    rm -f "$TMP"
    exit 1
fi

# Quick sanity: the dump must be a JSON object. Grep for the first brace.
if ! head -c 1 "$TMP" | grep -q '{'; then
    echo "unexpected output (not JSON); refusing to overwrite $OUT" >&2
    rm -f "$TMP"
    exit 1
fi

mkdir -p "$(dirname "$OUT")"
mv "$TMP" "$OUT"
echo "wrote $OUT"
