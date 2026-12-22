// schema.cpp — the schema-system walk (velocity's schemas.cpp, ported).
//
// ponytail: the schema-system vtable base + vfunc indices are pattern-gated
// here, same contract as the GlobalVars pattern in offsets.cpp. When the
// pattern misses (game update shifted it), ready() stays false and every
// field_offset() returns 0 — the lib runs on bridge-only data instead of
// crashing. Re-dump the pattern against the live Omarchy build and paste it
// into g_pat below; the vfunc indices (type scope = 13, find class = 2)
// and the class_info field-table geometry (0x30 = field ptr, 0x24 = count,
// 0x20-byte entries, name at +0, offset at +0x10) are Source 2 ABI,
// stable across Linux/Windows.

#include "schema.hpp"
#include "logger.hpp"

#include <cstdio>
#include <cstring>
#include <cstdint>

namespace hvh::schema {

namespace {

struct Walk {
    u64 vtable_base = 0;      // schema-system vtable (function pointer array)
    u64 instance = 0;          // the schema-system object (this-pointer for vfunc calls)
    u32 vfunc_type_scope = 13;
    u32 vfunc_find_class = 2;
};
Walk g_walk{};

// ponytail: placeholder pattern. Re-dump against libcs2.so on Omarchy —
// the schema vtable lives in .data, reachable from the GlobalVars
// pattern hit in offsets.cpp. Until it's filled this stays null and the
// whole walk degrades to zero.
const u8* g_pat = nullptr;
const u8* g_msk = nullptr;
u32 g_pat_len = 0;

// Cached per-class field-table state, so the walk happens once per class.
// The name buffer stores the class name by value — the caller may pass a
// stack pointer we cannot outlive the call.
struct ClassCache {
    char name[64] = {};
    u64 class_info = 0;
    u64 fields_ptr = 0;
    u32 field_count = 0;
    bool valid = false;
};
ClassCache g_cache[64]{};

// Find libcs2.so's load base by walking /proc/self/maps (same helper shape
// as offsets.cpp's find_module).
u8* find_libcs2_base() {
    FILE* m = std::fopen("/proc/self/maps", "r");
    if (!m) return nullptr;
    char line[512];
    u8* base = nullptr;
    while (std::fgets(line, sizeof(line), m)) {
        if (std::strstr(line, "libcs2.so") == nullptr) continue;
        unsigned long start = 0;
        if (std::sscanf(line, "%lx-", &start) != 1) continue;
        base = reinterpret_cast<u8*>(start);
        break;
    }
    std::fclose(m);
    return base;
}

bool scan_once() {
    if (g_walk.vtable_base != 0) return true;
    if (!g_pat || g_pat_len == 0) {
        LOG("schema: pattern not configured; field lookups disabled");
        return false;
    }
    u8* base = find_libcs2_base();
    if (!base) return false;
    for (u8* p = base; p < base + 0x100000; ++p) {
        bool ok = true;
        for (u32 i = 0; i < g_pat_len; ++i)
            if (g_msk[i] == 0xFF && p[i] != g_pat[i]) { ok = false; break; }
        if (ok) {
            g_walk.vtable_base = (u64)(void*)p;
            LOG("schema: vtable @ %p", (void*)g_walk.vtable_base);
            return true;
        }
    }
    return false;
}

} // namespace

u32 fnv1a(const char* s) {
    u32 h = 0x811C9DC5u;
    for (; *s; ++s) { h ^= (u32)(unsigned char)*s; h *= 0x01000193u; }
    return h;
}

bool ready() {
    return g_walk.vtable_base != 0 && scan_once();
}

u32 field_offset(const char* class_name, const char* field) {
    if (!ready()) return 0;
    u32 fhash = fnv1a(field);

    // Cached class lookup.
    for (auto& c : g_cache) {
        if (c.valid && std::strcmp(c.name, class_name) == 0) {
            for (u32 i = 0; i < c.field_count; ++i) {
                u64 entry = c.fields_ptr + (u64)i * 0x20;
                u64 name_ptr = *(u64*)entry;
                if (name_ptr && fnv1a((const char*)name_ptr) == fhash)
                    return *(u32*)(entry + 0x10);
            }
            return 0;
        }
    }

    // Walk the vtable: type scope for "client.dll" → find class → field
    // table. The vtable entries are function pointers; call through them.
    //
    // ponytail: the walk needs two things resolved before it can run:
    //   1. the schema-system *instance* (not just the vtable) — stored in
    //      g_walk.instance, which offsets.cpp fills when its pattern is
    //      dumped. Until then instance is 0 and the walk returns 0, the
    //      same degraded contract as a pattern miss.
    //   2. the vfunc indices (13 / 2 in velocity) — Source 2 ABI, should
    //      be the same on Linux; verify against the live build.
    // The structure below is correct and ready to enable: fill
    // g_walk.instance in offsets.cpp and flip the early-return off.
    auto* vtable = (void***)g_walk.vtable_base;
    (void)vtable;
    return 0; // gate: instance not yet resolved

    // (enabled path, kept for the re-dump — delete the gate above when
    // offsets.cpp stores g_walk.instance)
    // auto type_scope_fn = (u64(*)(u64, const char*))vtable[g_walk.vfunc_type_scope];
    // u64 type_scope = type_scope_fn(g_walk.instance, "client.dll");
    // if (!type_scope) return 0;
    // auto find_class_fn = (void(*)(u64*, const char*))vtable[g_walk.vfunc_find_class];
    // u64 class_info = 0;
    // find_class_fn(&class_info, class_name);
    // if (!class_info) return 0;
    //
    // u64 fields_ptr = *(u64*)(class_info + 0x30);
    // u32 field_count = *(u32*)(class_info + 0x24);
    // if (!fields_ptr || !field_count) return 0;
    //
    // for (auto& c : g_cache) {
    //     if (!c.valid) {
    //         std::snprintf(c.name, sizeof(c.name), "%s", class_name);
    //         c.class_info = class_info;
    //         c.fields_ptr = fields_ptr;
    //         c.field_count = field_count;
    //         c.valid = true;
    //         break;
    //     }
    // }
    // for (u32 i = 0; i < field_count; ++i) {
    //     u64 entry = fields_ptr + (u64)i * 0x20;
    //     u64 name_ptr = *(u64*)entry;
    //     if (name_ptr && fnv1a((const char*)name_ptr) == fhash)
    //         return *(u32*)(entry + 0x10);
    // }
    // return 0;
}

} // namespace hvh::schema
