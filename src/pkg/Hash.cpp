#include "Hash.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include "compat.hpp"
#include <vector>

namespace rook::pkg {

namespace {

constexpr std::uint32_t kSha256K[64] = {
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U,
    0xab1c5ed5U, 0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU,
    0x9bdc06a7U, 0xc19bf174U, 0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU,
    0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU, 0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U,
    0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U, 0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU,
    0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U, 0xa2bfe8a1U, 0xa81a664bU,
    0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U, 0x19a4c116U,
    0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U,
    0xc67178f2U,
};

constexpr std::uint32_t rotr(std::uint32_t x, unsigned n) noexcept {
    return (x >> n) | (x << (32U - n));
}

constexpr std::uint32_t ch(std::uint32_t x, std::uint32_t y, std::uint32_t z) noexcept {
    return (x & y) ^ (~x & z);
}

constexpr std::uint32_t maj(std::uint32_t x, std::uint32_t y, std::uint32_t z) noexcept {
    return (x & y) ^ (x & z) ^ (y & z);
}

constexpr std::uint32_t bigSigma0(std::uint32_t x) noexcept {
    return rotr(x, 2) ^ rotr(x, 13) ^ rotr(x, 22);
}

constexpr std::uint32_t bigSigma1(std::uint32_t x) noexcept {
    return rotr(x, 6) ^ rotr(x, 11) ^ rotr(x, 25);
}

constexpr std::uint32_t smallSigma0(std::uint32_t x) noexcept {
    return rotr(x, 7) ^ rotr(x, 18) ^ (x >> 3);
}

constexpr std::uint32_t smallSigma1(std::uint32_t x) noexcept {
    return rotr(x, 17) ^ rotr(x, 19) ^ (x >> 10);
}

struct WalkEntry {
    std::string relPosixPath;
    std::filesystem::path fullPath;
    std::uintmax_t size = 0;
};

struct DirCloser {
    DIR* d = nullptr;
    ~DirCloser() {
        if (d) ::closedir(d);
    }
};

struct FdCloser {
    int fd = -1;
    ~FdCloser() {
        if (fd >= 0) ::close(fd);
    }
};

void walkDirectoryNoFollow(const std::filesystem::path& curDir, const std::string& relPrefix,
                           std::size_t depth, bool ignoreTopLevelDotGit,
                           std::vector<WalkEntry>& outFiles, std::uintmax_t& totalBytes) {
    if (depth > kMaxDirectoryDepth) {
        throw PkgError(ErrorCode::RPKG011, "Package directory nesting exceeds maximum depth limit",
                       {{"limit", std::to_string(kMaxDirectoryDepth)}, {"path", relPrefix}});
    }

    int dirFd = ::open(curDir.string().c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (dirFd < 0) {
        if (errno == ELOOP) {
            throw PkgError(ErrorCode::RPKG003, "Unsafe symbolic link directory in package tree",
                           {{"path", relPrefix.empty() ? curDir.string() : relPrefix}});
        }
        throw PkgError(ErrorCode::RPKG003, "Cannot open package directory",
                       {{"path", curDir.string()}, {"reason", std::strerror(errno)}});
    }

    DIR* dirp = ::fdopendir(dirFd);
    if (!dirp) {
        int err = errno;
        ::close(dirFd);
        throw PkgError(ErrorCode::RPKG003, "Cannot read package directory",
                       {{"path", curDir.string()}, {"reason", std::strerror(err)}});
    }
    DirCloser guard{dirp};

    for (;;) {
        errno = 0;
        dirent* ent = ::readdir(dirp);
        if (!ent) {
            if (errno != 0) {
                throw PkgError(ErrorCode::RPKG003, "Error reading directory entry",
                               {{"path", curDir.string()}, {"reason", std::strerror(errno)}});
            }
            break;
        }
        std::string_view name(ent->d_name);
        if (name == "." || name == "..") continue;
        if (ignoreTopLevelDotGit && depth == 0 && name == ".git") continue;

        std::string rel = relPrefix.empty() ? std::string(name) : (relPrefix + "/" + std::string(name));
        std::filesystem::path full = curDir / std::string(name);

        struct stat st {};
        if (::fstatat(dirFd, ent->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0) {
            throw PkgError(ErrorCode::RPKG003, "Cannot stat file in package tree",
                           {{"path", rel}, {"reason", std::strerror(errno)}});
        }

        if (S_ISLNK(st.st_mode)) {
            throw PkgError(ErrorCode::RPKG003, "Symbolic links are forbidden in Rook packages",
                           {{"path", rel}, {"reason", "symlink detected in package tree"}});
        }
        if (S_ISDIR(st.st_mode)) {
            walkDirectoryNoFollow(full, rel, depth + 1, ignoreTopLevelDotGit, outFiles, totalBytes);
        } else if (S_ISREG(st.st_mode)) {
            if (outFiles.size() + 1 > kMaxPackageFiles) {
                throw PkgError(ErrorCode::RPKG011, "Package exceeds maximum file count limit",
                               {{"limit", std::to_string(kMaxPackageFiles)}, {"path", rel}});
            }
            const auto fileSize = static_cast<std::uintmax_t>(st.st_size);
            if (fileSize > kMaxPackageFileBytes) {
                throw PkgError(ErrorCode::RPKG011, "Package file exceeds 16 MiB size limit",
                               {{"path", rel}, {"size", std::to_string(fileSize)}});
            }
            if (totalBytes + fileSize > kMaxPackageTotalBytes) {
                throw PkgError(ErrorCode::RPKG011, "Package exceeds 64 MiB total size limit",
                               {{"path", rel}, {"total_limit", std::to_string(kMaxPackageTotalBytes)}});
            }
            totalBytes += fileSize;
            outFiles.push_back(WalkEntry{std::move(rel), std::move(full), fileSize});
        } else {
            throw PkgError(ErrorCode::RPKG003, "Unsupported special file in package tree",
                           {{"path", rel}, {"reason", "only regular files and directories are allowed"}});
        }
    }
}

void hashFileStream(const WalkEntry& entry, Sha256& hasher) {
    FdCloser fd{::open(entry.fullPath.string().c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC)};
    if (fd.fd < 0) {
        if (errno == ELOOP) {
            throw PkgError(ErrorCode::RPKG003, "Symbolic links are forbidden in Rook packages",
                           {{"path", entry.relPosixPath}});
        }
        throw PkgError(ErrorCode::RPKG003, "Cannot open file in package tree",
                       {{"path", entry.relPosixPath}, {"reason", std::strerror(errno)}});
    }

    struct stat st {};
    if (::fstat(fd.fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        throw PkgError(ErrorCode::RPKG003, "Invalid non-regular file in package tree",
                       {{"path", entry.relPosixPath}});
    }
    const auto actualSize = static_cast<std::uintmax_t>(st.st_size);
    if (actualSize != entry.size) {
        throw PkgError(ErrorCode::RPKG009, "Concurrent modification detected while hashing package file",
                       {{"path", entry.relPosixPath}});
    }

    hasher.update(entry.relPosixPath);
    hasher.update("\0", 1);
    std::string sizeDec = std::to_string(actualSize);
    hasher.update(sizeDec);
    hasher.update("\0", 1);

    std::uint8_t buf[32768];
    std::uintmax_t remaining = actualSize;
    while (remaining > 0) {
        const std::size_t toRead =
            static_cast<std::size_t>(std::min<std::uintmax_t>(remaining, sizeof(buf)));
        ssize_t n = ::read(fd.fd, buf, toRead);
        if (n < 0) {
            if (errno == EINTR) continue;
            throw PkgError(ErrorCode::RPKG003, "Failed reading package file",
                           {{"path", entry.relPosixPath}, {"reason", std::strerror(errno)}});
        }
        if (n == 0) {
            throw PkgError(ErrorCode::RPKG009, "Unexpected EOF while hashing package file",
                           {{"path", entry.relPosixPath}});
        }
        hasher.update(buf, static_cast<std::size_t>(n));
        remaining -= static_cast<std::uintmax_t>(n);
    }
}

} // namespace

Sha256::Sha256() noexcept {
    reset();
}

void Sha256::reset() noexcept {
    state_[0] = 0x6a09e667U;
    state_[1] = 0xbb67ae85U;
    state_[2] = 0x3c6ef372U;
    state_[3] = 0xa54ff53aU;
    state_[4] = 0x510e527fU;
    state_[5] = 0x9b05688cU;
    state_[6] = 0x1f83d9abU;
    state_[7] = 0x5be0cd19U;
    bitCount_ = 0;
    bufferLen_ = 0;
    finalized_ = false;
    digest_.fill(0);
}

void Sha256::transform(const std::uint8_t block[64]) noexcept {
    std::uint32_t w[64];
    for (int i = 0; i < 16; ++i) {
        w[i] = (static_cast<std::uint32_t>(block[i * 4]) << 24) |
               (static_cast<std::uint32_t>(block[i * 4 + 1]) << 16) |
               (static_cast<std::uint32_t>(block[i * 4 + 2]) << 8) |
               static_cast<std::uint32_t>(block[i * 4 + 3]);
    }
    for (int i = 16; i < 64; ++i) {
        w[i] = smallSigma1(w[i - 2]) + w[i - 7] + smallSigma0(w[i - 15]) + w[i - 16];
    }

    std::uint32_t a = state_[0];
    std::uint32_t b = state_[1];
    std::uint32_t c = state_[2];
    std::uint32_t d = state_[3];
    std::uint32_t e = state_[4];
    std::uint32_t f = state_[5];
    std::uint32_t g = state_[6];
    std::uint32_t h = state_[7];

    for (int i = 0; i < 64; ++i) {
        std::uint32_t t1 = h + bigSigma1(e) + ch(e, f, g) + kSha256K[i] + w[i];
        std::uint32_t t2 = bigSigma0(a) + maj(a, b, c);
        h = g;
        g = f;
        f = e;
        e = d + t1;
        d = c;
        c = b;
        b = a;
        a = t1 + t2;
    }

    state_[0] += a;
    state_[1] += b;
    state_[2] += c;
    state_[3] += d;
    state_[4] += e;
    state_[5] += f;
    state_[6] += g;
    state_[7] += h;
}

void Sha256::update(const void* data, std::size_t len) noexcept {
    if (finalized_ || len == 0) return;
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    bitCount_ += static_cast<std::uint64_t>(len) * 8ULL;

    std::size_t offset = 0;
    if (bufferLen_ > 0) {
        std::size_t take = std::min<std::size_t>(64 - bufferLen_, len);
        std::memcpy(buffer_ + bufferLen_, bytes, take);
        bufferLen_ += take;
        offset += take;
        if (bufferLen_ == 64) {
            transform(buffer_);
            bufferLen_ = 0;
        }
    }

    while (offset + 64 <= len) {
        transform(bytes + offset);
        offset += 64;
    }

    if (offset < len) {
        bufferLen_ = len - offset;
        std::memcpy(buffer_, bytes + offset, bufferLen_);
    }
}

void Sha256::update(std::string_view text) noexcept {
    update(text.data(), text.size());
}

void Sha256::update(std::span<const std::uint8_t> bytes) noexcept {
    update(bytes.data(), bytes.size());
}

std::array<std::uint8_t, 32> Sha256::finalize() noexcept {
    if (finalized_) return digest_;

    buffer_[bufferLen_++] = 0x80U;
    if (bufferLen_ > 56) {
        std::memset(buffer_ + bufferLen_, 0, 64 - bufferLen_);
        transform(buffer_);
        bufferLen_ = 0;
    }
    std::memset(buffer_ + bufferLen_, 0, 56 - bufferLen_);
    for (int i = 0; i < 8; ++i) {
        buffer_[56 + i] = static_cast<std::uint8_t>((bitCount_ >> ((7 - i) * 8)) & 0xFFU);
    }
    transform(buffer_);
    bufferLen_ = 0;

    for (int i = 0; i < 8; ++i) {
        digest_[i * 4] = static_cast<std::uint8_t>((state_[i] >> 24) & 0xFFU);
        digest_[i * 4 + 1] = static_cast<std::uint8_t>((state_[i] >> 16) & 0xFFU);
        digest_[i * 4 + 2] = static_cast<std::uint8_t>((state_[i] >> 8) & 0xFFU);
        digest_[i * 4 + 3] = static_cast<std::uint8_t>(state_[i] & 0xFFU);
    }
    finalized_ = true;
    return digest_;
}

std::string Sha256::toHex(std::span<const std::uint8_t, 32> digest) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.resize(64);
    for (std::size_t i = 0; i < 32; ++i) {
        out[i * 2] = kHex[(digest[i] >> 4) & 0x0FU];
        out[i * 2 + 1] = kHex[digest[i] & 0x0FU];
    }
    return out;
}

std::string Sha256::finalizeHex() {
    auto d = finalize();
    return toHex(d);
}

std::string sha256Hex(std::string_view data) {
    Sha256 h;
    h.update(data);
    return h.finalizeHex();
}

std::string sha256Hex(std::span<const std::uint8_t> data) {
    Sha256 h;
    h.update(data);
    return h.finalizeHex();
}

std::string sha256FileHex(const std::filesystem::path& file) {
    FdCloser fd{::open(file.string().c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC)};
    if (fd.fd < 0) {
        if (errno == ELOOP) {
            throw PkgError(ErrorCode::RPKG003, "Refusing to follow symbolic link",
                           {{"path", file.string()}});
        }
        throw PkgError(ErrorCode::RPKG003, "Cannot open file for SHA-256 hashing",
                       {{"path", file.string()}, {"reason", std::strerror(errno)}});
    }
    struct stat st {};
    if (::fstat(fd.fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        throw PkgError(ErrorCode::RPKG003, "Target is not a regular file",
                       {{"path", file.string()}});
    }

    Sha256 h;
    std::uint8_t buf[32768];
    for (;;) {
        ssize_t n = ::read(fd.fd, buf, sizeof(buf));
        if (n < 0) {
            if (errno == EINTR) continue;
            throw PkgError(ErrorCode::RPKG003, "Error reading file for SHA-256 hashing",
                           {{"path", file.string()}, {"reason", std::strerror(errno)}});
        }
        if (n == 0) break;
        h.update(buf, static_cast<std::size_t>(n));
    }
    return h.finalizeHex();
}

std::string hashDirectoryTree(const std::filesystem::path& dir, bool ignoreTopLevelDotGit) {
    struct stat st {};
    if (::lstat(dir.string().c_str(), &st) != 0) {
        throw PkgError(ErrorCode::RPKG003, "Package directory does not exist",
                       {{"path", dir.string()}, {"reason", std::strerror(errno)}});
    }
    if (S_ISLNK(st.st_mode)) {
        throw PkgError(ErrorCode::RPKG003, "Package root must not be a symbolic link",
                       {{"path", dir.string()}});
    }
    if (!S_ISDIR(st.st_mode)) {
        throw PkgError(ErrorCode::RPKG003, "Package path is not a directory",
                       {{"path", dir.string()}});
    }

    std::vector<WalkEntry> files;
    std::uintmax_t totalBytes = 0;
    walkDirectoryNoFollow(dir, "", 0, ignoreTopLevelDotGit, files, totalBytes);

    std::ranges::sort(files, [](const WalkEntry& a, const WalkEntry& b) {
        return a.relPosixPath < b.relPosixPath;
    });

    Sha256 hasher;
    hasher.update("rook-tree-v1\0", 13);
    for (const auto& entry : files) {
        hashFileStream(entry, hasher);
    }
    return "sha256:" + hasher.finalizeHex();
}

bool isValidIntegrityHash(std::string_view integrity) noexcept {
    if (integrity.size() != 71 || !integrity.starts_with("sha256:")) return false;
    std::string_view hex = integrity.substr(7);
    return std::ranges::all_of(hex, [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    });
}

} // namespace rook::pkg
