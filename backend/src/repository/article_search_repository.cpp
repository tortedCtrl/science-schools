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

bool ValidVector(const std::array<float, 384>& vector) {
  return std::ranges::all_of(
             vector, [](float value) { return std::isfinite(value); }) &&
         std::ranges::any_of(vector, [](float value) { return value != 0.0F; });
}

}  // namespace

Status ArticleSearchRepository::EnsureVectorIndex() {
  auto session = database_.Acquire();
  if (!session) {
    return std::unexpected(session.error());
  }
  try {
    auto& sql = **session;
    soci::transaction transaction{sql};
    sql << "CREATE EXTENSION IF NOT EXISTS vector WITH SCHEMA public";
    sql << "ALTER TABLE author_meta_articles ADD COLUMN IF NOT EXISTS "
           "embedding vector(384)";
    sql << "CREATE INDEX IF NOT EXISTS article_embedding_hnsw "
           "ON author_meta_articles USING hnsw (embedding vector_cosine_ops) "
           "WHERE embedding IS NOT NULL";
    sql << "CREATE INDEX IF NOT EXISTS article_embedding_pending "
           "ON author_meta_articles (id) WHERE embedding IS NULL "
           "AND abstract_text ~ '\\S'";
    transaction.commit();
    return {};
  } catch (const std::exception& error) {
    return MakeError(Errc::kDatabase, "initialize pgvector: {}", error.what());
  }
}

Result<std::vector<ArticlePassage>> ArticleSearchRepository::PendingPassages(
    const std::string& after) {
  auto session = database_.Acquire();
  if (!session) {
    return std::unexpected(session.error());
  }
  try {
    const soci::rowset<soci::row> rows =
        ((**session).prepare
             << "SELECT id, abstract_text FROM author_meta_articles "
                "WHERE id > :after_id AND embedding IS NULL AND "
                "abstract_text ~ '\\S' ORDER BY id LIMIT 32",
         soci::use(after));
    std::vector<ArticlePassage> passages{};
    for (const soci::row& row : rows) {
      passages.push_back({.article_id = row.get<std::string>(0),
                          .abstract = row.get<std::string>(1)});
    }
    return passages;
  } catch (const std::exception& error) {
    return MakeError(Errc::kDatabase, "read article passages: {}",
                     error.what());
  }
}

Status ArticleSearchRepository::StoreEmbedding(
    const ArticlePassage& passage, const std::array<float, 384>& embedding) {
  if (!ValidVector(embedding)) {
    return MakeError(Errc::kInvalidArgument, "invalid article embedding");
  }
  auto session = database_.Acquire();
  if (!session) {
    return std::unexpected(session.error());
  }
  try {
    const auto value = nlohmann::json(embedding).dump();
    **session
        << "UPDATE author_meta_articles SET embedding = CAST(:v AS vector) "
           "WHERE id = :id AND abstract_text = :body AND embedding IS NULL",
        soci::use(value), soci::use(passage.article_id),
        soci::use(passage.abstract);
    return {};
  } catch (const std::exception& error) {
    return MakeError(Errc::kDatabase, "store article embedding: {}",
                     error.what());
  }
}

Result<std::vector<SimilarArticle>>
ArticleSearchRepository::FindSimilarArticles(
    const std::array<float, 384>& query_embedding, std::size_t limit) {
  if (limit == 0) {
    return std::vector<SimilarArticle>{};
  }
  if (!ValidVector(query_embedding) || limit > 1000) {
    return MakeError(Errc::kInvalidArgument, "invalid query vector or limit");
  }
  auto session = database_.Acquire();
  if (!session) {
    return std::unexpected(session.error());
  }
  try {
    auto& sql = **session;
    soci::transaction transaction{sql};
    // pgvector defaults to 40 candidates, fewer than the API requests.
    sql << "SET LOCAL hnsw.ef_search = " +
               std::to_string(std::max(limit, std::size_t{40}));
    const auto value = nlohmann::json(query_embedding).dump();
    const auto count = static_cast<int>(limit);
    const soci::rowset<soci::row> rows = (sql.prepare << R"sql(
          WITH ranked AS (
            SELECT id, title, abstract_text, embedding <=> CAST(:v AS vector) AS distance
            FROM author_meta_articles
            WHERE embedding IS NOT NULL
            ORDER BY distance LIMIT :count
          )
          SELECT r.id, r.title, r.abstract_text, r.distance, a.id, a.name
          FROM ranked r
          LEFT JOIN author_to_article link ON link.article_id = r.id
          LEFT JOIN authors a ON a.id = link.author_id
          ORDER BY r.distance, r.id, a.id
        )sql",
                                          soci::use(value), soci::use(count));
    std::vector<SimilarArticle> matches{};
    for (const soci::row& row : rows) {
      const auto article_id{row.get<std::string>(0)};
      if (matches.empty() || matches.back().article_id != article_id) {
        matches.push_back({.article_id = article_id,
                           .similarity = 1.0 - row.get<double>(3),
                           .title = row.get<std::string>(1),
                           .abstract = row.get<std::string>(2)});
      }
      if (row.get_indicator(4) != soci::i_null) {
        matches.back().authors.push_back({.id = row.get<domain::AuthorId>(4),
                                          .name = row.get<std::string>(5)});
      }
    }
    transaction.commit();
    return matches;
  } catch (const std::exception& error) {
    return MakeError(Errc::kDatabase, "search article embeddings: {}",
                     error.what());
  }
}

Result<std::vector<MatchedCommunity>> ArticleSearchRepository::MapToCommunities(
    std::span<const SimilarArticle> articles, std::string_view algorithm) {
  if (algorithm != "leiden" && algorithm != "bigclam" && algorithm != "graphchi") {
    return MakeError(Errc::kInvalidArgument,
                     "algorithm must be leiden, bigclam or graphchi");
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
