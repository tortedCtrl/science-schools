#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace schools::domain {

struct AuthorByTopic {
  std::int32_t author_id{0};
  std::string openalex_id;
  std::string name;
  std::optional<std::string> institution_name;
  std::int64_t article_count{0};
  std::optional<std::int32_t> last_year;
};

}  // namespace schools::domain
