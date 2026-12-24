#include "service/query_service.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <nlohmann/json.hpp>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "domain/models.hpp"

namespace schools::service {
namespace {

using Json = nlohmann::json;

std::string_view AlgorithmName(domain::CommunityAlgorithm algorithm) {
  switch (algorithm) {
    case domain::CommunityAlgorithm::kLeiden:
      return "leiden";
    case domain::CommunityAlgorithm::kBigClam:
      return "bigclam";
    case domain::CommunityAlgorithm::kGraphChi:
      return "graphchi";
  }
  return "leiden";
}

Json AuthorJson(const domain::AuthorSummary& author) {
  Json value;
  value["id"] = author.id;
  value["openalex_id"] = author.openalex_id;
  value["name"] = author.name;
  value["community_id"] =
      author.community_id ? Json(*author.community_id) : Json(nullptr);
  value["institution_name"] =
      author.institution_name ? Json(*author.institution_name) : Json(nullptr);
  value["weighted_degree"] = author.weighted_degree;
  return value;
}

Json GraphNodeJson(const domain::GraphNodeDto& node) {
  Json value;
  value["id"] = node.id;
  value["name"] = node.name;
  value["community_id"] =
      node.community_id ? Json(*node.community_id) : Json(nullptr);
  value["communities"] = Json::array();
  for (const domain::CommunityMembershipDto& membership : node.communities) {
    value["communities"].push_back(
        {{"community_id", membership.community_id}});
  }
  value["institution_name"] =
      node.institution_name ? Json(*node.institution_name) : Json(nullptr);
  value["weighted_degree"] = node.weighted_degree;
  return value;
}

Json GraphLinkJson(const domain::GraphLinkDto& link) {
  Json value;
  value["source"] = link.source;
  value["target"] = link.target;
  value["weight"] = link.weight;
  return value;
}

Json GraphJson(const domain::GraphResponseDto& graph) {
  Json value;
  value["algorithm"] = AlgorithmName(graph.algorithm);
  value["nodes"] = Json::array();
  for (const domain::GraphNodeDto& node : graph.nodes) {
    value["nodes"].push_back(GraphNodeJson(node));
  }
  value["links"] = Json::array();
  for (const domain::GraphLinkDto& link : graph.links) {
    value["links"].push_back(GraphLinkJson(link));
  }
  return value;
}

Json ArticleSummaryJson(const domain::ArticleSummaryDto& article) {
  Json value;
  value["id"] = article.id;
  value["title"] = article.title;
  value["year"] = article.year;
  return value;
}

Json AuthorCardJson(const domain::AuthorCardResponseDto& card) {
  Json value;
  value["openalex_id"] = card.openalex_id;
  value["name"] = card.name;
  value["community_id"] =
      card.community_id ? Json(*card.community_id) : Json(nullptr);
  value["institution_name"] =
      card.institution_name ? Json(*card.institution_name) : Json(nullptr);
  value["weighted_degree"] = card.weighted_degree;
  value["articles"] = Json::array();
  for (const domain::ArticleSummaryDto& article : card.articles) {
    value["articles"].push_back(ArticleSummaryJson(article));
  }
  return value;
}

Json CommunityTopicJson(const domain::CommunityTopicDto& topic) {
  Json value;
  value["topic_id"] = topic.topic_id;
  value["name"] = topic.name;
  value["weight"] = topic.weight;
  value["article_count"] = topic.article_count;
  return value;
}

Json CommunitySummaryJson(const domain::CommunitySummary& community) {
  Json value;
  value["community_id"] = community.community_id;
  value["member_count"] = community.member_count;
  return value;
}

Json TopicInfoJson(const domain::TopicInfo& topic) {
  Json value;
  value["topic_id"] = topic.topic_id;
  value["topic_name"] = topic.topic_name;
  value["article_count"] = topic.article_count;
  return value;
}

Json ClusterMetadataJson(const domain::ClusterMetadata& cluster) {
  Json value;
  value["community_id"] = cluster.community_id;
  value["member_count"] = cluster.member_count;
  return value;
}

Json AuthorInClusterJson(const domain::AuthorInCluster& author) {
  Json value;
  value["author_id"] = author.author_id;
  value["openalex_id"] = author.openalex_id;
  value["name"] = author.name;
  return value;
}

Json ClusterByTopicJson(const domain::ClusterByTopic& cluster) {
  Json value;
  value["community_id"] = cluster.community_id;
  value["member_count"] = cluster.member_count;
  value["topic_weight"] = cluster.topic_weight;
  value["topic_article_count"] = cluster.topic_article_count;
  value["authors"] = Json::array();

  for (const domain::AuthorInCluster& author : cluster.authors) {
    value["authors"].push_back(AuthorInClusterJson(author));
  }

  return value;
}

Json ClusterContentJson(const domain::ClusterContent& cluster) {
  Json value;
  value["community_id"] = cluster.community_id;
  value["member_count"] = cluster.member_count;

  value["authors"] = Json::array();
  for (const domain::AuthorInCluster& author : cluster.authors) {
    value["authors"].push_back(AuthorInClusterJson(author));
  }

  value["topics"] = Json::array();
  for (const domain::TopicInfo& topic : cluster.topics) {
    value["topics"].push_back(TopicInfoJson(topic));
  }

  return value;
}

}  // namespace

Result<std::string> QueryService::ListAuthorsJson() {
  auto authors = authors_.ListAuthors();
  if (!authors) {
    return std::unexpected(authors.error());
  }

  Json result = Json::array();
  for (const domain::AuthorSummary& author : *authors) {
    result.push_back(AuthorJson(author));
  }
  return result.dump();
}


Result<std::string> QueryService::SearchAuthorsJson(
    std::string_view query
) {
    if (query.empty() || query.size() > 200) {
        return MakeError(
            Errc::kInvalidArgument,
            "author search must contain 1 to 200 bytes"
        );
    }

    auto authors = authors_.SearchAuthors(query);

    if (!authors) {
        return std::unexpected(authors.error());
    }

    Json result = Json::array();

    for (const domain::AuthorSummary& author : *authors) {
        result.push_back({
            {"id", author.id},
            {"name", author.name},
            {"openalex_id", author.openalex_id},
            {"institution_name", author.institution_name
                ? Json(*author.institution_name)
                : Json(nullptr)}
        });
    }

    return result.dump();
}


Result<std::string> QueryService::ListAuthorsByTopicJson(
    std::string_view topic_id, std::string_view organization,
    std::string_view author_name, std::int32_t min_articles,
    std::int32_t limit, std::int32_t offset,
    std::int32_t year_from, std::int32_t year_to, double min_score,
    std::int32_t min_collaborators, std::string_view sort) {
  if (topic_id.size() > 200 ||
      organization.size() > 200 || author_name.size() > 200 ||
      min_articles < 1 || min_articles > 10000 ||
      limit < 1 || limit > 100 || offset < 0 || offset > 1000000 ||
      year_from < 0 || year_from > 2100 ||
      year_to < 0 || year_to > 2100 ||
      (year_from != 0 && year_to != 0 && year_from > year_to) ||
      !std::isfinite(min_score) || min_score < 0.0 || min_score > 1.0 ||
      min_collaborators < 0 || min_collaborators > 1000000 ||
      (sort != "articles" && sort != "name" && sort != "recent")) {
    return MakeError(Errc::kInvalidArgument,
                     "invalid authors by topic parameters");
  }

  // Fetch one extra author to detect the existence of the next page.
  auto matches = authors_.ListAuthorsByTopic(
      topic_id, organization, author_name, min_articles, limit + 1, offset,
      year_from, year_to, min_score, min_collaborators, sort);
  if (!matches) {
    return std::unexpected(matches.error());
  }

  const bool has_more = matches->size() > static_cast<std::size_t>(limit);
  Json items = Json::array();
  const std::size_t displayed_count =
      std::min(matches->size(), static_cast<std::size_t>(limit));
  for (std::size_t index = 0; index < displayed_count; ++index) {
    const domain::AuthorByTopic& author = (*matches)[index];
    items.push_back({
        {"author_id", author.author_id},
        {"openalex_id", author.openalex_id},
        {"name", author.name},
        {"institution_name", author.institution_name
                                 ? Json(*author.institution_name)
                                 : Json(nullptr)},
        {"article_count", author.article_count},
        {"last_year", author.last_year
            ? Json(*author.last_year) : Json(nullptr)},
    });
  }
  return Json({{"items", std::move(items)},
               {"has_more", has_more},
               {"limit", limit},
               {"offset", offset}}).dump();
}

Result<std::string> QueryService::GetAuthorCardJson(std::int32_t author_id)
{
    auto card = authors_.GetAuthorCard(author_id);
  if (!card) {
    return std::unexpected(card.error());
  }
  const auto& optional_card = *card;
  if (!optional_card.has_value()) {
    Json empty;
    empty["articles"] = Json::array();
    return empty.dump();
  }

  const domain::AuthorCard& value = optional_card.value();
  domain::AuthorCardResponseDto response{
      .openalex_id = value.author.openalex_id,
      .name = value.author.name,
      .community_id = value.author.community_id,
      .institution_name = value.author.institution_name,
      .weighted_degree = value.author.weighted_degree,
      .articles = {}};
  response.articles.reserve(value.articles.size());
  for (const domain::Article& article : value.articles) {
    response.articles.push_back({.id = article.openalex_id,
                                 .title = article.title,
                                 .year = article.year});
  }
  return AuthorCardJson(response).dump();
}

Result<std::string> QueryService::ListEdgesJson(std::size_t max_edges) {
  if (max_edges == 0) {
    return MakeError(Errc::kInvalidArgument,
                     "max_edges must be greater than zero");
  }
  auto edges = graph_.ListEdges(std::min(max_edges, kMaxGraphEdges));
  if (!edges) {
    return std::unexpected(edges.error());
  }

  Json result = Json::array();
  for (const domain::Edge& edge : *edges) {
    result.push_back(GraphLinkJson({.source = std::to_string(edge.source),
                                    .target = std::to_string(edge.target),
                                    .weight = edge.weight}));
  }
  return result.dump();
}

std::string QueryService::SerializeGraph(const domain::GraphData& graph_data, std::string_view algorithm) {
  auto algorithm_value = domain::CommunityAlgorithm::kLeiden;
  if (algorithm == "bigclam") {
    algorithm_value = domain::CommunityAlgorithm::kBigClam;
  } else if (algorithm == "graphchi") {
    algorithm_value = domain::CommunityAlgorithm::kGraphChi;
  }
  std::unordered_map<std::int32_t,
                     std::vector<domain::CommunityMembershipDto>>
      memberships_by_author;
  for (const domain::Membership& membership : graph_data.memberships) {
    memberships_by_author[membership.author_id].push_back(
        {.community_id = membership.community_id});
  }

  domain::GraphResponseDto response{
                                    .algorithm = algorithm_value,
                                    .nodes = {},
                                    .links = {}};
  response.nodes.reserve(graph_data.nodes.size());
  for (const domain::AuthorSummary& author : graph_data.nodes) {
    auto memberships = memberships_by_author.find(author.id);
    response.nodes.push_back(
        {.id = std::to_string(author.id),
         .name = author.name,
         .community_id = author.community_id,
         .communities = memberships == memberships_by_author.end()
                            ? std::vector<domain::CommunityMembershipDto>{}
                            : memberships->second,
         .institution_name = author.institution_name,
         .weighted_degree = author.weighted_degree});
  }

  response.links.reserve(graph_data.links.size());
  for (const domain::Edge& edge : graph_data.links) {
    response.links.push_back({.source = std::to_string(edge.source),
                              .target = std::to_string(edge.target),
                              .weight = edge.weight});
  }
  return GraphJson(response).dump();
}

Result<std::string> QueryService::GetGraphJson(std::string_view algorithm,
                                               std::size_t max_authors) {
  if (max_authors == 0) {
    return MakeError(Errc::kInvalidArgument,
                     "max_authors must be greater than zero");
  }
  const std::size_t author_limit =
      std::min(max_authors, kMaxGraphAuthors);
  auto full = graph_.GetGraph(algorithm, {.root = {}, .cap = author_limit});
  if (!full) {
    return std::unexpected(full.error());
  }
  return SerializeGraph(*full, algorithm);
}

Result<std::string> QueryService::ListCommunitiesJson(
    std::string_view algorithm) {
  auto communities = communities_.ListCommunities(algorithm);
  if (!communities) {
    return std::unexpected(communities.error());
  }

  Json result = Json::array();
  for (const domain::CommunitySummary& community : *communities) {
    result.push_back(CommunitySummaryJson(community));
  }
  return result.dump();
}

Result<std::string> QueryService::ListCommunityTopicsJson(
    std::string_view algorithm, std::int32_t community_id) {
  auto topics = communities_.ListCommunityTopics(algorithm, community_id);
  if (!topics) {
    return std::unexpected(topics.error());
  }

  Json result = Json::array();
  for (const domain::CommunityTopic& topic : *topics) {
    result.push_back(CommunityTopicJson({.topic_id = topic.topic_id,
                                         .name = topic.topic_name,
                                         .weight = topic.weight,
                                         .article_count = topic.article_count}));
  }
  return result.dump();
}

Result<std::string> QueryService::ListAllTopicsJson() {
  auto topics = communities_.ListAllTopics();
  if (!topics) {
    return std::unexpected(topics.error());
  }

  Json result = Json::array();
  for (const domain::TopicInfo& topic : *topics) {
    result.push_back(TopicInfoJson(topic));
  }

  return result.dump();
}

Result<std::string> QueryService::ListClusterMetadataJson(
    std::string_view algorithm) {
  auto clusters = communities_.ListClusterMetadata(algorithm);
  if (!clusters) {
    return std::unexpected(clusters.error());
  }

  Json result = Json::array();
  for (const domain::ClusterMetadata& cluster : *clusters) {
    result.push_back(ClusterMetadataJson(cluster));
  }

  return result.dump();
}

Result<std::string> QueryService::ListClustersByTopicJson(
    std::string_view algorithm, std::string_view topic_id,
    const domain::ClusterTopicFilters& filters) {
  auto clusters = communities_.ListClustersByTopic(algorithm, topic_id, filters);
  if (!clusters) {
    return std::unexpected(clusters.error());
  }

  Json result = Json::array();
  for (const domain::ClusterByTopic& cluster : *clusters) {
    result.push_back(ClusterByTopicJson(cluster));
  }

  return result.dump();
}

Result<std::string> QueryService::GetClusterContentJson(
    std::string_view algorithm, std::int32_t community_id) {
  auto cluster = communities_.GetClusterContent(algorithm, community_id);
  if (!cluster) {
    return std::unexpected(cluster.error());
  }

  return ClusterContentJson(*cluster).dump();
}


Result<std::string> QueryService::GetNeighborhoodJson(
    std::string_view algorithm,
    std::int32_t author_id,
    int depth,
    std::size_t v_cap
) {
    if ((algorithm != "leiden" &&
         algorithm != "bigclam" && algorithm != "graphchi") ||
        author_id < 0 ||
        depth < 0 || depth > 3 ||
        v_cap == 0 || v_cap > 3000) {

        return MakeError(
            Errc::kInvalidArgument,
            "invalid neighborhood parameters"
        );
    }

    auto graph = graph_.GetGraph(algorithm, {author_id, depth, v_cap});
    if (!graph) {
        return std::unexpected(graph.error());
    }
    if (graph->nodes.empty()) {
        return MakeError(Errc::kNotFound, "author {} not found", author_id);
    }
    return SerializeGraph(*graph, algorithm);
}

Result<std::string> QueryService::GetClusterNeighborhoodJson(
    std::string_view algorithm, std::int32_t community_id, int depth,
    std::size_t v_cap) {
  if ((algorithm != "leiden" && algorithm != "bigclam" &&
       algorithm != "graphchi") ||
      community_id < 0 || depth < 0 || v_cap == 0 || v_cap > 3000) {
    return MakeError(Errc::kInvalidArgument,
                     "invalid cluster neighborhood parameters");
  }

  auto graph = graph_.GetGraph(
      algorithm, {.depth = depth,
                  .cap = v_cap,
                  .community_id = community_id});
  if (!graph) {
    return std::unexpected(graph.error());
  }
  if (graph->nodes.empty()) {
    return MakeError(Errc::kNotFound, "community {} not found for algorithm '{}'",
                     community_id, algorithm);
  }
  return SerializeGraph(*graph, algorithm);
}


}  // namespace schools::service
