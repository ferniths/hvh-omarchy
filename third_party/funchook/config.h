/* config.h — vendored funchook's generated config (normally produced by
 * funchook's CMake from src/cmake_config.h.in). Inlined here because the
 * vendored copy ships without it; without this file funchook's sources
 * pick up distorm's src/config.h via the include path (wrong config) and
 * disasm.h never gets DISASM_DISTORM defined, so funchook_disasm_t is an
 * unknown type. Kept in funchook/ so quoted includes find it before any
 * -I directory. */
#ifndef FUNCHOOK_CONFIG_H
#define FUNCHOOK_CONFIG_H 1

/* glibc: GNU strerror_r (returns char*) + MAP_ANONYMOUS et al.
 * Must precede every system header; each funchook .c includes this first. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1
#endif

/* funchook_unix.c: funchook_strerror() returns strerror_r() directly. */
#define GNU_SPECIFIC_STRERROR_R 1

/* distorm backend (no Zydis/capstone vendored). */
#define DISASM_DISTORM 1

/* funchook_internal.h: `#if SIZEOF_VOID_P == 8` for ADDR_FMT. */
#define SIZEOF_VOID_P __SIZEOF_POINTER__

#endif /* FUNCHOOK_CONFIG_H */
