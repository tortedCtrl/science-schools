#pragma once

#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "common/error.hpp"
#include "domain/models.hpp"
#include "repository/database.hpp"

namespace schools::repository {

class IngestRepository {
 public:
  explicit IngestRepository(Database& database) : database_(database) {}

  // Wipes the imported graph. Communities are a separate table owned by the
  // clustering step, so they are cleared with the rest of the imported graph.
  Status ClearImportData();

  // Writes authors, edges, articles and author-to-article links in one
  // transaction. Each table is written with multi-row INSERTs, not per row.
  Status SaveGraph(std::span<const domain::Author> authors,
                   std::span<const domain::Edge> edges,
                   std::span<const domain::Article> articles,
                   std::span<const domain::AuthorArticle> links);

  Result<std::optional<std::string>> GetPublishedSnapshotDate(
      double download_percent);
  Status PublishSnapshot(
      std::string_view release_date, double download_percent,
      std::span<const domain::Author> authors,
      std::span<const domain::Edge> edges,
      std::span<const domain::Article> articles,
      std::span<const domain::AuthorArticle> links,
      std::span<const domain::Membership> leiden,
      std::span<const domain::CommunityTopic> leiden_topics,
      std::span<const domain::Membership> bigclam,
      std::span<const domain::CommunityTopic> bigclam_topics);

 private:
  Database& database_;
};

}  // namespace schools::repository
