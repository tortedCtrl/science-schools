#include "semantic/e5_embedder.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <ranges>
#include <string>
#include <vector>

namespace schools::semantic {
namespace {

constexpr std::int64_t kBosId{0};
constexpr std::int64_t kEosId{2};
constexpr std::int64_t kUnkId{3};

}  // namespace

E5Embedder::E5Embedder(const std::filesystem::path& model_path)
    : session_{environment_, model_path.c_str(), Ort::SessionOptions{}} {}

Result<std::unique_ptr<E5Embedder>> E5Embedder::Load(
    const std::filesystem::path& model_directory) {
  try {
    auto embedder = std::unique_ptr<E5Embedder>{
        new E5Embedder{model_directory / "model_O4.onnx"}};
    const auto status = embedder->tokenizer_.Load(
        (model_directory / "sentencepiece.bpe.model").string());
    if (!status.ok()) {
      return MakeError(Errc::kUnavailable, "load E5 tokenizer: {}",
                       status.ToString());
    }
    if (embedder->tokenizer_.unk_id() != 0) {
      return MakeError(Errc::kInternal,
                       "unexpected E5 tokenizer unknown token ID");
    }
    return embedder;
  } catch (const Ort::Exception& error) {
    return MakeError(Errc::kUnavailable, "load E5 model: {}", error.what());
  }
}

Result<E5Embedder::Embedding> E5Embedder::Embed(std::string_view text,
                                                TextKind kind) {
  if (text.empty() || std::ranges::all_of(text, [](unsigned char ch) {
        return std::isspace(ch) != 0;
      })) {
    return MakeError(Errc::kInvalidArgument, "embedding text is empty");
  }

  const std::string prefixed =
      std::string{kind == TextKind::kQuery ? "query: " : "passage: "} +
      std::string{text};
  std::vector<int> pieces;
  const auto status = tokenizer_.Encode(prefixed, &pieces);
  if (!status.ok()) {
    return MakeError(Errc::kParse, "tokenize E5 text: {}", status.ToString());
  }

  const std::size_t piece_count = std::min(pieces.size(), kMaxTokens - 2);
  std::vector<std::int64_t> input_ids;
  input_ids.reserve(piece_count + 2);
  input_ids.push_back(kBosId);
  for (std::size_t index{0}; index < piece_count; ++index) {
    input_ids.push_back(pieces[index] == 0 ? kUnkId : pieces[index] + 1);
  }
  input_ids.push_back(kEosId);
  std::vector<std::int64_t> attention_mask(input_ids.size(), 1);
  std::vector<std::int64_t> token_type_ids(input_ids.size(), 0);
  const std::array<std::int64_t, 2> shape{
      1, static_cast<std::int64_t>(input_ids.size())};

  try {
    const auto memory =
        Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    std::vector<Ort::Value> tensors;
    tensors.push_back(Ort::Value::CreateTensor<std::int64_t>(
        memory, input_ids.data(), input_ids.size(), shape.data(),
        shape.size()));
    tensors.push_back(Ort::Value::CreateTensor<std::int64_t>(
        memory, attention_mask.data(), attention_mask.size(), shape.data(),
        shape.size()));

    const std::array<const char*, 3> input_names{"input_ids", "attention_mask",
                                                 "token_type_ids"};
    if (session_.GetInputCount() == 3) {
      tensors.push_back(Ort::Value::CreateTensor<std::int64_t>(
          memory, token_type_ids.data(), token_type_ids.size(), shape.data(),
          shape.size()));
    } else if (session_.GetInputCount() != 2) {
      return MakeError(Errc::kInternal, "unexpected E5 model input count");
    }
    const std::array<const char*, 1> output_names{"last_hidden_state"};
    auto outputs = session_.Run(Ort::RunOptions{nullptr}, input_names.data(),
                                tensors.data(), tensors.size(),
                                output_names.data(), output_names.size());
    const auto output_shape = outputs[0].GetTensorTypeAndShapeInfo().GetShape();
    if (output_shape !=
        std::vector<std::int64_t>{1, shape[1],
                                  static_cast<std::int64_t>(kDimensions)}) {
      return MakeError(Errc::kInternal, "unexpected E5 model output shape");
    }
    const auto* hidden = outputs[0].GetTensorData<float>();
    Embedding embedding{};
    for (std::size_t token{0}; token < input_ids.size(); ++token) {
      for (std::size_t dimension{0}; dimension < kDimensions; ++dimension) {
        embedding.at(dimension) += hidden[(token * kDimensions) + dimension];
      }
    }
    const auto count = static_cast<float>(input_ids.size());
    for (float& value : embedding) {
      value /= count;
    }
    const float squared_norm = std::inner_product(
        embedding.begin(), embedding.end(), embedding.begin(), 0.0F);
    if (!std::isfinite(squared_norm) || squared_norm <= 0.0F) {
      return MakeError(Errc::kInternal, "E5 model returned an invalid vector");
    }
    const float norm = std::sqrt(squared_norm);
    for (float& value : embedding) {
      value /= norm;
    }
    return embedding;
  } catch (const Ort::Exception& error) {
    return MakeError(Errc::kInternal, "run E5 model: {}", error.what());
  }
}

}  // namespace schools::semantic
