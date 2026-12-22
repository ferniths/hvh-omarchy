// offsets.cpp — internal offset / signature resolution for libcs2.so.
//
// ponytail: the signature bytes below are build-gated. When a CS2 update
// shifts them, resolve() returns false and the lib runs in degraded mode
// (the bridge still works; the hooks just don't install). Re-dump the
// patterns against your Omarchy build and paste them here.

#include "offsets.hpp"
#include "logger.hpp"
#include "schema.hpp"

#include <cstdio>
#include <cstring>
#include <dlfcn.h>

namespace hvh::offsets {

namespace {

// Find the base of a mapped module by name.
bool find_module(const char* name, u64& base, u64& size) {
    Dl_info info{};
    if (dladdr((void*)&find_module, &info) == 0) return false;
    // Walk /proc/self/maps for the named object; dladdr only gives us the
    // caller's own module.
    FILE* m = std::fopen("/proc/self/maps", "r");
    if (!m) return false;
    char line[512];
    bool found = false;
    while (std::fgets(line, sizeof(line), m)) {
        char* slash = std::strrchr(line, '/');
        if (!slash) continue;
        if (std::strstr(slash, name) == nullptr) continue;
        unsigned long start = 0;
        std::sscanf(line, "%lx-", &start);
        base = start;
        found = true;
        break;
    }
    std::fclose(m);
    size = 0x4000000; // ponytail: generous scan cap
    return found;
}

u64 scan(u8* base, u64 size, const u8* pat, const u8* msk, size_t len) {
    if (!base || size < len || !pat) return SIZE_MAX;
    const u8* data = base;
    const u8* end = data + (size > len ? size - len : size);
    for (const u8* p = data; p < end; ++p) {
        bool ok = true;
        for (size_t i = 0; i < len; ++i) {
            if (msk[i] == 0xFF && p[i] != pat[i]) { ok = false; break; }
        }
        if (ok) return (u64)(p - base);
    }
    return SIZE_MAX;
}

u64 rip_rel(u8* base, u64 hit, u64 off, u32 insn_size) {
    i32 rel;
    std::memcpy(&rel, base + hit + off, sizeof(rel));
    // `lea reg,[rip+disp32]`: the operand address is <rip at the next insn> +
    // disp32 = base + hit + insn_size + disp32. This is where the GlobalVars
    // pointer *lives* (its storage in .data); *that* is what the caller stores
    // in globalvars_base. The actual CGlobalVars* value is read later at the
    // call site, not here (the pointer target may be zero at resolve time).
    return base + hit + insn_size + (u64)rel;
}

Table g_table{};

} // namespace

bool resolve() {
    // ponytail: GlobalVars lea pattern. Replace the four wildcard bytes with
    // the real disp32 for your build. The +3 / 7 are the standard
    // `lea reg,[rip+disp]` operand geometry.
    static const u8 pat_gv[] = { 0x48, 0x8D, 0x05, 0x00, 0x00, 0x00, 0x00 };
    static const u8 msk_gv[] = { 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00 };

    u64 base = 0, size = 0;
    if (!find_module("libcs2.so", base, size)) {
        return false;
    }
    client_base = base;

    u8* text = (u8*)base;
    u64 hit = scan(text, size, pat_gv, msk_gv, sizeof(pat_gv));
    if (hit == SIZE_MAX) {
        LOG("offsets: GlobalVars pattern not found");
        return false;
    }
    globalvars_base = hit;
    globalvars_resolved = rip_rel(text, hit, 3, 7);

    g_table.client_base = base;
    g_table.createmove = createmove_fn;
    g_table.usercmd_viewangles = usercmd::viewangles;
    g_table.usercmd_forwardmove = usercmd::forwardmove;
    g_table.usercmd_sidemove = usercmd::sidemove;
    g_table.usercmd_upmove = usercmd::upmove;
    g_table.usercmd_buttons = usercmd::buttons;
    g_table.usercmd_impulse = usercmd::impulse;
    g_table.usercmd_tickbase = usercmd::tickbase;
    g_table.usercmd_input_history_va = usercmd::input_history_va;

    // The schema layer is independent of the GlobalVars hit: it walks
    // the schema-system vtable and resolves entity field offsets at
    // runtime. When the schema pattern is not yet configured
    // (placeholder in schema.cpp), ready() stays false and the lib runs
    // on bridge-only data — same degraded contract as the GlobalVars
    // miss. Callers gate on schema::ready() per field.
    LOG("offsets: libcs2 @ %p, GlobalVars @ %p, schema_ready=%d",
        (void*)base, (void*)globalvars_resolved, schema::ready() ? 1 : 0);
    // ponytail: the schema layer is resolved opportunistically; it does not
    // gate the lib's startup. When ready() is false the features that need
    // it (schema-resolved entity fields, the full spread-seed sweep) run in
    // degraded mode. Re-dump the pattern against the live build to enable.
    return globalvars_resolved != 0;
}

const Table& instance() {
    return g_table;
}

} // namespace hvh::offsets
