#include "ai_service.hpp"
#include "common/error.hpp"

#include <stdexcept>
#include <utility>

namespace schools::service {

AIService::AIService(std::unique_ptr<IAIProvider> provider)
    : provider_{std::move(provider)} {
  if (!provider_) {
    throw std::invalid_argument(
        "AIService requires a valid AI provider");
  }
}

Result<std::string> AIService::GenerateSummary(
    std::string_view graph_json) const {
  if (graph_json.empty()) {
    return MakeError(
        Errc::kInvalidArgument,
        "graph JSON is empty");
  }

  return provider_->GenerateSummary(graph_json);
}

}  // namespace schools::service