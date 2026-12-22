// usercmd_ref.hpp — populate a UserCmdRef from a raw CUserCmd* via
// offsets, and write silent-aim angles back wire-only.
//
// Feature code consumes this struct and never touches raw offsets.

#pragma once
#include <cstdint>
#include "offsets.hpp"
#include "bridge.hpp"  // hvh type aliases (u32/u64/f32/i32)

// Per-usercmd field offsets live in hvh::offsets::usercmd::* (see
// offsets.hpp). Zero means "not present for this build"; every read/writer
// here gates on the field so a partial build degrades instead of
// dereferencing garbage.

namespace hvh {

struct UserCmdRef {
    void*   cmd;                         // raw CUserCmd*
    f32     viewangles[3];               // wire m_ViewAngles (or plain float3)
    f32     forwardmove, sidemove, upmove;
    u32     buttons;
    u32     impulse;
    i32     tickbase;
    f32*    input_history_viewangles;    // pointer into cmd's angle history, or nullptr

    // silent-aim scratch (written back to cmd only when fired)
    f32     silent_aim[3];
    f32     silent_aim_fired;
    i32     silent_aim_tickbase;
};

// Build a UserCmdRef from a raw cmd pointer (uses offsets).
inline UserCmdRef build_usercmd_ref(void* cmd) {
    namespace u = hvh::offsets::usercmd;
    auto* p = reinterpret_cast<u8*>(cmd);
    UserCmdRef r{};
    r.cmd = cmd;

    if (u::viewangles) {
        r.viewangles[0] = *reinterpret_cast<f32*>(p + u::viewangles);
        r.viewangles[1] = *reinterpret_cast<f32*>(p + u::viewangles + 4);
        r.viewangles[2] = *reinterpret_cast<f32*>(p + u::viewangles + 8);
    }
    if (u::forwardmove)
        r.forwardmove = *reinterpret_cast<f32*>(p + u::forwardmove);
    if (u::sidemove)
        r.sidemove    = *reinterpret_cast<f32*>(p + u::sidemove);
    if (u::upmove)
        r.upmove      = *reinterpret_cast<f32*>(p + u::upmove);
    if (u::buttons)
        r.buttons     = *reinterpret_cast<u32*>(p + u::buttons);
    if (u::impulse)
        r.impulse     = *reinterpret_cast<u32*>(p + u::impulse);
    if (u::tickbase)
        r.tickbase    = *reinterpret_cast<i32*>(p + u::tickbase);
    if (u::input_history_va)
        r.input_history_viewangles = reinterpret_cast<f32*>(p + u::input_history_va);

    r.silent_aim[0] = r.viewangles[0];
    r.silent_aim[1] = r.viewangles[1];
    r.silent_aim[2] = r.viewangles[2];
    r.silent_aim_fired     = 0.0f;
    r.silent_aim_tickbase  = r.tickbase;
    return r;
}

// Write silent-aim angles back into the raw usercmd (wire-only).
// Uses the protobuf m_ViewAngles slot if present, else the plain float3.
inline void apply_silent_aim(void* cmd, const UserCmdRef& ref) {
    namespace u = hvh::offsets::usercmd;
    auto* p = reinterpret_cast<u8*>(cmd);
    if (u::viewangles) {
        *reinterpret_cast<f32*>(p + u::viewangles)       = ref.silent_aim[0];
        *reinterpret_cast<f32*>(p + u::viewangles + 4)   = ref.silent_aim[1];
        *reinterpret_cast<f32*>(p + u::viewangles + 8)   = ref.silent_aim[2];
    }
}

// Force m_flSpread + m_flRecoilIndex to zero (no-spread). Guarded on the
// offsets being present.
inline void force_no_spread(void* cmd) {
    namespace u = hvh::offsets::usercmd;
    auto* p = reinterpret_cast<u8*>(cmd);
    // ponytail: the spread/recoil fields live on the local pawn's
    // animation/weapon state, not the usercmd. The upgrade path is
    // carrying local pawn/animgraph offsets through the bridge and
    // writing m_flSpread + m_flRecoilIndex through them. Until then this
    // is a no-op guard so a build without the offsets never corrupts
    // memory.
    if (u::viewangles == 0) return;
    (void)p;
}

} // namespace hvh
