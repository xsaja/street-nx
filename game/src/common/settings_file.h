#pragma once
// The settings file edited in place, for the in-game menu (menu.cpp). From mvp-nx.
#include <map>
#include <string>

namespace settings_file {

// `text` (a toml of top-level keys) with each key's value replaced by its new literal ("true", "50", "\"deko3d\""):
// everything else stays as the player has it, comments and unknown keys too. A key not there goes at the end.
std::string WithValues(const std::string& text, const std::map<std::string, std::string>& values);

}  // namespace settings_file
