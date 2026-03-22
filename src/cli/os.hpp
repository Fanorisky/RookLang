#pragma once

#include <filesystem>
#include <random>
#include <string>

namespace rook::cli {
inline bool makeTempDir(std::string& pattern) {
    namespace fs = std::filesystem;
    auto prefix = pattern;
    auto marker = prefix.rfind("XXXXXX");
    if (marker == std::string::npos) return false;
    prefix.resize(marker);
    std::random_device random;
    for (int attempt = 0; attempt < 64; ++attempt) {
        std::string candidate = prefix;
        for (int i = 0; i < 6; ++i) candidate.push_back(char('a' + (random() % 26)));
        std::error_code error;
        if (fs::create_directory(candidate, error)) {
            fs::permissions(candidate, fs::perms::owner_all, error);
            pattern = candidate;
            return true;
        }
    }
    return false;
}
} // namespace rook::cli
