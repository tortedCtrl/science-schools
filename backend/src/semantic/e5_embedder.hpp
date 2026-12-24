#pragma once

#include <onnxruntime_cxx_api.h>
#include <sentencepiece_processor.h>

#include <array>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <string_view>

#include "common/error.hpp"

namespace schools::semantic {

enum class TextKind { kQuery, kPassage };

class E5Embedder {
 public:
  static constexpr std::size_t kDimensions{384};
  static constexpr std::size_t kMaxTokens{512};
  using Embedding = std::array<float, kDimensions>;

  static Result<std::unique_ptr<E5Embedder>> Load(
      const std::filesystem::path& model_directory);

  Result<Embedding> Embed(std::string_view text, TextKind kind);

 private:
  explicit E5Embedder(const std::filesystem::path& model_path);

  Ort::Env environment_{ORT_LOGGING_LEVEL_WARNING, "science-e5"};
  Ort::Session session_{nullptr};
  sentencepiece::SentencePieceProcessor tokenizer_{};
};

}  // namespace schools::semantic
