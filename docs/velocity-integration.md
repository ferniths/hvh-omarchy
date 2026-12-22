# Velocity integration plan

Adopts what from [wubly/velocity](https://github.com/wubly/velocity) maps onto our
architecture, and what it doesn't. The full mining report lives in
`velocity-mining.md` at the project root.

## What we port

### 1. Schema-system field resolution (kills documented gap #2)

Their `systems/impl/schemas.cpp`: `SchemaSystem_001` vfunc 13 (type scope) →
vfunc 2 (find class) → field table at `class_info + 0x30` (0x20-byte entries,
name ptr at +0, byte offset at +0x10) matched by FNV1a name hash. Entity
offsets never break on a game update — only the schema vtable indices and
stable field-name hashes matter.

We mirror this in `internal/src/core/schema.cpp` +
`internal/include/schema.hpp`. The schema-system vtable base and the two
vfunc indices are pattern-resolved in `offsets.cpp` and stored as inline
globals (`schema_system`, `schema_vfunc_type_scope = 13`,
`schema_vfunc_find_class = 2`), same pattern style as the existing
GlobalVars rip pattern. `resolve()` returns false (degraded mode) if the
pattern misses — the lib still works, just without entity-field offsets.

### 2. CS2 usercmd protobuf surface (kills documented gap #3)

Their `utilities/proto/proto.hpp` + `proto.cpp` are the exact Source 2
protobuf wire layout for `C_UserCmd`: `base_usercmd_pb`, `input_history_entry`,
`subtick_move_step`. Ported to `internal/include/usercmd_proto.hpp` with
working accessors (velocity's own accessors are split across
`proto.cpp`/`proto.hpp` with has-bit fiddling; we flatten to the minimum
that's correct for what we write — the wire layout is the contract, not
the accessor ceremony).

`usercmd_ref.hpp` gains the real `force_no_spread` (spread-seed brute
force, see #3) and `apply_backtrack`/`apply_doubletap` writing into the
protobuf fields instead of the bridge's tickbase claim approximation.

### 3. Spread-seed brute-force nospread

Their `shared::find_spread_correction`: 720-iteration pitch sweep. For each
half-degree, compute the spread seed (`get_tick_view_angles`), run
`weapon_calculate_spread`, and return the adjusted angle whose seed matches
the sweep seed. Needs two pattern-resolved functions
(`get_tick_view_angles`, `weapon_calculate_spread`) + the weapon's
accuracy/spread/recoil-incon/item-def fields (schema-resolved). Wired into
`usercmd_ref::force_no_spread` replacing the no-op.

### 4. Lagcomp record shape

Their `record::setup` (rewrite abs origin/rotation → force animgraph
re-eval → snapshot bone cache → restore) + `record_trace_scope` RAII. The
*shape* is portable; the bone-cache read itself (`CSkeletonInstance
::m_modelState + 0x80`) and the two force-reeval vfunc patterns are
Linux-verify-only, so we add the record struct + RAII scope to
`exploits.hpp`/`.cpp` now and keep the bone read behind the same
pattern-gated degraded-mode path as everything else. No behavior change
until the patterns are dumped on Omarchy.

## What we deliberately don't port

- **Anti-aim**: velocity's is weaker than our spec — face-away-only, no
  desync/spin/jitter/fakelag, no animgraph writes. We keep ours. Two
  refinements fold into `antiaim.cpp`:
  - `correct_movement` — re-project the player's movement intent into the
    rotated frame so the fake yaw doesn't change where they move.
  - backstab-avoidance — face the nearest knife enemy within 350u.
- **Prediction loop** (`prediction.cpp`): conceptually portable
  (Source 2 cross-platform) but the `CVMPGlobalVars` offsets are
  Linux-verify-only and it's only needed for autostop stop-ticks
  quality. Defer until the core loop runs.
- **DX11/xdraw/VMProtect/inline-syscall**: Windows-detection noise; we're
  Vulkan + ImGui on Linux.
- **RC4 rpack / xorstr / VAC hooks**: not applicable.

## Files touched

| file | change |
|---|---|
| `internal/include/schema.hpp` (new) | `SCHEMA_FIELD()` lookup API + FNV1a hash |
| `internal/src/core/schema.cpp` (new) | schema vtable walk implementation |
| `internal/include/usercmd_proto.hpp` (new) | protobuf wire structs + accessors |
| `internal/include/usercmd_ref.hpp` | real `force_no_spread`, `apply_backtrack`, `apply_doubletap` |
| `internal/src/features/exploits.cpp` | double-tap/backtrack via the protobuf surface; lagcomp record shape |
| `internal/src/features/antiaim.cpp` | `correct_movement` + backstab avoidance |
| `internal/src/core/offsets.cpp` / `.hpp` | schema vtable pattern + vfunc index globals; pattern-gated degrade |
| `docs/velocity-integration.md` (this file) | the plan itself |

Everything schema/pattern-gated returns a zero/`false` and the caller runs
its existing degraded path — same contract as the current
`offsets::resolve()` returning false.
