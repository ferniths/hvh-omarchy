# Beta-test logging runbook

First live test: what to watch, where, and what each line means. The whole
point of this pass is that **if something is broken, it is named in a log
line, with a timestamp, in a file you can grep after the round.**

## Where the logs land

| log | path | writer |
|---|---|---|
| internal | `$XDG_CONFIG_HOME/hvh/hvh_internal.log` | `libhvh.so` (`hvh::logger`) |
| external | `$XDG_CONFIG_HOME/hvh/hvh_external.log` | `hvh-external` |

Default dir on Omarchy is `~/.config/hvh/`. Both files are append-only,
timestamped `[HH:MM:SS.mmm]`, one line per event.

## Line grammar

```
[21:44:03.118] [!] bridge: bad magic 0x00000000 or version 0   <-- WARN
[21:44:03.118] [E]  offsets: GlobalVars pattern not found      <-- ERROR
[21:44:05.224] [i]  createmove: hook live cmd=0x... ready=1   <-- INFO
```

- `[!]` = warning (something degraded, still running)
- `[E]` = error (something failed, expect broken behavior)
- no tag = info
- Every hot-path line is **throttled** (see intervals in each section); a
  silent gap means the throttle is working, not that it stopped.

## Read order after a test session

1. **External heartbeat** — the external logs a heartbeat every 30s:
   tick count, enemy_count, last local_tickbase, ms since last readv.
   If heartbeats stop, the external is dead/stuck — check `dmesg` and the
   external log for the last `[E]`.

2. **Offset source** — external logs which offset source it used.
   `offsets: no usable offset source — running with defaults` means
   `offsets/offsets.json` was the all-zero placeholder (the known gap).
   Entity reads will be zero until `refresh_offsets.sh` runs live.

3. **Bridge bring-up** — internal logs `bridge: mapped 0x...` once. If you
   see repeated `bridge: no /dev/shm/hvh_bridge, using fallback`, the
   external never created the shm file; the internal is running blind on
   the zeroed fallback.

4. **Usercmd path** — internal logs once: `createmove: proto usercmd live`
   (the real protobuf surface is up) or `createmove: running on degraded
   (offset) usercmd path`. The first is the intended state; the second is
   the documented fallback.

5. **Schema layer** — internal warns `schema layer offline; entity offsets
   degraded` every 10s while the schema pattern is not dumped. Expected
   right now; it clears when the pattern is filled on Omarchy.

## Grep cheat-sheet (run after the session)

```sh
cd $XDG_CONFIG_HOME/hvh   # ~/.config/hvh

# Everything that went wrong, in time order:
grep -E '\[E\]|\[\!\]' hvh_internal.log hvh_external.log

# Is the external stuck? last 5 heartbeats:
grep heartbeat hvh_external.log | tail -5

# Is the usercmd path the good one?
grep 'proto usercmd live\|degraded' hvh_internal.log | head -3

# Did nospread stay degraded?
grep 'spread: patterns not live' hvh_internal.log | head -3

# Half-fed enemies (pos zero, health nonzero) — the known player.rs gap:
grep 'pos/vel zero' hvh_external.log | head
```

## Known-benign lines (do NOT chase these)

- `schema layer offline` — pattern not dumped yet. Benign until you dump it.
- `spread: patterns not live; nospread degraded to roll-zero` — same. Benign;
  nospread still does the roll-zero fallback.
- `offsets: no usable offset source` — `offsets.json` placeholder. Benign
  until `refresh_offsets.sh` runs against live cs2.
- `pos/vel zero` enemy warnings — the documented player.rs gap. Confirms the
  bridge is half-fed; the external fills health/armor/team but not pos/vel
  yet.

## Things that ARE bugs (chase these)

- `bridge: bad magic 0x00000000` *after* the first `mapped` line → the
  external's write is not landing (wrong size, or the shm file was recreated
  out from under the internal's mmap).
- `createmove: torn/zero usercmd` warnings → `build_usercmd_ref` is reading
  a usercmd whose viewangles are all zero while the bridge says ready. That
  is the #1 silent-aim breaker; it means the usercmd pointer is stale.
- `readv failed` errors in the external that *don't* stop → the cs2 process
  changed its mapping (re-launch, or the game updated mid-session).
- `ready 0→1` never happens in the external log → the external is up but
  never publishing a valid frame; the internal will sit on the fallback.
- Any `[E]` in the internal log with no matching `[E] in the external →
  the internal resolved something the external can't see (offset drift).

## What to hand back to O after the test

1. Both `.log` files (they're small — throttled, KB-scale even for a long
   session).
2. The output of the grep cheat-sheet above, if you run it.
3. `dmesg | tail -50` if the external ever died.
4. A one-line "did the game crash / did the overlay show up / did shots
   land" so O can correlate log state vs. observed behavior.

That's the whole beta loop: run, grep, hand back the two logs + dmesg, and
the breakage is already named.
