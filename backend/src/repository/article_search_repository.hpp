#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "common/error.hpp"
#include "domain/common/types.hpp"

namespace schools::repository {

class Database;

struct SimilarArticle {
  domain::ArticleId article_id;
  double similarity{0.0};
};

struct MatchedCommunity {
  domain::CommunityId community_id{0};
  std::vector<domain::AuthorId> matched_author_ids;
  std::size_t matched_article_count{0};
};

class ArticleSearchRepository {
 public:
  explicit ArticleSearchRepository(Database& database) : database_{database} {}

  Result<std::vector<SimilarArticle>> FindSimilarArticles(
      const std::array<float, 384>& query_embedding, std::size_t limit);

  Result<std::vector<MatchedCommunity>> MapToCommunities(
      std::span<const SimilarArticle> articles, std::string_view algorithm);

 private:
  Database& database_;
};

}  // namespace schools::repository
