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

namespace schools::openalex {
namespace {

constexpr std::size_t kOutputBytes = std::size_t{64} * 1024;
constexpr std::size_t kMaxLineBytes = std::size_t{32} * 1024 * 1024;

class SnapshotStream {
 public:
  SnapshotStream(const SnapshotWorkSink& sink, std::atomic<std::uint64_t>* received)
      : sink_{sink}, received_{received} {}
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

 private:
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
      auto record = ParseWorkRecord(nlohmann::json::parse(line_));
      if (!record) {
        return std::unexpected(record.error());
      }
      line_.clear();
      return sink_(std::move(*record));
    } catch (const nlohmann::json::exception& error) {
      return MakeError(Errc::kParse, "invalid snapshot work: {}", error.what());
    }
  }

  const SnapshotWorkSink& sink_;
  std::atomic<std::uint64_t>* received_;
  z_stream gzip_stream_{};
  bool gzip_{false};
  bool ended_{false};
  std::array<char, kOutputBytes> output_{};
  std::string line_;
  std::optional<Error> error_;
};

}  // namespace

Status StreamSnapshotWorksFile(std::string_view url,
                               const SnapshotWorkSink& sink,
                               std::atomic<std::uint64_t>* received) {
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
