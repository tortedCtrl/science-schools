#include "openalex/snapshot_manifest.hpp"

#include <curl/curl.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <filesystem>

namespace schools::openalex {
namespace {

constexpr std::string_view kManifestUrl =
    "https://openalex.s3.amazonaws.com/data/jsonl/works/manifest.json";
constexpr std::string_view kS3Prefix = "s3://openalex/";
constexpr std::string_view kHttpsPrefix = "https://openalex.s3.amazonaws.com/";
constexpr std::size_t kMaxManifestBytes = std::size_t{32} * 1024 * 1024;

std::size_t WriteManifest(char* data, std::size_t size, std::size_t count,
                          void* context) {
  auto* body = static_cast<std::string*>(context);
  const std::size_t bytes = size * count;
  if (bytes > kMaxManifestBytes - body->size()) {
    return 0;
  }
  body->append(data, bytes);
  return bytes;
}

}  // namespace

Result<SnapshotSelection> SelectSnapshotWorksFiles(std::string_view manifest,
                                                   double download_percent) {
  if (!std::isfinite(download_percent) || download_percent <= 0.0 ||
      download_percent > 100.0) {
    return MakeError(Errc::kInvalidArgument,
                     "snapshot.download_percent must be in (0, 100]");
  }

  try {
    const auto json = nlohmann::json::parse(manifest);
    if (json.at("entity").get<std::string>() != "works" ||
        json.at("format").get<std::string>() != "jsonl") {
      return MakeError(Errc::kParse, "expected JSONL works manifest");
    }
    SnapshotSelection selection;
    selection.release_date = json.at("date").get<std::string>();
    const auto& files = json.at("files");
    if (!files.is_array() || files.empty()) {
      return MakeError(Errc::kParse, "works manifest contains no files");
    }
    selection.manifest_files = files.size();
    selection.files.reserve(files.size());
    for (const auto& file : files) {
      const std::string object = file.at("url").get<std::string>();
      std::string url;
      if (object.starts_with(kS3Prefix)) {
        url = std::string(kHttpsPrefix) + object.substr(kS3Prefix.size());
      } else if (object.starts_with(kHttpsPrefix)) {
        url = object;
      } else {
        return MakeError(Errc::kParse, "unsupported snapshot object URL");
      }
      if (!url.starts_with(std::string(kHttpsPrefix) +
                           "data/jsonl/works/") ||
          !url.ends_with(".gz")) {
        return MakeError(Errc::kParse, "unexpected works object URL");
      }
      const auto bytes = file.at("meta").at("content_length")
                             .get<std::uint64_t>();
      if (bytes > std::numeric_limits<std::uint64_t>::max() -
                      selection.manifest_bytes) {
        return MakeError(Errc::kParse, "manifest size overflow");
      }
      selection.manifest_bytes += bytes;
      selection.files.push_back(
          {.url = std::move(url), .content_length = bytes});
    }
    std::ranges::sort(selection.files, [](const SnapshotFile& left,
                                           const SnapshotFile& right) {
      const auto left_hash = std::hash<std::string_view>{}(left.url);
      const auto right_hash = std::hash<std::string_view>{}(right.url);
      return left_hash == right_hash ? left.url < right.url
                                     : left_hash < right_hash;
    });
    const auto count = static_cast<std::size_t>(std::ceil(
        static_cast<double>(selection.files.size()) * download_percent / 100.0));
    selection.files.resize(std::clamp(count, std::size_t{1},
                                      selection.files.size()));
    for (const auto& file : selection.files) {
      selection.selected_bytes += file.content_length;
    }
    return selection;
  } catch (const nlohmann::json::exception& error) {
    return MakeError(Errc::kParse, "invalid works manifest: {}", error.what());
  }
}

Result<SnapshotSelection> FetchSnapshotWorksFiles(double download_percent) {
  if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
    return MakeError(Errc::kNetwork, "curl_global_init failed");
  }
  CURL* curl = curl_easy_init();
  if (curl == nullptr) {
    return MakeError(Errc::kNetwork, "curl_easy_init failed");
  }
  std::string body;
  const std::string address(kManifestUrl);
  curl_easy_setopt(curl, CURLOPT_URL, address.c_str());
  curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
  curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 20L);
  curl_easy_setopt(curl, CURLOPT_TIMEOUT, 60L);
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteManifest);
  curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
  const auto status = curl_easy_perform(curl);
  long http_status{};  // NOLINT(google-runtime-int): libcurl requires long*.
  curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_status);
  curl_easy_cleanup(curl);
  if (status != CURLE_OK || http_status != 200) {
    return MakeError(Errc::kNetwork,
                     "failed to fetch public works manifest: curl={}, HTTP {}",
                     static_cast<int>(status), http_status);
  }
  return SelectSnapshotWorksFiles(body, download_percent);
}

Result<SnapshotSelection> ResolveSnapshotArchiveFiles(
    const std::filesystem::path& archive_dir,
    std::string_view release_date,
    double download_percent) {
  if (!std::isfinite(download_percent) || download_percent <= 0.0 ||
      download_percent > 100.0) {
    return MakeError(Errc::kInvalidArgument,
                     "snapshot.download_percent must be in (0, 100]");
  }

  std::error_code ec;
  if (!std::filesystem::is_directory(archive_dir, ec) || ec) {
    return MakeError(Errc::kUnavailable,
                     "snapshot archive directory is unavailable: {}",
                     archive_dir.string());
  }

  std::filesystem::path files_dir = archive_dir;
  std::string resolved_release_date{release_date};

  if (!resolved_release_date.empty()) {
    files_dir /= resolved_release_date;
  } else {
    std::vector<std::filesystem::path> date_dirs;
    for (const auto& entry :
         std::filesystem::directory_iterator(archive_dir, ec)) {
      if (ec) {
        break;
      }
      if (entry.is_directory(ec) && !ec) {
        date_dirs.push_back(entry.path());
      }
    }
    if (ec) {
      return MakeError(Errc::kUnavailable,
                       "cannot scan snapshot archive directory: {}",
                       ec.message());
    }
    std::ranges::sort(date_dirs, [](const auto& left, const auto& right) {
      return left.filename().string() < right.filename().string();
    });
    for (auto iterator = date_dirs.rbegin(); iterator != date_dirs.rend();
         ++iterator) {
      std::error_code scan_ec;
      bool has_gzip = false;
      for (const auto& entry :
           std::filesystem::directory_iterator(*iterator, scan_ec)) {
        if (scan_ec) {
          break;
        }
        if (entry.is_regular_file(scan_ec) && !scan_ec &&
            entry.path().extension() == ".gz") {
          has_gzip = true;
          break;
        }
      }
      if (!scan_ec && has_gzip) {
        files_dir = *iterator;
        resolved_release_date = iterator->filename().string();
        break;
      }
    }
  }

  if (!std::filesystem::is_directory(files_dir, ec) || ec) {
    return MakeError(Errc::kUnavailable,
                     "snapshot archive files directory is unavailable: {}",
                     files_dir.string());
  }

  std::vector<std::filesystem::path> paths;
  for (const auto& entry :
       std::filesystem::directory_iterator(files_dir, ec)) {
    if (ec) {
      break;
    }
    if (entry.is_regular_file(ec) && !ec &&
        entry.path().extension() == ".gz") {
      paths.push_back(entry.path());
    }
  }
  if (ec) {
    return MakeError(Errc::kUnavailable,
                     "cannot scan snapshot archive: {}", ec.message());
  }
  if (paths.empty()) {
    return MakeError(Errc::kUnavailable,
                     "snapshot archive contains no .gz files: {}",
                     files_dir.string());
  }

  std::ranges::sort(paths, [](const auto& left, const auto& right) {
    std::uint64_t left_index{};
    std::uint64_t right_index{};
    const auto left_name = left.stem().string();
    const auto right_name = right.stem().string();
    const auto left_parsed = std::from_chars(
        left_name.data(), left_name.data() + left_name.size(), left_index);
    const auto right_parsed = std::from_chars(
        right_name.data(), right_name.data() + right_name.size(), right_index);
    if (left_parsed.ec == std::errc{} && left_parsed.ptr == left_name.data() + left_name.size() &&
        right_parsed.ec == std::errc{} && right_parsed.ptr == right_name.data() + right_name.size()) {
      return left_index < right_index;
    }
    return left.filename().string() < right.filename().string();
  });

  SnapshotSelection selection;
  selection.release_date =
      resolved_release_date.empty() ? "local" : resolved_release_date;
  selection.manifest_files = paths.size();
  selection.files.reserve(paths.size());
  for (const auto& path : paths) {
    ec.clear();
    const auto bytes = std::filesystem::file_size(path, ec);
    if (ec) {
      return MakeError(Errc::kUnavailable,
                       "cannot read snapshot archive file size: {}",
                       path.string());
    }
    selection.files.push_back(
        {.url = path.string(), .content_length = bytes});
    selection.manifest_bytes += bytes;
  }

  const auto count = static_cast<std::size_t>(std::ceil(
      static_cast<double>(selection.files.size()) * download_percent / 100.0));
  selection.files.resize(std::clamp(count, std::size_t{1},
                                    selection.files.size()));
  for (const auto& file : selection.files) {
    selection.selected_bytes += file.content_length;
  }
  return selection;
}

}  // namespace schools::openalex
