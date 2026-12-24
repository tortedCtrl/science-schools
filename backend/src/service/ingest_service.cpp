#include "service/ingest_service.hpp"

#include <spdlog/spdlog.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <future>
#include <limits>
#include <map>
#include <omp.h>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include <iterator>
#include <filesystem>
#include <system_error>

#include "common/scoped_timer.hpp"
#include "graph_engine/bigclam_wrapper.hpp"
#include "graph_engine/graphchi_wrapper.hpp"
#include "graph_engine/leiden_wrapper.hpp"
#include "openalex/snapshot_reader.hpp"
#include "service/community_topic_aggregator.hpp"

namespace schools::service {
namespace {

graph::GraphChiOptions GraphChiOptionsFrom(const Config& config) {
  return {.threads = config.pipeline_parallelism,
          .memory_mb = config.graphchi_memory_mb,
          .force_disk = config.ingestion_source == IngestionSource::kSnapshot};
}

Result<std::vector<domain::Membership>> ComputeLeidenMemberships(
    std::span<const domain::Edge> edges) {
  if (edges.empty()) {
    return std::vector<domain::Membership>{};
  }

  std::vector<graph::CoauthorshipEdge> input_edges;
  input_edges.reserve(edges.size());
  for (const domain::Edge& edge : edges) {
    if (edge.weight < 0 ||
        edge.weight > std::numeric_limits<std::int32_t>::max()) {
      return MakeError(Errc::kInvalidArgument,
                       "edge weight {} is outside the Leiden range",
                       edge.weight);
    }
    input_edges.push_back({.source_id = static_cast<std::uint32_t>(edge.source),
                           .target_id = static_cast<std::uint32_t>(edge.target),
                           .weight = static_cast<std::int32_t>(edge.weight)});
  }

  try {
    const std::vector<std::uint32_t> communities =
        graph::LeidenWrapper::RunLeiden(input_edges, 1.25);
    std::vector<domain::Membership> memberships;
    memberships.reserve(communities.size());
    for (std::size_t index = 0; index < communities.size(); ++index) {
      memberships.push_back(
          {.author_id = static_cast<std::int32_t>(index),
           .community_id = static_cast<std::int32_t>(communities[index])});
    }
    return memberships;
  } catch (const std::exception& error) {
    return MakeError(Errc::kInternal, "Leiden clustering failed: {}",
                     error.what());
  }
}

Result<std::vector<domain::Membership>> ComputeBigClamMemberships(
    std::span<const domain::Edge> edges, int communities, int threads) {
  if (edges.empty()) {
    return std::vector<domain::Membership>{};
  }
  return graph::BigClamWrapper::Run(edges, communities, threads);
}

struct AlgorithmResults {
  std::vector<domain::Membership> leiden;
  std::vector<domain::CommunityTopic> leiden_topics;
  std::vector<domain::Membership> bigclam;
  std::vector<domain::CommunityTopic> bigclam_topics;
  std::optional<Error> leiden_error;
  std::optional<Error> bigclam_error;
};

AlgorithmResults RunAlgorithms(
    const Config& config, std::span<const domain::Edge> edges,
    std::span<const domain::ArticleTopicInput> topic_inputs,
    Algorithms selected) {
  const int threads = config.pipeline_parallelism;
  const int leiden_threads = selected.bigclam ? threads / 2 : threads;
  const int bigclam_threads = selected.leiden ? threads - leiden_threads : threads;
  const bool show_timer_logs = config.show_timer_logs;
  const auto launch = selected.leiden && selected.bigclam
                          ? std::launch::async : std::launch::deferred;
  auto leiden_future = std::async(launch, [&] {
    if (!selected.leiden) {
      return Result<std::vector<domain::Membership>>{};
    }
    const schools::ScopedTimer timer{"LeidenClustering", show_timer_logs};
    spdlog::info("Starting Leiden algorithm on {} edges", edges.size());
    omp_set_num_threads(leiden_threads);
    auto memberships = ComputeLeidenMemberships(edges);
    return memberships;
  });
  auto bigclam_future = std::async(launch, [&] {
    if (!selected.bigclam) {
      return Result<std::vector<domain::Membership>>{};
    }
    const schools::ScopedTimer timer{"BigClamRun", show_timer_logs};
    spdlog::info(
        "Starting SNAP BigCLAM algorithm on {} edges "
        "(communities={}, threads={})",
        edges.size(), config.bigclam_communities, bigclam_threads);
    auto memberships = ComputeBigClamMemberships(
        edges, config.bigclam_communities, bigclam_threads);
    return memberships;
  });
  auto leiden = leiden_future.get();
  auto bigclam = bigclam_future.get();
  AlgorithmResults results;
  if (leiden) {
    results.leiden = std::move(*leiden);
  } else {
    results.leiden_error = leiden.error();
  }
  if (bigclam) {
    results.bigclam = std::move(*bigclam);
  } else {
    results.bigclam_error = bigclam.error();
  }

  const schools::ScopedTimer topics_timer{"CommunityTopics", show_timer_logs};
  if (selected.leiden && !results.leiden_error) {
    results.leiden_topics = ComputeCommunityTopics(
        results.leiden, topic_inputs, domain::CommunityAlgorithm::kLeiden);
  }
  if (selected.bigclam && !results.bigclam_error) {
    results.bigclam_topics = ComputeCommunityTopics(
        results.bigclam, topic_inputs, domain::CommunityAlgorithm::kBigClam);
  }
  return results;
}

std::size_t CommunityCount(const AlgorithmResults& results, Algorithms selected) {
  const auto& memberships = selected.leiden ? results.leiden : results.bigclam;
  std::unordered_set<std::int32_t> ids;
  for (const auto& membership : memberships) {
    ids.insert(membership.community_id);
  }
  return ids.size();
}

Result<domain::IngestResult> RunAndSaveAlgorithms(
    const Config& config, Algorithms selected,
    repository::AnyCommunityRepository::ref communities,
    std::span<const domain::Edge> edges,
    std::span<const domain::ArticleTopicInput> topic_inputs,
    domain::IngestResult result) {
  auto algorithms = RunAlgorithms(config, edges, topic_inputs, selected);
  const schools::ScopedTimer timer{"SaveAlgorithmResults", config.show_timer_logs};
  if (selected.leiden && !algorithms.leiden_error) {
    auto saved = communities.SaveLeidenResults(algorithms.leiden,
                                               algorithms.leiden_topics);
    if (!saved) {
      return std::unexpected(saved.error());
    }
  }
  if (selected.bigclam && !algorithms.bigclam_error) {
    auto saved = communities.SaveBigClamResults(algorithms.bigclam,
                                                algorithms.bigclam_topics);
    if (!saved) {
      return std::unexpected(saved.error());
    }
  }
  if (algorithms.leiden_error) {
    return std::unexpected(*algorithms.leiden_error);
  }
  if (algorithms.bigclam_error) {
    return std::unexpected(*algorithms.bigclam_error);
  }
  result.communities = CommunityCount(algorithms, selected);
  return result;
}

struct PreparedGraph {
  std::vector<domain::Edge> edges;
  std::vector<domain::Article> articles;
  std::vector<domain::AuthorArticle> links;
  std::vector<domain::ArticleTopicInput> topic_inputs;

  // GraphChi reads authorship links. Any coauthor pairs needed by the other
  // algorithms in a mixed run can stay in memory.
  std::span<const domain::Edge> EdgesToStore(Algorithms selected) const {
    if (selected.graphchi) {
      return {};
    }
    return edges;
  }
};

Result<std::vector<std::filesystem::path>> EnsureSnapshotFiles(
    const openalex::SnapshotSelection& selection,
    const std::filesystem::path& storage_root,
    std::size_t requested_workers,
    SnapshotFileMode file_mode) {

    if (selection.files.empty()) {
        return MakeError(
            Errc::kInvalidArgument,
            "snapshot selection contains no files");
    }

    std::error_code ec;

    std::filesystem::path snapshot_dir;
    if (file_mode == SnapshotFileMode::kDownload) {
        snapshot_dir = storage_root / selection.release_date;
        std::filesystem::create_directories(snapshot_dir, ec);
        if (ec) {
            return MakeError(
                Errc::kInternal,
                "Cannot create snapshot directory: {}",
                ec.message());
        }
    }

    const auto worker_count = std::min(
        std::max(requested_workers, std::size_t{1}),
        selection.files.size());

    std::vector<std::filesystem::path> local_files(
        selection.files.size());

    std::vector<std::string> failure_reasons(
        selection.files.size());

    std::atomic<std::size_t> next_file{0};
    std::atomic<std::size_t> completed_files{0};
    std::atomic<std::size_t> ready_files{0};
    std::atomic<std::size_t> failed_files{0};

    const auto log_interval =
        std::max(selection.files.size() / 10, std::size_t{1});

    spdlog::info(
        "{}",
        nlohmann::json({
            {"event", "snapshot_storage_started"},
            {"selected_files", selection.files.size()},
            {"workers", worker_count},
            {"expected_bytes", selection.selected_bytes},
            {"directory", snapshot_dir.string()},
        }).dump());

    {
        std::vector<std::jthread> workers;
        workers.reserve(worker_count);

        for (std::size_t worker = 0;
             worker < worker_count;
             ++worker) {

            workers.emplace_back([&] {
                while (true) {
                    const auto index =
                        next_file.fetch_add(1, std::memory_order_relaxed);

                    if (index >= selection.files.size()) {
                        return;
                    }

                    const auto& source = selection.files[index];

                    bool ready = false;
                    std::string failure_reason;
                    std::filesystem::path destination;

                    try {
                        if (file_mode == SnapshotFileMode::kArchive) {
                            const auto archive_path =
                                std::filesystem::path(source.url);
                            std::error_code archive_ec;
                            if (std::filesystem::is_regular_file(
                                    archive_path, archive_ec) &&
                                !archive_ec &&
                                std::filesystem::file_size(
                                    archive_path, archive_ec) > 0 &&
                                !archive_ec) {
                                local_files[index] = archive_path;
                                ready = true;
                            } else {
                                failure_reason =
                                    "snapshot archive file is missing or empty";
                            }
                        } else {
                        destination =
                            snapshot_dir /
                            (std::to_string(index) + ".gz");
                        Status status = MakeError(
                            Errc::kNetwork,
                            "Snapshot download was not attempted");

                        for (int attempt = 1; attempt <= 3; ++attempt) {
                            status =
                                openalex::DownloadSnapshotFileToDisk(
                                    source.url,
                                    destination);

                            if (status) {
                                ready = true;
                                break;
                            }

                            failure_reason = status.error().message;

                            // Remove incomplete destination and stale .part
                            // before retrying.
                            std::error_code ignored;
                            std::filesystem::remove(
                                destination, ignored);

                            auto temporary = destination;
                            temporary += ".part";

                            ignored.clear();
                            std::filesystem::remove(
                                temporary, ignored);
                        }
                        }
                    } catch (const std::exception& error) {
                        failure_reason = error.what();
                    }

                    if (ready) {
                        if (file_mode == SnapshotFileMode::kDownload) {
                            local_files[index] = destination;
                        }

                        ready_files.fetch_add(
                            1, std::memory_order_relaxed);
                    } else {
                        failure_reasons[index] = failure_reason;

                        failed_files.fetch_add(
                            1, std::memory_order_relaxed);

                        spdlog::warn(
                            "Snapshot file unavailable: {} ({})",
                            source.url,
                            failure_reason);
                    }

                    const auto completed =
                        completed_files.fetch_add(
                            1, std::memory_order_relaxed) + 1;

                    if (completed % log_interval == 0 ||
                        completed == selection.files.size()) {

                        spdlog::info(
                            "{}",
                            nlohmann::json({
                                {"event", "snapshot_storage_progress"},
                                {"completed_files", completed},
                                {"selected_files", selection.files.size()},
                                {"ready_files",
                                 ready_files.load(
                                     std::memory_order_relaxed)},
                                {"failed_files",
                                 failed_files.load(
                                     std::memory_order_relaxed)},
                            }).dump());
                    }
                }
            });
        }

        // jthread destructors join all workers.
        workers.clear();
    }

    const auto failed =
        failed_files.load(std::memory_order_relaxed);

    const auto ready =
        ready_files.load(std::memory_order_relaxed);

    spdlog::info(
        "{}",
        nlohmann::json({
            {"event", "snapshot_storage_finished"},
            {"ready_files", ready},
            {"failed_files", failed},
        }).dump());

    if (failed != 0) {
        std::string first_error;

        for (const auto& reason : failure_reasons) {
            if (!reason.empty()) {
                first_error = reason;
                break;
            }
        }

        return MakeError(
            Errc::kUnavailable,
            "snapshot storage incomplete: {} of {} files unavailable; "
            "first error: {}",
            failed,
            selection.files.size(),
            first_error);
    }

    return local_files;
}


template <typename Works, typename GetWork>
std::unordered_set<std::string> ConnectedAuthors(const Works& works,
                                                 GetWork get_work) {
  std::unordered_set<std::string> connected;
  for (const auto& entry : works) {
    const domain::Work& work = get_work(entry);
    if (work.author_ids.size() < 2) {
      continue;
    }
    for (const std::string& author_id : work.author_ids) {
      connected.insert(author_id);
    }
  }
  return connected;
}

template <typename Works, typename GetWork>
Result<PreparedGraph> PrepareGraph(
    std::span<const domain::Author> authors, const Works& works,
    GetWork get_work, Algorithms selected) {
  if (authors.size() >
      static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max())) {
    return MakeError(Errc::kInvalidArgument,
                     "too many authors for 32-bit graph IDs");
  }

  std::unordered_map<std::string, std::int32_t> dense_ids;
  dense_ids.reserve(authors.size());
  for (std::size_t index = 0; index < authors.size(); ++index) {
    dense_ids.emplace(authors[index].openalex_id,
                      static_cast<std::int32_t>(index));
  }

  PreparedGraph graph;
  graph.articles.reserve(works.size());
  const bool build_pairs = selected.leiden || selected.bigclam;
  if (build_pairs) {
    graph.topic_inputs.reserve(works.size());
  }
  std::map<std::pair<std::int32_t, std::int32_t>, std::int32_t> edge_weights;
  for (const auto& entry : works) {
    const domain::Work& work = get_work(entry);
    domain::Article article{.openalex_id = work.openalex_id,
                            .title = work.title,
                            .abstract = work.abstract,
                            .year = work.year,
                            .topics = work.topics};
    domain::ArticleTopicInput topic_input{
        .article = article,
        .author_ids = {}};
    for (const std::string& author_id : work.author_ids) {
      const auto it = dense_ids.find(author_id);
      if (it == dense_ids.end()) {
        continue;
      }
      graph.links.push_back(
          {.author_id = it->second, .article_id = work.openalex_id});
      topic_input.author_ids.push_back(it->second);
    }
    if (topic_input.author_ids.empty()) {
      continue;
    }
    if (!build_pairs) {
      graph.articles.push_back(std::move(article));
      continue;
    }
    topic_input.article = article;
    for (std::size_t first = 0; first < topic_input.author_ids.size(); ++first) {
      for (std::size_t second = first + 1;
           second < topic_input.author_ids.size(); ++second) {
        auto source = topic_input.author_ids[first];
        auto target = topic_input.author_ids[second];
        if (source > target) {
          std::swap(source, target);
        }
        auto& weight = edge_weights[{source, target}];
        if (weight == std::numeric_limits<std::int32_t>::max()) {
          return MakeError(Errc::kInvalidArgument,
                           "coauthor edge weight overflow");
        }
        ++weight;
      }
    }
    graph.articles.push_back(std::move(article));
    graph.topic_inputs.push_back(std::move(topic_input));
  }
  graph.edges.reserve(edge_weights.size());
  for (const auto& [pair, weight] : edge_weights) {
    graph.edges.push_back({.source = pair.first,
                           .target = pair.second,
                           .weight = weight});
  }
  return graph;
}

}  // namespace

IngestService::IngestService(
    const Config& config, repository::AnyIngestRepository::ref repository,
    repository::AnyCommunityRepository::ref communities,
    repository::AnyGraphRepository::ref graph, AnyIngestSource::ref source)
    : config_{config},
      repository_{repository},
      communities_{communities},
      graph_{graph},
      source_{source} {}

Result<domain::IngestResult> IngestService::Run() {
  spdlog::info(
      "Download started: fetching up to {} authors with {} workers "
      "and {} req/s",
      config_.ingest_max_authors, config_.ingest_concurrency,
      config_.openalex_rps);
  domain::IngestResult result{};
  {
    std::vector<domain::Author> authors;
    {
      const schools::ScopedTimer timer{"LoadAuthors", config_.show_timer_logs};
      auto loaded = source_.LoadAuthors();
      if (!loaded) {
        return std::unexpected(loaded.error());
      }
      authors = std::move(*loaded);
    }
    if (authors.empty()) {
      spdlog::warn("Download finished: OpenAlex returned no authors");
      spdlog::info("Processing finished: no authors to process");
      return domain::IngestResult{};
    }

    spdlog::info("Download progress: fetching works for {} selected authors",
                 authors.size());
    spdlog::info("Ingest: downloaded {} authors", authors.size());

    std::vector<domain::Work> works;
    {
      const schools::ScopedTimer timer{"LoadWorks", config_.show_timer_logs};
      auto loaded = source_.LoadWorks(authors);
      if (!loaded) {
        return std::unexpected(loaded.error());
      }
      works = std::move(*loaded);
    }
    spdlog::info("Ingest: collected {} unique works", works.size());

    if (works.empty()) {
      spdlog::warn("OpenAlex returned no works, keeping the previous graph");
      return result;
    }
    std::vector<domain::Author> stored_authors;
    PreparedGraph prepared;
    {
      const schools::ScopedTimer timer{"BuildGraphAndEdges",
                                       config_.show_timer_logs};
      const auto connected_authors = ConnectedAuthors(works, std::identity{});
      stored_authors.reserve(connected_authors.size());
      for (const domain::Author& author : authors) {
        if (!connected_authors.contains(author.openalex_id)) {
          continue;
        }
        stored_authors.push_back(author);
      }
      auto graph = PrepareGraph(stored_authors, works, std::identity{},
                                config_.algorithms);
      if (!graph) {
        return std::unexpected(graph.error());
      }
      prepared = std::move(*graph);

      {
        const schools::ScopedTimer save_timer{"SaveGraph",
                                              config_.show_timer_logs};
        auto saved = repository_.SaveGraph(
            stored_authors, prepared.EdgesToStore(config_.algorithms),
            prepared.articles, prepared.links);
        if (!saved) {
          return std::unexpected(saved.error());
        }
      }
    }

    result.authors = stored_authors.size();
    result.works = works.size();
    result.edges = config_.algorithms.GraphChiOnly() ? prepared.links.size()
                                                     : prepared.edges.size();
    result.articles = prepared.articles.size();
    spdlog::info("Download finished: {} authors, {} works, {} edges, {} articles",
                 result.authors, result.works, result.edges, result.articles);
    if (!config_.algorithms.GraphChiOnly()) {
      auto processed = RunAndSaveAlgorithms(config_, config_.algorithms, communities_,
                                            prepared.edges,
                                            prepared.topic_inputs, result);
      if (!processed) {
        return std::unexpected(processed.error());
      }
      result = *processed;
    }
  }

  if (!config_.algorithms.graphchi) {
    return result;
  }
  auto graphchi = repository_.ClusterGraphChi(GraphChiOptionsFrom(config_));
  if (!graphchi) {
    return std::unexpected(graphchi.error());
  }
  if (config_.algorithms.GraphChiOnly()) {
    result.communities = graphchi->communities;
  }
  return result;
}

Result<domain::IngestResult> IngestService::RunSnapshot(
    const openalex::SnapshotSelection& selection) {
  const schools::ScopedTimer total_timer{"SnapshotTotal",
                                          config_.show_timer_logs};
  std::size_t edge_count{};
  std::size_t graph_authors{};
  std::size_t imported_works_count{};
  std::size_t imported_authors_count{};
  std::unordered_map<std::string, domain::Work> works;
  std::unordered_map<std::string, domain::Author> authors_by_id;
  std::size_t successful_files{0};
  std::size_t skipped_files{0};
  if (selection.files.empty()) {
    return MakeError(
        Errc::kInvalidArgument,
        "snapshot selection contains no files");
  }

  const auto requested_workers =
      config_.ingest_concurrency > 0
          ? static_cast<std::size_t>(config_.ingest_concurrency)
          : std::size_t{1};

  const auto width = std::min(
      requested_workers,
      selection.files.size());

  const auto worker_count = width;
  const auto log_summary = [&](std::string_view status, std::string_view reason) {
    const nlohmann::json event = {
        {"event", "snapshot_pipeline"},
        {"status", status},
        {"reason", reason},
        {"download_percent", config_.snapshot_download_percent},
        {"manifest_files", selection.manifest_files},
        {"manifest_bytes", selection.manifest_bytes},
        {"selected_files", selection.files.size()},
        {"selected_bytes", selection.selected_bytes},
        {"successful_files", successful_files},
        {"skipped_files", skipped_files},
        {"works", imported_works_count},
        {"authors", graph_authors},
        {"imported_authors", imported_authors_count},
        {"edges", edge_count},
    };
    spdlog::info("{}", event.dump());
  };

  // PHASE 1: ensure snapshot files exist on disk.

  auto local_files_result = EnsureSnapshotFiles(
      selection,
      std::filesystem::path{config_.snapshot_storage_dir},
      worker_count,
      config_.snapshot_file_mode
  );

  if (!local_files_result) {
      log_summary("failed", "snapshot_storage_failed");

      return std::unexpected(local_files_result.error());
  }

  auto local_files = std::move(*local_files_result);

  successful_files = local_files.size();
  skipped_files = 0;

  spdlog::info(
      "Snapshot files ready: {}",
      local_files.size());

  if (config_.algorithms.GraphChiOnly()) {
    spdlog::info(
        "{}",
        nlohmann::json({
            {"event", "snapshot_graphchi_staging_started"},
            {"selected_files", local_files.size()},
            {"workers", worker_count},
            {"filter_russian_authors", config_.filter_russian_authors},
        }).dump());

    auto imported = repository_.ReplaceGraphFromSnapshot(
        selection,
        local_files,
        config_.filter_russian_authors,
        {},
        config_.snapshot_download_percent,
        GraphChiOptionsFrom(config_),
        worker_count
    );

    if (!imported) {
      log_summary("failed", "snapshot_import_failed");
      return std::unexpected(imported.error());
    }

    successful_files = imported->successful_files;
    skipped_files = imported->skipped_files;

    imported_works_count = imported->graph.works;
    imported_authors_count = imported->imported_authors;
    graph_authors = imported->graph.authors;
    edge_count = imported->graph.edges;

    log_summary(
        skipped_files == 0 &&
        selection.files.size() == selection.manifest_files
            ? "success"
            : "partial",
        ""
    );

    return imported->graph;
  }

  // Counters for subsequent parsing phases.
  std::atomic<std::size_t> next_file{0};
  std::atomic<std::size_t> completed_files{0};
  std::atomic<std::size_t> downloaded_files{0};
  std::atomic<std::size_t> failed_files{0};

  const auto log_interval =
      std::max(local_files.size() / 10, std::size_t{10});

  // PHASE 2: collect Russian author IDs
  std::unordered_set<std::string> russian_author_ids;
  if (config_.filter_russian_authors) {
    std::vector<std::unordered_set<std::string>> russian_id_buckets(worker_count);

    next_file.store(0);
    completed_files.store(0);
    downloaded_files.store(0);
    failed_files.store(0);

    {
      const schools::ScopedTimer parse_timer{
          "SnapshotRussianAuthors", config_.show_timer_logs};

      std::vector<std::jthread> workers;
      workers.reserve(worker_count);

      for (std::size_t worker = 0; worker < worker_count; ++worker) {
        workers.emplace_back([&, worker] {
          while (true) {
            const std::size_t index =
                next_file.fetch_add(1, std::memory_order_relaxed);

            if (index >= local_files.size()) {
              break;
            }

            const auto status =
                openalex::StreamSnapshotRussianAuthorIdsFromDisk(
                    local_files[index],
                    [&](std::unordered_set<std::string>&& ids) -> Status {
                      auto& bucket = russian_id_buckets[worker];
                      bucket.insert(
                          std::make_move_iterator(ids.begin()),
                          std::make_move_iterator(ids.end()));
                      return {};
                    });

            if (status) {
              downloaded_files.fetch_add(1, std::memory_order_relaxed);
            } else {
              failed_files.fetch_add(1, std::memory_order_relaxed);
              spdlog::error(
                  "Failed to parse Russian author IDs from {}: {}",
                  local_files[index].string(),
                  status.error().message);
            }

            completed_files.fetch_add(1, std::memory_order_relaxed);
          }
        });
      }

      workers.clear();
    }

    successful_files = downloaded_files.load();
    skipped_files = failed_files.load();

    for (auto& bucket : russian_id_buckets) {
      russian_author_ids.merge(bucket);
    }

    spdlog::info(
        "Russian author IDs collected: {}",
        russian_author_ids.size());

    if (failed_files.load() > 0) {
      log_summary("failed", "russian_author_id_parse_failed");
      return MakeError(
          Errc::kParse,
          "Failed to parse {} snapshot files while collecting Russian authors",
          failed_files.load());
    }
  }


  // Non-GraphChi-only modes continue with the existing
  // local parsing, Russian filtering and PrepareGraph().


  //parse downloaded local archives.

  next_file.store(0, std::memory_order_relaxed);
  completed_files.store(0, std::memory_order_relaxed);
  downloaded_files.store(0, std::memory_order_relaxed);
  failed_files.store(0, std::memory_order_relaxed);

  struct SnapshotBucket {
    std::unordered_map<std::string, domain::Work> works;
    std::unordered_map<std::string, domain::Author> authors;
  };

  std::vector<SnapshotBucket> buckets(worker_count);

  {
    const schools::ScopedTimer parse_timer{
        "SnapshotParse", config_.show_timer_logs};

    std::vector<std::jthread> workers;
    workers.reserve(worker_count);

    for (std::size_t worker = 0; worker < worker_count; ++worker) {
      workers.emplace_back([&, worker] {
        auto& bucket = buckets[worker];

        while (true) {
          const auto index =
              next_file.fetch_add(1, std::memory_order_relaxed);

          if (index >= local_files.size()) {
            return;
          }


          auto status = openalex::StreamSnapshotWorksFileFromDisk(
              local_files[index],
              [&](openalex::ParsedWork&& record) -> Status {
                if (config_.filter_russian_authors &&
                    !openalex::FilterToRussianAuthors(record, russian_author_ids)) {
                  return {};
                }

                const std::string id = record.work.openalex_id;
                record.work.snapshot_index =
                    static_cast<std::int64_t>(index);

                auto existing = bucket.works.find(id);
                if (existing == bucket.works.end()) {
                  bucket.works.emplace(id, std::move(record.work));
                } else if (record.work.updated_date >
                           existing->second.updated_date ||
                           (record.work.updated_date ==
                                existing->second.updated_date &&
                            record.work.snapshot_index >
                                existing->second.snapshot_index)) {
                    existing->second = std::move(record.work);
                } else {
                  return {};
                }

                for (auto& author : record.authors) {
                  const std::string author_id = author.openalex_id;
                  bucket.authors.emplace(
                      author_id, std::move(author));
                }

                return {};
              }
          );


          if (status) {
            downloaded_files.fetch_add(1, std::memory_order_relaxed);
          } else {
            failed_files.fetch_add(1, std::memory_order_relaxed);

            spdlog::warn(
                "{}",
                nlohmann::json({
                    {"event", "snapshot_file_parse_failed"},
                    {"path", local_files[index].string()},
                    {"reason", status.error().message},
                }).dump());
          }

          const auto completed =
              completed_files.fetch_add(1, std::memory_order_relaxed) + 1;

          if (completed < local_files.size() &&
              completed % log_interval == 0) {
            spdlog::info(
                "{}",
                nlohmann::json({
                    {"event", "snapshot_parse_progress"},
                    {"completed_files", completed},
                    {"selected_files", local_files.size()},
                }).dump());
          }
        }
      });
    }

    workers.clear();
  }

  successful_files = downloaded_files.load(std::memory_order_relaxed);
  skipped_files = failed_files.load(std::memory_order_relaxed);

  for (auto& bucket : buckets) {
    for (auto& [id, work] : bucket.works) {
      auto existing = works.find(id);
      if (existing == works.end()) {
        works.emplace(id, std::move(work));
      } else if (work.updated_date > existing->second.updated_date ||
                 (work.updated_date == existing->second.updated_date &&
                  work.snapshot_index > existing->second.snapshot_index)) {
        existing->second = std::move(work);
      }
    }
    authors_by_id.merge(bucket.authors);
  }

  spdlog::info(
      "{}",
      nlohmann::json({
          {"event", "snapshot_parse_finished"},
          {"successful_files", successful_files},
          {"skipped_files", skipped_files},
      }).dump());

  imported_works_count = works.size();
  imported_authors_count = authors_by_id.size();

  if (skipped_files != 0 || successful_files != selection.files.size()) {
    log_summary("failed", "incomplete_parse");

    return MakeError(
        Errc::kUnavailable,
        "snapshot parsing incomplete: {} of {} files parsed",
        successful_files, selection.files.size());
  }

  std::vector<domain::Author> authors;
  auto prepared = [&] {
    const schools::ScopedTimer graph_timer{"SnapshotGraph",
                                           config_.show_timer_logs};
    const auto connected_authors =
        ConnectedAuthors(works, [](const auto& entry) -> const domain::Work& {
          return entry.second;
        });
    authors.reserve(connected_authors.size());
    for (auto& [id, author] : authors_by_id) {
      if (connected_authors.contains(id)) {
        authors.push_back(std::move(author));
      }
    }
    std::ranges::sort(authors, [](const auto& left, const auto& right) {
      return left.openalex_id < right.openalex_id;
    });
    graph_authors = authors.size();
    return PrepareGraph(
        authors, works,
        [](const auto& entry) -> const domain::Work& { return entry.second; },
        config_.algorithms);
  }();
  if (!prepared) {
    log_summary("failed", "graph_build_failed");
    return std::unexpected(prepared.error());
  }
  edge_count = prepared->edges.size();
  works.clear();

  domain::IngestResult result{};
  result.authors = authors.size();
  result.works = imported_works_count;
  result.edges = prepared->edges.size();
  result.articles = prepared->articles.size();
  auto algorithms = RunAlgorithms(config_, prepared->edges,
                                  prepared->topic_inputs, config_.algorithms);
  if (algorithms.leiden_error || algorithms.bigclam_error) {
    log_summary("failed", "algorithm_failed");
    return std::unexpected(algorithms.leiden_error
                               ? *algorithms.leiden_error
                               : *algorithms.bigclam_error);
  }
  {
    const schools::ScopedTimer publish_timer{"SnapshotPublish", config_.show_timer_logs};
    auto published = repository_.PublishSnapshot(
        selection.release_date, config_.snapshot_download_percent, authors,
        prepared->EdgesToStore(config_.algorithms), prepared->articles,
        prepared->links, algorithms.leiden, algorithms.leiden_topics,
        algorithms.bigclam, algorithms.bigclam_topics, GraphChiOptionsFrom(config_),
        config_.algorithms);
    if (!published) {
      log_summary("failed", "publish_failed");
      return std::unexpected(published.error());
    }
  }
  result.communities = CommunityCount(algorithms, config_.algorithms);
  log_summary(skipped_files == 0 && selection.files.size() == selection.manifest_files? "success" : "partial","");
  return result;
}

Result<domain::IngestResult> IngestService::RunFromDatabase() {
  return RunFromDatabase(config_.algorithms);
}

Result<domain::IngestResult> IngestService::RunFromDatabase(Algorithms selected) {
  spdlog::info("Download skipped: reusing existing PostgreSQL data");
  if (!selected.leiden && !selected.bigclam && !selected.graphchi) {
    spdlog::info("No algorithms selected; preserving stored results");
    return domain::IngestResult{};
  }
  //здесь осталась старая логика
  if (selected.GraphChiOnly()) {
    return repository_.ClusterGraphChi(GraphChiOptionsFrom(config_));
  }

  std::vector<domain::Edge> edges;
  {
    const schools::ScopedTimer timer{"LoadEdges", config_.show_timer_logs};
    auto loaded = graph_.ListEdges(100'000);
    if (!loaded) {
      return std::unexpected(loaded.error());
    }
    edges = std::move(*loaded);
  }

  std::vector<domain::ArticleTopicInput> topic_inputs;
  {
    const schools::ScopedTimer timer{"LoadArticleTopicInputs",
                                     config_.show_timer_logs};
    auto loaded = graph_.GetArticleTopicInputs();
    if (!loaded) {
      return std::unexpected(loaded.error());
    }
    topic_inputs = std::move(*loaded);
  }

  std::unordered_set<std::int32_t> author_ids;
  for (const domain::Edge& edge : edges) {
    author_ids.insert(edge.source);
    author_ids.insert(edge.target);
  }

  domain::IngestResult result{};
  result.authors = author_ids.size();
  result.works = topic_inputs.size();
  result.edges = edges.size();
  result.articles = topic_inputs.size();
  auto processed = RunAndSaveAlgorithms(config_, selected, communities_, edges, topic_inputs,
                                        result);
  if (!processed) {
    return std::unexpected(processed.error());
  }
  if (selected.graphchi) {
    auto graphchi = repository_.ClusterGraphChi(GraphChiOptionsFrom(config_));
    if (!graphchi) {
      return std::unexpected(graphchi.error());
    }
  }
  return processed;
}

}  // namespace schools::service
