#include "openalex/snapshot_reader.hpp"

#include <curl/curl.h>
#include <nlohmann/json.hpp>
#include <zlib.h>

#include <array>
#include <algorithm>
#include <cstddef>
#include <exception>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace schools::openalex {
namespace {

constexpr std::size_t kOutputBytes = std::size_t{64} * 1024;

Result<ParsedWork> ParseLine(std::string_view line) {
  try {
    const auto item = nlohmann::json::parse(line);
    return ParseWorkRecord(item);
  } catch (const nlohmann::json::exception& error) {
    return MakeError(Errc::kParse, "invalid snapshot work: {}", error.what());
  }
}

std::size_t WriteData(char* data, std::size_t size, std::size_t count,
                      void* context) {
  auto* body = static_cast<std::string*>(context);
  const std::size_t bytes = size * count;
  body->append(data, bytes);
  return bytes;
}

Result<std::string> InflateGzip(std::string& compressed) {
  z_stream stream{};
  if (inflateInit2(&stream, MAX_WBITS + 16) != Z_OK) {
    return MakeError(Errc::kInternal, "cannot initialize gzip reader");
  }
  std::string text;
  std::array<char, kOutputBytes> output{};
  std::size_t input_offset{};
  while (true) {
    if (stream.avail_in == 0 && input_offset < compressed.size()) {
      const auto count = std::min<std::size_t>(
          compressed.size() - input_offset,
          std::numeric_limits<uInt>::max());
      stream.next_in = reinterpret_cast<Bytef*>(compressed.data() + input_offset);
      stream.avail_in = static_cast<uInt>(count);
      input_offset += count;
    }
    stream.next_out = reinterpret_cast<Bytef*>(output.data());
    stream.avail_out = static_cast<uInt>(output.size());
    const int status = inflate(&stream, Z_NO_FLUSH);
    text.append(output.data(), output.size() - stream.avail_out);
    if (status == Z_STREAM_END) {
      const bool trailing_data = stream.avail_in != 0 ||
                                 input_offset != compressed.size();
      inflateEnd(&stream);
      if (trailing_data) {
        return MakeError(Errc::kParse, "trailing data after gzip stream");
      }
      return text;
    }
    if (status != Z_OK ||
        (stream.avail_in == 0 && input_offset == compressed.size() &&
         stream.avail_out != 0)) {
      inflateEnd(&stream);
      return MakeError(Errc::kParse, "invalid or incomplete snapshot gzip stream");
    }
  }
}

Result<std::vector<ParsedWork>> ParseJsonlWorks(std::string_view text) {
  std::vector<ParsedWork> works;
  std::size_t offset{};
  while (offset < text.size()) {
    const auto newline = text.find('\n', offset);
    const auto end = newline == std::string_view::npos ? text.size() : newline;
    const auto line = text.substr(offset, end - offset);
    if (!line.empty()) {
      auto work = ParseLine(line);
      if (!work) {
        return std::unexpected{work.error()};
      }
      works.push_back(std::move(*work));
    }
    if (newline == std::string_view::npos) {
      break;
    }
    offset = newline + 1;
  }
  return works;
}

}  // namespace

Result<std::vector<ParsedWork>> ReadSnapshotWorksFile(std::string_view url) {
  std::string body;
  CURL* curl = curl_easy_init();
  if (curl == nullptr) {
    return MakeError(Errc::kNetwork, "curl_easy_init failed");
  }
  const std::string address(url);
  curl_easy_setopt(curl, CURLOPT_URL, address.c_str());
  curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
  curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 20L);
  curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1024L);
  curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 120L);
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteData);
  curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
  const auto status = curl_easy_perform(curl);
  long http_status{};  // NOLINT(google-runtime-int): libcurl requires long*.
  curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_status);
  curl_easy_cleanup(curl);
  if (status != CURLE_OK || (http_status != 0 && http_status != 200)) {
    return MakeError(Errc::kNetwork, "snapshot file download failed: curl={}, HTTP {}",
                     static_cast<int>(status), http_status);
  }
  if (url.ends_with(".gz")) {
    auto text = InflateGzip(body);
    if (!text) {
      return std::unexpected(text.error());
    }
    return ParseJsonlWorks(*text);
  }
  return ParseJsonlWorks(body);
}

}  // namespace schools::openalex
