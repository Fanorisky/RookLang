#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace rook::pkg::detail {

struct ProjectFileOperations {
    std::function<int(const std::filesystem::path&, const std::filesystem::path&)> hardLink;
    std::function<int(const std::filesystem::path&, const std::filesystem::path&)> rename;
    std::function<int(const std::filesystem::path&)> unlink;
};

void commitProjectFiles(
    const std::filesystem::path& projectRoot,
    const std::vector<std::pair<std::string, std::string>>& filesToWrite,
    const std::vector<std::string>& filesToRemove,
    const ProjectFileOperations& operations);

} // namespace rook::pkg::detail
