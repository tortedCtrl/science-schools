#pragma once

#include <string>
#include <string_view>

#include "common/config.hpp"
#include "common/error.hpp"

namespace schools::service {

class AIService {
 public:
  explicit AIService(const Config& config) : config_{config} {}

  [[nodiscard]] Result<std::string> GenerateSummary(std::string_view graph_json) const;

 private:
  const Config& config_;
};

}  // namespace schools::service