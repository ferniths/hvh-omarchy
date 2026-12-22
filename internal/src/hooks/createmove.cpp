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

    if (g_ref.silent_aim_fired) {
        apply_silent_aim(cmd, g_ref);
    }

    // Forward to the original consumer through the funchook trampoline.
    createmove_trampoline_call(self, cmd);
}

} // namespace hvh
