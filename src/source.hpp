#pragma once
#include <filesystem>

namespace rook {
inline constexpr const char* sourceExtensions[] = {".rk", ".rook"};

inline bool isSource(const std::filesystem::path& file) {
    auto ext = file.extension();
    for (auto suffix : sourceExtensions)
        if (ext == suffix) return true;
    return false;
}

// Prefer the new spelling in the same directory. Explicit file names stay as written.
inline std::filesystem::path sourcePath(std::filesystem::path file) {
    if (std::filesystem::is_regular_file(file)) return file;
    auto legacy = file;
    legacy.replace_extension(".rook");
    return std::filesystem::is_regular_file(legacy) ? legacy : file;
}
} // namespace rook
