#pragma once
#include <string>
#include <vector>

// Config persistence for the internal lib.
//
// File location: $XDG_CONFIG_HOME/hvh/configs/<name>.json, falling back to
// ~/.config/hvh/configs/<name>.json when XDG_CONFIG_HOME is unset.
//
// The JSON schema is byte-compatible with the Rust external's HvHvConfig, so a
// config saved by the menu can be read back by the external on the next launch
// and vice versa. Field names are stable; adding a field = add it here and in
// settings.hpp + HvHvConfig in shared/.
namespace hvh::config {

// Writes settings() to configs/<name>.json. Returns false on IO error.
bool save(const std::string& name);

// Loads configs/<name>.json into settings(). Missing file = keep current state.
bool load(const std::string& name);

// Loads the most-recently-modified file in the configs dir. Used at app start.
// Returns false (keeps defaults) when the dir is empty or unreadable.
bool load_last();

// Lists config names (no .json extension) in the configs dir, newest first.
std::vector<std::string> list();

// The configs directory, computed once. Exposed so the menu can show it.
const std::string& dir();

} // namespace hvh::config
