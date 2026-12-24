
#include "gigachat_token_provider.hpp"

#include <curl/curl.h>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <iomanip>
#include <random>
#include <sstream>
#include <string>
#include <utility>

#include "common/config.hpp"

namespace schools::service::providers::gigachat {

namespace {

using json = nlohmann::json;

// Генерация UUID v4 для обязательного заголовка RqUID.
std::string GenerateUuidV4() {
  std::array<std::uint8_t, 16> bytes{};

  std::random_device random_device;

  for (auto& byte : bytes) {
    byte = static_cast<std::uint8_t>(random_device() & 0xFF);
  }

  // UUID version 4.
  bytes[6] = (bytes[6] & 0x0F) | 0x40;

  // UUID variant.
  bytes[8] = (bytes[8] & 0x3F) | 0x80;

  std::ostringstream result;
  result << std::hex << std::setfill('0');

  for (std::size_t i = 0; i < bytes.size(); ++i) {
    if (i == 4 || i == 6 || i == 8 || i == 10) {
      result << '-';
    }

    result << std::setw(2)
           << static_cast<unsigned int>(bytes[i]);
  }

  return result.str();
}

size_t WriteCallback(
    char* data,
    size_t size,
    size_t count,
    void* userdata) {

  const size_t total_size = size * count;
  auto* response = static_cast<std::string*>(userdata);

  try {
    response->append(data, total_size);
    return total_size;
  } catch (...) {
    return 0;
  }
}

}  // namespace

GigaChatTokenProvider::GigaChatTokenProvider(const Config& config)
    : config_{config} {}

Result<std::string> GigaChatTokenProvider::GetAccessToken() const {
  std::lock_guard lock(mutex_);

  const auto now = std::chrono::steady_clock::now();

  // Используем сохранённый токен, пока он действителен.
  if (cached_token_ &&
      now < cached_token_->expires_at) {
    return cached_token_->access_token;
  }

  cached_token_.reset();

  if (config_.giga_chat_auth_key.empty()) {
    return MakeError(
        Errc::kInvalidArgument,
        "GigaChat authorization key is not configured");
  }

  if (config_.giga_chat_scope.empty()) {
    return MakeError(
        Errc::kInvalidArgument,
        "GigaChat scope is not configured");
  }

  CURL* curl = curl_easy_init();

  if (!curl) {
    return MakeError(
        Errc::kInternal,
        "Failed to initialize CURL");
  }

  // Временно для локального тестирования.
  // В рабочей конфигурации проверку сертификатов нужно включить.
  curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
  curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);

  std::string response;

  struct curl_slist* headers = nullptr;

  // Заголовки OAuth-запроса.
  const std::string authorization =
      "Authorization: Basic " + config_.giga_chat_auth_key;

  const std::string request_id = GenerateUuidV4();
  const std::string rq_uid = "RqUID: " + request_id;

  auto add_header = [&headers](const std::string& value) {
    curl_slist* updated =
        curl_slist_append(headers, value.c_str());

    if (!updated) {
      return false;
    }

    headers = updated;
    return true;
  };

  if (!add_header("Content-Type: application/x-www-form-urlencoded") ||
      !add_header("Accept: application/json") ||
      !add_header(authorization) ||
      !add_header(rq_uid)) {

    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    return MakeError(
        Errc::kInternal,
        "Failed to create GigaChat OAuth headers");
  }

  // Кодируем scope как application/x-www-form-urlencoded.
  char* escaped_scope = curl_easy_escape(
      curl,
      config_.giga_chat_scope.c_str(),
      static_cast<int>(config_.giga_chat_scope.size()));

  if (!escaped_scope) {
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    return MakeError(
        Errc::kInternal,
        "Failed to encode GigaChat OAuth scope");
  }

  const std::string body =
      "scope=" + std::string(escaped_scope);

  curl_free(escaped_scope);

  curl_easy_setopt(
      curl,
      CURLOPT_URL,
      config_.giga_chat_oauth_url.c_str());

  curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
  curl_easy_setopt(curl, CURLOPT_POST, 1L);

  curl_easy_setopt(
      curl,
      CURLOPT_POSTFIELDS,
      body.c_str());

  curl_easy_setopt(
      curl,
      CURLOPT_POSTFIELDSIZE,
      static_cast<long>(body.size()));

  curl_easy_setopt(
      curl,
      CURLOPT_WRITEFUNCTION,
      WriteCallback);

  curl_easy_setopt(
      curl,
      CURLOPT_WRITEDATA,
      &response);

  curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
  curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
  curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);

  // Выполняем OAuth-запрос.
  const CURLcode curl_result =
      curl_easy_perform(curl);

  long http_status = 0;

  curl_easy_getinfo(
      curl,
      CURLINFO_RESPONSE_CODE,
      &http_status);

  curl_slist_free_all(headers);
  curl_easy_cleanup(curl);

  if (curl_result != CURLE_OK) {
    spdlog::error(
        "GigaChat OAuth request failed: {}",
        curl_easy_strerror(curl_result));

    return MakeError(
        Errc::kNetwork,
        "GigaChat OAuth request failed: {}",
        curl_easy_strerror(curl_result));
  }

  // Показываем тело ответа, чтобы диагностировать HTTP 400.
  if (http_status != 200) {
    spdlog::error(
        "GigaChat OAuth returned HTTP status {}. Response: {}",
        http_status,
        response);

    return MakeError(
        Errc::kUnavailable,
        "GigaChat OAuth returned HTTP status {}",
        http_status);
  }

  // Разбираем полученный токен.
  try {
    const auto json_response = json::parse(response);

    const std::string access_token =
        json_response.at("access_token").get<std::string>();

    if (access_token.empty()) {
      return MakeError(
          Errc::kParse,
          "GigaChat returned an empty access token");
    }

    const auto expires_at =
        json_response.at("expires_at").get<std::int64_t>();

    // Поддерживаем Unix timestamp в секундах
    // и миллисекундах.
    std::chrono::system_clock::time_point expiration_time;

    if (expires_at > 100'000'000'000LL) {
      expiration_time =
          std::chrono::system_clock::time_point{
              std::chrono::milliseconds{expires_at}};
    } else {
      expiration_time =
          std::chrono::system_clock::time_point{
              std::chrono::seconds{expires_at}};
    }

    const auto current_time =
        std::chrono::system_clock::now();

    const auto remaining =
        std::chrono::duration_cast<std::chrono::seconds>(
            expiration_time - current_time);

    if (remaining.count() <= 0) {
      return MakeError(
          Errc::kUnavailable,
          "GigaChat returned an expired access token");
    }

    // Обновляем токен за 60 секунд до истечения срока действия.
    if (remaining > std::chrono::seconds{60}) {
      cached_token_ = CachedToken{
          access_token,
          std::chrono::steady_clock::now() +
              remaining - std::chrono::seconds{60}};
    }

    return access_token;

  } catch (const json::exception& exception) {
    spdlog::error(
        "Failed to parse GigaChat OAuth response: {}",
        exception.what());

    return MakeError(
        Errc::kParse,
        "Failed to parse GigaChat OAuth response: {}",
        exception.what());
  }
}

}  // namespace schools::service::providers::gigachat
