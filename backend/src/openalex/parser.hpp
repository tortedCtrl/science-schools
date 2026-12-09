#pragma once

#include <optional>
#include <string_view>
#include <unordered_set>
#include <vector>
#include <nlohmann/json.hpp>

#include "common/error.hpp"
#include "domain/models.hpp"

namespace schools::openalex {

struct ParsedWork {
  domain::Work work;
  std::vector<domain::Author> authors;
};

struct AuthorsCursorPage {
  std::vector<domain::Author> authors;
  std::optional<std::string> next_cursor;
};

// Converts one Work object shared by API responses and snapshot JSONL records.
Result<ParsedWork> ParseWorkRecord(const nlohmann::json& item);

// Converts one OpenAlex /authors response page into domain authors.
Result<std::vector<domain::Author>> ParseAuthors(std::string_view body);

// Converts one cursor-paginated OpenAlex /authors response.
Result<AuthorsCursorPage> ParseAuthorsCursorPage(std::string_view body);

// Converts one OpenAlex /works response page into domain works. Only the
// authors listed in `selected_authors` are kept in each work.
Result<std::vector<domain::Work>> ParseWorks(
    std::string_view body,
    const std::unordered_set<std::string>& selected_authors);

}  // namespace schools::openalex
