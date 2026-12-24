#include <httplib.h>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <string>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

#include "api/routes.hpp"
#include "api/semantic_routes.hpp"
#include "common/config.hpp"
#include "common/scoped_timer.hpp"
#include "openalex/snapshot_manifest.hpp"
#include "repository/author_repository.hpp"
#include "repository/article_search_repository.hpp"
#include "repository/community_repository.hpp"
#include "repository/database.hpp"
#include "repository/graph_repository.hpp"
#include "repository/ingest_repository.hpp"
#include "repository/schema.hpp"
#include "semantic/e5_embedder.hpp"
#include "service/ingest_service.hpp"
#include "service/openalex_ingest_source.hpp"
#include "service/query_service.hpp"
#include "service/ai/ai_provider_factory.hpp"
#include "service/ai/ai_service.hpp"

namespace {

void IndexPassages(std::stop_token stop, schools::semantic::E5Embedder& model,
                   schools::repository::ArticleSearchRepository& repository) {
  std::condition_variable_any wakeup{};
  std::mutex mutex{};
  std::string after{};
  while (!stop.stop_requested()) {
    const auto passages = repository.PendingPassages(after);
    if (!passages) {
      spdlog::error("Reading article passages failed: {}",
                    passages.error().message);
    } else if (!passages->empty()) {
      for (const auto& passage : *passages) {
        if (stop.stop_requested()) {
          return;
        }
        after = passage.article_id;
        const auto vector = model.Embed(passage.abstract,
                                        schools::semantic::TextKind::kPassage);
        if (!vector) {
          spdlog::error("Embedding article {} failed: {}", after,
                        vector.error().message);
          continue;
        }
        const auto stored = repository.StoreEmbedding(passage, *vector);
        if (!stored) {
          spdlog::error("Storing article {} failed: {}", after,
                        stored.error().message);
        }
      }
      continue;
    }
    after.clear();
    std::unique_lock lock{mutex};
    wakeup.wait_for(lock, stop, std::chrono::seconds{10}, [] { return false; });
  }
}

void SetCorsHeaders(httplib::Response& response) {
  response.set_header("Access-Control-Allow-Methods", "GET, POST, OPTIONS");
  response.set_header("Access-Control-Allow-Headers", "Content-Type, Accept");
}

}  // namespace

int main() {
  auto config = schools::Config::Load();
  if (!config) {
    spdlog::error("Invalid configuration: {}", config.error().message);
    return 2;
  }

  spdlog::set_level(spdlog::level::from_str(config->log_level));
  spdlog::set_pattern("%Y-%m-%d %H:%M:%S.%e [%^%l%$] [t%t] %v");
  spdlog::info("Configuration: max_authors={}", config->ingest_max_authors);

  spdlog::info("Connecting to PostgreSQL");
  schools::repository::Database database;
  auto opened = database.Open(config->db_connection, config->db_pool_size);
  if (!opened) {
    spdlog::error("{}", opened.error().message);
    return 1;
  }

  auto schema = schools::repository::EnsureSchema(database);
  if (!schema) {
    spdlog::error("{}", schema.error().message);
    return 1;
  }

  schools::repository::AuthorRepository author_repository(database);
  schools::repository::GraphRepository graph_repository(database);
  schools::repository::CommunityRepository community_repository(database);
  schools::service::QueryService query_service(
    author_repository, graph_repository, community_repository);

  auto ai_provider_result = schools::service::AIProviderFactory::Create(*config);

  if (!ai_provider_result) {
    spdlog::error("Failed to create AI provider: {}",
                  ai_provider_result.error().message);
    return 1;
  }

  schools::service::AIService ai_service(std::move(*ai_provider_result));

  schools::repository::IngestRepository ingest_repository(database);
  schools::service::OpenAlexIngestSource ingest_source(*config);
  schools::service::IngestService ingest_service(
      *config, ingest_repository, community_repository, graph_repository,
      ingest_source);
  if (config->ingestion_source != schools::IngestionSource::kSnapshot) {
    const schools::Result<schools::domain::IngestResult> ingested = [&]() {
    if (config->ingestion_source == schools::IngestionSource::kApi) {
      return ingest_service.Run();
    }
    return ingest_service.RunFromDatabase();
    }();
    if (!ingested) {
      spdlog::error("{}", ingested.error().message);
      return 1;
    }
  }

  std::unique_ptr<schools::semantic::E5Embedder> embedding_model{};
  if (!config->semantic_model_dir.empty()) {
    auto loaded =
        schools::semantic::E5Embedder::Load(config->semantic_model_dir);
    if (!loaded) {
      spdlog::error("Semantic model initialization failed: {}",
                    loaded.error().message);
      return 1;
    }
    embedding_model = std::move(*loaded);
    spdlog::info("Semantic model loaded");
  }

  httplib::Server server;
  schools::repository::ArticleSearchRepository article_search_repository{
      database};
  std::jthread embedding_worker{};
  if (embedding_model) {
    const auto initialized = article_search_repository.EnsureVectorIndex();
    if (!initialized) {
      spdlog::error("{}", initialized.error().message);
      return 1;
    }
    embedding_worker = std::jthread{[&](std::stop_token stop) {
      IndexPassages(stop, *embedding_model, article_search_repository);
    }};
  }
  schools::api::RegisterRoutes(server, query_service, ai_service, *config);
  schools::api::RegisterSemanticRoutes(server, embedding_model.get(),
                                       article_search_repository);

  const std::string frontend_port = config->frontend_port;
  server.set_post_routing_handler(
      [frontend_port](const httplib::Request& request,
                      httplib::Response& response) {
        const std::string origin = request.get_header_value("Origin");
        if (origin == "http://127.0.0.1:" + frontend_port ||
            origin == "http://localhost:" + frontend_port) {
          response.set_header("Access-Control-Allow-Origin", origin);
        }
        SetCorsHeaders(response);
      });

  std::jthread snapshot_worker;
  if (config->ingestion_source == schools::IngestionSource::kSnapshot) {
    snapshot_worker = std::jthread{[&](std::stop_token stop) {
      std::condition_variable_any wakeup;
      std::mutex mutex;
      while (!stop.stop_requested()) {
        {
          const schools::ScopedTimer timer{"SnapshotManifest",
                                           config->show_timer_logs};
          schools::Result<schools::openalex::SnapshotSelection> selection =
              config->snapshot_file_mode ==
                      schools::SnapshotFileMode::kArchive
                  ? schools::openalex::ResolveSnapshotArchiveFiles(
                        config->snapshot_archive_dir,
                        config->snapshot_release_date,
                        config->snapshot_download_percent)
                  : schools::openalex::FetchSnapshotWorksFiles(
                        config->snapshot_download_percent);
          if (!selection) {
            spdlog::error("Snapshot manifest check failed: {}",
                          selection.error().message);
          } else {
            auto published = ingest_repository.GetPublishedSnapshotDate(
                config->snapshot_download_percent);
            if (!published) {
              spdlog::error("Snapshot state check failed: {}",
                            published.error().message);
            } else if (*published != selection->release_date) {
              spdlog::info("Importing OpenAlex snapshot {}",
                           selection->release_date);
              auto result = ingest_service.RunSnapshot(*selection);
              if (!result) {
                spdlog::error("Snapshot import failed: {}",
                              result.error().message);
              }
            }
          }
        }
        std::unique_lock lock{mutex};
        wakeup.wait_for(lock, stop, std::chrono::hours{24},
                        [] { return false; });
      }
    }};
  }

  spdlog::info("Listening on {}:{}", config->backend_host,
               config->backend_port);
  if (!server.listen(config->backend_host, config->backend_port)) {
    spdlog::error("Failed to start HTTP server");
    return 1;
  }

  return 0;
}
