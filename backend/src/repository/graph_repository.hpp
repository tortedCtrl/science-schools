#pragma once

#include <cstddef>
#include <string_view>
#include <vector>

#include "common/error.hpp"
#include "domain/models.hpp"
#include "repository/database.hpp"

namespace schools::repository {

class GraphRepository {
 public:
  explicit GraphRepository(Database& database) : database_(database) {}

  Result<std::vector<domain::Edge>> ListEdges(
      std::size_t max_edges = 100'000);
  Result<domain::GraphData> GetGraph(std::string_view algorithm,
                                     domain::GraphScope scope = {});
  Result<std::vector<domain::ArticleTopicInput>> GetArticleTopicInputs();

 private:
  Database& database_;
};

}  // namespace schools::repository
