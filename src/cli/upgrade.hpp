#pragma once
#include <string>
#include <vector>

namespace rook::cli {
int upgrade(const std::vector<std::string>& args);
// Once a day, look for a new version in the background.
void refreshLatest(const std::string& command);
// Mention a version that an earlier check found.
void announceLatest(const std::string& command);
} // namespace rook::cli
