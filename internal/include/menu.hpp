#pragma once

// Public menu API. The vulkan present hook in core/bridge.cpp (or the
// input path in core/input.cpp) calls render() once per frame; the SDL3
// input hook forwards every event to poll_event().
//
// Key state: menu_key, panic_key, antiaim_key come from hvh::settings()
// (core/settings.hpp). Defaults: INSERT / F9 / B.

// Forward decl; full type from <SDL3/SDL_events.h> (union in SDL3 — must
// match the tag kind or -fpermissive / global builds break on redefinition).
union SDL_Event;

namespace hvh::menu {

// Entry the vulkan present hook calls every frame (vsync-aligned).
// Handles: menu-key toggle, panic-key safe-off, AA-key toggle, keybind
// capture, tab UI, AA visualizer, resolver readout.
// Safe to call from the vulkan worker thread (the only thread that calls
// it). The SDL3 input path is on the same thread as the present hook.
void render();

// Once-only style setup (dark HVH theme). Implemented in style.cpp.
// render() calls it first-thing; it is idempotent.
void apply_style();

// Polls one SDL3 event for keybind-capture + panic/AA-key handling.
// Called from the SDL input hook on every event. Mirrors key state into
// ImGui::GetIO() so the GetIO path in render() and this event path agree
// (two views of the same key state).
void poll_event(const SDL_Event& ev);

} // namespace hvh::menu
