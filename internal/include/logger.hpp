#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <atomic>

namespace hvh::logger {

// Appends to $HOME/.hvh/hvh.log; falls back to /tmp/hvh.log if HOME is not set.
// Thread-safe via a global mutex around the write.
void init();
void write(const char* fmt, ...);
void shutdown();

} // namespace hvh::logger

#define LOG(fmt, ...) ::hvh::logger::write(fmt, ##__VA_ARGS__)
