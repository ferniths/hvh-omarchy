// hooks.cpp — funchook install/uninstall for the two hook groups.
//
// funchook is a trampoline-style hook. prepare(hook, &target, shim)
// captures target's prologue; install() patches the *live* target slot to
// jump to the shim. The shim forwards through a copy of the original proc
// captured before the patch.
//
// Targets, resolved at runtime:
//   - CreateMove / ProcessUsercmd consumer (signature-scanned in libcs2)
//   - vkQueuePresentKHR / vkAcquireNextImageKHR / vkCreateSwapchainKHR
//     (driver device procs, looked up through a fake VkDevice)

#include <funchook.h>

#include "logger.hpp"
#include "offsets.hpp"

namespace hvh {

// Shim entry points, defined in hooks/createmove.cpp and
// hooks/vulkan_present.cpp.
extern void createmove_shim(void* self, void* cmd);
// Forwarding target: calls the original consumer through funchook's
// trampoline (defined in hooks.cpp).
extern void createmove_trampoline_call(void* self, void* cmd);
extern bool vulkan_install_all();
extern void vulkan_uninstall_all();

namespace {
funchook_t* g_createmove = nullptr;
bool g_createmove_installed = false;
// After funchook_prepare, this holds the trampoline that calls the
// ORIGINAL consumer. The shim forwards through it.
void* g_createmove_trampoline = nullptr;
} // namespace

// Forwarding target for the createmove shim: calls the original consumer
// via the funchook trampoline. Exported so createmove.cpp can call it
// without linking funchook itself.
void createmove_trampoline_call(void* self, void* cmd) {
    if (!g_createmove_trampoline) return;
    typedef void (*fn_t)(void*, void*);
    ((fn_t)g_createmove_trampoline)(self, cmd);
}

void hooks_install_createmove() {
    // The createmove consumer must be resolved before we can hook it.
    // resolve() is idempotent; the startup thread polls until it works.
    if (!offsets::createmove_fn) {
        LOG("hooks: createmove target not resolved; skipping");
        return;
    }

    g_createmove_trampoline = (void*)offsets::createmove_fn;

    g_createmove = funchook_create();
    // funchook_prepare patches the live consumer in place; on success it
    // rewrites *g_createmove_trampoline to hold a trampoline that calls
    // the ORIGINAL consumer. The shim forwards through that trampoline.
    if (funchook_prepare(g_createmove, &g_createmove_trampoline,
                         (void*)createmove_shim) != FUNCHOOK_ERROR_SUCCESS) {
        LOG("hooks: createmove prepare failed: %s", funchook_error_message(g_createmove));
        funchook_destroy(g_createmove);
        g_createmove = nullptr;
        return;
    }
    if (funchook_install(g_createmove, 0) != FUNCHOOK_ERROR_SUCCESS) {
        LOG("hooks: createmove install failed: %s", funchook_error_message(g_createmove));
        funchook_destroy(g_createmove);
        g_createmove = nullptr;
        return;
    }
    g_createmove_installed = true;
    LOG("hooks: createmove installed");
}

void hooks_install_vulkan() {
    bool ok = vulkan_install_all();
    LOG("hooks: vulkan %s", ok ? "installed" : "not installed");
}

void hooks_uninstall() {
    if (g_createmove_installed && g_createmove) {
        funchook_uninstall(g_createmove, 0);
        funchook_destroy(g_createmove);
        g_createmove = nullptr;
        g_createmove_installed = false;
    }
    vulkan_uninstall_all();
}

} // namespace hvh
