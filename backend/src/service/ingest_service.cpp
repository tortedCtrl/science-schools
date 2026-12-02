#include "service/ingest_service.hpp"

#include <spdlog/spdlog.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <functional>
#include <future>
#include <limits>
#include <map>
#include <mutex>
#include <omp.h>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "common/scoped_timer.hpp"
#include "graph_engine/bigclam_wrapper.hpp"
#include "graph_engine/leiden_wrapper.hpp"
#include "openalex/snapshot_reader.hpp"
#include "service/community_topic_aggregator.hpp"

namespace schools::service {
namespace {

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
};

Result<AlgorithmResults> RunAlgorithms(
    const Config& config, std::span<const domain::Edge> edges,
    std::span<const domain::ArticleTopicInput> topic_inputs,
    int leiden_threads, int bigclam_threads, bool show_timer_logs) {
  spdlog::info("Processing started: {} edges, {} articles", edges.size(),
               topic_inputs.size());
  spdlog::info("Algorithms to run: Leiden and SNAP BigCLAM");

  auto leiden_future = std::async(std::launch::async, [&] {
    const schools::ScopedTimer timer{"LeidenClustering", show_timer_logs};
    spdlog::info("Starting Leiden algorithm on {} edges", edges.size());
    omp_set_num_threads(leiden_threads);
    auto memberships = ComputeLeidenMemberships(edges);
    return memberships;
  });
  auto bigclam_future = std::async(std::launch::async, [&] {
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
  if (!leiden) {
    return std::unexpected(leiden.error());
  }
  if (!bigclam) {
    return std::unexpected(bigclam.error());
  }

  AlgorithmResults results;
  results.leiden = std::move(*leiden);
  results.bigclam = std::move(*bigclam);
  const schools::ScopedTimer topics_timer{"CommunityTopics", show_timer_logs};
  results.leiden_topics = ComputeCommunityTopics(
      results.leiden, topic_inputs, domain::CommunityAlgorithm::kLeiden);
  results.bigclam_topics = ComputeCommunityTopics(
      results.bigclam, topic_inputs, domain::CommunityAlgorithm::kBigClam);
  return results;
}

Result<std::pair<std::int64_t, std::int64_t>> SaveAlgorithmResults(
    repository::CommunityRepository& communities, const AlgorithmResults& results,
    bool show_timer_logs) {
  std::int64_t leiden_run_id{};
  {
    const schools::ScopedTimer timer{"SaveLeidenResults", show_timer_logs};
    auto saved =
        communities.SaveLeidenResults(results.leiden, results.leiden_topics);
    if (!saved) {
      return std::unexpected(saved.error());
    }
    leiden_run_id = *saved;
  }
  std::int64_t bigclam_run_id{};
  {
    const schools::ScopedTimer timer{"SaveBigClamResults", show_timer_logs};
    auto saved =
        communities.SaveBigClamResults(results.bigclam, results.bigclam_topics);
    if (!saved) {
      return std::unexpected(saved.error());
    }
    bigclam_run_id = *saved;
  }
  return std::pair{leiden_run_id, bigclam_run_id};
}

Result<domain::IngestResult> RunAndSaveAlgorithms(
    const Config& config, repository::CommunityRepository& communities,
    std::span<const domain::Edge> edges,
    std::span<const domain::ArticleTopicInput> topic_inputs,
    domain::IngestResult result) {
  const int leiden_threads = config.pipeline_parallelism / 2;
  const int bigclam_threads = config.pipeline_parallelism - leiden_threads;
  const bool show_timer_logs = config.show_timer_logs;
  auto algorithms = RunAlgorithms(config, edges, topic_inputs, leiden_threads,
                                  bigclam_threads, show_timer_logs);
  if (!algorithms) {
    return std::unexpected(algorithms.error());
  }
  const schools::ScopedTimer save_timer{"SaveAlgorithmResults", show_timer_logs};
  auto saved = SaveAlgorithmResults(communities, *algorithms,
                                    config.show_timer_logs);
  if (!saved) {
    return std::unexpected(saved.error());
  }
  result.communities = algorithms->leiden.size();
  spdlog::info(
      "Ingest: saved Leiden run {} ({} memberships) and BigCLAM run {} "
      "({} memberships); {} authors, {} edges, {} articles",
      saved->first, algorithms->leiden.size(), saved->second,
      algorithms->bigclam.size(), result.authors, result.edges,
      result.articles);
  spdlog::info("Processing finished");
  return result;
}

struct PreparedGraph {
  std::vector<domain::Edge> edges;
  std::vector<domain::Article> articles;
  std::vector<domain::AuthorArticle> links;
  std::vector<domain::ArticleTopicInput> topic_inputs;
};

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
    GetWork get_work) {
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
  graph.topic_inputs.reserve(works.size());
  std::map<std::pair<std::int32_t, std::int32_t>, std::int32_t> edge_weights;
  for (const auto& entry : works) {
    const domain::Work& work = get_work(entry);
    domain::Article article{.openalex_id = work.openalex_id,
                            .title = work.title,
                            .year = work.year,
                            .topics = work.topics};
    domain::ArticleTopicInput topic_input{.article = article};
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

IngestService::IngestService(const Config& config,
                             repository::IngestRepository& repository,
                             repository::CommunityRepository& communities,
                             repository::GraphRepository& graph)
    : config_{config},
      repository_{repository},
      communities_{communities},
      graph_{graph},
      limiter_{config.openalex_rps} {}

openalex::ClientOptions IngestService::ClientOptions() const {
  openalex::ClientOptions options{};
  options.mailto = config_.openalex_mailto;
  options.api_key = config_.openalex_api_key;
  options.max_retries = config_.openalex_max_retries;
  return options;
}

Result<std::vector<domain::Author>> IngestService::LoadAuthors() {
  const int page_size = std::max(config_.ingest_author_page_size, 1);
  const int page_count =
      std::max((config_.ingest_max_authors + page_size - 1) / page_size, 1);

  std::vector<std::vector<domain::Author>> pages(
      static_cast<std::size_t>(page_count));
  std::atomic<int> next_page{0};
  std::atomic<int> completed_pages{0};
  std::atomic<bool> failed{false};
  std::mutex error_mutex;
  std::optional<Error> error;

  const auto record_error = [&](Error value) {
    failed.store(true);
    const std::scoped_lock lock(error_mutex);
    if (!error.has_value()) {
      error = std::move(value);
    }
  };

  const int worker_count = std::min(config_.ingest_concurrency, page_count);
  std::vector<std::jthread> workers;
  workers.reserve(static_cast<std::size_t>(worker_count));

  for (int worker = 0; worker < worker_count; ++worker) {
    workers.emplace_back([&] {
      openalex::OpenAlexClient client(ClientOptions(), limiter_);
      while (!failed.load()) {
        const int page = next_page.fetch_add(1);
        if (page >= page_count) {
          return;
        }
        auto result = client.FetchAuthorsPage(page + 1, page_size);
        if (!result) {
          const Error& fetch_error = result.error();
          record_error(Error{
              .code = fetch_error.code,
              .message = fmt::format("OpenAlex author page {} failed: {}",
                                     page + 1, fetch_error.message)});
          return;
        }
        pages[static_cast<std::size_t>(page)] = std::move(*result);
        const int completed = completed_pages.fetch_add(1) + 1;
        const int log_interval = std::max(page_count / 10, 1);
        if (completed == 1 || completed == page_count ||
            completed % log_interval == 0) {
          spdlog::info(
              "Download progress: completed author pages {}/{} (page {}: {} "
              "authors)",
              completed, page_count, page + 1,
              pages[static_cast<std::size_t>(page)].size());
        }
      }
    });
  }
  workers.clear();  // jthread destructors join all workers

  if (error.has_value()) {
    return std::unexpected(std::move(*error));
  }

  std::vector<domain::Author> authors;
  std::unordered_set<std::string> seen;
  authors.reserve(static_cast<std::size_t>(config_.ingest_max_authors));
  for (const auto& page : pages) {
    for (const domain::Author& author : page) {
      if (authors.size() >=
          static_cast<std::size_t>(config_.ingest_max_authors)) {
        return authors;
      }
      if (author.openalex_id.empty() ||
          !seen.insert(author.openalex_id).second) {
        continue;
      }
      authors.push_back(author);
    }
  }
  return authors;
}

Result<std::vector<domain::Work>> IngestService::LoadWorks(
    std::span<const domain::Author> authors) {
  const int batch_size = std::max(config_.ingest_work_batch_size, 1);
  std::vector<std::vector<std::string>> batches;
  for (std::size_t offset = 0; offset < authors.size();
       offset += static_cast<std::size_t>(batch_size)) {
    const std::size_t count =
        std::min(static_cast<std::size_t>(batch_size), authors.size() - offset);
    std::vector<std::string> ids;
    ids.reserve(count);
    for (const domain::Author& author : authors.subspan(offset, count)) {
      ids.push_back(author.openalex_id);
    }
    batches.push_back(std::move(ids));
  }

  std::unordered_set<std::string> selected_authors;
  selected_authors.reserve(authors.size());
  for (const domain::Author& author : authors) {
    selected_authors.insert(author.openalex_id);
  }

  std::unordered_map<std::string, domain::Work> works;
  std::mutex merge_mutex;
  std::atomic<std::size_t> next_batch{0};
  std::atomic<std::size_t> completed_batches{0};
  std::atomic<bool> failed{false};
  std::mutex error_mutex;
  std::optional<Error> error;

  const auto record_error = [&](Error value) {
    failed.store(true);
    const std::scoped_lock lock(error_mutex);
    if (!error.has_value()) {
      error = std::move(value);
    }
  };

  const int worker_count = std::min<int>(config_.ingest_concurrency,
                                         static_cast<int>(batches.size()));
  if (worker_count == 0) {
    return std::vector<domain::Work>{};
  }

  std::vector<std::jthread> workers;
  workers.reserve(static_cast<std::size_t>(worker_count));

  for (int worker = 0; worker < worker_count; ++worker) {
    workers.emplace_back([&] {
      openalex::OpenAlexClient client(ClientOptions(), limiter_);
      while (!failed.load()) {
        const std::size_t batch = next_batch.fetch_add(1);
        if (batch >= batches.size()) {
          return;
        }
        std::size_t batch_work_count{0};
        for (int page = 1; page <= config_.ingest_work_pages; ++page) {
          auto page_works =
              client.FetchWorksPage(batches[batch], selected_authors, page,
                                    config_.ingest_work_page_size);
          if (!page_works) {
            const Error& fetch_error = page_works.error();
            record_error(Error{
                .code = fetch_error.code,
                .message = fmt::format(
                    "OpenAlex works batch {}/{} page {} failed: {}",
                    batch + 1, batches.size(), page, fetch_error.message)});
            return;
          }

          batch_work_count += page_works->size();
          const std::scoped_lock lock(merge_mutex);
          for (domain::Work& work : *page_works) {
            const std::string work_id = work.openalex_id;
            works.emplace(work_id, std::move(work));
          }
        }
        const std::size_t completed = completed_batches.fetch_add(1) + 1;
        const std::size_t log_interval =
            std::max(batches.size() / 10, std::size_t{1});
        if (completed == 1 || completed == batches.size() ||
            completed % log_interval == 0) {
          spdlog::info(
              "Download progress: completed work batches {}/{} (batch {}: {} "
              "works)",
              completed, batches.size(), batch + 1, batch_work_count);
        }
      }
    });
  }
  workers.clear();

  if (error.has_value()) {
    return std::unexpected(std::move(*error));
  }

  std::vector<domain::Work> result;
  result.reserve(works.size());
  for (auto& [id, work] : works) {
    (void)id;
    result.push_back(std::move(work));
  }
  return result;
}

Result<domain::IngestResult> IngestService::Run() {
  spdlog::info("Download started: fetching up to {} authors with {} workers "
               "and {} req/s",
               config_.ingest_max_authors, config_.ingest_concurrency,
               config_.openalex_rps);
  {
    const schools::ScopedTimer timer{"ClearImportData", config_.show_timer_logs};
    auto cleared = repository_.ClearImportData();
    if (!cleared) {
      return std::unexpected(cleared.error());
    }
  }

  std::vector<domain::Author> authors;
  {
    const schools::ScopedTimer timer{"LoadAuthors", config_.show_timer_logs};
    auto loaded = LoadAuthors();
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
    auto loaded = LoadWorks(authors);
    if (!loaded) {
      return std::unexpected(loaded.error());
    }
    works = std::move(*loaded);
  }
  spdlog::info("Ingest: collected {} unique works", works.size());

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
    auto graph = PrepareGraph(stored_authors, works, std::identity{});
    if (!graph) {
      return std::unexpected(graph.error());
    }
    prepared = std::move(*graph);

    {
      const schools::ScopedTimer save_timer{"SaveGraph",
                                            config_.show_timer_logs};
      auto saved = repository_.SaveGraph(stored_authors, prepared.edges,
                                         prepared.articles, prepared.links);
      if (!saved) {
        return std::unexpected(saved.error());
      }
    }
  }

  domain::IngestResult result{};
  result.authors = stored_authors.size();
  result.works = works.size();
  result.edges = prepared.edges.size();
  result.articles = prepared.articles.size();
  spdlog::info("Download finished: {} authors, {} works, {} edges, {} articles",
               result.authors, result.works, result.edges, result.articles);
  return RunAndSaveAlgorithms(config_, communities_, prepared.edges,
                              prepared.topic_inputs, result);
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
  const auto width = std::max<std::size_t>(
      1, std::min(static_cast<std::size_t>(config_.ingest_concurrency),
                  selection.files.size()));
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
  std::atomic<std::size_t> next_file{0};
  std::atomic<std::size_t> completed_files{0};
  std::atomic<std::size_t> loaded_files{0};
  std::atomic<std::size_t> failed_files{0};
  struct SnapshotBucket {
    std::unordered_map<std::string, domain::Work> works;
    std::unordered_map<std::string, domain::Author> authors;
  };
  const auto worker_count = std::min(width, selection.files.size());
  std::vector<SnapshotBucket> buckets(worker_count);
  const auto log_interval =
      std::max(selection.files.size() / 10, std::size_t{10});
  {
    const schools::ScopedTimer download_timer{"SnapshotDownload",
                                              config_.show_timer_logs};
    spdlog::info(
        "{}", nlohmann::json({
                                 {"event", "snapshot_download_started"},
                                 {"selected_files", selection.files.size()},
                                 {"workers", worker_count},
                                 {"expected_bytes", selection.selected_bytes},
                             })
                  .dump());
    std::vector<std::jthread> workers;
    workers.reserve(worker_count);
    for (std::size_t worker = 0; worker < worker_count; ++worker) {
      workers.emplace_back([&, worker] {
        auto& bucket = buckets[worker];
        while (true) {
          const auto index = next_file.fetch_add(1, std::memory_order_relaxed);
          if (index >= selection.files.size()) {
            return;
          }
          const auto& file = selection.files[index];
          auto read = openalex::ReadSnapshotWorksFile(file.url);
          for (int attempt = 1; !read && attempt < 3; ++attempt) {
            read = openalex::ReadSnapshotWorksFile(file.url);
          }
          if (!read) {
            failed_files.fetch_add(1, std::memory_order_relaxed);
            spdlog::warn("{}",
                         nlohmann::json({
                                            {"event", "snapshot_file_skipped"},
                                            {"url", file.url},
                                            {"reason", read.error().message},
                                            {"attempts", 3},
                                        })
                             .dump());
          } else {
            for (auto& record : *read) {
              const std::string id = record.work.openalex_id;
              if (!bucket.works.emplace(id, std::move(record.work)).second) {
                continue;
              }
              for (auto& author : record.authors) {
                const std::string author_id = author.openalex_id;
                bucket.authors.emplace(author_id, std::move(author));
              }
            }
            loaded_files.fetch_add(1, std::memory_order_relaxed);
          }
          const auto completed =
              completed_files.fetch_add(1, std::memory_order_relaxed) + 1;
          if (completed < selection.files.size() &&
              completed % log_interval == 0) {
            spdlog::info("{}",
                         nlohmann::json(
                             {
                                 {"event", "snapshot_download_progress"},
                                 {"completed_files", completed},
                                 {"selected_files", selection.files.size()},
                                 {"successful_files",
                                  loaded_files.load(std::memory_order_relaxed)},
                                 {"skipped_files",
                                  failed_files.load(std::memory_order_relaxed)},
                             })
                             .dump());
          }
        }
      });
    }
    workers.clear();
  }
  for (auto& bucket : buckets) {
    works.merge(bucket.works);
    authors_by_id.merge(bucket.authors);
  }
  successful_files = loaded_files.load(std::memory_order_relaxed);
  skipped_files = failed_files.load(std::memory_order_relaxed);
  spdlog::info("{}", nlohmann::json({
      {"event", "snapshot_download_finished"},
      {"successful_files", successful_files},
      {"skipped_files", skipped_files},
  }).dump());
  imported_works_count = works.size();
  imported_authors_count = authors_by_id.size();

  if (successful_files == 0) {
    log_summary("failed", "no_files_loaded");
    return MakeError(Errc::kUnavailable, "no snapshot works files were loaded");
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
        [](const auto& entry) -> const domain::Work& { return entry.second; });
  }();
  if (!prepared) {
    log_summary("failed", "graph_build_failed");
    return std::unexpected(prepared.error());
  }
  edge_count = prepared->edges.size();
  std::unordered_map<std::string, domain::Work>{}.swap(works);

  {
    const schools::ScopedTimer publish_timer{"SnapshotPublish",
                                             config_.show_timer_logs};
    auto cleared = repository_.ClearImportData();
    if (!cleared) {
      log_summary("failed", "clear_failed");
      return std::unexpected(cleared.error());
    }
    auto graph_saved = repository_.SaveGraph(
        authors, prepared->edges, prepared->articles, prepared->links);
    if (!graph_saved) {
      log_summary("failed", "graph_save_failed");
      return std::unexpected(graph_saved.error());
    }
  }
  domain::IngestResult result{};
  result.authors = authors.size();
  result.works = imported_works_count;
  result.edges = prepared->edges.size();
  result.articles = prepared->articles.size();
  auto processed = RunAndSaveAlgorithms(config_, communities_, prepared->edges,
                                        prepared->topic_inputs, result);
  if (!processed) {
    log_summary("failed", "processing_failed");
    return std::unexpected(processed.error());
  }
  log_summary(skipped_files == 0 && selection.files.size() ==
                                      selection.manifest_files
                  ? "success"
                  : "partial",
              "");
  return processed;
}

Result<domain::IngestResult> IngestService::RunFromDatabase() {
  spdlog::info("Download skipped: reusing existing PostgreSQL data");
  std::vector<domain::Edge> edges;
  {
    const schools::ScopedTimer timer{"LoadEdges", config_.show_timer_logs};
    auto loaded = graph_.ListEdges();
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
  return RunAndSaveAlgorithms(config_, communities_, edges, topic_inputs,
                              result);
}

}  // namespace schools::service
