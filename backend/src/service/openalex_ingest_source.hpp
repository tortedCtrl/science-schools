#pragma once

#include <span>
#include <vector>

#include "common/config.hpp"
#include "common/error.hpp"
#include "common/rate_limiter.hpp"
#include "domain/models.hpp"
#include "openalex/client.hpp"

namespace schools::service {

class OpenAlexIngestSource {
 public:
  explicit OpenAlexIngestSource(const Config& config)
      : config_{config}, limiter_{config.openalex_rps} {}

  Result<std::vector<domain::Author>> LoadAuthors();
  Result<std::vector<domain::Work>> LoadWorks(
      std::span<const domain::Author> authors);

 private:
  [[nodiscard]] openalex::ClientOptions ClientOptions() const;

  const Config& config_;
  RateLimiter limiter_;
};

}  // namespace schools::service
