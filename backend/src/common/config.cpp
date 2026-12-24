#include "common/config.hpp"

#include <charconv>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <filesystem>

namespace schools {
namespace {

std::string EnvString(const char* name, std::string fallback = {}) {
  const char* value = std::getenv(name);
  if (value == nullptr || *value == '\0') {
    return fallback;
  }
  return value;
}

Result<std::string> RequiredEnv(const char* name) {
  const char* value = std::getenv(name);
  if (value == nullptr || *value == '\0') {
    return MakeError(Errc::kInvalidArgument,
                     "required environment variable is not set: {}", name);
  }
  return std::string(value);
}

template <typename T>
T ReadValue(const nlohmann::json& json, const char* name) {
  return json.at(name).get<T>();
}

void ValidateRange(int value, const char* name, int min_value, int max_value) {
  if (value < min_value || value > max_value) {
    throw std::invalid_argument(
        fmt::format("value for {} must be between {} and {}", name, min_value,
                    max_value));
  }
}

void ValidateLogLevel(const std::string& value) {
  if (value != "trace" && value != "debug" && value != "info" &&
      value != "warning" && value != "warn" && value != "error" &&
      value != "err" && value != "critical" && value != "off") {
    throw std::invalid_argument(
        fmt::format("unsupported log_level: {}", value));
  }
}

void OverrideStringFromEnv(std::string& value, const char* name) {
  const char* env_value = std::getenv(name);
  if (env_value != nullptr && *env_value != '\0') {
    value = env_value;
  }
}

void OverrideIntFromEnv(int& value, const char* name, int min_value,
                        int max_value) {
  const char* env_value = std::getenv(name);
  if (env_value == nullptr || *env_value == '\0') {
    return;
  }

  int parsed{};
  const std::string_view text{env_value};
  const auto [end, error] =
      std::from_chars(text.data(), text.data() + text.size(), parsed);
  if (error != std::errc{} || end != text.data() + text.size()) {
    throw std::invalid_argument(
        fmt::format("invalid value for {}: {}", name, text));
  }
  value = parsed;
  ValidateRange(value, name, min_value, max_value);
}

void ValidateDoubleRange(double value, const char* name, double min_value,
                         double max_value) {
  if (!std::isfinite(value) || value < min_value || value > max_value) {
    throw std::invalid_argument(
        fmt::format("value for {} must be between {} and {}", name, min_value,
                    max_value));
  }
}

}  // namespace

Result<Config> Config::Load() {
  auto connection = RequiredEnv("ConnectionStrings__DefaultConnection");
  if (!connection) {
    return std::unexpected(connection.error());
  }

  const std::string config_path = EnvString("CONFIG_PATH", "config.json");
  std::ifstream file(config_path);
  if (!file) {
    return MakeError(Errc::kInvalidArgument,
                     "cannot open configuration file: {}", config_path);
  }

  try {
    const nlohmann::json json = nlohmann::json::parse(file);
    Config config{};
    config.db_connection = std::move(*connection);
    const std::string ai_provider =
    EnvString("AI_PROVIDER",
              json.value("ai_provider", std::string{"gigachat"}));

    if (ai_provider == "gigachat") {
      config.ai_provider = AIProviderKind::kGigaChat;
    } else {
      throw std::invalid_argument(
          "unsupported AI provider: " + ai_provider);
    }

    config.db_pool_size = ReadValue<int>(json, "db_pool_size");
    config.log_level = ReadValue<std::string>(json, "log_level");
    config.show_timer_logs = ReadValue<bool>(json, "show_timer_logs");
    config.backend_host = ReadValue<std::string>(json, "backend_host");
    config.backend_port = ReadValue<int>(json, "backend_port");
    config.frontend_port = ReadValue<std::string>(json, "frontend_port");
    config.semantic_model_dir =
        json.value("semantic_model_dir", std::string{});

    config.ingest_max_authors = ReadValue<int>(json, "ingest_max_authors");
    config.ingest_author_page_size =
        ReadValue<int>(json, "ingest_author_page_size");
    config.ingest_work_page_size =
        ReadValue<int>(json, "ingest_work_page_size");
    config.ingest_work_pages = ReadValue<int>(json, "ingest_work_pages");
    config.ingest_work_batch_size =
        ReadValue<int>(json, "ingest_work_batch_size");
    config.ingest_concurrency = ReadValue<int>(json, "ingest_concurrency");
    const auto source = json.at("ingestion").at("source").get<std::string>();
    if (source == "api") {
      config.ingestion_source = IngestionSource::kApi;
    } else if (source == "database") {
      config.ingestion_source = IngestionSource::kDatabase;
    } else if (source == "snapshot") {
      config.ingestion_source = IngestionSource::kSnapshot;
    } else {
      throw std::invalid_argument(
          "ingestion.source must be api, database or snapshot");
    }
    config.snapshot_download_percent = 100.0;
    config.snapshot_storage_dir =
        "/var/lib/science-schools/snapshot";

    if (config.ingestion_source == IngestionSource::kSnapshot) {
      const auto& snapshot = json.at("snapshot");

      config.snapshot_download_percent =
          snapshot.at("download_percent").get<double>();

      config.snapshot_storage_dir =
          snapshot.value(
              "storage_dir",
              "/var/lib/science-schools/snapshot");

      config.filter_russian_authors = snapshot.value("filter_russian_authors", true);

      config.snapshot_archive_dir =
          snapshot.value("archive_dir", config.snapshot_storage_dir);
      config.snapshot_release_date =
          snapshot.value("release_date", "");

      std::string file_mode = snapshot.value("mode", "download");
      if (snapshot.contains("file_source")) {
        file_mode = snapshot.value("file_source", file_mode);
      }
      if (snapshot.contains("source")) {
        file_mode = snapshot.value("source", file_mode);
      }
      if (file_mode == "download") {
        config.snapshot_file_mode = SnapshotFileMode::kDownload;
      } else if (file_mode == "archive" || file_mode == "disk" ||
                 file_mode == "local") {
        config.snapshot_file_mode = SnapshotFileMode::kArchive;
      } else {
        throw std::invalid_argument(
            "snapshot.mode must be download or archive");
      }
      if (config.snapshot_storage_dir.empty() ||
          !std::filesystem::path(config.snapshot_storage_dir).is_absolute()) {
        throw std::invalid_argument(
            "snapshot.storage_dir must be a non-empty absolute path");
      }
      if (config.snapshot_archive_dir.empty() ||
          !std::filesystem::path(config.snapshot_archive_dir).is_absolute()) {
        throw std::invalid_argument(
            "snapshot.archive_dir must be a non-empty absolute path");
      }

      if (!std::isfinite(config.snapshot_download_percent) ||
          config.snapshot_download_percent <= 0.0 ||
          config.snapshot_download_percent > 100.0) {
        throw std::invalid_argument(
            "snapshot.download_percent must be greater than 0 and at most 100");
      }
    }
    config.pipeline_parallelism = 4;
    if (json.contains("pipeline")) {
      const auto& pipeline = json.at("pipeline");
      config.pipeline_parallelism = pipeline.value("parallelism", 4);
      if (pipeline.contains("algorithms")) {
        const auto& names = pipeline.at("algorithms");
        if (!names.is_array() || pipeline.contains("algorithm")) {
          throw std::invalid_argument(
              "specify pipeline.algorithms as an array or pipeline.algorithm, not both");
        }
        config.algorithms = {false, false, false};
        for (const auto& name : names) {
          if (name == "leiden") {
            config.algorithms.leiden = true;
          } else if (name == "bigclam") {
            config.algorithms.bigclam = true;
          } else if (name == "graphchi") {
            config.algorithms.graphchi = true;
          } else {
            throw std::invalid_argument("unknown pipeline algorithm");
          }
        }
      } else {
        const auto algorithm = pipeline.value("algorithm", std::string{"all"});
        if (algorithm == "graphchi") {
          config.algorithms = {false, false, true};
        } else if (algorithm != "all") {
          throw std::invalid_argument("pipeline.algorithm must be all or graphchi");
        }
      }
      config.graphchi_memory_mb = pipeline.value("graphchi_memory_mb", 256);
    }
    ValidateRange(config.pipeline_parallelism, "pipeline.parallelism",
                  config.algorithms.leiden && config.algorithms.bigclam ? 2 : 1, 256);
    ValidateRange(config.graphchi_memory_mb, "pipeline.graphchi_memory_mb",
                  32, 1024);
    config.bigclam_communities =
        ReadValue<int>(json, "bigclam_communities");

    config.openalex_rps = ReadValue<double>(json, "openalex_rps");
    config.openalex_max_retries = ReadValue<int>(json, "openalex_max_retries");
    config.openalex_mailto = EnvString("OPENALEX_MAILTO");
    config.openalex_api_key = EnvString("OPENALEX_API_KEY");

    config.openrouter_api_key = EnvString("OPENROUTER_API_KEY");
    config.openrouter_model = EnvString("OPENROUTER_MODEL", "openai/gpt-4o-mini");
    config.openrouter_base_url = EnvString("OPENROUTER_BASE_URL", "https://openrouter.ai/api/v1");

    config.giga_chat_auth_key = EnvString("GIGA_CHAT_AUTH_KEY");
    config.giga_chat_scope = EnvString("GIGA_CHAT_SCOPE", "GIGACHAT_API_PERS");
    config.giga_chat_base_url = EnvString("GIGA_CHAT_BASE_URL", "https://api.giga.chat/");
    config.giga_chat_oauth_url = EnvString("GIGA_CHAT_OAUTH_URL", "https://ngw.devices.sberbank.ru:9443/api/v2/oauth");
    config.giga_chat_model = EnvString("GIGA_CHAT_MODEL", "GigaChat");

    OverrideStringFromEnv(config.log_level, "LOG_LEVEL");
    OverrideStringFromEnv(config.backend_host, "BACKEND_HOST");
    OverrideStringFromEnv(config.frontend_port, "FRONTEND_PORT");
    OverrideStringFromEnv(config.semantic_model_dir, "SEMANTIC_MODEL_DIR");
    OverrideIntFromEnv(config.db_pool_size, "DB_POOL_SIZE", 1, 128);
    OverrideIntFromEnv(config.backend_port, "BACKEND_PORT", 1, 65535);

    ValidateRange(config.db_pool_size, "db_pool_size", 1, 128);
    ValidateRange(config.backend_port, "backend_port", 1, 65535);
    ValidateLogLevel(config.log_level);
    ValidateRange(config.ingest_max_authors, "ingest_max_authors", 1, 200000);
    ValidateRange(config.ingest_author_page_size, "ingest_author_page_size", 1,
                  200);
    ValidateRange(config.ingest_work_page_size, "ingest_work_page_size", 1,
                  200);
    ValidateRange(config.ingest_work_pages, "ingest_work_pages", 1, 1000);
    ValidateRange(config.ingest_work_batch_size, "ingest_work_batch_size", 1,
                  50);
    ValidateRange(config.ingest_concurrency, "ingest_concurrency", 1, 64);
    ValidateRange(config.bigclam_communities, "bigclam_communities", 1, 100000);
    ValidateRange(config.openalex_max_retries, "openalex_max_retries", 0, 20);
    ValidateDoubleRange(config.openalex_rps, "openalex_rps", 0.1, 100.0);
    return config;
  } catch (const nlohmann::json::exception& error) {
    return MakeError(Errc::kInvalidArgument,
                     "invalid configuration file {}: {}", config_path,
                     error.what());
  } catch (const std::invalid_argument& error) {
    return MakeError(Errc::kInvalidArgument,
                     "invalid configuration value: {}", error.what());
  }
}

}  // namespace schools
