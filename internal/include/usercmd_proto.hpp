// usercmd_proto.hpp — CS2 CUserCmd protobuf wire layout (velocity's
// proto.hpp, ported).
//
// The Source 2 client builds CUserCmd as a protobuf message; the struct
// here is the in-memory layout the engine writes. Two access rules:
//
//   * `base_usercmd_pb` and `input_history_entry` are *pointed to* by
//     `csgo_usercmd_pb` (the engine allocates them separately, so they're
//     pointer fields, not embedded).
//   * `repeated_ptr_field<T>` elements are allocated by the engine with a
//     0x10 header prefix — `impl_ptr<T>(elem)` skips it to reach the
//     actual message payload.
//
// Every accessor is guarded: a nullptr submessage or repeated field means
// "the engine didn't fill this tick"; the caller degrades.

#pragma once
#include <cstdint>
#include "bridge.hpp"

namespace hvh::proto {

constexpr std::uintptr_t kMsgImplOffset = 0x10;

template <typename T>
inline T* impl_ptr(void* msg) {
    return msg ? reinterpret_cast<T*>(reinterpret_cast<std::uintptr_t>(msg) + kMsgImplOffset) : nullptr;
}
template <typename T>
inline const T* impl_ptr(const void* msg) {
    return msg ? reinterpret_cast<const T*>(reinterpret_cast<std::uintptr_t>(msg) + kMsgImplOffset) : nullptr;
}

struct has_bits {
    u32 bits[1]{};
    bool test(u32 mask) const { return (bits[0] & mask) != 0; }
    void set(u32 mask)       { bits[0] |= mask; }
    void clear(u32 mask)     { bits[0] &= ~mask; }
};

// QAngle — three floats, set_x/y/z mark the has-bits.
struct msg_qangle {
    has_bits m_has_bits;
    u32 m_cached_size;
    f32 m_x, m_y, m_z;
};

// Vector4 — used for shoot / target position fields.
struct msg_vector {
    has_bits m_has_bits;
    u32 m_cached_size;
    f32 m_x, m_y, m_z, m_w;
};

// The interpolation stamps the backtrack recipe writes.
struct interpolation_info {
    has_bits m_has_bits;
    u32 m_cached_size;
    f32 m_frac;
    i32 m_src_tick;
    i32 m_dst_tick;
};

struct interpolation_info_cl {
    has_bits m_has_bits;
    u32 m_cached_size;
    f32 m_frac;
};

// The 96-bit button state (bit 0 = IN_ATTACK, bit 11 = IN_ATTACK2).
struct in_button_state_pb {
    has_bits m_has_bits;
    u32 m_cached_size;
    u64 m_buttonstate1;
    u64 m_buttonstate2;
    u64 m_buttonstate3;
};

// A subtick move step: one press/release of a button within a tick.
// The double-tap writes press(when=0.0) + release(when=1.0) of
// IN_ATTACK so the server sees two attacks in one tick.
struct subtick_move_step {
    has_bits m_has_bits;
    u32 m_cached_size;
    u64 m_button;
    bool m_pressed;
    f32 m_when;
    f32 m_analog_forward_delta;
    f32 m_analog_left_delta;
    f32 m_pitch_delta;
    f32 m_yaw_delta;
};

// The repeated-field header the engine uses for `m_subtick_moves` and
// `m_input_history`. `m_rep->elements[i]` is the raw (header-prefixed)
// element pointer; `add()` hands back the next free slot or nullptr when
// the arena is full.
template <typename T>
struct repeated_ptr_field {
    void* m_arena;
    i32 m_current_size;
    i32 m_total_size;
    struct rep_t { i32 m_allocated_size; void* m_elements[1]; };
    rep_t* m_rep;

    bool empty() const { return m_current_size == 0; }
    int  size()  const { return m_current_size; }

    T* mutable_at(int i) {
        if (!m_rep || i < 0 || i >= m_rep->m_allocated_size) return nullptr;
        return impl_ptr<T>(m_rep->m_elements[i]);
    }

    // Reserve slot `m_current_size` (does NOT grow the arena — the engine
    // pre-allocated it; if the slot is already used we return nullptr so
    // the caller degrades instead of corrupting a sibling entry).
    T* add() {
        if (!m_rep || m_current_size >= m_rep->m_allocated_size) return nullptr;
        return impl_ptr<T>(m_rep->m_elements[m_current_size++]);
    }

    void clear() { m_current_size = 0; }
};

// The base usercmd: movement, buttons, viewangles, tick counts.
struct base_usercmd_pb {
    has_bits m_has_bits;
    u32 m_cached_size;
    repeated_ptr_field<subtick_move_step> m_subtick_moves;
    void* m_move_crc;
    in_button_state_pb* m_buttons_pb;
    msg_qangle* m_viewangles;
    void* m_execution_notes;
    i32 m_legacy_command_number;
    i32 m_client_tick;
    f32 m_forwardmove;
    f32 m_leftmove;
    f32 m_upmove;
    i32 m_impulse;
    i32 m_weaponselect;
    i32 m_random_seed;
    i32 m_mousedx;
    i32 m_mousedy;
    u32 m_prediction_offset_ticks_x256;
    u32 m_consumed_server_angle_changes;
    i32 m_cmd_flags;
    u32 m_pawn_entity_handle;

    // Accessors (null-guarded).
    in_button_state_pb* mutable_buttons_pb()        { return m_buttons_pb; }
    const msg_qangle*   viewangles()        const  { return m_viewangles; }
    msg_qangle*         mutable_viewangles()       { return m_viewangles; }
    int subtick_moves_size() const            { return m_subtick_moves.size(); }
    subtick_move_step* mutable_subtick_moves(int i) {
        return m_subtick_moves.mutable_at(i);
    }
    repeated_ptr_field<subtick_move_step>* mutable_subtick_moves() {
        return &m_subtick_moves;
    }
    i32 client_tick() const       { return m_client_tick; }
    f32 forwardmove() const       { return m_forwardmove; }
    f32 leftmove() const          { return m_leftmove; }

    void set_client_tick(i32 v)                { m_client_tick = v; m_has_bits.set(1 << 1); }
    void set_forwardmove(f32 v)                { m_forwardmove = v; m_has_bits.set(1 << 3); }
    void set_leftmove(f32 v)                   { m_leftmove = v;  m_has_bits.set(1 << 4); }
};

// One input-history entry: the per-tick viewangle + interpolation stamps
// the backtrack recipe writes into entry 0.
struct input_history_entry {
    has_bits m_has_bits;
    u32 m_cached_size;
    msg_qangle* m_view_angles;
    interpolation_info_cl* m_cl_interp;
    interpolation_info* m_sv_interp0;
    interpolation_info* m_sv_interp1;
    interpolation_info* m_player_interp;
    msg_vector* m_shoot_position;
    msg_vector* m_target_head_pos_check;
    msg_vector* m_target_abs_pos_check;
    msg_qangle* m_target_abs_ang_check;
    i32 m_render_tick_count;
    f32 m_render_tick_fraction;
    i32 m_player_tick_count;
    f32 m_player_tick_fraction;
    i32 m_frame_number;
    i32 m_target_ent_index;

    msg_qangle* mutable_view_angles()          { return m_view_angles; }
    interpolation_info* mutable_sv_interp0()    { return m_sv_interp0; }
    interpolation_info* mutable_sv_interp1()    { return m_sv_interp1; }
    interpolation_info_cl* mutable_cl_interp()  { return m_cl_interp; }

    void set_render_tick_count(i32 v)           { m_render_tick_count = v; m_has_bits.set(1 << 10); }
    void set_render_tick_fraction(f32 v)        { m_render_tick_fraction = v; m_has_bits.set(1 << 11); }
    void set_player_tick_count(i32 v)           { m_player_tick_count = v; m_has_bits.set(1 << 12); }
    void set_player_tick_fraction(f32 v)        { m_player_tick_fraction = v; m_has_bits.set(1 << 13); }
};

// The top-level CSGO usercmd: wraps base + input_history.
struct csgo_usercmd_pb {
    has_bits m_has_bits;
    u32 m_cached_size;
    repeated_ptr_field<input_history_entry> m_input_history;
    base_usercmd_pb* m_base;
    bool m_left_hand_desired;
    bool m_is_predicting_body_shot_fx;
    bool m_is_predicting_head_shot_fx;
    bool m_is_predicting_kill_ragdolls;
    i32 m_attack1_start_history_index;
    i32 m_attack2_start_history_index;

    base_usercmd_pb* mutable_base()            { return m_base; }
    int input_history_size() const              { return m_input_history.size(); }
    input_history_entry* mutable_input_history(int i) {
        return m_input_history.mutable_at(i);
    }
    void set_attack1_start_history_index(i32 v) { m_attack1_start_history_index = v; m_has_bits.set(1 << 6); }
    void set_attack2_start_history_index(i32 v) { m_attack2_start_history_index = v; m_has_bits.set(1 << 7); }
};

// The raw CUserCmd is the csgo_usercmd_pb payload; the engine allocates it
// as a message with the 0x10 impl header, so the consumer sees the pointer
// already at the payload — we treat the `cmd` we're handed as the
// csgo_usercmd_pb directly.
using UserCmd = csgo_usercmd_pb;

} // namespace hvh::proto
