#pragma once

#include <cstdint>
#include <string>

#include "common/error.hpp"

namespace schools {

enum class IngestionSource : std::uint8_t { kApi, kDatabase, kSnapshot };
enum class SnapshotFileMode : std::uint8_t { kDownload, kArchive };
enum class AIProviderKind : std::uint8_t { kGigaChat };

struct Algorithms {
  bool leiden{true};
  bool bigclam{true};
  bool graphchi{true};

  [[nodiscard]] bool GraphChiOnly() const {
    return graphchi && !leiden && !bigclam;
  }
};

// Runtime settings come from config.json; credentials and deployment-specific
// network overrides remain in environment variables.
struct Config {
  std::string db_connection;
  int db_pool_size{};

  // spdlog threshold: trace, debug, info, warning, error, critical, or off.
  std::string log_level;
  bool show_timer_logs{};

  std::string backend_host;
  int backend_port{};
  std::string frontend_port;
  std::string semantic_model_dir;

  int ingest_max_authors{};
  int ingest_author_page_size{};
  int ingest_work_page_size{};
  int ingest_work_pages{};
  int ingest_work_batch_size{};
  int ingest_concurrency{};
  IngestionSource ingestion_source{};
  double snapshot_download_percent{};
  std::string snapshot_storage_dir{"/var/lib/science-schools/snapshot"};
  SnapshotFileMode snapshot_file_mode{SnapshotFileMode::kDownload};
  std::string snapshot_archive_dir{"/var/lib/science-schools/snapshot"};
  std::string snapshot_release_date;
  bool filter_russian_authors{true};
  int pipeline_parallelism{};
  Algorithms algorithms;
  int graphchi_memory_mb{256};
  int bigclam_communities{};

  double openalex_rps{};
  int openalex_max_retries{};
  std::string openalex_mailto;
  std::string openalex_api_key;

  std::string openrouter_api_key;
  std::string openrouter_model;
  std::string openrouter_base_url;
  AIProviderKind ai_provider{AIProviderKind::kGigaChat};

  std::string giga_chat_auth_key;      // Authorization key для Basic auth (из личного кабинета Сбера)
  std::string giga_chat_scope = "GIGACHAT_API_PERS";
  std::string giga_chat_base_url = "https://api.giga.chat/";
  std::string giga_chat_oauth_url = "https://ngw.devices.sberbank.ru:9443/api/v2/oauth";
  std::string giga_chat_model = "GigaChat"; // уточните актуальное имя модели

  static Result<Config> Load();
};

}  // namespace schools
