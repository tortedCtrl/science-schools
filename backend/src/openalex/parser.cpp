#include "openalex/parser.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <nlohmann/json.hpp>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace schools::openalex {
namespace {

using Json = nlohmann::json;

std::string GetString(const Json& object, const char* key) {
  if (!object.contains(key) || !object[key].is_string()) {
    return {};
  }
  return object[key].get<std::string>();
}

std::int32_t GetInt(const Json& object, const char* key) {
  if (!object.contains(key) || !object[key].is_number_integer()) {
    return 0;
  }
  return object[key].get<std::int32_t>();
}

double GetDouble(const Json& object, const char* key) {
  if (!object.contains(key) || !object[key].is_number()) {
    return 0.0;
  }
  return object[key].get<double>();
}

std::string ReconstructAbstract(const Json& item) {
  if (!item.contains("abstract_inverted_index") ||
      !item["abstract_inverted_index"].is_object()) {
    return {};
  }

  std::vector<std::pair<std::int64_t, std::string>> words;
  for (auto it = item["abstract_inverted_index"].begin();
       it != item["abstract_inverted_index"].end(); ++it) {
    if (!it.value().is_array()) {
      return {};
    }
    for (const Json& position : it.value()) {
      if (!position.is_number_integer() || position.get<std::int64_t>() < 0) {
        return {};
      }
      words.emplace_back(position.get<std::int64_t>(), it.key());
    }
  }
  std::ranges::sort(words, {}, &std::pair<std::int64_t, std::string>::first);
  std::string abstract;
  for (std::size_t index{0}; index < words.size(); ++index) {
    if (index != 0 && words[index].first == words[index - 1].first) {
      return {};
    }
    if (index != 0) {
      abstract += ' ';
    }
    abstract += words[index].second;
  }
  return abstract;
}

domain::ArticleTopic ParseTopic(const Json& item,
                                bool is_primary = false) {
  domain::ArticleTopic topic{};

  topic.topic_id = GetString(item, "id");
  topic.name = GetString(item, "display_name");
  topic.score = GetDouble(item, "score");
  topic.is_primary = is_primary;

  if (item.contains("subfield") && item["subfield"].is_object()) {
    topic.subfield = {
        .id = GetString(item["subfield"], "id"),
        .name = GetString(item["subfield"], "display_name")
    };
  }

  if (item.contains("field") && item["field"].is_object()) {
    topic.field = {
        .id = GetString(item["field"], "id"),
        .name = GetString(item["field"], "display_name")
    };
  }

  if (item.contains("domain") && item["domain"].is_object()) {
    topic.domain = {
        .id = GetString(item["domain"], "id"),
        .name = GetString(item["domain"], "display_name")
    };
  }

  return topic;
}

domain::Work ParseWorkFields(const Json& item) {
  domain::Work work{};
  work.openalex_id = GetString(item, "id");
  work.title = GetString(item, "title");
  work.abstract = ReconstructAbstract(item);
  work.year = GetInt(item, "publication_year");
  work.updated_date = GetString(item, "updated_date");

  if (item.contains("topics") && item["topics"].is_array()) {
    for (const Json& topic_json : item["topics"]) {
      if (!topic_json.is_object()) {
        continue;
      }

      const std::string topic_id = GetString(topic_json, "id");
      if (topic_id.empty()) {
        continue;
      }

      const bool is_primary =
          item.contains("primary_topic") &&
          item["primary_topic"].is_object() &&
          GetString(item["primary_topic"], "id") == topic_id;

      work.topics.push_back(ParseTopic(topic_json, is_primary));
    }
  }
  return work;
}

Result<Json> ParseRoot(std::string_view body) {
  Json root;
  try {
    root = Json::parse(body);
  } catch (const Json::parse_error& error) {
    return MakeError(Errc::kParse, "invalid OpenAlex JSON response: {}",
                     error.what());
  }
  if (!root.is_object() || !root.contains("results") ||
      !root["results"].is_array()) {
    return MakeError(Errc::kParse, "OpenAlex response has no 'results' array");
  }
  return root;
}

}  // namespace

Result<std::vector<domain::Author>> ParseAuthors(std::string_view body) {
  auto root = ParseRoot(body);
  if (!root) {
    return std::unexpected(root.error());
  }

  std::vector<domain::Author> authors;
  authors.reserve(root->at("results").size());

  for (const Json& item : root->at("results")) {
    if (!item.is_object()) {
      continue;
    }

    domain::Author author{};
    author.openalex_id = GetString(item, "id");
    author.name = GetString(item, "display_name");
    if (item.contains("last_known_institutions") &&
        item["last_known_institutions"].is_array()) {
      for (const auto& institution : item["last_known_institutions"]) {
        const auto id{GetString(institution, "id")};
        if (id == kSpbuId || id == std::string{"https://openalex.org/"} + kSpbuId) {
          author.institution_name = GetString(institution, "display_name");
          break;
        }
        if (author.institution_name.empty()) {
          author.institution_name = GetString(institution, "display_name");
        }
      }
    }

    if (!author.openalex_id.empty()) {
      authors.push_back(std::move(author));
    }
  }
  return authors;
}

Result<ParsedWork> ParseWorkRecord(const Json& item) {
  if (!item.is_object()) {
    return MakeError(Errc::kParse, "OpenAlex work is not an object");
  }
  try {
    ParsedWork record;
    if (GetString(item, "id").empty()) {
      return MakeError(Errc::kParse, "OpenAlex work has no id");
    }
    record.work = ParseWorkFields(item);

    std::unordered_set<std::string> seen_in_work;
    if (item.contains("authorships") && item["authorships"].is_array()) {
      for (const Json& authorship : item["authorships"]) {
        if (!authorship.is_object() || !authorship.contains("author") ||
            !authorship["author"].is_object()) {
          continue;
        }
        const Json& author = authorship["author"];
        std::string author_id = GetString(author, "id");
        if (author_id.empty() || !seen_in_work.insert(author_id).second) {
          continue;
        }
        domain::Author parsed{.openalex_id = std::move(author_id),
                              .name = GetString(author, "display_name"),
                              .institution_name = ""};
        if (authorship.contains("institutions") &&
            authorship["institutions"].is_array()) {
          for (const Json& institution : authorship["institutions"]) {
            if (institution.is_object()) {
              parsed.institution_name = GetString(institution, "display_name");
              parsed.country_code = GetString(institution, "country_code");
              break;
            }
          }
        }
        record.work.author_ids.push_back(parsed.openalex_id);
        record.authors.push_back(std::move(parsed));
      }
    }
    return record;
  } catch (const Json::exception& error) {
    return MakeError(Errc::kParse, "invalid OpenAlex work: {}", error.what());
  }
}
Result<std::unordered_set<std::string>> ParseRussianAuthorIds(
    const nlohmann::json& item) {
  if (!item.is_object()) {
    return MakeError(Errc::kParse, "OpenAlex work is not an object");
  }

  std::unordered_set<std::string> russian_author_ids;

  if (!item.contains("authorships") || !item["authorships"].is_array()) {
    return russian_author_ids;
  }

  for (const Json& authorship : item["authorships"]) {
    if (!authorship.is_object() ||
        !authorship.contains("author") ||
        !authorship["author"].is_object()) {
      continue;
    }

    const std::string author_id = GetString(authorship["author"], "id");
    if (author_id.empty()) {
      continue;
    }

    if (!authorship.contains("institutions") ||
        !authorship["institutions"].is_array()) {
      continue;
    }

    for (const Json& institution : authorship["institutions"]) {
      if (institution.is_object() &&
          GetString(institution, "country_code") == "RU") {
        russian_author_ids.insert(author_id);
        break;
      }
    }
  }

  return russian_author_ids;
}

Result<std::vector<domain::Work>> ParseWorks(
    std::string_view body,
    const std::unordered_set<std::string>& selected_authors) {
  auto root = ParseRoot(body);
  if (!root) {
    return std::unexpected(root.error());
  }

  std::vector<domain::Work> works;
  works.reserve(root->at("results").size());

  for (const Json& item : root->at("results")) {
    if (!item.is_object()) {
      continue;
    }

    domain::Work work = ParseWorkFields(item);

    if (work.openalex_id.empty()) {
      continue;
    }

    if (item.contains("authorships") && item["authorships"].is_array()) {
      std::unordered_set<std::string> seen_in_work;
      for (const Json& authorship : item["authorships"]) {
        if (!authorship.is_object() || !authorship.contains("author") ||
            !authorship["author"].is_object()) {
          continue;
        }
        const Json& author = authorship["author"];
        const std::string author_id = GetString(author, "id");
        if (!author_id.empty() && selected_authors.contains(author_id) &&
            seen_in_work.insert(author_id).second) {
          work.author_ids.push_back(author_id);
        }
      }
    }

    if (work.author_ids.empty()) {
      continue;
    }

    std::ranges::sort(work.author_ids);
    works.push_back(std::move(work));
  }
  return works;
}

}  // namespace schools::openalex
