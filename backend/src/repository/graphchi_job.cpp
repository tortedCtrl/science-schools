#include "repository/graphchi_job.hpp"

#include <soci/soci.h>
#include <spdlog/spdlog.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <random>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "repository/bulk_insert.hpp"
#include "repository/community_write.hpp"

namespace schools::repository {
namespace {

struct GraphChiDirectory {
  explicit GraphChiDirectory(std::filesystem::path directory)
      : path{std::move(directory)} {}
  GraphChiDirectory(const GraphChiDirectory&) = delete;
  GraphChiDirectory& operator=(const GraphChiDirectory&) = delete;
  GraphChiDirectory(GraphChiDirectory&&) = delete;
  GraphChiDirectory& operator=(GraphChiDirectory&&) = delete;

  std::filesystem::path path;

  ~GraphChiDirectory() {
    std::error_code error{};
    std::filesystem::remove_all(path, error);
  }
};

Result<std::size_t> ExportVertexMapping(
    soci::session& sql, const std::filesystem::path& author_ids_path) {
  std::ofstream author_ids{author_ids_path, std::ios::binary};
  if (!author_ids) {
    return MakeError(Errc::kInternal, "cannot create GraphChi vertex mapping");
  }
  sql << R"sql(
      CREATE TEMP TABLE graphchi_vertex_ids ON COMMIT DROP AS
      SELECT id, (ROW_NUMBER() OVER (ORDER BY id) - 1)::integer AS vertex_id
      FROM (SELECT DISTINCT author_id AS id FROM author_to_article) linked
      )sql";
  sql << "CREATE UNIQUE INDEX ON graphchi_vertex_ids (id)";
  sql << "ANALYZE graphchi_vertex_ids";

  std::size_t count{};
  sql << "DECLARE graphchi_authors NO SCROLL CURSOR FOR "
         "SELECT id FROM graphchi_vertex_ids ORDER BY vertex_id";
  while (true) {
    const auto before = count;
    const soci::rowset<soci::row> rows =
        (sql.prepare << "FETCH FORWARD 4096 FROM graphchi_authors");
    for (const soci::row& row : rows) {
      const auto id = row.get<std::int32_t>(0);
      if (id < 0) {
        return MakeError(Errc::kInvalidArgument,
                         "invalid GraphChi author ID {}", id);
      }
      author_ids.write(reinterpret_cast<const char*>(&id), sizeof(id));
      ++count;
    }
    if (!author_ids) {
      return MakeError(Errc::kInternal, "cannot write GraphChi author IDs");
    }
    if (count == before) {
      break;
    }
  }
  sql << "CLOSE graphchi_authors";
  author_ids.close();
  if (!author_ids) {
    return MakeError(Errc::kInternal, "cannot finish GraphChi vertex mapping");
  }
  return count;
}

Result<domain::IngestResult> ExportGraphChiInput(
    soci::session& sql, const std::filesystem::path& edges_path,
    const std::filesystem::path& author_ids_path,
    bool snapshot_staging = false) {
  domain::IngestResult result{};
  std::ofstream edges{edges_path};
  if (!edges) {
    return MakeError(Errc::kInternal, "cannot create GraphChi input");
  }
  if (author_ids_path.empty()) {
    // Snapshot authors are connected and numbered consecutively from zero.
    std::int64_t count{};
    sql << (snapshot_staging
                ? "SELECT COUNT(*) FROM snapshot_import_authors"
                : "SELECT COUNT(*) FROM authors"),
        soci::into(count);
    result.authors = static_cast<std::size_t>(count);
  } else {
    auto count = ExportVertexMapping(sql, author_ids_path);
    if (!count) {
      return std::unexpected(count.error());
    }
    result.authors = *count;
  }

  // Authors occupy the first vertices. GraphChi labels in that prefix can
  // be stored as author memberships without sorting or holding labels in RAM.
  // DENSE_RANK assigns one ID per publication across all cursor batches.
  const auto article_offset = static_cast<std::int64_t>(result.authors);
  const std::string author_vertex =
      author_ids_path.empty() ? "link.author_id" : "author.vertex_id";
  const std::string author_join = author_ids_path.empty()
      ? ""
      : " JOIN graphchi_vertex_ids author ON author.id = link.author_id";
  const std::string link_table = snapshot_staging
      ? "snapshot_import_author_to_article"
      : "author_to_article";
  sql << "DECLARE graphchi_edges NO SCROLL CURSOR FOR SELECT " + author_vertex +
             ", DENSE_RANK() OVER (ORDER BY link.article_id) - 1 + :article_offset "
             "FROM " + link_table + " link" + author_join +
             " ORDER BY link.article_id, link.author_id",
      soci::use(article_offset);
  while (true) {
    const auto before = result.edges;
    const soci::rowset<soci::row> rows =
        (sql.prepare << "FETCH FORWARD 4096 FROM graphchi_edges");
    for (const soci::row& row : rows) {
      const auto source = row.get<std::int32_t>(0);
      const auto target = row.get<std::int64_t>(1);
      if (target >= std::numeric_limits<std::int32_t>::max()) {
        return MakeError(Errc::kInvalidArgument, "too many vertices for GraphChi IDs");
      }
      if (source < 0 || source >= article_offset || target < article_offset) {
        return MakeError(Errc::kInvalidArgument,
                         "invalid GraphChi edge {} - {}", source, target);
      }
      result.articles = static_cast<std::size_t>(target - article_offset + 1);
      edges << source << ' ' << target << '\n';
      ++result.edges;
    }
    if (!edges) {
      return MakeError(Errc::kInternal, "cannot write GraphChi edges");
    }
    if (result.edges == before) {
      break;
    }
  }
  result.works = result.articles;
  sql << "CLOSE graphchi_edges";
  edges.close();
  if (!edges) {
    return MakeError(Errc::kInternal, "cannot finish writing GraphChi input");
  }

  return result;
}

Result<std::int64_t> SaveGraphChiResults(
    soci::session& sql, const std::filesystem::path& author_ids_path,
    const std::filesystem::path& labels_path, std::size_t author_count,
    std::size_t vertex_count) {
  std::int64_t run_id{};
  sql << "INSERT INTO clustering_runs (algorithm) VALUES ('graphchi') "
         "RETURNING id",
      soci::into(run_id);
  if (author_count != 0) {
    std::ifstream authors;
    if (!author_ids_path.empty()) {
      authors.open(author_ids_path, std::ios::binary);
    }
    std::ifstream labels{labels_path, std::ios::binary};
    std::error_code error;
    const auto bytes = std::filesystem::file_size(labels_path, error);
    if (error || bytes != vertex_count * sizeof(std::uint32_t) ||
        !authors || !labels) {
      return MakeError(Errc::kParse,
                       "cannot read GraphChi author IDs and labels");
    }
    std::vector<domain::Membership> batch;
    batch.reserve(kBulkChunkSize);
    for (std::size_t index = 0; index < author_count; ++index) {
      auto author_id = static_cast<std::int32_t>(index);
      std::uint32_t label{};
      if ((authors.is_open() && !authors.read(reinterpret_cast<char*>(&author_id),
                                              sizeof(author_id))) ||
          !labels.read(reinterpret_cast<char*>(&label), sizeof(label)) ||
          label >= vertex_count) {
        return MakeError(Errc::kParse,
                         "invalid GraphChi vertex data at index {}", index);
      }
      batch.push_back({.author_id = author_id,
                       .community_id = static_cast<std::int32_t>(label)});
      if (batch.size() == kBulkChunkSize) {
        InsertMemberships(sql, batch, run_id);
        batch.clear();
      }
    }
    if (!batch.empty()) {
      InsertMemberships(sql, batch, run_id);
    }
    if (authors.is_open() && authors.peek() != std::char_traits<char>::eof()) {
      return MakeError(Errc::kParse,
                       "unexpected trailing GraphChi vertex data");
    }

    // Match ComputeCommunityTopics used by Leiden and BigCLAM. The existing
    // weighting heuristic multiplies the OpenAlex topic score by 1 for each
    // coauthor in the community and by 0.01 for each coauthor outside it.
    // With 'authors' total coauthors and 'members' in this community, the
    // article contributes score * 0.01^(authors - members). For a score of
    // 0.8 and two of three coauthors in the community, the contribution is 0.008.
    // Sum these contributions per community and topic, and count each article
    // once. PostgreSQL can spill the aggregation to disk for large snapshots.
    sql << R"sql(
        INSERT INTO community_topics
          (run_id, community_id, topic_id, topic_name, weight, article_count)
        WITH member_counts AS (
          SELECT link.article_id, membership.community_id, COUNT(*) AS members
          FROM author_communities membership
          JOIN author_to_article link ON link.author_id = membership.author_id
          WHERE membership.run_id = :membership_run
          GROUP BY link.article_id, membership.community_id
        ), author_counts AS (
          SELECT article_id, COUNT(*) AS authors
          FROM author_to_article
          GROUP BY article_id
        ), totals AS (
          -- With 162 or more outside coauthors, the multiplier rounds to zero
          -- in double precision. Skip the power call to avoid underflow.
          SELECT community_id, topic_id, MIN(article_id COLLATE "C") AS first_article,
                 SUM(CASE WHEN authors - members >= 162 THEN 0
                          ELSE power(0.01::double precision,
                                     (authors - members)::double precision)::numeric
                               * score::numeric END) AS weight,
                 COUNT(*) AS article_count
          FROM member_counts
          JOIN author_counts USING (article_id)
          JOIN article_topics USING (article_id)
          WHERE topic_id <> ''
          GROUP BY community_id, topic_id
        )
        -- Round weights too small to store as double precision to zero.
        SELECT :run_id, community_id, totals.topic_id, article_topics.topic_name,
               CASE WHEN abs(weight) < 2.5e-324 THEN 0 ELSE weight END,
               article_count
        FROM totals
        JOIN article_topics ON article_id = first_article
                           AND article_topics.topic_id = totals.topic_id
        )sql",
        soci::use(run_id, "membership_run"), soci::use(run_id, "run_id");
  }
  return run_id;
}

Status SaveSnapshotGraphChiLabels(soci::session& sql,
                                  const std::filesystem::path& labels_path,
                                  std::size_t author_count,
                                  std::size_t vertex_count) {
  sql << "TRUNCATE snapshot_import_graphchi_labels";
  if (author_count == 0) {
    return {};
  }

  std::ifstream labels{labels_path, std::ios::binary};
  std::error_code error;
  const auto bytes = std::filesystem::file_size(labels_path, error);
  if (error || bytes != vertex_count * sizeof(std::uint32_t) || !labels) {
    return MakeError(Errc::kParse,
                     "cannot read GraphChi snapshot labels");
  }

  std::vector<std::int32_t> author_ids;
  std::vector<std::int32_t> community_ids;
  author_ids.reserve(kBulkChunkSize);
  community_ids.reserve(kBulkChunkSize);
  const auto insert_batch = [&]() {
    soci::statement statement =
        (sql.prepare << "INSERT INTO snapshot_import_graphchi_labels "
                        "(author_id, community_id) "
                        "VALUES (:author_id, :community_id)",
         soci::use(author_ids), soci::use(community_ids));
    statement.execute(true);
    author_ids.clear();
    community_ids.clear();
  };

  for (std::size_t index = 0; index < author_count; ++index) {
    std::uint32_t label{};
    if (!labels.read(reinterpret_cast<char*>(&label), sizeof(label)) ||
        label >= vertex_count ||
        label > static_cast<std::uint32_t>(
                    std::numeric_limits<std::int32_t>::max())) {
      return MakeError(Errc::kParse,
                       "invalid GraphChi snapshot label at index {}", index);
    }
    author_ids.push_back(static_cast<std::int32_t>(index));
    community_ids.push_back(static_cast<std::int32_t>(label));
    if (author_ids.size() == kBulkChunkSize) {
      insert_batch();
    }
  }
  if (!author_ids.empty()) {
    insert_batch();
  }
  return {};
}

}  // namespace

Result<domain::IngestResult> RunGraphChiJob(
    soci::session& sql, const graph::GraphChiOptions& options, AuthorIds ids) {
  std::random_device random{};
  std::mt19937_64 generator{random()};
  const auto temp = std::filesystem::temp_directory_path();
  std::filesystem::path path{};
  bool created{false};
  for (int attempt = 0; attempt < 16 && !created; ++attempt) {
    path = temp / ("science-schools-graphchi-" + std::to_string(generator()));
    created = std::filesystem::create_directory(path);
  }
  if (!created) {
    return MakeError(Errc::kInternal, "cannot create GraphChi work directory");
  }
  const GraphChiDirectory directory{std::move(path)};
  const auto edges = directory.path / "edges.tsv";
  const auto authors = ids == AuthorIds::kDenseSnapshot
                           ? std::filesystem::path{}
                           : directory.path / "author_ids.bin";
  auto result = ExportGraphChiInput(sql, edges, authors);
  if (!result) {
    return std::unexpected(result.error());
  }
  spdlog::info(
      "Starting GraphChi LPA on {} author–article links with {} threads and {} MiB memory "
      "budget",
      result->edges, options.threads, options.memory_mb);
  if (result->edges != 0) {
    auto ran =
        graph::GraphChiWrapper::Run(edges, options);
    if (!ran) {
      return std::unexpected(ran.error());
    }
  }
  auto saved = SaveGraphChiResults(
      sql, authors, directory.path / "edges.tsv.labels", result->authors,
      result->authors + result->articles);
  if (!saved) {
    return std::unexpected(saved.error());
  }
  spdlog::info("GraphChi run {} produced {} memberships", *saved,
               result->authors);
  std::int64_t count{};
  sql << "SELECT COUNT(DISTINCT community_id) FROM author_communities "
         "WHERE run_id = :run_id",
      soci::use(*saved), soci::into(count);
  result->communities = static_cast<std::size_t>(count);
  return result;
}

Result<domain::IngestResult> RunSnapshotGraphChiCheckpoint(
    soci::session& sql, const graph::GraphChiOptions& options) {
  std::random_device random{};
  std::mt19937_64 generator{random()};
  const auto temp = std::filesystem::temp_directory_path();
  std::filesystem::path path{};
  bool created{false};
  for (int attempt = 0; attempt < 16 && !created; ++attempt) {
    path = temp / ("science-schools-graphchi-" + std::to_string(generator()));
    created = std::filesystem::create_directory(path);
  }
  if (!created) {
    return MakeError(Errc::kInternal, "cannot create GraphChi work directory");
  }
  const GraphChiDirectory directory{std::move(path)};
  const auto edges = directory.path / "edges.tsv";
  auto result = ExportGraphChiInput(sql, edges, {}, true);
  if (!result) {
    return std::unexpected(result.error());
  }
  spdlog::info(
      "Starting GraphChi LPA on {} author–article links with {} threads and {} MiB memory "
      "budget",
      result->edges, options.threads, options.memory_mb);
  if (result->edges != 0) {
    auto ran = graph::GraphChiWrapper::Run(edges, options);
    if (!ran) {
      return std::unexpected(ran.error());
    }
  }
  if (auto saved = SaveSnapshotGraphChiLabels(
          sql, directory.path / "edges.tsv.labels", result->authors,
          result->authors + result->articles);
      !saved) {
    return std::unexpected(saved.error());
  }
  std::int64_t communities{};
  sql << "SELECT COUNT(DISTINCT community_id) "
         "FROM snapshot_import_graphchi_labels",
      soci::into(communities);
  result->communities = static_cast<std::size_t>(communities);
  return result;
}

}  // namespace schools::repository
