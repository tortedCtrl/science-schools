#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include <filesystem>

#include "common/error.hpp"

namespace schools::openalex {

struct SnapshotFile {
  std::string url;
  std::uint64_t content_length{};
};

struct SnapshotSelection {
  std::string release_date;
  std::vector<SnapshotFile> files;
  std::uint64_t manifest_files{};
  std::uint64_t manifest_bytes{};
  std::uint64_t selected_bytes{};
};

Result<SnapshotSelection> SelectSnapshotWorksFiles(std::string_view manifest,
                                                   double download_percent);
Result<SnapshotSelection> FetchSnapshotWorksFiles(double download_percent);
Result<SnapshotSelection> ResolveSnapshotArchiveFiles(
    const std::filesystem::path& archive_dir,
    std::string_view release_date,
    double download_percent);

}  // namespace schools::openalex
