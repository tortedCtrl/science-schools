
#pragma once

#include <string>
#include <string_view>

#include "common/error.hpp"
#include "service/ai/ai_provider.hpp"
#include "service/ai/providers/gigachat/gigachat_token_provider.hpp"

namespace schools {

struct Config;

namespace service::providers::gigachat {

class GigaChatProvider final : public IAIProvider {
 public:
  explicit GigaChatProvider(const Config& config);

  [[nodiscard]]
  Result<std::string> GenerateSummary(
      std::string_view graph_json) const override;

 private:
  const Config& config_;
  mutable GigaChatTokenProvider token_provider_;
};

}  // namespace service::providers::gigachat
}  // namespace schools
