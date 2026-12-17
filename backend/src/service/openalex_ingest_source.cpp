#include "service/openalex_ingest_source.hpp"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace schools::service {

openalex::ClientOptions OpenAlexIngestSource::ClientOptions() const {
  openalex::ClientOptions options{};
  options.mailto = config_.openalex_mailto;
  options.api_key = config_.openalex_api_key;
  options.max_retries = config_.openalex_max_retries;
  return options;
}

Result<std::vector<domain::Author>> OpenAlexIngestSource::LoadAuthors() {
  const int page_size = std::max(config_.ingest_author_page_size, 1);
  const int sample_size = std::min(config_.ingest_max_authors, 10000);
  const int pages_per_seed = (sample_size + page_size - 1) / page_size;
  std::vector<domain::Author> authors;
  std::unordered_set<std::string> seen;
  authors.reserve(static_cast<std::size_t>(config_.ingest_max_authors));
  int next_seed{1};

  while (authors.size() <
         static_cast<std::size_t>(config_.ingest_max_authors)) {
    const int remaining =
        config_.ingest_max_authors - static_cast<int>(authors.size());
    const int seed_count = (remaining + sample_size - 1) / sample_size;
    const int task_count = seed_count * pages_per_seed;
    std::vector<std::vector<domain::Author>> pages(
        static_cast<std::size_t>(task_count));
    std::atomic<int> next_task{0};
    std::atomic<int> completed_tasks{0};
    std::atomic<bool> failed{false};
    std::mutex error_mutex;
    std::optional<Error> error;

    const int worker_count = std::min(config_.ingest_concurrency, task_count);
    std::vector<std::jthread> workers;
    workers.reserve(static_cast<std::size_t>(worker_count));
    for (int worker = 0; worker < worker_count; ++worker) {
      workers.emplace_back([&] {
        openalex::OpenAlexClient client(ClientOptions(), limiter_);
        while (!failed.load()) {
          const int task = next_task.fetch_add(1);
          if (task >= task_count) {
            return;
          }
          const int seed = next_seed + task / pages_per_seed;
          const int page = task % pages_per_seed + 1;
          auto result =
              client.FetchAuthorsSamplePage(sample_size, seed, page, page_size);
          if (!result) {
            const Error& fetch_error = result.error();
            const std::lock_guard<std::mutex> lock(error_mutex);
            if (!error.has_value()) {
              error = Error{.code = fetch_error.code,
                            .message = fmt::format(
                                "OpenAlex author sample {} page {} failed: {}",
                                seed, page, fetch_error.message)};
            }
            failed.store(true);
            return;
          }
          pages[static_cast<std::size_t>(task)] = std::move(*result);
          const int completed = completed_tasks.fetch_add(1) + 1;
          const int log_interval = std::max(task_count / 10, 1);
          if (completed == 1 || completed == task_count ||
              completed % log_interval == 0) {
            spdlog::info("Download progress: completed author pages {}/{}",
                         completed, task_count);
          }
        }
      });
    }
    workers.clear();  // jthread destructors join all workers

    if (error.has_value()) {
      return std::unexpected(std::move(*error));
    }

    const std::size_t before = authors.size();
    for (auto& page : pages) {
      for (domain::Author& author : page) {
        if (authors.size() ==
            static_cast<std::size_t>(config_.ingest_max_authors)) {
          return authors;
        }
        if (author.openalex_id.empty() ||
            !seen.insert(author.openalex_id).second) {
          continue;
        }
        authors.push_back(std::move(author));
      }
    }
    spdlog::info("Download progress: {} unique authors collected",
                 authors.size());
    if (authors.size() == before) {
      return MakeError(Errc::kUnavailable,
                       "OpenAlex author samples returned no new authors");
    }
    next_seed += seed_count;
  }
  return authors;
}

Result<std::vector<domain::Work>> OpenAlexIngestSource::LoadWorks(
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
    const std::lock_guard<std::mutex> lock(error_mutex);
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
                    "OpenAlex works batch {}/{} page {} failed: {}", batch + 1,
                    batches.size(), page, fetch_error.message)});
            return;
          }

          batch_work_count += page_works->size();
          const std::lock_guard<std::mutex> lock(merge_mutex);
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

}  // namespace schools::service
