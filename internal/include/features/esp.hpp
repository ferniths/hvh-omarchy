// esp.hpp — enemy rendering on the game's swapchain.
//
// render() is called from the Vulkan present hook (vulkan_present.cpp),
// on the render thread, after the menu. It projects each live enemy in
// the latest bridge snapshot to screen and draws box / health / armor /
// name / distance / weapon through the ImGui draw list — no extra
// surfaces, no FocusOut.
//
// Enemy screen positions come from the external's projection when the
// bridge carries them, or from a view-proj matrix when the internal
// side computes them. The draw list is the ImGui one, owned by the
// Vulkan backend the present hook maintains; render() is a no-op before
// that backend is up.

#pragma once
#include "bridge.hpp"

namespace hvh::features::esp {

// Draw the ESP for every live enemy in the latest snapshot. Called from
// the Vulkan present shim after menu::render(). render() reads the bridge
// itself (read_bridge is a copy-based tear-free snapshot, safe on the
// render thread), so no separate refresh pass is needed.
void render();

} // namespace hvh::features::esp
