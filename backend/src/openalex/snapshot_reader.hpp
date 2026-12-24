#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string_view>
#include <vector>
#include <filesystem>
#include <unordered_set>


#include "common/error.hpp"
#include "openalex/parser.hpp"

namespace schools::openalex {

using SnapshotWorkSink = std::function<Status(ParsedWork&&)>;
using RussianAuthorIdSink = std::function<Status(std::unordered_set<std::string>&&)>;

bool FilterToRussianAuthors(
    ParsedWork& record,
    const std::unordered_set<std::string>& russian_author_ids
);

Status StreamSnapshotRussianAuthorIdsFromDisk(
    const std::filesystem::path& path,
    const RussianAuthorIdSink& sink);

Status StreamSnapshotWorksFile(std::string_view url,
                               const SnapshotWorkSink& sink,
                               std::atomic<std::uint64_t>* received = nullptr);

Status DownloadSnapshotFileToDisk(
    std::string_view url,
    const std::filesystem::path& destination,
    std::atomic<std::uint64_t>* received = nullptr);

Status StreamSnapshotWorksFileFromDisk(
    const std::filesystem::path& path,
    const SnapshotWorkSink& sink,
    std::atomic<std::uint64_t>* received = nullptr);

Result<std::vector<ParsedWork>> ReadSnapshotWorksFile(std::string_view url);

}  // namespace schools::openalex
