#include "repository/author_repository.hpp"

#include <soci/soci.h>
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <exception>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace schools::repository {
namespace {

constexpr std::string_view kWeightedDegreeCte = R"sql(
  WITH article_sizes AS (
    SELECT article_id, COUNT(*) - 1 AS coauthors
    FROM author_to_article
    WHERE NOT EXISTS (SELECT 1 FROM coauthorship_edges)
    GROUP BY article_id
  ), weighted_degrees AS (
    SELECT author_id, SUM(weight)::bigint AS weighted_degree
    FROM (
      SELECT source_author_id AS author_id, weight FROM coauthorship_edges
      UNION ALL
      SELECT target_author_id AS author_id, weight FROM coauthorship_edges
      UNION ALL
      SELECT author_id, coauthors FROM author_to_article JOIN article_sizes USING (article_id)
    ) AS incident_edges
    GROUP BY author_id
  )
)sql";

domain::AuthorSummary ReadAuthorSummary(const soci::row& row) {
  domain::AuthorSummary author{};
  author.id = row.get<std::int32_t>(0);
  author.openalex_id = row.get<std::string>(1);
  author.name = row.get<std::string>(2);
  if (row.get_indicator(3) != soci::i_null) {
    author.community_id = row.get<std::int32_t>(3);
  }
  if (row.get_indicator(4) != soci::i_null) {
    author.institution_name = row.get<std::string>(4);
  }
  author.weighted_degree = row.get<std::int64_t>(5);
  return author;
}

domain::AuthorSummary ReadAuthorSearchSummary(const soci::row& row) {
    domain::AuthorSummary author{};

    author.id = row.get<std::int32_t>(0);
    author.openalex_id = row.get<std::string>(1);
    author.name = row.get<std::string>(2);

    if (row.get_indicator(3) != soci::i_null) {
        author.institution_name = row.get<std::string>(3);
    }

    return author;
}

}  // namespace

Result<std::vector<domain::AuthorSummary>> AuthorRepository::ListAuthors() {
  auto session = database_.Acquire();
  if (!session) {
    return std::unexpected(session.error());
  }

  soci::session& sql = **session;
  try {
    const std::string query = std::string(kWeightedDegreeCte) + R"sql(
      SELECT a.id, a.openalex_id, a.name, ac.community_id,
             a.institution_name, COALESCE(wd.weighted_degree, 0)
      FROM authors a
      LEFT JOIN author_communities ac
        ON ac.author_id = a.id
       AND ac.run_id = (SELECT MAX(id) FROM clustering_runs
                        WHERE algorithm = 'leiden')
      LEFT JOIN weighted_degrees wd ON wd.author_id = a.id
      ORDER BY a.id
    )sql";

    const soci::rowset<soci::row> rows = (sql.prepare << query);
    std::vector<domain::AuthorSummary> authors;
    for (const soci::row& row : rows) {
      authors.push_back(ReadAuthorSummary(row));
    }
    return authors;
  } catch (const std::exception& error) {
    return MakeError(Errc::kDatabase, "list authors: {}", error.what());
  }
}


Result<std::vector<domain::AuthorSummary>>
AuthorRepository::SearchAuthors(std::string_view query_text) {

    auto session = database_.Acquire();
    if (!session) {
        return std::unexpected(session.error());
    }

    soci::session& sql = **session;

    try {
        std::string query{query_text};
        std::vector<domain::AuthorSummary> authors;

        const bool numeric =
            !query.empty() &&
            std::ranges::all_of(query, [](char ch) {
                return ch >= '0' && ch <= '9';
            });

        if (numeric) {
            std::int32_t id = 0;

            auto [ptr, ec] = std::from_chars(
                query.data(),
                query.data() + query.size(),
                id
            );

            if (ec != std::errc{} ||
                ptr != query.data() + query.size()) {
                return MakeError(
                    Errc::kInvalidArgument,
                    "invalid author ID"
                );
            }

            const soci::rowset<soci::row> rows =
                (sql.prepare <<
                    "SELECT id, openalex_id, name, institution_name "
                    "FROM authors WHERE id = :id",
                    soci::use(id));

            for (const soci::row& row : rows) {
                authors.push_back(ReadAuthorSearchSummary(row));
            }

        } else {
            std::string pattern = "%";

            for (const char ch : query) {
                if (ch == '!' || ch == '%' || ch == '_') {
                    pattern += '!';
                }
                pattern += ch;
            }

            pattern += '%';

            const soci::rowset<soci::row> rows =
                (sql.prepare <<
                    "SELECT id, openalex_id, name, institution_name "
                    "FROM authors "
                    "WHERE name ILIKE :pattern ESCAPE '!' "
                    "ORDER BY "
                    "CASE WHEN lower(name) = lower(:exact_name) "
                    "THEN 0 ELSE 1 END, name, id "
                    "LIMIT 20",
                    soci::use(pattern),
                    soci::use(query));

            for (const soci::row& row : rows) {
                authors.push_back(ReadAuthorSearchSummary(row));
            }
        }

        return authors;

    } catch (const std::exception& error) {
        return MakeError(
            Errc::kDatabase,
            "search authors: {}",
            error.what()
        );
    }
}


Result<std::vector<domain::AuthorByTopic>> AuthorRepository::ListAuthorsByTopic(
    std::string_view topic_id, std::string_view organization,
    std::string_view author_name, std::int32_t min_articles,
    std::int32_t limit, std::int32_t offset, std::int32_t year_from,
    std::int32_t year_to, double min_score, std::int32_t min_collaborators,
    std::string_view sort) {
  auto session = database_.Acquire();
  if (!session) {
    return std::unexpected(session.error());
  }

  // Escape SQL LIKE wildcards, then bind user input as values (not SQL).
  const auto pattern_for = [](std::string_view text) {
    std::string pattern = "%";
    for (const char ch : text) {
      if (ch == '!' || ch == '%' || ch == '_') {
        pattern.push_back('!');
      }
      pattern.push_back(ch);
    }
    pattern.push_back('%');
    return pattern;
  };

  const std::int32_t all_topics = topic_id.empty() ? 1 : 0;
  const std::string topic{topic_id};
  const std::string org_pattern = pattern_for(organization);
  const std::string name_pattern = pattern_for(author_name);
  const std::int32_t all_organizations = organization.empty() ? 1 : 0;
  const std::int32_t all_names = author_name.empty() ? 1 : 0;
  const std::int32_t all_years_from = year_from == 0 ? 1 : 0;
  const std::int32_t all_years_to = year_to == 0 ? 1 : 0;
  const std::int32_t all_collaborators = min_collaborators == 0 ? 1 : 0;

  // This clause is chosen only from fixed, server-controlled strings.
  std::string order_by =
      "ORDER BY COUNT(DISTINCT ata.article_id) DESC, a.id ";
  if (sort == "name") {
    order_by = "ORDER BY a.name, a.id ";
  } else if (sort == "recent") {
    order_by = "ORDER BY MAX(art.year) DESC NULLS LAST, "
               "COUNT(DISTINCT ata.article_id) DESC, a.id ";
  }

  try {
    soci::session& sql = **session;
    const std::string statement =
        "SELECT a.id, a.openalex_id, a.name, a.institution_name, "
        "COUNT(DISTINCT ata.article_id)::bigint, MAX(art.year) "
        "FROM author_to_article ata "
        "JOIN authors a ON a.id = ata.author_id "
        "JOIN author_meta_articles art ON art.id = ata.article_id "
        "WHERE (:all_topics = 1 OR EXISTS ("
        "SELECT 1 FROM article_topics at WHERE at.article_id = ata.article_id "
        "AND at.topic_id = :topic_id AND at.score >= :min_score)) "
        "AND (:all_organizations = 1 OR "
        "a.institution_name ILIKE :organization ESCAPE '!') "
        "AND (:all_names = 1 OR a.name ILIKE :author_name ESCAPE '!') "
        "AND (:all_years_from = 1 OR art.year >= :year_from) "
        "AND (:all_years_to = 1 OR art.year <= :year_to) "
        "AND (:all_collaborators = 1 OR "
        "(SELECT COUNT(*) FROM coauthorship_edges ce "
        "WHERE ce.source_author_id = a.id OR ce.target_author_id = a.id) "
        ">= :min_collaborators) "
        "GROUP BY a.id, a.openalex_id, a.name, a.institution_name "
        "HAVING COUNT(DISTINCT ata.article_id) >= :min_articles " +
        order_by + "LIMIT :limit OFFSET :offset";

    const soci::rowset<soci::row> rows =
        (sql.prepare << statement,
         soci::use(all_topics), soci::use(topic), soci::use(min_score),
         soci::use(all_organizations),
         soci::use(org_pattern), soci::use(all_names),
         soci::use(name_pattern), soci::use(all_years_from),
         soci::use(year_from), soci::use(all_years_to),
         soci::use(year_to),
         soci::use(all_collaborators), soci::use(min_collaborators), soci::use(min_articles),
         soci::use(limit), soci::use(offset));

    std::vector<domain::AuthorByTopic> authors;
    for (const soci::row& row : rows) {
      domain::AuthorByTopic author{
          .author_id = row.get<std::int32_t>(0),
          .openalex_id = row.get<std::string>(1),
          .name = row.get<std::string>(2),
          .institution_name = std::nullopt,
          .article_count = row.get<std::int64_t>(4),
          .last_year = std::nullopt};
      if (row.get_indicator(3) != soci::i_null) {
        author.institution_name = row.get<std::string>(3);
      }
      if (row.get_indicator(5) != soci::i_null) {
        author.last_year = row.get<std::int32_t>(5);
      }
      authors.push_back(std::move(author));
    }
    return authors;
  } catch (const std::exception& error) {
    return MakeError(Errc::kDatabase, "list authors by topic: {}",
                     error.what());
  }
}

Result<std::optional<domain::AuthorCard>> AuthorRepository::GetAuthorCard(
    std::int32_t author_id) {
  auto session = database_.Acquire();
  if (!session) {
    return std::unexpected(session.error());
  }

  soci::session& sql = **session;
  try {
    const std::string query = std::string(kWeightedDegreeCte) + R"sql(
      SELECT a.id, a.openalex_id, a.name, ac.community_id,
             a.institution_name, COALESCE(wd.weighted_degree, 0),
             art.id, art.title, art.year, art.abstract_text
      FROM authors a
      LEFT JOIN author_communities ac
        ON ac.author_id = a.id
       AND ac.run_id = (SELECT MAX(id) FROM clustering_runs
                        WHERE algorithm = 'leiden')
      LEFT JOIN weighted_degrees wd ON wd.author_id = a.id
      LEFT JOIN author_to_article ata ON ata.author_id = a.id
      LEFT JOIN author_meta_articles art ON art.id = ata.article_id
      WHERE a.id = :author_id
      ORDER BY art.year DESC NULLS LAST
      LIMIT 5
    )sql";

    const soci::rowset<soci::row> rows =
        (sql.prepare << query, soci::use(author_id));

    domain::AuthorCard card{};
    bool found = false;
    for (const soci::row& row : rows) {
      if (!found) {
        card.author = ReadAuthorSummary(row);
        found = true;
      }
      if (row.get_indicator(6) == soci::i_null) {
        continue;
      }
      domain::Article article{};
      article.openalex_id = row.get<std::string>(6);
      article.title = row.get<std::string>(7);
      article.abstract = row.get<std::string>(9);
      if (row.get_indicator(8) != soci::i_null) {
        article.year = row.get<std::int32_t>(8);
      }
      card.articles.push_back(std::move(article));
    }

    if (!found) {
      return std::optional<domain::AuthorCard>{};
    }
    return card;
  } catch (const std::exception& error) {
    return MakeError(Errc::kDatabase, "get author card {}: {}", author_id,
                     error.what());
  }
}

}  // namespace schools::repository
