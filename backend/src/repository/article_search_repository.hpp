#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common/error.hpp"
#include "domain/common/types.hpp"

namespace schools::repository {

class Database;

struct ArticlePassage {
  domain::ArticleId article_id{};
  std::string abstract{};
};

struct ArticleAuthor {
  domain::AuthorId id{0};
  std::string name{};
};

struct SimilarArticle {
  domain::ArticleId article_id;
  double similarity{0.0};
  std::string title{};
  std::string abstract{};
  std::vector<ArticleAuthor> authors{};
};

struct MatchedCommunity {
  domain::CommunityId community_id{0};
  std::vector<domain::AuthorId> matched_author_ids;
  std::size_t matched_article_count{0};
};

class ArticleSearchRepository {
 public:
  explicit ArticleSearchRepository(Database& database) : database_{database} {}

  Status EnsureVectorIndex();
  Result<std::vector<ArticlePassage>> PendingPassages(const std::string& after = {});
  Status StoreEmbedding(const ArticlePassage& passage,
                        const std::array<float, 384>& embedding);

  Result<std::vector<SimilarArticle>> FindSimilarArticles(
      const std::array<float, 384>& query_embedding, std::size_t limit);

  Result<std::vector<MatchedCommunity>> MapToCommunities(
      std::span<const SimilarArticle> articles, std::string_view algorithm);

 private:
  Database& database_;
};

}  // namespace schools::repository
