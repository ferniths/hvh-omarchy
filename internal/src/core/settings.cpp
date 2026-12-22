// settings.cpp — global settings instance.

#include "core/settings.hpp"

#include <cstdio>
#include <cstring>

#include "logger.hpp"

namespace hvh {

static Settings g_settings;

Settings& settings() {
    return g_settings;
}

} // namespace hvh
