#pragma once

#include "Diagnostics.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace rook::pkg {

inline constexpr std::size_t kMaxPackageFiles = 2048;
inline constexpr std::uintmax_t kMaxPackageFileBytes = 16ULL * 1024ULL * 1024ULL;  // 16 MiB
inline constexpr std::uintmax_t kMaxPackageTotalBytes = 64ULL * 1024ULL * 1024ULL; // 64 MiB
inline constexpr std::size_t kMaxDirectoryDepth = 64;

class Sha256 {
public:
    Sha256() noexcept;

    void reset() noexcept;
    void update(const void* data, std::size_t len) noexcept;
    void update(std::string_view text) noexcept;
    void update(std::span<const std::uint8_t> bytes) noexcept;

    std::array<std::uint8_t, 32> finalize() noexcept;
    std::string finalizeHex();

    static std::string toHex(std::span<const std::uint8_t, 32> digest);

private:
    void transform(const std::uint8_t block[64]) noexcept;

    std::uint32_t state_[8]{};
    std::uint64_t bitCount_ = 0;
    std::uint8_t buffer_[64]{};
    std::size_t bufferLen_ = 0;
    bool finalized_ = false;
    std::array<std::uint8_t, 32> digest_{};
};

std::string sha256Hex(std::string_view data);
std::string sha256Hex(std::span<const std::uint8_t> data);
std::string sha256FileHex(const std::filesystem::path& file);

// Walks dir via lstat (rejecting any symlink or non-regular file with RPKG003, and enforcing
// kMaxPackageFiles / kMaxPackageFileBytes / kMaxPackageTotalBytes with RPKG011).
// Hashes "rook-tree-v1\0" + sorted regular files (relPosixPath + "\0" + decimalSize + "\0" + bytes).
// Returns "sha256:<64-lowercase-hex>".
std::string hashDirectoryTree(const std::filesystem::path& dir,
                              bool ignoreTopLevelDotGit = false);

// Checks whether text has exact format "sha256:<64-lowercase-hex>".
bool isValidIntegrityHash(std::string_view integrity) noexcept;

} // namespace rook::pkg
