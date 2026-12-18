#include "repository/article_search_repository.hpp"

#include <soci/soci.h>

#include <algorithm>
#include <cmath>
#include <exception>
#include <limits>
#include <map>
#include <nlohmann/json.hpp>
#include <ranges>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "repository/database.hpp"

namespace schools::repository {
namespace {

struct CommunityMatches {
  std::set<domain::AuthorId> author_ids;
  std::set<domain::ArticleId> article_ids;
  double best_similarity{std::numeric_limits<double>::lowest()};
};

struct RankedCommunity {
  MatchedCommunity match;
  double best_similarity{0.0};
};

}  // namespace

Result<std::vector<SimilarArticle>>
ArticleSearchRepository::FindSimilarArticles(
    const std::array<float, 384>& query_embedding, std::size_t limit) {
  // TODO #86: search the article vector index using query_embedding and
  // return up to limit articles ordered by similarity.
  static_cast<void>(query_embedding);
  static_cast<void>(limit);
  return MakeError(Errc::kNotImplemented,
                   "article vector search is not implemented");
}

Result<std::vector<MatchedCommunity>> ArticleSearchRepository::MapToCommunities(
    std::span<const SimilarArticle> articles, std::string_view algorithm) {
  if (algorithm != "leiden" && algorithm != "bigclam") {
    return MakeError(Errc::kInvalidArgument,
                     "algorithm must be leiden or bigclam");
  }

  std::map<domain::ArticleId, double> article_scores;
  for (const SimilarArticle& article : articles) {
    if (article.article_id.empty() || !std::isfinite(article.similarity)) {
      return MakeError(Errc::kInvalidArgument,
                       "article matches contain an invalid ID or score");
    }
    auto [score, inserted] =
        article_scores.try_emplace(article.article_id, article.similarity);
    if (!inserted) {
      score->second = std::max(score->second, article.similarity);
    }
  }
  if (article_scores.empty()) {
    return std::vector<MatchedCommunity>{};
  }

  nlohmann::json article_ids = nlohmann::json::array();
  for (const auto& entry : article_scores) {
    article_ids.push_back(entry.first);
  }
  const std::string article_ids_json = article_ids.dump();
  const std::string algorithm_name{algorithm};

  auto session = database_.Acquire();
  if (!session) {
    return std::unexpected(session.error());
  }

  try {
    const soci::rowset<soci::row> rows =
        ((**session).prepare << R"sql(
          WITH matched_articles AS (
            SELECT DISTINCT article_id
            FROM jsonb_array_elements_text(CAST(:article_ids AS jsonb))
              AS input(article_id)
          )
          SELECT ac.community_id, ata.author_id, matched.article_id
          FROM matched_articles matched
          JOIN author_to_article ata ON ata.article_id = matched.article_id
          JOIN author_communities ac ON ac.author_id = ata.author_id
          WHERE ac.run_id = (
            SELECT id FROM clustering_runs
            WHERE algorithm = :algorithm
            ORDER BY id DESC LIMIT 1
          )
        )sql",
         soci::use(article_ids_json), soci::use(algorithm_name));

    std::map<domain::CommunityId, CommunityMatches> groups;
    for (const soci::row& row : rows) {
      const auto community_id = row.get<domain::CommunityId>(0);
      const auto author_id = row.get<domain::AuthorId>(1);
      const auto article_id = row.get<domain::ArticleId>(2);
      CommunityMatches& group = groups[community_id];
      group.author_ids.insert(author_id);
      group.article_ids.insert(article_id);
      group.best_similarity =
          std::max(group.best_similarity, article_scores.at(article_id));
    }

    std::vector<RankedCommunity> ranked;
    ranked.reserve(groups.size());
    for (const auto& [community_id, group] : groups) {
      std::vector<domain::AuthorId> author_ids{group.author_ids.begin(),
                                               group.author_ids.end()};
      ranked.push_back(
          {.match = {.community_id = community_id,
                     .matched_author_ids = std::move(author_ids),
                     .matched_article_count = group.article_ids.size()},
           .best_similarity = group.best_similarity});
    }
    std::ranges::sort(
        ranked, [](const RankedCommunity& left, const RankedCommunity& right) {
          if (left.best_similarity != right.best_similarity) {
            return left.best_similarity > right.best_similarity;
          }
          if (left.match.matched_article_count !=
              right.match.matched_article_count) {
            return left.match.matched_article_count >
                   right.match.matched_article_count;
          }
          return left.match.community_id < right.match.community_id;
        });

    std::vector<MatchedCommunity> result;
    result.reserve(ranked.size());
    for (RankedCommunity& entry : ranked) {
      result.push_back(std::move(entry.match));
    }
    return result;
  } catch (const std::exception& error) {
    return MakeError(Errc::kDatabase, "map article matches to communities: {}",
                     error.what());
  }
}

}  // namespace schools::repository
