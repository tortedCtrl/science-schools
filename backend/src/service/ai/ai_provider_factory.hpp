#pragma once

#include <memory>

#include "common/error.hpp"
#include "service/ai/ai_provider.hpp"

namespace schools {

struct Config;

namespace service {

class AIProviderFactory {
 public:
  [[nodiscard]]
  static Result<std::unique_ptr<IAIProvider>> Create(
      const Config& config);
};

}  // namespace service
}  // namespace schools