#include "openalex/snapshot_reader.hpp"

#include <curl/curl.h>
#include <zlib.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <algorithm>
#include <unordered_set>
#include <spdlog/spdlog.h>


namespace schools::openalex {
namespace {

constexpr std::size_t kOutputBytes = std::size_t{64} * 1024;
constexpr std::size_t kMaxLineBytes = std::size_t{32} * 1024 * 1024;

class SnapshotStream {
 public:
  SnapshotStream(const SnapshotWorkSink& sink, std::atomic<std::uint64_t>* received)
      : sink_{&sink}, received_{received} {}

  SnapshotStream(const RussianAuthorIdSink& sink)
      : russian_id_sink_{&sink}, received_{nullptr} {}


  SnapshotStream(const SnapshotStream&) = delete;
  SnapshotStream& operator=(const SnapshotStream&) = delete;
  SnapshotStream(SnapshotStream&&) = delete;
  SnapshotStream& operator=(SnapshotStream&&) = delete;

  ~SnapshotStream() {
    if (gzip_) {
      inflateEnd(&gzip_stream_);
    }
  }

  Status InitGzip() {
    gzip_ = inflateInit2(&gzip_stream_, MAX_WBITS + 16) == Z_OK;
    if (!gzip_) {
      return MakeError(Errc::kInternal, "cannot initialize gzip reader");
    }
    return {};
  }

  static std::size_t Write(char* data, std::size_t size, std::size_t count,
                           void* context) {
    auto& reader = *static_cast<SnapshotStream*>(context);
    try {
      const auto bytes = size * count;
      // Count compressed payload bytes, before gzip expands the input.
      if (reader.received_ != nullptr) {
        reader.received_->fetch_add(bytes, std::memory_order_relaxed);
      }
      auto status = reader.Consume(data, bytes);
      if (status) {
        return bytes;
      }
      reader.error_ = std::move(status.error());
    } catch (const std::exception& error) {
      reader.error_ = Error{.code = Errc::kInternal, .message = error.what()};
    }
    return 0;
  }

  Status Finish(CURLcode status, std::int64_t http_status) {
    if (http_status != 0 && http_status != 200) {
      return MakeError(Errc::kNetwork, "snapshot file download failed: HTTP {}",
                       http_status);
    }
    if (error_) {
      return std::unexpected(std::move(*error_));
    }
    if (status != CURLE_OK) {
      return MakeError(Errc::kNetwork, "snapshot file download failed: curl={}",
                       static_cast<int>(status));
    }
    if (gzip_ && !ended_) {
      return MakeError(Errc::kParse, "incomplete snapshot gzip stream");
    }
    return FinishLine();
  }

  Status FinishLocal() {
    if (error_) {
      return std::unexpected(std::move(*error_));
    }
    if (gzip_ && !ended_) {
      return MakeError(Errc::kParse, "incomplete snapshot gzip stream");
    }
    return FinishLine();
  }

 private:
  const SnapshotWorkSink* sink_{nullptr};
  const RussianAuthorIdSink* russian_id_sink_{nullptr};
  std::atomic<std::uint64_t>* received_{nullptr};
  Status Consume(char* data, std::size_t size) {
    if (!gzip_) {
      return ConsumeText({data, size});
    }
    if (ended_) {
      return MakeError(Errc::kParse, "trailing data after gzip stream");
    }
    // libcurl supplies at most CURL_MAX_WRITE_SIZE bytes in a body callback.
    gzip_stream_.next_in = reinterpret_cast<Bytef*>(data);
    gzip_stream_.avail_in = static_cast<uInt>(size);
    while (gzip_stream_.avail_in != 0 || gzip_stream_.avail_out == 0) {
      gzip_stream_.next_out = reinterpret_cast<Bytef*>(output_.data());
      gzip_stream_.avail_out = static_cast<uInt>(output_.size());
      const int status = inflate(&gzip_stream_, Z_NO_FLUSH);
      if (status == Z_BUF_ERROR && gzip_stream_.avail_in == 0) {
        break;
      }
      if (status != Z_OK && status != Z_STREAM_END) {
        return MakeError(Errc::kParse, "invalid snapshot gzip stream");
      }
      auto consumed = ConsumeText(
          {output_.data(), output_.size() - gzip_stream_.avail_out});
      if (!consumed) {
        return consumed;
      }
      if (status == Z_STREAM_END) {
        ended_ = true;
        if (gzip_stream_.avail_in != 0) {
          return MakeError(Errc::kParse, "trailing data after gzip stream");
        }
        break;
      }
    }
    return {};
  }

  Status ConsumeText(std::string_view text) {
    while (!text.empty()) {
      const auto newline = text.find('\n');
      const auto fragment = text.substr(0, newline);
      if (fragment.size() > kMaxLineBytes - line_.size()) {
        return MakeError(Errc::kParse, "snapshot JSONL line exceeds 32 MiB");
      }
      line_.append(fragment);
      if (newline == std::string_view::npos) {
        break;
      }
      auto parsed = FinishLine();
      if (!parsed) {
        return parsed;
      }
      text.remove_prefix(newline + 1);
    }
    return {};
  }

Status FinishLine() {
  if (line_.empty()) {
    return {};
  }

  try {
    auto json = nlohmann::json::parse(line_);
    line_.clear();

    if (russian_id_sink_ != nullptr) {
      auto ids = ParseRussianAuthorIds(json);
      if (!ids) {
        return std::unexpected(ids.error());
      }
      return (*russian_id_sink_)(std::move(*ids));
    }

    auto record = ParseWorkRecord(json);
    if (!record) {
      return std::unexpected(record.error());
    }

    return (*sink_)(std::move(*record));
  } catch (const nlohmann::json::exception& error) {
    return MakeError(
        Errc::kParse,
        "invalid snapshot work: {}",
        error.what());
  }
}

  z_stream gzip_stream_{};
  bool gzip_{false};
  bool ended_{false};
  std::array<char, kOutputBytes> output_{};
  std::string line_;
  std::optional<Error> error_;
};

}  // namespace


bool FilterToRussianAuthors(
    ParsedWork& record,
    const std::unordered_set<std::string>& russian_author_ids
) {
    auto& author_ids = record.work.author_ids;

    std::unordered_set<std::string> latest_russian_ids;
    for (const auto& author : record.authors) {
        if (author.country_code == "RU") {
            latest_russian_ids.insert(author.openalex_id);
        } else if (author.country_code.empty() &&
                   russian_author_ids.contains(author.openalex_id)) {
            latest_russian_ids.insert(author.openalex_id);
        }
    }

    author_ids.erase(
        std::remove_if(
            author_ids.begin(),
            author_ids.end(),
            [&](const std::string& id) {
                return !latest_russian_ids.contains(id);
            }),
        author_ids.end()
    );

    if (author_ids.empty()) {
        return false;
    }

    record.authors.erase(
        std::remove_if(
            record.authors.begin(),
            record.authors.end(),
            [&](const domain::Author& author) {
                return !latest_russian_ids.contains(author.openalex_id);
            }),
        record.authors.end()
    );

    return true;
}

struct FileWriteContext {
    std::FILE* file{};
    std::atomic<std::uint64_t>* received{};
    bool write_error{};
};

std::size_t WriteToFile(char* data, std::size_t size,
                        std::size_t count, void* userdata) {
    auto* context = static_cast<FileWriteContext*>(userdata);

    if (size != 0 &&
        count > std::numeric_limits<std::size_t>::max() / size) {
        context->write_error = true;
        return 0;
    }

    const std::size_t bytes = size * count;
    if (bytes == 0) {
        return 0;
    }

    const std::size_t written =
        std::fwrite(data, 1, bytes, context->file);

    if (context->received != nullptr && written > 0) {
        context->received->fetch_add(
            static_cast<std::uint64_t>(written),
            std::memory_order_relaxed);
    }

    if (written != bytes) {
        context->write_error = true;
        return 0;
    }

    return written;
}

Status DownloadSnapshotFileToDisk(
    std::string_view url,
    const std::filesystem::path& destination,
    std::atomic<std::uint64_t>* received) {

    if (url.empty()) {
        return MakeError(Errc::kNetwork, "Snapshot URL is empty");
    }

    std::error_code ec;

    if (std::filesystem::exists(destination, ec)) {
      if (ec) {
          return MakeError(
              Errc::kInternal,
              "Cannot check destination: {}",
              ec.message());
      }

      const auto file_size =
          std::filesystem::file_size(destination, ec);

      if (!ec && file_size > 0) {
          spdlog::info(
              "Reusing existing snapshot file: {}",
              destination.string());
          return {};
      }

      return MakeError(
          Errc::kInternal,
          "Existing snapshot file is empty or inaccessible: {}",
          destination.string());
    }

    if (ec) {
        return MakeError(
            Errc::kInternal,
            "Cannot check destination: {}",
            ec.message());
    }

    const auto parent = destination.parent_path();

    if (!parent.empty()) {
        std::filesystem::create_directories(parent, ec);

        if (ec) {
            return MakeError(
                Errc::kInternal,
                "Cannot create snapshot directory: {}",
                ec.message());
        }
    }

    auto temp = destination;
    temp += ".part";

    if (std::filesystem::exists(temp, ec)) {
        return MakeError(
            Errc::kInternal,
            "Temporary snapshot file already exists: {}",
            temp.string());
    }

    if (ec) {
        return MakeError(
            Errc::kInternal,
            "Cannot check temporary file: {}",
            ec.message());
    }

    std::FILE* file = std::fopen(temp.string().c_str(), "wb");

    if (file == nullptr) {
        return MakeError(
            Errc::kInternal,
            "Cannot open temporary snapshot file: {}",
            temp.string());
    }

    FileWriteContext context{
        .file = file,
        .received = received
    };

    CURL* curl = curl_easy_init();

    if (curl == nullptr) {
        std::fclose(file);
        std::filesystem::remove(temp, ec);

        return MakeError(Errc::kNetwork, "curl_easy_init failed");
    }

    const std::string url_string(url);

    curl_easy_setopt(curl, CURLOPT_URL, url_string.c_str());
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1024L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 120L);

    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteToFile);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &context);

    const CURLcode result = curl_easy_perform(curl);

    long response_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &response_code);

    curl_easy_cleanup(curl);

    const bool flush_ok = std::fflush(file) == 0;
    const bool close_ok = std::fclose(file) == 0;

    if (result != CURLE_OK || context.write_error ||
        !flush_ok || !close_ok || response_code != 200) {

        std::filesystem::remove(temp, ec);

        if (context.write_error || !flush_ok || !close_ok) {
            return MakeError(
                Errc::kInternal,
                "Failed to write snapshot file: {}",
                temp.string());
        }

        if (result != CURLE_OK) {
            return MakeError(
                Errc::kNetwork,
                "Snapshot download failed: curl={}",
                curl_easy_strerror(result));
        }

        return MakeError(
            Errc::kNetwork,
            "Snapshot download failed: HTTP {}",
            response_code);
    }

    std::filesystem::rename(temp, destination, ec);

    if (ec) {
        const auto message = ec.message();
        std::filesystem::remove(temp, ec);

        return MakeError(
            Errc::kInternal,
            "Cannot finalize snapshot file: {}",
            message);
    }

    return {};
}

Status StreamSnapshotWorksFileFromDisk(
    const std::filesystem::path& path,
    const SnapshotWorkSink& sink,
    std::atomic<std::uint64_t>* received) {
  std::FILE* file = std::fopen(path.string().c_str(), "rb");
  if (file == nullptr) {
    return MakeError(
        Errc::kInternal,
        "Cannot open local snapshot file: {}",
        path.string());
  }

  const auto close_file = [](std::FILE* value) {
    if (value != nullptr) {
      std::fclose(value);
    }
  };
  const std::unique_ptr<std::FILE, decltype(close_file)> file_guard{
      file, close_file};

  SnapshotStream stream{sink, received};

  if (auto initialized = stream.InitGzip(); !initialized) {
    return initialized;
  }

  std::array<char, kOutputBytes> buffer{};

  while (true) {
    const std::size_t bytes =
        std::fread(buffer.data(), 1, buffer.size(), file);

    if (bytes > 0) {
      const auto consumed =
          SnapshotStream::Write(buffer.data(), 1, bytes, &stream);

      if (consumed != bytes) {
        return stream.FinishLocal();
      }
    }

    if (bytes < buffer.size()) {
      if (std::ferror(file)) {
        return MakeError(
            Errc::kInternal,
            "Failed to read local snapshot file: {}",
            path.string());
      }

      if (std::feof(file)) {
        break;
      }
    }
  }

  return stream.FinishLocal();
}

Status StreamSnapshotRussianAuthorIdsFromDisk(
    const std::filesystem::path& path,
    const RussianAuthorIdSink& sink) {
  std::FILE* file = std::fopen(path.string().c_str(), "rb");

  if (file == nullptr) {
    return MakeError(
        Errc::kInternal,
        "Cannot open local snapshot file: {}",
        path.string());
  }

  const auto close_file = [](std::FILE* value) {
    if (value != nullptr) {
      std::fclose(value);
    }
  };

  const std::unique_ptr<std::FILE, decltype(close_file)> file_guard{
      file, close_file};

  SnapshotStream stream{sink};

  if (auto initialized = stream.InitGzip(); !initialized) {
    return initialized;
  }

  std::array<char, kOutputBytes> buffer{};

  while (true) {
    const std::size_t bytes =
        std::fread(buffer.data(), 1, buffer.size(), file);

    if (bytes > 0) {
      const auto consumed =
          SnapshotStream::Write(buffer.data(), 1, bytes, &stream);

      if (consumed != bytes) {
        return stream.FinishLocal();
      }
    }

    if (bytes < buffer.size()) {
      if (std::ferror(file)) {
        return MakeError(
            Errc::kInternal,
            "Failed to read local snapshot file: {}",
            path.string());
      }

      if (std::feof(file)) {
        break;
      }
    }
  }

  return stream.FinishLocal();
}

Status StreamSnapshotWorksFile(std::string_view url, const SnapshotWorkSink& sink, std::atomic<std::uint64_t>* received) {
  const std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl{
      curl_easy_init(), curl_easy_cleanup};
  if (!curl) {
    return MakeError(Errc::kNetwork, "curl_easy_init failed");
  }
  SnapshotStream stream{sink, received};
  if (url.ends_with(".gz")) {
    if (auto initialized = stream.InitGzip(); !initialized) {
      return initialized;
    }
  }
  const std::string address{url};
  curl_easy_setopt(curl.get(), CURLOPT_URL, address.c_str());
  curl_easy_setopt(curl.get(), CURLOPT_FOLLOWLOCATION, 0L);
  curl_easy_setopt(curl.get(), CURLOPT_FAILONERROR, 1L);
  curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(curl.get(), CURLOPT_CONNECTTIMEOUT, 20L);
  curl_easy_setopt(curl.get(), CURLOPT_LOW_SPEED_LIMIT, 1024L);
  curl_easy_setopt(curl.get(), CURLOPT_LOW_SPEED_TIME, 120L);
  curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, SnapshotStream::Write);
  curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &stream);
  const auto status = curl_easy_perform(curl.get());
  long http_status{0};  // NOLINT(google-runtime-int): libcurl requires long*.
  curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &http_status);
  return stream.Finish(status, http_status);
}

Result<std::vector<ParsedWork>> ReadSnapshotWorksFile(std::string_view url) {
  std::vector<ParsedWork> works;
  auto status = StreamSnapshotWorksFile(url, [&](ParsedWork&& record) -> Status {
    works.push_back(std::move(record));
    return {};
  });
  if (!status) {
    return std::unexpected(status.error());
  }
  return works;
}

}  // namespace schools::openalex
