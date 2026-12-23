// schema.hpp — runtime entity-field offset resolution via the Source 2
// schema system (velocity's SCHEMA() idea, ported).
//
// `field_offset(class_name, "m_field")` walks the schema vtable and returns
// the live byte offset of that field. Zero means "not resolvable" (the
// caller runs its degraded path, same contract as offsets::resolve()).
//
// The walk itself (vfunc indices, class_info layout) lives in
// core/schema.cpp, pattern-gated: if the schema-system base wasn't found,
// every call returns 0 and the lib keeps running on bridge-only data.
#pragma once
#include "bridge.hpp"  // u32/u64 aliases
#include <cstring>

namespace hvh::schema {

// FNV1a 32-bit, the hash the schema field table indexes on.
u32 fnv1a(const char* s);

// True when the schema system resolved (vtable base + indices found).
bool ready();

// Byte offset of `field` inside a `class_name` instance, or 0.
u32 field_offset(const char* class_name, const char* field);

// Convenience: the FNV1a of a literal, usable at namespace scope or in
// precomputed lookup tables.
template <std::size_t N>
constexpr u32 field_hash(const char (&name)[N]) {
    u32 h = 0x811C9DC5u;
    // Stop at the NUL: must match schema::fnv1a() (which also stops at NUL)
    // so precomputed hashes compare equal to runtime field-table hashes.
    // N is the literal size incl. the terminator, so iterate N-1 bytes.
    for (std::size_t i = 0; i + 1 < N; ++i) {
        h ^= (u32)(unsigned char)name[i];
        h *= 0x01000193u;
    }
    return h;
}

} // namespace hvh::schema
