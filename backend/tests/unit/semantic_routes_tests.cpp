#include <catch2/catch_test_macros.hpp>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "api/semantic_routes.hpp"
#include "repository/article_search_repository.hpp"
#include "repository/database.hpp"
#include "semantic/e5_embedder.hpp"

TEST_CASE("semantic search validates its request before using the model") {
  httplib::Request request{};
  httplib::Response response{};
  schools::repository::Database database{};
  schools::repository::ArticleSearchRepository article_search{database};

  schools::api::HandleSemanticSearch(request, response, nullptr,
                                     article_search);
  CHECK(response.status == 400);

  request.params.emplace("q", "computer vision");
  schools::api::HandleSemanticSearch(request, response, nullptr,
                                     article_search);
  CHECK(response.status == 400);

  request.params.emplace("algorithm", "other");
  schools::api::HandleSemanticSearch(request, response, nullptr,
                                     article_search);
  CHECK(response.status == 400);
}

TEST_CASE("semantic search rejects blank and oversized queries") {
  httplib::Request request{};
  request.params.emplace("algorithm", "leiden");
  request.params.emplace("q", " \t ");
  httplib::Response response{};
  schools::repository::Database database{};
  schools::repository::ArticleSearchRepository article_search{database};

  schools::api::HandleSemanticSearch(request, response, nullptr,
                                     article_search);
  CHECK(response.status == 400);

  request.params.clear();
  request.params.emplace("algorithm", "bigclam");
  request.params.emplace("q", std::string(1025, 'x'));
  schools::api::HandleSemanticSearch(request, response, nullptr,
                                     article_search);
  CHECK(response.status == 400);
}

TEST_CASE("semantic search reports an unavailable model") {
  httplib::Request request{};
  request.params.emplace("q", "computer vision");
  request.params.emplace("algorithm", "bigclam");
  httplib::Response response{};
  schools::repository::Database database{};
  schools::repository::ArticleSearchRepository article_search{database};

  schools::api::HandleSemanticSearch(request, response, nullptr,
                                     article_search);

  CHECK(response.status == 503);
  CHECK(response.body.find("semantic model is unavailable") !=
        std::string::npos);
}

TEST_CASE("semantic search reports an unopened database") {
  const char* model_directory = std::getenv("SCIENCE_E5_MODEL_DIR");
  if (model_directory == nullptr) {
    SKIP("Set SCIENCE_E5_MODEL_DIR to run the real model test");
  }

  auto model = schools::semantic::E5Embedder::Load(
      std::filesystem::path{model_directory});
  REQUIRE(model.has_value());
  httplib::Request request{};
  request.params.emplace("q", "компьютерное зрение");
  request.params.emplace("algorithm", "leiden");
  httplib::Response response{};
  schools::repository::Database database{};
  schools::repository::ArticleSearchRepository article_search{database};

  schools::api::HandleSemanticSearch(request, response, model->get(),
                                     article_search);

  CHECK(response.status == 500);
  CHECK(response.body.find("semantic article search failed") != std::string::npos);
}

TEST_CASE("semantic search validates the similarity threshold before inference") {
  schools::repository::Database database{};
  schools::repository::ArticleSearchRepository search{database};
  for (const auto* threshold : {"", "nan", "1.1", "-1.1", "0.8junk"}) {
    httplib::Request request{};
    request.params.emplace("q", "medical imaging");
    request.params.emplace("algorithm", "graphchi");
    request.params.emplace("min_similarity", threshold);
    httplib::Response response{};
    schools::api::HandleSemanticSearch(request, response, nullptr, search);
    CHECK(response.status == 400);
    CHECK(response.body.find("min_similarity") != std::string::npos);
  }
}
