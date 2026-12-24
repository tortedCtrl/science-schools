#include "service/ai/ai_provider_factory.hpp"

#include <memory>

#include "common/config.hpp"
#include "service/ai/providers/gigachat/gigachat_provider.hpp"

namespace schools::service {

Result<std::unique_ptr<IAIProvider>> AIProviderFactory::Create(
    const Config& config) {
  switch (config.ai_provider) {
    case AIProviderKind::kGigaChat: {
      std::unique_ptr<IAIProvider> provider =
          std::make_unique<providers::gigachat::GigaChatProvider>(
              config);

      return provider;
    }
  }

  return MakeError(Errc::kInvalidArgument,
                   "Unsupported AI provider");
}

}  // namespace schools::service