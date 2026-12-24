#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <numeric>
#include <string>

#include "semantic/e5_embedder.hpp"

using schools::semantic::E5Embedder;
using schools::semantic::TextKind;

TEST_CASE("E5 reports missing model files") {
  const auto model = E5Embedder::Load("/nonexistent-science-e5-model");
  CHECK_FALSE(model.has_value());
}

TEST_CASE("E5 embeds query and passage with unit length") {
  const char* model_directory = std::getenv("SCIENCE_E5_MODEL_DIR");
  if (model_directory == nullptr) {
    SKIP("Set SCIENCE_E5_MODEL_DIR to run the real model test");
  }

  auto model = E5Embedder::Load(std::filesystem::path{model_directory});
  REQUIRE(model.has_value());
  const auto query = (*model)->Embed("компьютерное зрение", TextKind::kQuery);
  const auto passage =
      (*model)->Embed("Computer vision for medical images", TextKind::kPassage);
  REQUIRE(query.has_value());
  REQUIRE(passage.has_value());
  CHECK(query->size() == E5Embedder::kDimensions);
  const auto norm = [](const E5Embedder::Embedding& vector) {
    return std::sqrt(
        std::inner_product(vector.begin(), vector.end(), vector.begin(), 0.0F));
  };
  CHECK(std::abs(norm(*query) - 1.0F) < 0.0001F);
  CHECK(std::abs(norm(*passage) - 1.0F) < 0.0001F);
  const float similarity =
      std::inner_product(query->begin(), query->end(), passage->begin(), 0.0F);
  CHECK(std::abs(similarity - 0.8444F) < 0.001F);
  CHECK_FALSE((*model)->Embed(" ", TextKind::kQuery).has_value());
}
