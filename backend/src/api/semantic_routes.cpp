#include "api/semantic_routes.hpp"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <nlohmann/json.hpp>
#include <string>

#include "common/error.hpp"
#include "repository/article_search_repository.hpp"
#include "semantic/e5_embedder.hpp"

namespace schools::api {
namespace {

constexpr std::size_t kMaxQueryBytes{1024};
constexpr std::size_t kCandidateArticles{100};
constexpr std::size_t kMaxCommunityResults{20};

void SendJson(httplib::Response& response, int status, const char* body) {
  response.status = status;
  response.set_content(body, "application/json");
}

}  // namespace

void HandleSemanticSearch(const httplib::Request& request,
                          httplib::Response& response,
                          semantic::E5Embedder* embedder,
                          repository::ArticleSearchRepository& article_search) {
  if (!request.has_param("q")) {
    SendJson(response, 400, R"({"error":"q parameter is required"})");
    return;
  }
  if (!request.has_param("algorithm")) {
    SendJson(response, 400, R"({"error":"algorithm parameter is required"})");
    return;
  }

  const std::string algorithm = request.get_param_value("algorithm");
  if (algorithm != "leiden" && algorithm != "bigclam" &&
      algorithm != "graphchi") {
    SendJson(response, 400,
             R"({"error":"algorithm must be leiden, bigclam or graphchi"})");
    return;
  }

  const std::string query = request.get_param_value("q");
  if (query.empty() ||
      query.find_first_not_of(" \t\r\n\f\v") == std::string::npos ||
      query.size() > kMaxQueryBytes) {
    SendJson(response, 400,
             R"({"error":"q must contain 1 to 1024 bytes of text"})");
    return;
  }
  double min_similarity{-1.0};
  if (request.has_param("min_similarity")) {
    const auto text = request.get_param_value("min_similarity");
    const auto* end = text.data() + text.size();
    const auto [ptr, error] = std::from_chars(text.data(), end, min_similarity);
    if (error != std::errc{} || ptr != end || !std::isfinite(min_similarity) ||
        min_similarity < -1.0 || min_similarity > 1.0) {
      SendJson(response, 400,
               R"({"error":"min_similarity must be between -1 and 1"})");
      return;
    }
  }
  if (embedder == nullptr) {
    SendJson(response, 503, R"({"error":"semantic model is unavailable"})");
    return;
  }

  const auto embedding = embedder->Embed(query, semantic::TextKind::kQuery);
  if (!embedding) {
    if (embedding.error().code == Errc::kInvalidArgument) {
      SendJson(response, 400, R"({"error":"q is invalid"})");
    } else {
      spdlog::error("Semantic query embedding failed: {}",
                    embedding.error().message);
      SendJson(response, 500, R"({"error":"embedding failed"})");
    }
    return;
  }

  auto articles =
      article_search.FindSimilarArticles(*embedding, kCandidateArticles);
  if (!articles) {
    spdlog::error("Semantic article search failed: {}",
                  articles.error().message);
    SendJson(response, 500, R"({"error":"semantic article search failed"})");
    return;
  }

  std::erase_if(*articles, [min_similarity](const auto& article) {
    return article.similarity < min_similarity;
  });
  const auto communities =
      article_search.MapToCommunities(*articles, algorithm);
  if (!communities) {
    spdlog::error("Semantic community mapping failed: {}",
                  communities.error().message);
    SendJson(response, 500, R"({"error":"semantic community mapping failed"})");
    return;
  }

  nlohmann::json result{{"algorithm", algorithm},
                        {"total_communities", communities->size()},
                        {"articles", nlohmann::json::array()},
                        {"communities", nlohmann::json::array()}};
  for (const auto& article : *articles) {
    auto authors = nlohmann::json::array();
    for (const auto& author : article.authors) {
      authors.push_back({{"id", author.id}, {"name", author.name}});
    }
    result["articles"].push_back({{"article_id", article.article_id},
                                  {"authors", authors},
                                  {"title", article.title},
                                  {"abstract", article.abstract},
                                  {"similarity", article.similarity}});
  }
  const auto count = std::min(communities->size(), kMaxCommunityResults);
  for (std::size_t index{0}; index < count; ++index) {
    const repository::MatchedCommunity& community = communities->at(index);
    result["communities"].push_back(
        {{"community_id", community.community_id},
         {"matched_author_ids", community.matched_author_ids},
         {"matched_article_count", community.matched_article_count}});
  }
  response.status = 200;
  response.set_content(result.dump(), "application/json");
}

void RegisterSemanticRoutes(
    httplib::Server& server, semantic::E5Embedder* embedder,
    repository::ArticleSearchRepository& article_search) {
  server.Options("/search/semantic",
                 [](const httplib::Request&, httplib::Response& response) {
                   response.status = 204;
                 });
  server.Get("/search/semantic", [embedder, &article_search](
                                     const httplib::Request& request,
                                     httplib::Response& response) {
    HandleSemanticSearch(request, response, embedder, article_search);
  });
}

}  // namespace schools::api
