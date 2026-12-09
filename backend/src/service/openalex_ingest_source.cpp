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
  const int page_count =
      std::max((config_.ingest_max_authors + page_size - 1) / page_size, 1);
  const bool offset_limit_exceeded = page_count * page_size > 10000;
  if (offset_limit_exceeded && !config_.openalex_api_key.empty()) {
    openalex::OpenAlexClient client(ClientOptions(), limiter_);
    std::vector<domain::Author> authors;
    authors.reserve(static_cast<std::size_t>(config_.ingest_max_authors));
    std::unordered_set<std::string> seen;
    std::string cursor{"*"};
    std::size_t completed_pages{0};
    while (authors.size() <
           static_cast<std::size_t>(config_.ingest_max_authors)) {
      auto result = client.FetchAuthorsCursorPage(cursor, page_size);
      if (!result) {
        return std::unexpected(MakeError(
            result.error().code, "OpenAlex author cursor page {} failed: {}",
            completed_pages + 1, result.error().message));
      }

      ++completed_pages;
      for (domain::Author& author : result->authors) {
        if (authors.size() >=
            static_cast<std::size_t>(config_.ingest_max_authors)) {
          break;
        }
        if (seen.insert(author.openalex_id).second) {
          authors.push_back(std::move(author));
        }
      }
      if (completed_pages == 1 || completed_pages % 10 == 0 ||
          authors.size() >=
              static_cast<std::size_t>(config_.ingest_max_authors)) {
        spdlog::info(
            "Download progress: completed author cursor pages {} ({} authors)",
            completed_pages, authors.size());
      }

      if (result->authors.empty() || !result->next_cursor.has_value()) {
        break;
      }
      if (*result->next_cursor == cursor) {
        return MakeError(Errc::kParse,
                         "OpenAlex returned a repeated author cursor");
      }
      cursor = std::move(*result->next_cursor);
    }
    return authors;
  }

  if (offset_limit_exceeded) {
    return MakeError(
        Errc::kInvalidArgument,
        "author offset pagination exceeds OpenAlex's 10000-result limit; "
        "reduce ingest_max_authors or configure OPENALEX_API_KEY");
  }

  std::vector<std::vector<domain::Author>> pages(
      static_cast<std::size_t>(page_count));
  std::atomic<int> next_page{0};
  std::atomic<int> completed_pages{0};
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
          record_error(
              Error{.code = fetch_error.code,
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
