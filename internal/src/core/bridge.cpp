// bridge.cpp — C++ side of the shared-memory bridge.
//
// mmaps /dev/shm/hvh_bridge (created by the external). If the file does
// not exist yet we return a zeroed static fallback so the lib never
// crashes on a fresh start. read_bridge() copies the live frame into a
// BridgeSnapshot so the CreateMove hook never consumes a torn read.

#include "bridge.hpp"
#include "logger.hpp"

#include <cstring>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <atomic>
#include <mutex>

namespace hvh {

namespace {
HvHvBridge g_fallback{};
volatile HvHvBridge* g_map = nullptr;
std::atomic<bool> g_mapped{false};
std::mutex g_open_mu;
}

HvHvBridge* open_bridge() {
    if (g_mapped.load(std::memory_order_acquire)) {
        return const_cast<HvHvBridge*>(g_map);
    }
    // Serialize concurrent first-time openers so g_map is written exactly
    // once (a second thread's clobbering write would be a data race).
    std::lock_guard<std::mutex> lk(g_open_mu);
    if (g_mapped.load(std::memory_order_acquire)) {
        return const_cast<HvHvBridge*>(g_map);
    }
    int fd = ::open("/dev/shm/hvh_bridge", O_RDWR);
    if (fd < 0) {
        if (logger::log_throttle("bridge_open_fallback", 5000)) {
            LOGW("bridge: no /dev/shm/hvh_bridge, using fallback");
        }
        return &g_fallback;
    }
    size_t sz = sizeof(HvHvBridge);
    void* m = ::mmap(nullptr, sz, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    ::close(fd);
    if (m == MAP_FAILED) {
        if (logger::log_throttle("bridge_mmap_fallback", 5000)) {
            LOGW("bridge: mmap failed; using fallback");
        }
        return &g_fallback;
    }
    g_map = (HvHvBridge*)m;
    g_mapped.store(true, std::memory_order_release);
    LOG("bridge: mapped %p", m);
    return const_cast<HvHvBridge*>(g_map);
}

void read_bridge(BridgeSnapshot& out) {
    auto* b = open_bridge();
    if (!b) {
        std::memset(&out, 0, sizeof(out));
        return;
    }
    // Copy the live frame; the external is the single writer, so a full
    // struct copy is the tear-window guard.
    out.magic          = b->magic;
    out.version        = b->version;

    static bool s_logged_ready = false;
    if (!s_logged_ready &&
        b->magic == BRIDGE_MAGIC && b->version == BRIDGE_VERSION &&
        b->ready != 0) {
        s_logged_ready = true;
        LOG("bridge: external online, ready frame received (magic=0x%x ver=%u)",
            b->magic, b->version);
    } else if (!s_logged_ready &&
               (b->magic != BRIDGE_MAGIC || b->version != BRIDGE_VERSION) &&
               logger::log_throttle("bridge_bad_magic_version", 5000)) {
        LOGW("bridge: bad magic 0x%x or version %u", b->magic, b->version);
    }

    out.ready          = b->ready;
    out.tick           = b->tick;
    out.local_tickbase = b->local_tickbase;
    out.local_health   = b->local_health;
    out.local_armor    = b->local_armor;
    out.team_count     = b->team_count;
    out.enemy_count    = b->enemy_count;
    std::memcpy(out.local_pos, b->local_pos, sizeof(out.local_pos));
    std::memcpy(out.local_viewangles, b->local_viewangles, sizeof(out.local_viewangles));
    out.local_controller = b->local_controller;
    out.local_pawn       = b->local_pawn;
    out.local_animgraph  = b->local_animgraph;
    for (int i = 0; i < BRIDGE_MAX_ENEMIES; ++i) {
        out.enemies[i] = b->enemies[i];
    }
}

bool bridge_ready() {
    auto* b = open_bridge();
    return b && b->magic == BRIDGE_MAGIC && b->ready != 0;
}

} // namespace hvh
