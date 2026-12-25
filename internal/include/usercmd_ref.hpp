// usercmd_ref.hpp — populate a UserCmdRef from a raw CUserCmd* via
// offsets, and write silent-aim angles back wire-only.
//
// Feature code consumes this struct and never touches raw offsets.

#pragma once
#include <cstdint>
#include "offsets.hpp"
#include "bridge.hpp"  // hvh type aliases (u32/u64/f32/i32)
#include "usercmd_proto.hpp"

// Per-usercmd field offsets live in hvh::offsets::usercmd::* (see
// offsets.hpp). Zero means "not present for this build"; every read/writer
// here gates on the field so a partial build degrades instead of
// dereferencing garbage.
//
// The raw `cmd` pointer is both: (a) the legacy offset table target
// (usercmd::* fields), and (b) the csgo_usercmd_pb payload when the
// schema walk is live (the engine hands the CreateMove consumer the
// protobuf message directly). Both paths coexist: the offset path is the
// degraded fallback; the proto path is the real write surface once the
// schema layer resolves.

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

    // Proto view (valid when the cmd is the csgo_usercmd_pb payload).
    proto::UserCmd* proto;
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

    // The proto view is the same memory re-typed; valid when the engine
    // hands us the csgo_usercmd_pb (schema live).
    r.proto = reinterpret_cast<proto::UserCmd*>(cmd);
    return r;
}

// Write silent-aim angles back into the raw usercmd (wire-only).
// Uses the protobuf m_ViewAngles slot when present (the modern CS2
// layout), else the plain float3 slot.
inline void apply_silent_aim(void* cmd, const UserCmdRef& ref) {
    apply_wire_angles_values(cmd, ref, ref.silent_aim);
}

// Generic wire-angle writeback. The caller picks which triple owns the
// tick: silent-aim on the shot tick, the anti-aim fake everywhere else.
inline void apply_wire_angles_values(void* cmd, const UserCmdRef& ref, const f32 a[3]) {
    namespace u = hvh::offsets::usercmd;
    auto* p = reinterpret_cast<u8*>(cmd);
    if (auto* pb = ref.proto ? ref.proto->mutable_base() : nullptr;
        pb && pb->mutable_viewangles()) {
        auto* va = pb->mutable_viewangles();
        va->m_x = a[0];
        va->m_y = a[1];
        va->m_z = a[2];
        va->m_has_bits.set(0b111); // x|y|z set
        return;
    }
    if (u::viewangles) {
        *reinterpret_cast<f32*>(p + u::viewangles)      = a[0];
        *reinterpret_cast<f32*>(p + u::viewangles + 4)  = a[1];
        *reinterpret_cast<f32*>(p + u::viewangles + 8)  = a[2];
    }
}

// Write the wire angles the feature wrote into ref.viewangles (anti-aim
// fake yaw + pitch modes) back to the real usercmd. Silent-aim owns the
// shot tick; this covers every other tick where the wire was faked.
inline void apply_wire_angles(void* cmd, const UserCmdRef& ref) {
    apply_wire_angles_values(cmd, ref, ref.viewangles);
}

// Commit the buttons the ragebot/trigger set (attack, use, ...) to the
// real usercmd. No-op when the proto is absent and the offset slot is
// unresolved.
inline void apply_buttons(void* cmd, const UserCmdRef& ref) {
    if (auto* pb = ref.proto ? ref.proto->mutable_base() : nullptr; pb) {
        if (auto* st = pb->mutable_buttons_pb()) {
            st->m_buttonstate1 = ref.buttons;
            st->m_buttonstate2 = 0;
            st->m_buttonstate3 = 0;
            st->m_has_bits.set(0b111);
        }
    } else if (hvh::offsets::usercmd::buttons) {
        auto* p = reinterpret_cast<u8*>(cmd);
        *reinterpret_cast<u32*>(p + hvh::offsets::usercmd::buttons) = ref.buttons;
    }
}

// Commit the exploits' tickbase claim. Proto surface: the shot-tick
// stamp is input_history[0].player_tick_count (the backtrack recipe in
// apply_backtrack covers the full shot-tick case; a plain claim is a
// legacy-offset write).
inline void apply_tickbase(void* cmd, const UserCmdRef& ref) {
    if (hvh::offsets::usercmd::tickbase) {
        auto* p = reinterpret_cast<u8*>(cmd);
        *reinterpret_cast<i32*>(p + hvh::offsets::usercmd::tickbase) = ref.tickbase;
    }
    // ponytail: the modern wire carries the tick claim through
    // input_history[0].player_tick_count, written by apply_backtrack on
    // shot ticks. A per-tick claim on non-shot ticks has no dedicated
    // proto slot; the legacy offset slot is the surface. Upgrade path:
    // extend apply_backtrack to run on the claim tick when input_history
    // is present.
}

// Force m_flSpread + m_flRecoilIndex to zero (no-spread).
//
// Real implementation: the spread-seed brute force from velocity's
// shared::find_spread_correction — sweep 720 half-degree pitch values,
// compute the spread seed for each (get_tick_view_angles), run
// weapon_calculate_spread, and find the pitch whose spread vector
// collapses to zero. That needs two pattern-resolved functions +
// schema-resolved weapon fields, all of which are gated; the upgrade
// path lands in a features/spread.cpp behind schema::ready().
//
// Degraded path (schema/pattern not live yet): zero the wire roll
// (viewangles.z) when the offset is present — the engine uses roll as a
// partial spread input. This is not full nospread, but it's the safe
// fallback that never corrupts memory.
inline void force_no_spread(const UserCmdRef& ref) {
    auto* pb = ref.proto ? ref.proto->mutable_base() : nullptr;
    if (pb && pb->mutable_viewangles()) {
        pb->mutable_viewangles()->m_z = 0.0f;
        pb->mutable_viewangles()->m_has_bits.set(1u << 2); // z set
    } else if (hvh::offsets::usercmd::viewangles) {
        auto* p = reinterpret_cast<u8*>(ref.cmd);
        *reinterpret_cast<f32*>(p + hvh::offsets::usercmd::viewangles + 8) = 0.0f;
    }
}

// Backtrack recipe (velocity's fire_gun): stamp input_history[0] so the
// shot resolves against the chosen (older) tick.
//   render_tick_count  = target_tick + 1   (renderer draws the world at
//                        that tick)
//   sv_interp0/1       = (-1, -1, 0)       (server ignores interpolation
//                        for this shot)
//   cl_interp.frac     = 0                 (client-side lerp off for the
//                        shot tick)
// No-op when the proto base / input_history aren't present.
inline void apply_backtrack(const UserCmdRef& ref, i32 target_tick) {
    auto* pb = ref.proto;
    if (!pb || !pb->mutable_input_history(0)) return;
    auto* e = pb->mutable_input_history(0);
    e->set_render_tick_count(target_tick + 1);
    e->set_render_tick_fraction(0.0f);
    if (auto* sv0 = e->mutable_sv_interp0()) {
        sv0->m_src_tick = -1; sv0->m_dst_tick = -1; sv0->m_frac = 0.0f;
        sv0->m_has_bits.set(0b111);
    }
    if (auto* sv1 = e->mutable_sv_interp1()) {
        sv1->m_src_tick = -1; sv1->m_dst_tick = -1; sv1->m_frac = 0.0f;
        sv1->m_has_bits.set(0b111);
    }
    if (auto* cl = e->mutable_cl_interp()) {
        cl->m_frac = 0.0f;
        cl->m_has_bits.set(0b1);
    }
}

// Double-tap subtick pair (velocity's process_doubletap): write a
// subtick_move_step IN_ATTACK press at when=0.0 and release at
// when=1.0 into base->m_subtick_moves. The engine splits the usercmd
// into two sub-steps so the server sees two attacks in one tick.
// No-op when the subtick_moves repeated field is empty.
inline void apply_doubletap(const UserCmdRef& ref) {
    auto* pb = ref.proto ? ref.proto->mutable_base() : nullptr;
    if (!pb) return;
    auto* rep = pb->mutable_subtick_moves();
    if (!rep || rep->empty()) return;
    if (auto* press = rep->add()) {
        press->m_button = 0x0002; // IN_ATTACK
        press->m_pressed = true;
        press->m_when = 0.0f;
        press->m_analog_forward_delta = 0.0f;
        press->m_analog_left_delta = 0.0f;
    }
    if (auto* rel = rep->add()) {
        rel->m_button = 0x0002;
        rel->m_pressed = false;
        rel->m_when = 1.0f;
        rel->m_analog_forward_delta = 0.0f;
        rel->m_analog_left_delta = 0.0f;
    }
}

// Set the attack-button edge on the base usercmd (in_attack bit).
inline void set_attack(const UserCmdRef& ref, bool down) {
    auto* pb = ref.proto ? ref.proto->mutable_base() : nullptr;
    if (!pb) return;
    if (auto* bs = pb->mutable_buttons_pb()) {
        if (down) bs->m_buttonstate1 |= 0x2ull;
        else      bs->m_buttonstate1 &= ~0x2ull;
    }
}

} // namespace hvh
