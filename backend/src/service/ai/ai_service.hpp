#pragma once

#include <memory>
#include <string>
#include <string_view>

#include "ai_provider.hpp"

namespace schools::service {

class AIService {
 public:
  explicit AIService(std::unique_ptr<IAIProvider> provider);

  [[nodiscard]]
  Result<std::string> GenerateSummary(
      std::string_view graph_json) const;

 private:
  std::unique_ptr<IAIProvider> provider_;
};

}  // namespace schools::service