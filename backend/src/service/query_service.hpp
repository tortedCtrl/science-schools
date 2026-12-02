#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <cstddef>
#include "domain/models.hpp"
#include "common/error.hpp"
#include "repository/author_repository.hpp"
#include "repository/community_repository.hpp"
#include "repository/graph_repository.hpp"

namespace schools::service {

// Read-only use cases used by the HTTP layer. Keeping JSON serialization here
// means the repositories never depend on the API representation.
class QueryService {
 public:
  QueryService(repository::AuthorRepository& authors,
              repository::GraphRepository& graph,
              repository::CommunityRepository& communities)
      : authors_{authors}, graph_{graph},  communities_{communities} {}

  Result<std::string> ListAuthorsJson();
  Result<std::string> GetAuthorCardJson(std::int32_t author_id);
  Result<std::string> ListEdgesJson();
  Result<std::string> GetGraphJson(std::string_view algorithm = "leiden");
  Result<std::string> ListCommunitiesJson(std::string_view algorithm);
  Result<std::string> ListCommunityTopicsJson(std::string_view algorithm,
                                              std::int32_t community_id);
  Result<std::string> ListAllTopicsJson();
  Result<std::string> ListClusterMetadataJson(std::string_view algorithm);
  Result<std::string> ListClustersByTopicJson(std::string_view algorithm,
                                              std::string_view topic_id);
  Result<std::string> GetClusterContentJson(std::string_view algorithm,
                                            std::int32_t community_id);
  Result<std::string> GetNeighborhoodJson(std::string_view algorithm, std::int32_t author_id, int depth, std::size_t v_cap);
  Result<std::string> SearchAuthorsJson(std::string_view query);
  Result<std::string> ListAuthorsByTopicJson(
      std::string_view topic_id, std::string_view organization,
      std::string_view author_name, std::int32_t min_articles,
      std::int32_t limit, std::int32_t offset,
      std::int32_t year_from, std::int32_t year_to, double min_score,
      std::int32_t min_collaborators, std::string_view sort);
 private:
  std::string SerializeGraph(const domain::GraphData& graph_data, std::string_view algorithm);
  repository::AuthorRepository& authors_;
  repository::GraphRepository& graph_;
  repository::CommunityRepository& communities_;
};

}  // namespace schools::service

