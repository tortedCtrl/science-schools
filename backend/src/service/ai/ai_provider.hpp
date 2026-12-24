
#pragma once

#include <string>
#include <string_view>

#include "common/error.hpp"

namespace schools::service {

class IAIProvider {
 public:
  virtual ~IAIProvider() = default;

  [[nodiscard]]
  virtual Result<std::string> GenerateSummary(
      std::string_view graph_json) const = 0;
};

}  // namespace schools::service
