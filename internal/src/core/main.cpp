// main.cpp — libhvh.so entry point.
//
// dlopen'd into cs2 via hvh-inject or gdb. The constructor detaches a
// thread that:
//   1. polls libcs2.so until it's mapped (client module fully loaded),
//   2. resolves internal offsets/signatures (offsets::resolve),
//   3. mmaps /dev/shm/hvh_bridge and waits for the external's ready flag,
//   4. installs the CreateMove + Vulkan hooks,
//   5. starts the ImGui/Vulkan backend on the first present.
//
// No DllMain on Linux; constructor/destructor attributes on a function are
// the equivalent. The detached thread is what does the real work so the
// dlopen return (and the injector's remote-thread wait) doesn't block.

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <unistd.h>

#include "logger.hpp"
#include "offsets.hpp"
#include "bridge.hpp"
#include "core/settings.hpp"
#include "core/config.hpp"

namespace hvh {

// Hook entry points, defined in internal/src/hooks/.
void hooks_install_createmove();
void hooks_install_vulkan();
void hooks_uninstall();

namespace {

// Poll the offsets resolver until the client module + GlobalVars are ready.
bool poll_client_ready() {
    constexpr int TIMEOUT_S = 30;
    for (int i = 0; i < TIMEOUT_S * 4; ++i) {
        if (offsets::resolve()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
    return false;
}

// Wait for the external to publish a ready bridge frame. If it never does
// within 20s, continue in degraded standalone mode (internal-only, no
// external enemy feed).
void wait_for_bridge() {
    if (!hvh::bridge_ready()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }
    if (hvh::bridge_ready()) {
        LOG("bridge ready (external online)");
    } else {
        LOG("bridge not ready; running in degraded standalone mode");
    }
}

} // namespace
} // namespace hvh

extern "C" __attribute__((visibility("default")))
__attribute__((constructor)) void hvh_entry() {
    std::thread([] {
        hvh::logger::init();
        LOG("libhvh.so loaded (pid %d)", (int)getpid());

        if (!hvh::poll_client_ready()) {
            LOG("client module never became ready; aborting init");
            return;
        }

        hvh::wait_for_bridge();

        // Load the most-recently-saved config (or keep defaults).
        hvh::config::load_last();

        hvh::hooks_install_createmove();
        hvh::hooks_install_vulkan();

        LOG("hooks installed; menu on key 0x%X",
            (unsigned)hvh::settings().keybinds.menu_key);
    }).detach();
}

extern "C" __attribute__((visibility("default")))
__attribute__((destructor)) void hvh_shutdown() {
    hvh::hooks_uninstall();
    hvh::logger::shutdown();
}
