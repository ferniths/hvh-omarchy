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
void warn(const char* fmt, ...);   // [!] prefix
void error(const char* fmt, ...);  // [E] prefix
void shutdown();

// Returns true at most once per ms_interval per key; false otherwise.
// Used to throttle per-tick hot-path logs.
bool log_throttle(const char* key, int ms_interval);

} // namespace hvh::logger

#define LOG(fmt, ...)    ::hvh::logger::write(fmt, ##__VA_ARGS__)
#define LOGW(fmt, ...)   ::hvh::logger::warn(fmt, ##__VA_ARGS__)
#define LOGE(fmt, ...)   ::hvh::logger::error(fmt, ##__VA_ARGS__)
