#include "repository/ingest_repository.hpp"
#include "repository/community_write.hpp"
#include "repository/graphchi_job.hpp"

#include <nlohmann/json.hpp>
#include <soci/soci.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <unordered_set>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <future>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>
#include <deque>

#include "openalex/snapshot_reader.hpp"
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
    titles.push_back(article.title);
    years.push_back(article.year);
  }

  for (std::size_t offset = 0; offset < ids.size(); offset += kBulkChunkSize) {
    const std::size_t end = std::min(offset + kBulkChunkSize, ids.size());
    auto id_chunk = Slice(ids, offset, end);
    auto title_chunk = Slice(titles, offset, end);
    auto year_chunk = Slice(years, offset, end);
    soci::statement statement =
        (sql.prepare << "INSERT INTO author_meta_articles (id, title, year) "
                        "VALUES (:id, LEFT(:title, 512), :year) "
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

void ClearSnapshotImportCheckpoint(soci::session& sql) {
  sql << "DELETE FROM snapshot_import_state";
  sql << "TRUNCATE snapshot_import_author_ids, snapshot_import_works, "
         "snapshot_import_authors, snapshot_import_articles, "
         "snapshot_import_author_to_article, "
         "snapshot_import_article_topics, "
         "snapshot_import_graphchi_labels RESTART IDENTITY";
}

void ClearImportedGraph(soci::session& sql,
                        bool preserve_snapshot_checkpoint = false) {
  if (!preserve_snapshot_checkpoint) {
    ClearSnapshotImportCheckpoint(sql);
  }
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

std::string SerializeSnapshotWork(const openalex::ParsedWork& record) {
  auto authors = nlohmann::json::array();
  for (const auto& author : record.authors) {
    authors.push_back({{"id", author.openalex_id}, {"name", author.name},
                       {"institution", author.institution_name},
                       {"country_code", author.country_code}});
  }
  auto topics = nlohmann::json::array();
  for (const auto& topic : record.work.topics) {
    topics.push_back({{"topic_id", topic.topic_id}, {"topic_name", topic.name},
                      {"score", topic.score}, {"is_primary", topic.is_primary},
                      {"subfield_id", topic.subfield.id},
                      {"subfield_name", topic.subfield.name},
                      {"field_id", topic.field.id}, {"field_name", topic.field.name},
                      {"domain_id", topic.domain.id}, {"domain_name", topic.domain.name}});
  }
  return nlohmann::json{
      {"id", record.work.openalex_id}, {"title", record.work.title},
      {"year", record.work.year}, {"authors", std::move(authors)},
      {"updated_date", record.work.updated_date},
      {"topics", std::move(topics)}}.dump();
}

Status StageSnapshotBatch(
    soci::session& sql,
    const std::string& batch,
    std::int64_t file_index
) {
    if (batch == "[]") {
        return {};
    }

    sql << R"sql(
        INSERT INTO snapshot_import_works (work_id, work, file_index)
        SELECT work_id, item, :file_index
        FROM (
            SELECT DISTINCT ON (item->>'id')
                item->>'id' AS work_id,
                item,
                ordinal
            FROM jsonb_array_elements(CAST(:batch AS jsonb))
                WITH ORDINALITY AS records(item, ordinal)
            ORDER BY item->>'id', ordinal
        ) first_occurrences
        ORDER BY ordinal
        ON CONFLICT (work_id) DO UPDATE
        SET
            work = EXCLUDED.work,
            file_index = EXCLUDED.file_index,
            position = EXCLUDED.position
        WHERE COALESCE(EXCLUDED.work->>'updated_date', '') >
              COALESCE(snapshot_import_works.work->>'updated_date', '')
           OR (
              COALESCE(EXCLUDED.work->>'updated_date', '') =
              COALESCE(snapshot_import_works.work->>'updated_date', '')
              AND EXCLUDED.file_index > snapshot_import_works.file_index
           )
           OR (
              COALESCE(EXCLUDED.work->>'updated_date', '') =
              COALESCE(snapshot_import_works.work->>'updated_date', '')
              AND EXCLUDED.file_index = snapshot_import_works.file_index
              AND EXCLUDED.position > snapshot_import_works.position
           )
    )sql",
    soci::use(file_index, "file_index"),
    soci::use(batch, "batch");

    return {};
}

struct SnapshotBatch {
    std::int64_t file_index;
    std::string json;
};

class SnapshotBatchQueue {
public:
    explicit SnapshotBatchQueue(std::size_t capacity)
        : capacity_{std::max(capacity, std::size_t{1})} {}

    bool Push(SnapshotBatch batch) {
        std::unique_lock lock{mutex_};

        not_full_.wait(lock, [&] {
            return cancelled_ || closed_ ||
                   queue_.size() < capacity_;
        });

        if (cancelled_ || closed_) {
            return false;
        }

        queue_.push_back(std::move(batch));
        not_empty_.notify_one();

        return true;
    }

    bool Pop(SnapshotBatch& batch) {
        std::unique_lock lock{mutex_};

        not_empty_.wait(lock, [&] {
            return cancelled_ || closed_ || !queue_.empty();
        });

        if (cancelled_ || queue_.empty()) {
            return false;
        }

        batch = std::move(queue_.front());
        queue_.pop_front();

        not_full_.notify_one();

        return true;
    }

    void Close() {
        {
            std::lock_guard lock{mutex_};
            closed_ = true;
        }

        not_empty_.notify_all();
        not_full_.notify_all();
    }

    void Cancel() {
        {
            std::lock_guard lock{mutex_};
            cancelled_ = true;
            queue_.clear();
        }

        not_empty_.notify_all();
        not_full_.notify_all();
    }

    bool IsCancelled() const {
        std::lock_guard lock{mutex_};
        return cancelled_;
    }

private:
    std::size_t capacity_;
    std::deque<SnapshotBatch> queue_;

    mutable std::mutex mutex_;
    std::condition_variable not_empty_;
    std::condition_variable not_full_;

    bool closed_{false};
    bool cancelled_{false};
};


Status StageSnapshotFilesFromDisk(
    soci::session& sql,
    std::span<const std::filesystem::path> local_files,
    bool filter_russian_authors,
    const std::unordered_set<std::string>& russian_author_ids,
    std::size_t requested_workers,
    domain::SnapshotImportResult& result
) {
    if (local_files.empty()) {
        return MakeError(
            Errc::kInvalidArgument,
            "no local snapshot files provided"
        );
    }

    constexpr std::size_t kBatchBytes =
        std::size_t{4} * 1024 * 1024;

    const auto worker_count = std::min(
        std::max(requested_workers, std::size_t{1}),
        local_files.size()
    );

    // Keep only a limited number of batches in memory.
    const auto queue_capacity = std::min(worker_count, std::size_t{4}) * 2;

    SnapshotBatchQueue queue{queue_capacity};

    std::atomic<std::size_t> next_file{0};
    std::atomic<std::size_t> remaining_workers{worker_count};
    std::atomic<std::size_t> completed_files{0};
    std::atomic<std::size_t> failed_files{0};

    std::mutex error_mutex;
    std::optional<Error> first_error;
    std::mutex failed_indices_mutex;
    std::vector<std::size_t> failed_file_indices;

    const auto record_error = [&](Error error) {
        {
            std::lock_guard lock{error_mutex};

            if (!first_error) {
                first_error = std::move(error);
            }
        }

        queue.Cancel();
    };

    const auto log_interval = std::max(
        local_files.size() / 10,
        std::size_t{1}
    );
    const auto report_completed_file = [&] {
      const auto completed =
          completed_files.fetch_add(
              1,
              std::memory_order_relaxed) + 1;

      if (completed % log_interval == 0 ||
          completed == local_files.size()) {
          spdlog::info(
              "Snapshot parsing progress: {} of {} files",
              completed,
              local_files.size());
      }
  };

    std::vector<std::jthread> workers;
    workers.reserve(worker_count);

    // PHASE A: parallel reading, decompression and parsing.
    for (std::size_t worker = 0; worker < worker_count; ++worker) {
        workers.emplace_back([&] {
            try {
                while (!queue.IsCancelled()) {
                    const auto index = next_file.fetch_add(
                        1,
                        std::memory_order_relaxed
                    );

                    if (index >= local_files.size()) {
                        break;
                    }

                    std::string batch{"["};

                    const auto flush = [&]() -> Status {
                        if (batch.size() == 1) {
                            return {};
                        }

                        batch.push_back(']');

                        SnapshotBatch item{
                            static_cast<std::int64_t>(index),
                            std::move(batch)
                        };

                        batch = "[";

                        if (!queue.Push(std::move(item))) {
                            return MakeError(
                                Errc::kUnavailable,
                                "snapshot staging queue was cancelled"
                            );
                        }

                        return {};
                    };

                    auto parsed =
                        openalex::StreamSnapshotWorksFileFromDisk(
                             local_files[index],
                            [&](openalex::ParsedWork&& record) -> Status {
                                if (filter_russian_authors &&
                                    !openalex::FilterToRussianAuthors(
                                        record,
                                        russian_author_ids)) {
                                    return {};
                                }

                                const auto row = SerializeSnapshotWork(record);

                                const std::size_t separator =
                                    batch.size() > 1 ? 1 : 0;

                                if (batch.size() + separator + row.size() >
                                    kBatchBytes) {
                                    if (auto status = flush(); !status) {
                                        return status;
                                    }
                                }

                                if (batch.size() > 1) {
                                    batch.push_back(',');
                                }

                                batch += row;

                                return {};
                            }
                        );

                    if (!parsed) {
                      const auto& error = parsed.error();

                      if (error.code == Errc::kParse ||
                          error.code == Errc::kNetwork) {
                          failed_files.fetch_add(
                              1,
                              std::memory_order_relaxed);

                          {
                              std::lock_guard lock{failed_indices_mutex};
                              failed_file_indices.push_back(index);
                          }

                          spdlog::warn(
                              "Snapshot file skipped after parsing failed: {} ({})",
                              local_files[index].string(),
                              error.message);

                          report_completed_file();
                          continue;
                      }

                      failed_files.fetch_add(
                          1,
                          std::memory_order_relaxed);

                      record_error(error);
                      break;
                  }

                    if (auto status = flush(); !status) {
                        failed_files.fetch_add(
                            1,
                            std::memory_order_relaxed
                        );

                        record_error(status.error());
                        break;
                    }

                    report_completed_file();
                }
            } catch (const std::exception& error) {
                failed_files.fetch_add(
                    1,
                    std::memory_order_relaxed
                );

                record_error(Error{
                    .code = Errc::kInternal,
                    .message = error.what()
                });
            } catch (...) {
                failed_files.fetch_add(
                    1,
                    std::memory_order_relaxed
                );

                record_error(Error{
                    .code = Errc::kInternal,
                    .message = "unknown exception in snapshot worker"
                });
            }

            // The last worker closes the queue.
            if (remaining_workers.fetch_sub(
                    1,
                    std::memory_order_acq_rel) == 1) {
                queue.Close();
            }
        });
    }

    // PHASE B: one thread writes all batches to PostgreSQL.
    SnapshotBatch batch;

    while (queue.Pop(batch)) {
        try {
            auto inserted = StageSnapshotBatch(
                sql,
                batch.json,
                batch.file_index
            );

            if (!inserted) {
                record_error(inserted.error());
                break;
            }
        } catch (const std::exception& error) {
            record_error(Error{
                .code = Errc::kDatabase,
                .message = error.what()
            });

            break;
        }
    }

    // Join all parsing workers.
    workers.clear();

    if (first_error) {
        result.skipped_files = std::max(
            failed_files.load(std::memory_order_relaxed),
            std::size_t{1}
        );

        return std::unexpected(std::move(*first_error));
    }

    // Remove partially staged records belonging to failed files.
if (!failed_file_indices.empty()) {
    sql << R"sql(
        CREATE INDEX IF NOT EXISTS snapshot_import_works_file_index_idx
        ON snapshot_import_works(file_index)
    )sql";
}

for (const auto index : failed_file_indices) {
    const auto file_index = static_cast<std::int64_t>(index);

    sql << R"sql(
        DELETE FROM snapshot_import_works
        WHERE file_index = :file_index
    )sql",
    soci::use(file_index, "file_index");
}

// Keep the earliest occurrence of every work.
// Manifest order first, then position within the file.
  sql << R"sql(
      WITH ranked AS (
          SELECT
              position,
              ROW_NUMBER() OVER (
                  PARTITION BY work_id
                  ORDER BY file_index, position
              ) AS duplicate_rank
          FROM snapshot_import_works
      )
      DELETE FROM snapshot_import_works AS target
      USING ranked
      WHERE target.position = ranked.position
        AND ranked.duplicate_rank > 1
  )sql";

    result.skipped_files = failed_file_indices.size();
    result.successful_files = local_files.size() - result.skipped_files;

    spdlog::info(
        "Snapshot staging completed: {} files",
        result.successful_files
    );

    return {};
}

struct DownloadProgress {
  explicit DownloadProgress(std::size_t files) : received(files) {}

  std::vector<std::atomic<std::uint64_t>> received;
  std::atomic<std::size_t> active{};
  std::atomic<std::size_t> downloaded{};
  std::atomic<std::size_t> staged{};
  std::atomic<std::size_t> skipped{};

  void Report(std::stop_token stop, std::uint64_t total) const {
    using Clock = std::chrono::steady_clock;
    auto previous = Clock::now();
    std::uint64_t last_bytes{};
    std::mutex mutex;
    std::condition_variable_any timer;
    std::unique_lock lock{mutex};
    while (!stop.stop_requested()) {
      timer.wait_for(lock, stop, std::chrono::seconds{10}, [] { return false; });
      if (stop.stop_requested()) {
        return;
      }
      std::uint64_t bytes{};
      for (const auto& file : received) {
        bytes += file.load(std::memory_order_relaxed);
      }
      const auto now = Clock::now();
      const double seconds = std::chrono::duration<double>(now - previous).count();
      const double rate = static_cast<double>(bytes - std::min(bytes, last_bytes)) / seconds;
      const auto remaining = total - std::min(bytes, total);
      nlohmann::json eta = nullptr;
      if (total != 0 && skipped.load() == 0) {
        if (remaining == 0) {
          eta = 0;
        } else if (rate > 0) {
          eta = static_cast<std::uint64_t>(std::ceil(static_cast<double>(remaining) / rate));
        }
      }
      const auto gigabytes = [](std::uint64_t size) {
        return std::round(static_cast<double>(size) / 1e7) / 100.0;
      };
      spdlog::info("{}", nlohmann::json({
          {"event", "snapshot_transfer"},
          {"downloaded_gb", gigabytes(bytes)}, {"total_gb", gigabytes(total)},
          {"received_bytes", bytes}, {"expected_bytes", total},
          {"percent", total == 0 ? 0.0 : std::round(
              1000.0 * static_cast<double>(std::min(bytes, total)) /
              static_cast<double>(total)) / 10.0},
          {"speed_mb_s", std::round(rate / 10000.0) / 100.0},
          {"eta_seconds", eta}, {"active_workers", active.load()},
          {"downloaded_files", downloaded.load()}, {"selected_files", received.size()},
          {"staged_files", staged.load()}, {"skipped_files", skipped.load()},
      }).dump());
      previous = now;
      last_bytes = bytes;
    }
  }
};

// Status DownloadAndStage(soci::session& sql, const openalex::SnapshotSelection& selection,
//                         std::size_t workers, domain::SnapshotImportResult& result) {
//   const auto& files = selection.files;
//   const auto width = std::min(files.size(), std::max(workers, std::size_t{1}));
//   DownloadProgress progress{files.size()};
//   std::jthread reporter{[&](std::stop_token stop) {
//     progress.Report(stop, selection.selected_bytes);
//   }};

//   struct Slot {
//     std::size_t index{};
//     std::future<Result<SnapshotBuffer>> download;
//   };
//   std::vector<Slot> slots(width);
//   std::size_t next{};
//   const auto start = [&](Slot& slot) {
//     const auto index = next++;
//     slot.index = index;
//     slot.download = std::async(std::launch::async, [&, index] {
//       ++progress.active;
//       auto loaded = DownloadSnapshotFile(files[index].url, progress.received[index]);
//       if (loaded) {
//         ++progress.downloaded;
//       } else {
//         progress.received[index] = 0;
//         ++progress.skipped;
//       }
//       --progress.active;
//       return loaded;
//     });
//   };
//   for (auto& slot : slots) {
//     start(slot);
//   }

//   for (std::size_t completed = 0; completed < files.size();) {
//     auto ready = std::ranges::find_if(slots, [](const Slot& slot) {
//       return slot.download.valid() &&
//              slot.download.wait_for(std::chrono::seconds{0}) == std::future_status::ready;
//     });
//     if (ready == slots.end()) {
//       std::this_thread::sleep_for(std::chrono::milliseconds{50});
//       continue;
//     }
//     const auto index = ready->index;
//     auto loaded = ready->download.get();
//     if (!loaded && loaded.error().code != Errc::kNetwork &&
//         loaded.error().code != Errc::kParse) {
//       return std::unexpected(loaded.error());
//     }
//     // Start the next transfer before writing this file. Only this thread uses SQL.
//     if (next < files.size()) {
//       start(*ready);
//     }
//     if (loaded) {
//       auto staged = StageSnapshotFile(sql, loaded->get(), static_cast<std::int64_t>(index));
//       if (!staged) {
//         return staged;
//       }
//       ++result.successful_files;
//       ++progress.staged;
//     } else {
//       ++result.skipped_files;
//       spdlog::warn("Snapshot file skipped after 3 attempts: {} ({})",
//                    files[index].url, loaded.error().message);
//     }
//     ++completed;
//     spdlog::info("{}", nlohmann::json({
//         {"event", "snapshot_download_progress"}, {"file_index", index},
//         {"completed_files", completed}, {"selected_files", files.size()},
//         {"successful_files", result.successful_files},
//         {"skipped_files", result.skipped_files},
//     }).dump());
//   }
//   return {};
// }

void SaveSnapshotState(soci::session& sql, std::string_view release_date,
                       double download_percent) {
  const std::string date{release_date};
  sql << "INSERT INTO snapshot_state (id, release_date, download_percent) "
         "VALUES (1, :date, :percent)",
      soci::use(date), soci::use(download_percent);
}

void StageSnapshotAuthorship(soci::session& sql) {
  sql << R"sql(
      CREATE TEMP TABLE snapshot_authorship ON COMMIT DROP AS
      SELECT work_id, file_index, position, author->>'id' AS author_id,
             author->>'name' AS name, author->>'institution' AS institution,
             jsonb_array_length(work->'authors') >= 2 AS connected
      FROM snapshot_import_works
      CROSS JOIN LATERAL jsonb_array_elements(work->'authors') AS items(author)
      )sql";
  sql << "ANALYZE snapshot_authorship";
}

void BuildSnapshotGraphStage(soci::session& sql) {
  sql << "TRUNCATE snapshot_import_authors, snapshot_import_articles, "
         "snapshot_import_author_to_article, snapshot_import_article_topics";
  // Use the first available record for author metadata. Keep authors with at
  // least one joint work, including their solo articles in the next step.
  sql << R"sql(
      INSERT INTO snapshot_import_authors
        (id, openalex_id, name, institution_name)
      SELECT ROW_NUMBER() OVER (ORDER BY author_id COLLATE "C") - 1,
             author_id, LEFT(name, 512), LEFT(institution, 512)
      FROM (
        SELECT DISTINCT ON (author_id) author_id, name, institution,
               bool_or(connected) OVER (PARTITION BY author_id) AS connected
        FROM snapshot_authorship
        ORDER BY author_id, file_index, position
      ) first_author
      WHERE connected
      )sql";
  sql << R"sql(
      CREATE TEMP TABLE snapshot_links ON COMMIT DROP AS
      SELECT snapshot_import_authors.id AS author_id, work_id AS article_id
      FROM snapshot_authorship
      JOIN snapshot_import_authors
        ON snapshot_import_authors.openalex_id =
           snapshot_authorship.author_id
      )sql";
  sql << "CREATE INDEX ON snapshot_links (article_id, author_id)";
  sql << "ANALYZE snapshot_links";

  sql << R"sql(
      INSERT INTO snapshot_import_articles (id, title, year)
      SELECT work_id, LEFT(work->>'title', 512), (work->>'year')::integer
      FROM snapshot_import_works
      WHERE EXISTS (SELECT 1 FROM snapshot_links WHERE article_id = work_id)
      )sql";
  sql << R"sql(
      INSERT INTO snapshot_import_article_topics
        (article_id, topic_id, topic_name, score, is_primary,
         subfield_id, subfield_name, field_id, field_name, domain_id, domain_name)
      SELECT work_id, topic_id, topic_name, score, is_primary,
             subfield_id, subfield_name, field_id, field_name, domain_id, domain_name
      FROM snapshot_import_works
      JOIN snapshot_import_articles ON id = work_id
      CROSS JOIN LATERAL jsonb_to_recordset(work->'topics') AS topic(
        topic_id text, topic_name text, score double precision, is_primary boolean,
        subfield_id text, subfield_name text, field_id text, field_name text,
        domain_id text, domain_name text)
      ON CONFLICT (article_id, topic_id) DO NOTHING
      )sql";
  sql << "INSERT INTO snapshot_import_author_to_article "
         "SELECT author_id, article_id FROM snapshot_links";
}

void MaterializeCoauthorshipEdges(soci::session& sql) {
  sql << R"sql(
      INSERT INTO coauthorship_edges
        (source_author_id, target_author_id, weight)
      SELECT a.author_id, b.author_id, COUNT(*)::integer
      FROM author_to_article a
      JOIN author_to_article b
        ON b.article_id = a.article_id
       AND a.author_id < b.author_id
      GROUP BY a.author_id, b.author_id
      ON CONFLICT (source_author_id, target_author_id) DO UPDATE
      SET weight = EXCLUDED.weight
      )sql";
  sql << "ANALYZE coauthorship_edges";
}

void PublishSnapshotGraph(soci::session& sql) {
  ClearImportedGraph(sql, true);
  sql << "INSERT INTO authors SELECT id, openalex_id, name, institution_name "
         "FROM snapshot_import_authors";
  sql << "INSERT INTO author_meta_articles SELECT id, title, year "
         "FROM snapshot_import_articles";
  sql << "INSERT INTO article_topics SELECT article_id, topic_id, topic_name, "
         "score, is_primary, subfield_id, subfield_name, field_id, field_name, "
         "domain_id, domain_name FROM snapshot_import_article_topics";
  sql << "INSERT INTO author_to_article SELECT author_id, article_id "
         "FROM snapshot_import_author_to_article";
  MaterializeCoauthorshipEdges(sql);
}

std::string SnapshotSelectionKey(
    const openalex::SnapshotSelection& selection,
    bool filter_russian_authors, double download_percent,
    const graph::GraphChiOptions& options,
    std::span<const std::filesystem::path> local_files) {
  std::uint64_t hash = 14695981039346656037ULL;
  const auto add = [&](std::string_view value) {
    for (const unsigned char byte : value) {
      hash ^= byte;
      hash *= 1099511628211ULL;
    }
    hash ^= 0xffU;
    hash *= 1099511628211ULL;
  };
  add("snapshot-import-checkpoint-v1");
  add(selection.release_date);
  add(std::to_string(selection.manifest_files));
  add(std::to_string(selection.selected_bytes));
  add(std::to_string(download_percent));
  add(filter_russian_authors ? "filter" : "no-filter");
  add(std::to_string(options.threads));
  add(std::to_string(options.memory_mb));
  add(options.force_disk ? "disk" : "auto");
  for (std::size_t index = 0; index < selection.files.size(); ++index) {
    const auto& file = selection.files[index];
    add(file.url);
    add(std::to_string(file.content_length));
    add(local_files[index].string());
    std::error_code error;
    const auto size = std::filesystem::file_size(local_files[index], error);
    add(error ? "unavailable" : std::to_string(size));
    error.clear();
    const auto modified =
        std::filesystem::last_write_time(local_files[index], error);
    add(error ? "unavailable"
              : std::to_string(modified.time_since_epoch().count()));
  }
  return std::to_string(hash);
}

Result<std::unordered_set<std::string>> CollectSnapshotRussianAuthorIds(
    std::span<const std::filesystem::path> local_files,
    std::size_t requested_workers) {
  const auto worker_count = std::min(
      std::max(requested_workers, std::size_t{1}), local_files.size());
  std::vector<std::unordered_set<std::string>> buckets(worker_count);
  std::atomic<std::size_t> next_file{0};
  std::mutex error_mutex;
  std::optional<Error> first_error;
  std::vector<std::jthread> workers;
  workers.reserve(worker_count);

  for (std::size_t worker = 0; worker < worker_count; ++worker) {
    workers.emplace_back([&, worker] {
      while (true) {
        const auto index = next_file.fetch_add(1, std::memory_order_relaxed);
        if (index >= local_files.size()) {
          return;
        }
        auto status = openalex::StreamSnapshotRussianAuthorIdsFromDisk(
            local_files[index],
            [&](std::unordered_set<std::string>&& ids) -> Status {
              auto& bucket = buckets[worker];
              bucket.insert(std::make_move_iterator(ids.begin()),
                            std::make_move_iterator(ids.end()));
              return {};
            });
        if (!status) {
          std::lock_guard lock{error_mutex};
          if (!first_error) {
            first_error = status.error();
          }
        }
      }
    });
  }
  workers.clear();

  if (first_error) {
    return std::unexpected(std::move(*first_error));
  }
  std::unordered_set<std::string> ids;
  for (auto& bucket : buckets) {
    ids.merge(bucket);
  }
  return ids;
}

void SaveSnapshotGraphChiResults(soci::session& sql) {
  std::int64_t run_id{};
  sql << "INSERT INTO clustering_runs (algorithm) VALUES ('graphchi') "
         "RETURNING id",
      soci::into(run_id);
  sql << "INSERT INTO author_communities (run_id, author_id, community_id) "
         "SELECT :run_id, author_id, community_id "
         "FROM snapshot_import_graphchi_labels",
      soci::use(run_id);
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
        SELECT community_id, topic_id,
               MIN(article_id COLLATE "C") AS first_article,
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
      SELECT :run_id, community_id, totals.topic_id, article_topics.topic_name,
             CASE WHEN abs(weight) < 2.5e-324 THEN 0 ELSE weight END,
             article_count
      FROM totals
      JOIN article_topics ON article_id = first_article
                         AND article_topics.topic_id = totals.topic_id
      )sql",
      soci::use(run_id, "membership_run"), soci::use(run_id, "run_id");
}

}  // namespace

Status IngestRepository::ClearImportData() {
  auto session = database_.Acquire();
  if (!session) {
    return std::unexpected(session.error());
  }

  soci::session& sql = **session;
  try {
    soci::transaction transaction{sql};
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
    soci::transaction transaction{sql};
    ClearImportedGraph(sql);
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

Result<Algorithms> IngestRepository::MissingAlgorithms(Algorithms requested) {
  auto session = database_.Acquire();
  if (!session) {
    return std::unexpected(session.error());
  }
  try {
    const soci::rowset<soci::row> rows =
        ((**session).prepare << "SELECT DISTINCT algorithm FROM clustering_runs");
    for (const auto& row : rows) {
      const auto name = row.get<std::string>(0);
      if (name == "leiden") {
        requested.leiden = false;
      }
      if (name == "bigclam") {
        requested.bigclam = false;
      }
      if (name == "graphchi") {
        requested.graphchi = false;
      }
    }
    return requested;
  } catch (const std::exception& error) {
    return MakeError(Errc::kDatabase, "read clustering runs: {}", error.what());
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
    std::span<const domain::CommunityTopic> bigclam_topics,
    const graph::GraphChiOptions& graphchi_options, Algorithms algorithms) {
  auto session = database_.Acquire();
  if (!session) {
    return std::unexpected(session.error());
  }
  soci::session& sql = **session;
  try {
    soci::transaction transaction{sql};
    ClearImportedGraph(sql);
    if (auto inserted = InsertGraph(sql, authors, edges, articles, links);
        !inserted) {
      return inserted;
    }
    if (algorithms.leiden) {
      SaveCommunityResults(sql, "leiden", leiden, leiden_topics);
    }
    if (algorithms.bigclam) {
      SaveCommunityResults(sql, "bigclam", bigclam, bigclam_topics);
    }
    if (algorithms.graphchi) {
      if (auto graphchi = RunGraphChiJob(sql, graphchi_options); !graphchi) {
        return std::unexpected(graphchi.error());
      }
    }
    SaveSnapshotState(sql, release_date, download_percent);
    transaction.commit();
    return {};
  } catch (const std::exception& error) {
    return MakeError(Errc::kDatabase, "publish snapshot: {}", error.what());
  }
}
Result<domain::SnapshotImportResult>
IngestRepository::ReplaceGraphFromSnapshot(
    const openalex::SnapshotSelection& selection,
    std::span<const std::filesystem::path> local_files,
    bool filter_russian_authors,
    const std::unordered_set<std::string>& russian_author_ids,
    double download_percent,
    const graph::GraphChiOptions& options,
    std::size_t workers) {
  auto session = database_.Acquire();
  if (!session) {
    return std::unexpected(session.error());
  }

  soci::session& sql = **session;
  try {
    domain::SnapshotImportResult result{};
    if (selection.files.empty() ||
        local_files.size() != selection.files.size()) {
      return MakeError(
          Errc::kInvalidArgument,
          "local snapshot file count does not match non-empty selection");
    }

    const std::string selection_key = SnapshotSelectionKey(
        selection, filter_russian_authors, download_percent, options,
        local_files);
    std::int16_t phase{};
    bool checkpoint_found{false};
    soci::rowset<soci::row> checkpoint_rows =
        (sql.prepare << "SELECT selection_key, phase, authors, works, edges, "
                        "articles, imported_authors, communities "
                        "FROM snapshot_import_state WHERE id = 1");
    for (const soci::row& row : checkpoint_rows) {
      checkpoint_found = true;
      if (row.get<std::string>(0) == selection_key) {
        phase = row.get<std::int16_t>(1);
        result.graph.authors =
            static_cast<std::size_t>(row.get<std::int64_t>(2));
        result.graph.works =
            static_cast<std::size_t>(row.get<std::int64_t>(3));
        result.graph.edges =
            static_cast<std::size_t>(row.get<std::int64_t>(4));
        result.graph.articles =
            static_cast<std::size_t>(row.get<std::int64_t>(5));
        result.imported_authors =
            static_cast<std::size_t>(row.get<std::int64_t>(6));
        result.graph.communities =
            static_cast<std::size_t>(row.get<std::int64_t>(7));
      } else {
        phase = -1;
      }
    }

    if (!checkpoint_found || phase < 0) {
      soci::transaction transaction{sql};
      ClearSnapshotImportCheckpoint(sql);
      const std::string release_date = selection.release_date;
      const std::int32_t filter_enabled = filter_russian_authors ? 1 : 0;
      sql << "INSERT INTO snapshot_import_state "
             "(id, selection_key, release_date, download_percent, "
             "filter_russian_authors, phase) "
             "VALUES (1, :selection_key, :release_date, :percent, "
             "(:filter <> 0), 0)",
          soci::use(selection_key), soci::use(release_date),
          soci::use(download_percent), soci::use(filter_enabled);
      transaction.commit();
      phase = 0;
      result = {};
    }

    if (phase == 4) {
      result.successful_files = local_files.size();
      return result;
    }

    std::unordered_set<std::string> author_ids = russian_author_ids;
    if (phase < 1) {
      spdlog::info(
          "Snapshot import checkpoint 1/4: collecting Russian authors");
      if (filter_russian_authors && author_ids.empty()) {
        auto collected = CollectSnapshotRussianAuthorIds(local_files, workers);
        if (!collected) {
          return std::unexpected(collected.error());
        }
        author_ids = std::move(*collected);
      }

      soci::transaction transaction{sql};
      sql << "TRUNCATE snapshot_import_author_ids";
      std::vector<std::string> ids(author_ids.begin(), author_ids.end());
      for (std::size_t offset = 0; offset < ids.size();
           offset += kBulkChunkSize) {
        const auto end = std::min(offset + kBulkChunkSize, ids.size());
        auto id_chunk = Slice(ids, offset, end);
        soci::statement statement =
            (sql.prepare << "INSERT INTO snapshot_import_author_ids "
                            "(openalex_id) VALUES (:openalex_id)",
             soci::use(id_chunk));
        statement.execute(true);
      }
      sql << "UPDATE snapshot_import_state SET phase = 1 WHERE id = 1";
      transaction.commit();
      phase = 1;
      spdlog::info(
          "Snapshot import checkpoint 1/4 saved: {} Russian authors",
          author_ids.size());
    } else if (phase == 1 && filter_russian_authors) {
      author_ids.clear();
      soci::rowset<soci::row> rows =
          (sql.prepare << "SELECT openalex_id "
                          "FROM snapshot_import_author_ids");
      for (const soci::row& row : rows) {
        author_ids.insert(row.get<std::string>(0));
      }
    }

    if (phase < 2) {
      spdlog::info("Snapshot import checkpoint 2/4: staging filtered works");
      soci::transaction transaction{sql};
      sql << "TRUNCATE snapshot_import_works, snapshot_import_authors, "
             "snapshot_import_articles, snapshot_import_author_to_article, "
             "snapshot_import_article_topics RESTART IDENTITY";
      if (auto loaded = StageSnapshotFilesFromDisk(
              sql, local_files, filter_russian_authors, author_ids, workers,
              result);
          !loaded) {
        return std::unexpected(loaded.error());
      }
      if (result.skipped_files != 0 || result.successful_files == 0) {
        return MakeError(
            Errc::kUnavailable,
            "snapshot staging incomplete: {} of {} files loaded",
            result.successful_files, selection.files.size());
      }
      sql << "ANALYZE snapshot_import_works";
      StageSnapshotAuthorship(sql);
      BuildSnapshotGraphStage(sql);
      std::int64_t authors{};
      std::int64_t works{};
      std::int64_t edges{};
      std::int64_t articles{};
      std::int64_t imported_authors{};
      sql << "SELECT (SELECT COUNT(*) FROM snapshot_import_authors), "
             "(SELECT COUNT(*) FROM snapshot_import_works), "
             "(SELECT COUNT(*) FROM snapshot_import_author_to_article), "
             "(SELECT COUNT(*) FROM snapshot_import_articles), "
             "(SELECT COUNT(DISTINCT author_id) FROM snapshot_authorship)",
          soci::into(authors), soci::into(works), soci::into(edges),
          soci::into(articles), soci::into(imported_authors);
      result.graph.authors = static_cast<std::size_t>(authors);
      result.graph.works = static_cast<std::size_t>(works);
      result.graph.edges = static_cast<std::size_t>(edges);
      result.graph.articles = static_cast<std::size_t>(articles);
      result.imported_authors = static_cast<std::size_t>(imported_authors);
      sql << "TRUNCATE snapshot_import_author_ids, snapshot_import_works "
             "RESTART IDENTITY";
      sql << "UPDATE snapshot_import_state "
             "SET phase = 2, authors = :authors, works = :works, "
             "edges = :edges, articles = :articles, "
             "imported_authors = :imported_authors "
             "WHERE id = 1",
          soci::use(authors), soci::use(works), soci::use(edges),
          soci::use(articles), soci::use(imported_authors);
      transaction.commit();
      phase = 2;
      spdlog::info(
          "Snapshot import checkpoint 2/4 saved: {} works, {} authors",
          result.graph.works, result.graph.authors);
    }

    if (phase < 3) {
      spdlog::info("Snapshot import checkpoint 3/4: running GraphChi");
      soci::transaction transaction{sql};
      auto graphchi = RunSnapshotGraphChiCheckpoint(sql, options);
      if (!graphchi) {
        return std::unexpected(graphchi.error());
      }
      result.graph.articles = graphchi->articles;
      result.graph.communities = graphchi->communities;
      const auto articles = static_cast<std::int64_t>(result.graph.articles);
      const auto communities =
          static_cast<std::int64_t>(result.graph.communities);
      sql << "UPDATE snapshot_import_state "
             "SET phase = 3, articles = :articles, communities = :count "
             "WHERE id = 1",
          soci::use(articles), soci::use(communities);
      transaction.commit();
      phase = 3;
      spdlog::info(
          "Snapshot import checkpoint 3/4 saved: {} communities",
          result.graph.communities);
    }

    if (phase < 4) {
      spdlog::info(
          "Snapshot import checkpoint 4/4: publishing graph and labels");
      soci::transaction transaction{sql};
      PublishSnapshotGraph(sql);
      SaveSnapshotGraphChiResults(sql);
      SaveSnapshotState(sql, selection.release_date, download_percent);
      sql << "UPDATE snapshot_import_state SET phase = 4 WHERE id = 1";
      sql << "TRUNCATE snapshot_import_author_ids, snapshot_import_works, "
             "snapshot_import_authors, snapshot_import_articles, "
             "snapshot_import_author_to_article, "
             "snapshot_import_article_topics, "
             "snapshot_import_graphchi_labels RESTART IDENTITY";
      transaction.commit();
      phase = 4;
      spdlog::info("Snapshot import checkpoint 4/4 saved");
    }

    result.successful_files = local_files.size();
    return result;
  } catch (const std::exception& error) {
    return MakeError(Errc::kDatabase, "resume snapshot import: {}", error.what());
  }
}

Result<domain::IngestResult> IngestRepository::ClusterGraphChi(
    const graph::GraphChiOptions& options) {
  auto session = database_.Acquire();
  if (!session) {
    return std::unexpected(session.error());
  }
  soci::session& sql = **session;
  try {
    soci::transaction transaction{sql};
    sql << "SET TRANSACTION ISOLATION LEVEL REPEATABLE READ";
    auto graphchi = RunGraphChiJob(sql, options);
    if (!graphchi) {
      return std::unexpected(graphchi.error());
    }
    transaction.commit();
    return graphchi;
  } catch (const std::exception& error) {
    return MakeError(Errc::kDatabase, "calculate GraphChi: {}", error.what());
  }
}

}  // namespace schools::repository
