#pragma once
#include <cstddef>
#include <cstdint>
#include "bridge.hpp"

// Offsets / signatures table for libcs2.so.
//
// The interface the rest of the internal lib compiles against.
// `internal/src/core/offsets.cpp` implements resolve() and fills the inline
// globals + the lazily-populated Table.
//
// Layout notes (Omarchy Linux / CS2):
//   - libcs2.so is the client module; GlobalVars lives inside it.
//   - GlobalVars pointer: `48 8D 05 ? ? ? ?` (lea rip) read back as a
//     pointer; poll until the module is mapped and the pointer is non-null.
//   - CreateMove / ProcessUsercmd consumer: resolved the same way once
//     GlobalVars is known.
namespace hvh::offsets {

// Resolves all offsets and signatures against the running libcs2.so.
// Returns false while the module is not mapped yet (poll at startup).
// Safe to call repeatedly; cheap after the first success.
bool resolve();

// Per-usercmd field offsets (bytes from the start of the CUserCmd struct).
// Zero means "not present"; use the alternate slot logic in usercmd_ref.
namespace usercmd {
inline u32 viewangles       = 0;
inline u32 forwardmove      = 0;
inline u32 sidemove         = 0;
inline u32 upmove           = 0;
inline u32 buttons          = 0;
inline u32 impulse          = 0;
inline u32 tickbase         = 0;
inline u32 input_history_va = 0;
}

// GlobalVars + client base (filled by resolve()).
inline u64 globalvars_base     = 0;
inline u64 globalvars_resolved = 0; // *globalvars pointer
inline u64 client_base         = 0; // base of libcs2.so
inline u64 createmove_fn       = 0;
inline u64 createmove_sig      = 0;

// Vulkan function pointers captured during hook install.
inline void* vk_create_device_fn      = nullptr;
inline void* vk_create_swapchain_fn   = nullptr;
inline void* vk_acquire_next_image_fn = nullptr;

// Single resolved instance (lazily populated by resolve()).
struct Table {
    u64 client_base;
    u64 createmove;
    u32 usercmd_viewangles, usercmd_forwardmove, usercmd_sidemove;
    u32 usercmd_upmove, usercmd_buttons, usercmd_impulse;
    u32 usercmd_tickbase, usercmd_input_history_va;
    u32 local_pawn_off, local_anim_off;
};
const Table& instance();

} // namespace hvh::offsets
