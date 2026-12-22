// logger.cpp — append-only file logger for libhvh.so.
//
// Writes to $HOME/.hvh/hvh.log (falls back to /tmp/hvh.log). A single
// global FILE* + a spinlock-free atomic guard is enough for the hook
// thread + menu thread.

#include "logger.hpp"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdarg>
#include <ctime>
#include <mutex>
#include <thread>
#include <map>
#include <chrono>

namespace hvh::logger {

namespace {
std::mutex g_mu;
FILE* g_fp = nullptr;
std::map<std::string, int64_t> g_throttle;
}

void init() {
    std::lock_guard<std::mutex> lk(g_mu);
    if (g_fp) return;

    char path[512] = "/tmp/hvh.log";
    if (const char* home = std::getenv("HOME")) {
        std::snprintf(path, sizeof(path), "%s/.hvh/hvh.log", home);
    }
    g_fp = std::fopen(path, "a");
    if (!g_fp) {
        g_fp = std::fopen("/tmp/hvh.log", "a");
    }
    if (g_fp) {
        char line[600];
        std::snprintf(line, sizeof(line), "[hvh] logger -> %s\n", path);
        std::fputs(line, g_fp);
        std::fflush(g_fp);
    }
}

void write(const char* fmt, ...) {
    if (!g_fp) {
        init();
        if (!g_fp) return;
    }
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n <= 0) return;

    time_t t = std::time(nullptr);
    struct tm tm{};
#if defined(_WIN32)
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char ts[32];
    std::strftime(ts, sizeof(ts), "%H:%M:%S", &tm);

    std::lock_guard<std::mutex> lk(g_mu);
    // Cap the precision at the buffer size — vsnprintf returns the *intended*
    // length when truncated, so passing it straight to %.*s would read past buf.
    const int len = (n > (int)sizeof(buf)) ? (int)sizeof(buf) - 1 : n;
    std::fprintf(g_fp, "[%s] %.*s\n", ts, len, buf);
    std::fflush(g_fp);
}

void warn(const char* fmt, ...) {
    char inner[1024];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(inner, sizeof(inner), fmt, ap);
    va_end(ap);
    write("[!] %s", inner);
}

void error(const char* fmt, ...) {
    char inner[1024];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(inner, sizeof(inner), fmt, ap);
    va_end(ap);
    write("[E] %s", inner);
}

bool log_throttle(const char* key, int ms_interval) {
    if (ms_interval <= 0) return true;
    auto now = std::chrono::steady_clock::now().time_since_epoch();
    int64_t now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
    std::lock_guard<std::mutex> lk(g_mu);
    auto it = g_throttle.find(key);
    if (it == g_throttle.end()) {
        g_throttle[key] = now_ms;
        return true;
    }
    if (now_ms - it->second >= ms_interval) {
        it->second = now_ms;
        return true;
    }
    return false;
}

void shutdown() {
    std::lock_guard<std::mutex> lk(g_mu);
    if (g_fp) {
        std::fclose(g_fp);
        g_fp = nullptr;
    }
    g_throttle.clear();
}

} // namespace hvh::logger
