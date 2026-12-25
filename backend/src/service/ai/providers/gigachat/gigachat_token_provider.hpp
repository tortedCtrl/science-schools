#pragma once

#include <chrono>
#include <mutex>
#include <optional>
#include <string>

#include "common/error.hpp"

namespace schools {

struct Config;

namespace service::providers::gigachat {

class GigaChatTokenProvider {
 public:
  explicit GigaChatTokenProvider(const Config& config);

  [[nodiscard]]
  Result<std::string> GetAccessToken() const;

 private:
  struct CachedToken {
    std::string access_token;
    std::chrono::steady_clock::time_point expires_at;
  };

  const Config& config_;

  mutable std::mutex mutex_;
  mutable std::optional<CachedToken> cached_token_;
};

}  // namespace service::providers::gigachat
}  // namespace schools