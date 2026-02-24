#pragma once
#include <filesystem>

namespace rook {
// The MinGW standard library follows links in symlink_status, so ask Windows directly.
bool isLink(const std::filesystem::path& path) noexcept;
} // namespace rook
