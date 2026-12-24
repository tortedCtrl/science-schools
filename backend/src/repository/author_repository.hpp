#pragma once

#include <cstdint>
#include <optional>
#include <vector>
#include <string_view>

#include "common/error.hpp"
#include "domain/models.hpp"
#include "repository/database.hpp"

namespace schools::repository {

class AuthorRepository {
 public:
  explicit AuthorRepository(Database& database) : database_(database) {}
  Result<std::vector<domain::AuthorSummary>> SearchAuthors(std::string_view query);
  Result<std::vector<domain::AuthorByTopic>> ListAuthorsByTopic(
      std::string_view topic_id, std::string_view organization,
      std::string_view author_name, std::int32_t min_articles,
      std::int32_t limit, std::int32_t offset,
      std::int32_t year_from, std::int32_t year_to, double min_score,
      std::int32_t min_collaborators, std::string_view sort);
  Result<std::vector<domain::AuthorSummary>> ListAuthors();
  Result<std::optional<domain::AuthorCard>> GetAuthorCard(
      std::int32_t author_id);

 private:
  Database& database_;
};

}  // namespace schools::repository
