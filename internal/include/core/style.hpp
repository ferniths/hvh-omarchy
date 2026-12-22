#pragma once

// apply_style() sets up the dark HVH theme on the global ImGui style.
// It is implemented in style.cpp and called once by the vulkan present
// hook before the first frame. Safe to call repeatedly (idempotent).
namespace hvh::menu {
void apply_style();
}
