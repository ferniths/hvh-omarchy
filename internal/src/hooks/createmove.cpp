// createmove.cpp — the CreateMove / ProcessUsercmd hook shim.
//
// funchook patches the prologue of the usercmd consumer to jump here. The
// consumer's real signature is `(self, cmd)` — the shim matches that ABI
// exactly (funchook's hook_func must mirror the target's calling
// signature). Forwarding back into the original consumer goes through
// `hvh::createmove_trampoline_call`, which hooks.cpp routes through
// funchook's trampoline.
//
// The CreateMove consumer runs on the game's usercmd thread, single-
// threaded, so the static ref below is safe.

#include "usercmd_ref.hpp"
#include "bridge.hpp"
#include "logger.hpp"
#include "offsets.hpp"
#include "core/settings.hpp"
#include "core/math.hpp"

#include "features/ragebot.hpp"
#include "features/antiaim.hpp"
#include "features/resolver.hpp"
#include "features/exploits.hpp"
#include "features/trigger.hpp"
#include "features/spread.hpp"
#include "schema.hpp"

namespace hvh {

// Exported by hooks.cpp; forwarded into the original consumer through
// funchook's trampoline.
void createmove_trampoline_call(void* self, void* cmd);

namespace {
UserCmdRef g_ref;
} // namespace

void createmove_shim(void* self, void* cmd) {
    BridgeSnapshot b;
    read_bridge(b);

    g_ref = build_usercmd_ref(cmd);

    // First-call hook-liveness probe: log once so a beta log confirms the
    // shim is receiving usercmds at all.
    {
        static bool s_logged_hook_live = false;
        if (!s_logged_hook_live) {
            s_logged_hook_live = true;
            LOG("createmove: hook live, cmd=%p b.ready=%d",
                cmd, b.ready ? 1 : 0);
        }
    }

    // Torn/zero usercmd heuristic: all wire viewangles zero while the
    // bridge is ready usually means the consumer handed us a zeroed
    // usercmd (or our offset slots are wrong). Throttled to avoid a
    // per-tick log storm.
    if (b.ready &&
        g_ref.viewangles[0] == 0.0f &&
        g_ref.viewangles[1] == 0.0f &&
        g_ref.viewangles[2] == 0.0f &&
        logger::log_throttle("createmove_zero_viewangles", 2000)) {
        LOGW("createmove: zero viewangles with bridge ready (torn/zero usercmd?)");
    }

    // Schema-layer liveness, throttled to 10s so a dead schema system is
    // visible in the log without spamming. Test ready() first so the
    // throttle window is only consumed when we actually log.
    if (!schema::ready() && logger::log_throttle("createmove_schema_offline", 10000)) {
        LOGW("createmove: schema layer offline; entity offsets degraded");
    }

    // Feature pipeline, in order. The resolver decides each enemy's real
    // yaw first so the ragebot can aim at the resolved angle; antiaim runs
    // after ragebot so it can overwrite the wire angle with a desync (or
    // leave the on-shot real angle); exploits adjust the usercmd for
    // double-tap / backtrack; trigger handles the crosshair fire.
    features::resolver::run(g_ref, b, settings());
    features::ragebot::run(g_ref, b, settings());
    features::antiaim::run(g_ref, b, settings());
    features::exploits::run(g_ref, b, settings());
    features::trigger::run(g_ref, b, settings());
    // Nospread: run after the pipeline so the spread correction sees the
    // final wire angles + tickbase. Internally gated on s.ragebot.nospread
    // || s.triggerbot.nospread, so a no-op when either is off.
    features::spread::correct_spread(g_ref);

    // The pipeline is done; record whether we're on the modern proto
    // write path or the degraded offset-only path. Logged once per session
    // so the beta log shows which surface is actually in use.
    {
        static bool s_logged_proto_state = false;
        if (!s_logged_proto_state) {
            s_logged_proto_state = true;
            if (g_ref.silent_aim_fired != 0.0f && g_ref.proto != nullptr) {
                LOG("createmove: proto usercmd live");
            } else if (g_ref.proto == nullptr) {
                LOG("createmove: running on degraded (offset) usercmd path");
            }
        }
    }

    // Features write into cmd.* scratch; the apply_* helpers writeback to
    // the real usercmd (proto first, offset fallback).
    if (g_ref.silent_aim_fired) {
        apply_silent_aim(cmd, g_ref);
    }
    // Anti-aim wrote a fake wire yaw into cmd.viewangles: commit it unless
    // a silent-aim shot this tick just overwrote it.
    if (g_ref.viewangles[1] != g_ref.silent_aim[1] && g_ref.silent_aim_fired == 0.0f) {
        apply_wire_angles(cmd, g_ref);
    }
    // Buttons (trigger/ragebot attack) + tickbase (exploits claim).
    apply_buttons(cmd, g_ref);
    apply_tickbase(cmd, g_ref);

    // Forward to the original consumer through the funchook trampoline.
    createmove_trampoline_call(self, cmd);
}

} // namespace hvh
