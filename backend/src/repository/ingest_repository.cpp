#include "repository/ingest_repository.hpp"
#include "repository/community_write.hpp"

#include <soci/soci.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "repository/bulk_insert.hpp"

namespace schools::repository {
namespace {

void InsertAuthors(soci::session& sql,
                   std::span<const domain::Author> authors) {
  std::vector<std::int32_t> ids;
  std::vector<std::string> openalex_ids;
  std::vector<std::string> names;
  std::vector<std::string> institutions;
  ids.reserve(authors.size());
  openalex_ids.reserve(authors.size());
  names.reserve(authors.size());
  institutions.reserve(authors.size());

  std::int32_t id{0};
  for (const domain::Author& author : authors) {
    ids.push_back(id);
    ++id;
    openalex_ids.push_back(author.openalex_id);
    names.push_back(author.name);
    institutions.push_back(author.institution_name);
  }

  for (std::size_t offset = 0; offset < ids.size(); offset += kBulkChunkSize) {
    const std::size_t end = std::min(offset + kBulkChunkSize, ids.size());
    auto id_chunk = Slice(ids, offset, end);
    auto openalex_chunk = Slice(openalex_ids, offset, end);
    auto name_chunk = Slice(names, offset, end);
    auto institution_chunk = Slice(institutions, offset, end);
    soci::statement statement =
        (sql.prepare << "INSERT INTO authors "
                        "(id, openalex_id, name, institution_name) "
                        "VALUES (:id, :openalex_id, :name, :institution_name) "
                        "ON CONFLICT DO NOTHING",
         soci::use(id_chunk), soci::use(openalex_chunk), soci::use(name_chunk),
         soci::use(institution_chunk));
    statement.execute(true);
  }
}

Status InsertEdges(soci::session& sql, std::span<const domain::Edge> edges) {
  std::vector<std::int32_t> sources;
  std::vector<std::int32_t> targets;
  std::vector<std::int32_t> weights;
  sources.reserve(edges.size());
  targets.reserve(edges.size());
  weights.reserve(edges.size());
  for (const domain::Edge& edge : edges) {
    if (edge.weight < 0 ||
        edge.weight > std::numeric_limits<std::int32_t>::max()) {
      return MakeError(Errc::kInvalidArgument,
                       "edge weight {} is outside the database range",
                       edge.weight);
    }
    sources.push_back(edge.source);
    targets.push_back(edge.target);
    weights.push_back(static_cast<std::int32_t>(edge.weight));
  }

  for (std::size_t offset = 0; offset < sources.size();
       offset += kBulkChunkSize) {
    const std::size_t end = std::min(offset + kBulkChunkSize, sources.size());
    auto source_chunk = Slice(sources, offset, end);
    auto target_chunk = Slice(targets, offset, end);
    auto weight_chunk = Slice(weights, offset, end);
    soci::statement statement =
        (sql.prepare << "INSERT INTO coauthorship_edges "
                        "(source_author_id, target_author_id, weight) "
                        "VALUES (:source, :target, :weight) "
                        "ON CONFLICT DO NOTHING",
         soci::use(source_chunk), soci::use(target_chunk),
         soci::use(weight_chunk));
    statement.execute(true);
  }
  return {};
}

void InsertArticles(soci::session& sql,
                    std::span<const domain::Article> articles) {
  std::vector<std::string> ids;
  std::vector<std::string> titles;
  std::vector<std::int32_t> years;
  ids.reserve(articles.size());
  titles.reserve(articles.size());
  years.reserve(articles.size());
  for (const domain::Article& article : articles) {
    ids.push_back(article.openalex_id);
    std::string title = article.title;
    if (title.size() > 512) {
        title.resize(512);
    }
    titles.push_back(std::move(title));
    years.push_back(article.year);
  }

  for (std::size_t offset = 0; offset < ids.size(); offset += kBulkChunkSize) {
    const std::size_t end = std::min(offset + kBulkChunkSize, ids.size());
    auto id_chunk = Slice(ids, offset, end);
    auto title_chunk = Slice(titles, offset, end);
    auto year_chunk = Slice(years, offset, end);
    soci::statement statement =
        (sql.prepare << "INSERT INTO author_meta_articles (id, title, year) "
                        "VALUES (:id, :title, :year) "
                        "ON CONFLICT DO NOTHING",
         soci::use(id_chunk), soci::use(title_chunk), soci::use(year_chunk));
    statement.execute(true);
  }
}

void InsertAuthorArticles(soci::session& sql,
                          std::span<const domain::AuthorArticle> links) {
  std::vector<std::int32_t> author_ids;
  std::vector<std::string> article_ids;
  author_ids.reserve(links.size());
  article_ids.reserve(links.size());
  for (const domain::AuthorArticle& link : links) {
    author_ids.push_back(link.author_id);
    article_ids.push_back(link.article_id);
  }

  for (std::size_t offset = 0; offset < author_ids.size();
       offset += kBulkChunkSize) {
    const std::size_t end =
        std::min(offset + kBulkChunkSize, author_ids.size());
    auto author_chunk = Slice(author_ids, offset, end);
    auto article_chunk = Slice(article_ids, offset, end);
    soci::statement statement =
        (sql.prepare << "INSERT INTO author_to_article (author_id, article_id) "
                        "VALUES (:author_id, :article_id) "
                        "ON CONFLICT DO NOTHING",
         soci::use(author_chunk), soci::use(article_chunk));
    statement.execute(true);
  }
}

void InsertArticleTopics(
    soci::session& sql,
    std::span<const domain::Article> articles) {
  std::vector<std::string> article_ids;
  std::vector<std::string> topic_ids;
  std::vector<std::string> topic_names;
  std::vector<double> scores;
  std::vector<std::int32_t> is_primary;
  std::vector<std::string> subfield_ids;
  std::vector<std::string> subfield_names;
  std::vector<std::string> field_ids;
  std::vector<std::string> field_names;
  std::vector<std::string> domain_ids;
  std::vector<std::string> domain_names;

  for (const domain::Article& article : articles) {
    for (const domain::ArticleTopic& topic : article.topics) {
      article_ids.push_back(article.openalex_id);
      topic_ids.push_back(topic.topic_id);
      topic_names.push_back(topic.name);
      scores.push_back(topic.score);
      is_primary.push_back(topic.is_primary ? 1 : 0);
      subfield_ids.push_back(topic.subfield.id);
      subfield_names.push_back(topic.subfield.name);
      field_ids.push_back(topic.field.id);
      field_names.push_back(topic.field.name);
      domain_ids.push_back(topic.domain.id);
      domain_names.push_back(topic.domain.name);
    }
  }

  for (std::size_t offset = 0; offset < article_ids.size();
       offset += kBulkChunkSize) {
    const std::size_t end =
        std::min(offset + kBulkChunkSize, article_ids.size());

    auto article_chunk = Slice(article_ids, offset, end);
    auto topic_id_chunk = Slice(topic_ids, offset, end);
    auto topic_name_chunk = Slice(topic_names, offset, end);
    auto score_chunk = Slice(scores, offset, end);
    auto primary_chunk = Slice(is_primary, offset, end);
    auto subfield_id_chunk = Slice(subfield_ids, offset, end);
    auto subfield_name_chunk = Slice(subfield_names, offset, end);
    auto field_id_chunk = Slice(field_ids, offset, end);
    auto field_name_chunk = Slice(field_names, offset, end);
    auto domain_id_chunk = Slice(domain_ids, offset, end);
    auto domain_name_chunk = Slice(domain_names, offset, end);

    soci::statement statement =
        (sql.prepare
             << "INSERT INTO article_topics "
                "(article_id, topic_id, topic_name, score, is_primary, "
                "subfield_id, subfield_name, field_id, field_name, "
                "domain_id, domain_name) "
                "VALUES (:article_id, :topic_id, :topic_name, :score, "
                ":is_primary <> 0, :subfield_id, :subfield_name, :field_id, "
                ":field_name, :domain_id, :domain_name) "
                "ON CONFLICT (article_id, topic_id) DO NOTHING",
         soci::use(article_chunk), soci::use(topic_id_chunk),
         soci::use(topic_name_chunk), soci::use(score_chunk),
         soci::use(primary_chunk), soci::use(subfield_id_chunk),
         soci::use(subfield_name_chunk), soci::use(field_id_chunk),
         soci::use(field_name_chunk), soci::use(domain_id_chunk),
         soci::use(domain_name_chunk));

    statement.execute(true);
  }
}

void ClearImportedGraph(soci::session& sql) {
  sql << "DELETE FROM snapshot_state";
  sql << "DELETE FROM clustering_runs";
  sql << "DELETE FROM author_communities";
  sql << "DELETE FROM community_topics";
  sql << "DELETE FROM author_to_article";
  sql << "DELETE FROM coauthorship_edges";
  sql << "DELETE FROM article_topics";
  sql << "DELETE FROM author_meta_articles";
  sql << "DELETE FROM authors";
}

Status InsertGraph(soci::session& sql,
                   std::span<const domain::Author> authors,
                   std::span<const domain::Edge> edges,
                   std::span<const domain::Article> articles,
                   std::span<const domain::AuthorArticle> links) {
  InsertAuthors(sql, authors);
  auto edges_inserted = InsertEdges(sql, edges);
  if (!edges_inserted) {
    return edges_inserted;
  }
  InsertArticles(sql, articles);
  InsertArticleTopics(sql, articles);
  InsertAuthorArticles(sql, links);
  return {};
}

}  // namespace

Status IngestRepository::ClearImportData() {
  auto session = database_.Acquire();
  if (!session) {
    return std::unexpected(session.error());
  }

  soci::session& sql = **session;
  try {
    soci::transaction transaction(sql);
    ClearImportedGraph(sql);
    transaction.commit();
    return {};
  } catch (const std::exception& error) {
    return MakeError(Errc::kDatabase, "clear imported graph: {}", error.what());
  }
}

Status IngestRepository::SaveGraph(
    std::span<const domain::Author> authors,
    std::span<const domain::Edge> edges,
    std::span<const domain::Article> articles,
    std::span<const domain::AuthorArticle> links) {
  auto session = database_.Acquire();
  if (!session) {
    return std::unexpected(session.error());
  }

  soci::session& sql = **session;
  try {
    soci::transaction transaction(sql);
    if (auto inserted = InsertGraph(sql, authors, edges, articles, links); !inserted) {
      return inserted;
    }
    transaction.commit();
    return {};
  } catch (const std::exception& error) {
    return MakeError(Errc::kDatabase, "save imported graph: {}", error.what());
  }
}

Result<std::optional<std::string>> IngestRepository::GetPublishedSnapshotDate(
    double download_percent) {
  auto session = database_.Acquire();
  if (!session) {
    return std::unexpected(session.error());
  }
  try {
    const soci::rowset<soci::row> rows =
        ((**session).prepare << "SELECT release_date FROM snapshot_state "
                              "WHERE id = 1 AND download_percent = :percent",
         soci::use(download_percent));
    for (const soci::row& row : rows) {
      return row.get<std::string>(0);
    }
    return std::nullopt;
  } catch (const std::exception& error) {
    return MakeError(Errc::kDatabase, "read published snapshot date: {}",
                     error.what());
  }
}

Status IngestRepository::PublishSnapshot(
    std::string_view release_date, double download_percent,
    std::span<const domain::Author> authors,
    std::span<const domain::Edge> edges,
    std::span<const domain::Article> articles,
    std::span<const domain::AuthorArticle> links,
    std::span<const domain::Membership> leiden,
    std::span<const domain::CommunityTopic> leiden_topics,
    std::span<const domain::Membership> bigclam,
    std::span<const domain::CommunityTopic> bigclam_topics) {
  auto session = database_.Acquire();
  if (!session) {
    return std::unexpected(session.error());
  }
  soci::session& sql = **session;
  try {
    soci::transaction transaction(sql);
    ClearImportedGraph(sql);
    if (auto inserted = InsertGraph(sql, authors, edges, articles, links);
        !inserted) {
      return inserted;
    }
    SaveCommunityResults(sql, "leiden", leiden, leiden_topics);
    SaveCommunityResults(sql, "bigclam", bigclam, bigclam_topics);
    const std::string date{release_date};
    sql << "INSERT INTO snapshot_state (id, release_date, download_percent) "
           "VALUES (1, :date, :percent)",
        soci::use(date), soci::use(download_percent);
    transaction.commit();
    return {};
  } catch (const std::exception& error) {
    return MakeError(Errc::kDatabase, "publish snapshot: {}", error.what());
  }
}

}  // namespace schools::repository
