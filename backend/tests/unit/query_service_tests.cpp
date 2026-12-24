#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "common/error.hpp"
#include "domain/models.hpp"
#include "service/query_service.hpp"
#include "graph_engine/neighborhood_bfs.hpp"

namespace {

using schools::Errc;
using schools::Result;
using schools::domain::ArticleTopicInput;
using schools::domain::AuthorCard;
using schools::domain::AuthorByTopic;
using schools::domain::AuthorSummary;
using schools::domain::ClusterByTopic;
using schools::domain::ClusterContent;
using schools::domain::ClusterMetadata;
using schools::domain::CommunitySummary;
using schools::domain::CommunityTopic;
using schools::domain::Edge;
using schools::domain::GraphData;
using schools::domain::Membership;
using schools::domain::TopicInfo;
using Json = nlohmann::json;

AuthorSummary MakeAuthor(std::int32_t id, std::string name) {
  AuthorSummary author{};
  author.id = id;
  author.openalex_id = "A" + std::to_string(id);
  author.name = std::move(name);
  return author;
}

struct FakeAuthors {
  std::string last_query;
  int search_calls{0};
  std::int32_t last_author_id{-1};
  Result<std::vector<AuthorSummary>> list_result{std::vector<AuthorSummary>{}};
  Result<std::vector<AuthorSummary>> search_result{
      std::vector<AuthorSummary>{}};
  Result<std::vector<AuthorByTopic>> by_topic_result{
      std::vector<AuthorByTopic>{}};
  Result<std::optional<AuthorCard>> card_result{std::optional<AuthorCard>{}};

  Result<std::vector<AuthorSummary>> SearchAuthors(std::string_view query) {
    ++search_calls;
    last_query = query;
    return search_result;
  }
  [[nodiscard]] Result<std::vector<AuthorSummary>> ListAuthors() const {
    return list_result;
  }
  Result<std::vector<AuthorByTopic>> ListAuthorsByTopic(
      std::string_view /*topic_id*/,
      std::string_view /*organization*/,
      std::string_view /*author_name*/,
      std::int32_t /*min_articles*/,
      std::int32_t /*limit*/,
      std::int32_t /*offset*/,
      std::int32_t /*year_from*/,
      std::int32_t /*year_to*/,
      double /*min_score*/,
      std::int32_t /*min_collaborators*/,
      std::string_view /*sort*/) {
    return by_topic_result;
  }
  Result<std::optional<AuthorCard>> GetAuthorCard(std::int32_t author_id) {
    last_author_id = author_id;
    return card_result;
  }
};

struct FakeGraph {
  std::string last_algorithm;
  int graph_calls{0};
  std::size_t last_cap{0};
  int last_depth{0};
  std::optional<std::int32_t> last_community_id;
  Result<std::vector<Edge>> edges_result{std::vector<Edge>{}};
  Result<GraphData> graph_result{GraphData{}};

  [[nodiscard]] Result<std::vector<Edge>> ListEdges(
      std::size_t /*max_edges*/) const {
    return edges_result;
  }
  Result<GraphData> GetGraph(std::string_view algorithm, schools::domain::GraphScope scope) {
    ++graph_calls;
    last_algorithm = algorithm;
    last_cap = scope.cap;
    last_depth = scope.depth;
    last_community_id = scope.community_id;
    if (scope.root && graph_result) {
      return schools::graph::NeighborhoodBfs(*graph_result, *scope.root, scope.depth, scope.cap);
    }
    return graph_result;
  }
  Result<std::vector<ArticleTopicInput>> GetArticleTopicInputs() {
    return std::vector<ArticleTopicInput>{};
  }
};

struct FakeCommunities {
  Result<std::vector<CommunitySummary>> communities_result{
      std::vector<CommunitySummary>{}};
  Result<std::vector<TopicInfo>> all_topics_result{std::vector<TopicInfo>{}};
  Result<std::vector<ClusterMetadata>> metadata_result{
      std::vector<ClusterMetadata>{}};
  Result<std::vector<ClusterByTopic>> clusters_result{
      std::vector<ClusterByTopic>{}};
  Result<ClusterContent> content_result{ClusterContent{}};
  std::string last_topic_id;

  Result<std::vector<CommunityTopic>> topics_result{
      std::vector<CommunityTopic>{}};
  std::string last_algorithm;
  std::int32_t last_community_id{-1};

  Result<std::int64_t> SaveLeidenResults(
      std::span<const Membership> /*memberships*/,
      std::span<const CommunityTopic> /*topics*/) {
    return 1;
  }
  Result<std::vector<CommunitySummary>> ListCommunities(
      std::string_view algorithm) {
    last_algorithm = algorithm;
    return communities_result;
  }
  Result<std::vector<CommunityTopic>> ListCommunityTopics(
      std::string_view algorithm, std::int32_t community_id) {
    last_algorithm = algorithm;
    last_community_id = community_id;
    return topics_result;
  }
  [[nodiscard]] Result<std::vector<TopicInfo>> ListAllTopics() const {
    return all_topics_result;
  }
  Result<std::vector<ClusterMetadata>> ListClusterMetadata(
      std::string_view algorithm) {
    last_algorithm = algorithm;
    return metadata_result;
  }
  Result<std::vector<ClusterByTopic>> ListClustersByTopic(
      std::string_view algorithm, std::string_view topic_id,
      const schools::domain::ClusterTopicFilters&) {
    last_algorithm = algorithm;
    last_topic_id = topic_id;
    return clusters_result;
  }
  Result<ClusterContent> GetClusterContent(std::string_view algorithm,
                                           std::int32_t community_id) {
    last_algorithm = algorithm;
    last_community_id = community_id;
    return content_result;
  }
  Result<std::int64_t> SaveBigClamResults(
      std::span<const Membership> /*memberships*/,
      std::span<const CommunityTopic> /*topics*/) {
    return 1;
  }
};

TEST_CASE("author search validates input before reading repository") {
  FakeAuthors authors;
  FakeGraph graph;
  FakeCommunities communities;
  schools::service::QueryService query{authors, graph, communities};

  auto empty = query.SearchAuthorsJson("");
  auto long_query = query.SearchAuthorsJson(std::string(201, 'a'));

  REQUIRE(!(empty.has_value()));
  CHECK(empty.error().code == Errc::kInvalidArgument);
  REQUIRE(!(long_query.has_value()));
  CHECK(long_query.error().code == Errc::kInvalidArgument);
  CHECK(authors.search_calls == 0);
}

TEST_CASE("author search forwards query and converts result to JSON") {
  FakeAuthors authors;
  FakeGraph graph;
  FakeCommunities communities;
  authors.search_result =
      std::vector<AuthorSummary>{{.id = 7,
                                  .openalex_id = "A7",
                                  .name = "Anna",
                                  .community_id = std::nullopt,
                                  .institution_name = "Institute"}};
  schools::service::QueryService query{authors, graph, communities};

  auto result = query.SearchAuthorsJson("Ann");

  REQUIRE(result.has_value());
  CHECK(authors.search_calls == 1);
  CHECK(authors.last_query == "Ann");
  const Json json = Json::parse(*result);
  REQUIRE(json.size() == 1);
  CHECK(json[0]["id"] == 7);
  CHECK(json[0]["name"] == "Anna");
  CHECK(json[0]["institution_name"] == "Institute");
}

TEST_CASE("repository errors reach the query service caller") {
  FakeAuthors authors;
  FakeGraph graph;
  FakeCommunities communities;
  authors.search_result = std::unexpected(
      schools::Error{.code = Errc::kDatabase, .message = "db unavailable"});
  schools::service::QueryService query{authors, graph, communities};

  auto result = query.SearchAuthorsJson("Anna");

  REQUIRE(!(result.has_value()));
  CHECK(result.error().code == Errc::kDatabase);
  CHECK(result.error().message == "db unavailable");
}

TEST_CASE("graph response preserves overlapping community memberships") {
  FakeAuthors authors;
  FakeGraph graph;
  FakeCommunities communities;
  graph.graph_result =
      GraphData{.nodes = {MakeAuthor(7, "Anna"), MakeAuthor(8, "Boris")},
                .links = {{.source = 7, .target = 8, .weight = 2}},
                .memberships = {{.author_id = 7, .community_id = 3},
                                {.author_id = 7, .community_id = 4}}};
  schools::service::QueryService query{authors, graph, communities};

  auto result = query.GetGraphJson("bigclam");

  REQUIRE(result.has_value());
  CHECK(graph.last_algorithm == "bigclam");
  const Json json = Json::parse(*result);
  CHECK(json["algorithm"] == "bigclam");
  REQUIRE(json["nodes"].size() == 2);
  CHECK(json["nodes"][0]["communities"].size() == 2);
  CHECK(json["nodes"][0]["communities"][0]["community_id"] == 3);
  CHECK(json["nodes"][0]["communities"][1]["community_id"] == 4);
  CHECK(json["links"][0]["weight"] == 2);
}

TEST_CASE("full graph author limit defaults and clamps to the backend maximum") {
  FakeAuthors authors;
  FakeGraph graph;
  FakeCommunities communities;
  schools::service::QueryService query{authors, graph, communities};

  auto default_result = query.GetGraphJson("graphchi");
  REQUIRE(default_result.has_value());
  CHECK(graph.last_cap == 100'000);

  auto capped_result = query.GetGraphJson("graphchi", 150'000);
  REQUIRE(capped_result.has_value());
  CHECK(graph.last_cap == 100'000);

  auto small_result = query.GetGraphJson("graphchi", 250);
  REQUIRE(small_result.has_value());
  CHECK(graph.last_cap == 250);
}

TEST_CASE("full graph rejects a zero author limit") {
  FakeAuthors authors;
  FakeGraph graph;
  FakeCommunities communities;
  schools::service::QueryService query{authors, graph, communities};

  const auto result = query.GetGraphJson("graphchi", 0);

  REQUIRE(!result.has_value());
  CHECK(result.error().code == Errc::kInvalidArgument);
  CHECK(graph.graph_calls == 0);
}

TEST_CASE("neighborhood rejects invalid input without loading the graph") {
  FakeAuthors authors;
  FakeGraph graph;
  FakeCommunities communities;
  schools::service::QueryService query{authors, graph, communities};

  std::string_view algorithm = "leiden";
  std::int32_t author_id = 7;
  int depth = 1;
  std::size_t cap = 100;
  SECTION("unknown algorithm") { algorithm = "unknown"; }
  SECTION("negative author ID") { author_id = -1; }
  SECTION("negative depth") { depth = -1; }
  SECTION("depth exceeds limit") { depth = 4; }
  SECTION("zero cap") { cap = 0; }
  SECTION("cap exceeds limit") { cap = 3001; }

  const auto result =
      query.GetNeighborhoodJson(algorithm, author_id, depth, cap);

  REQUIRE(!(result.has_value()));
  CHECK(result.error().code == Errc::kInvalidArgument);
  CHECK(graph.graph_calls == 0);
}

TEST_CASE("neighborhood accepts the maximum cap of 3000") {
  FakeAuthors authors;
  FakeGraph graph;
  FakeCommunities communities;
  schools::service::QueryService query{authors, graph, communities};

  const auto result = query.GetNeighborhoodJson("leiden", 1, 1, 3000);

  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().code == Errc::kNotFound);
  CHECK(graph.graph_calls == 1);
  CHECK(graph.last_cap == 3000);
}

TEST_CASE("neighborhood reports an unknown author") {
  FakeAuthors authors;
  FakeGraph graph;
  FakeCommunities communities;
  GraphData data{};
  data.nodes.push_back(MakeAuthor(7, "Anna"));
  graph.graph_result = data;
  schools::service::QueryService query{authors, graph, communities};

  auto result = query.GetNeighborhoodJson("leiden", 9, 1, 100);

  REQUIRE(!(result.has_value()));
  CHECK(result.error().code == Errc::kNotFound);
  CHECK(graph.graph_calls == 1);
}

TEST_CASE("community topics forward identifiers and preserve scores") {
  FakeAuthors authors;
  FakeGraph graph;
  FakeCommunities communities;
  communities.topics_result =
      std::vector<CommunityTopic>{{.community_id = 4,
                                   .topic_id = "T1",
                                   .topic_name = "Vision",
                                   .weight = 0.8,
                                   .article_count = 2}};
  schools::service::QueryService query{authors, graph, communities};

  auto result = query.ListCommunityTopicsJson("bigclam", 4);

  REQUIRE(result.has_value());
  CHECK(communities.last_algorithm == "bigclam");
  CHECK(communities.last_community_id == 4);
  const Json json = Json::parse(*result);
  REQUIRE(json.size() == 1);
  CHECK(json[0]["topic_id"] == "T1");
  CHECK(json[0]["weight"] == 0.8);
  CHECK(json[0]["article_count"] == 2);
}

TEST_CASE(
    "author card forwards the ID and serializes author and publications") {
  FakeAuthors authors;
  FakeGraph graph;
  FakeCommunities communities;
  AuthorCard card{};
  card.author = MakeAuthor(7, "Anna");
  card.author.community_id = 4;
  card.author.institution_name = "Institute";
  card.author.weighted_degree = 12;
  for (const auto& id : {"W1", "W2"}) {
    schools::domain::Article article{};
    article.openalex_id = id;
    article.title = "Publication " + std::string(id);
    article.year = 2025;
    card.articles.push_back(std::move(article));
  }
  authors.card_result = card;
  schools::service::QueryService query{authors, graph, communities};

  const auto result = query.GetAuthorCardJson(7);

  REQUIRE(result.has_value());
  CHECK(authors.last_author_id == 7);
  const Json json = Json::parse(*result);
  CHECK(json.at("openalex_id") == "A7");
  CHECK(json.at("name") == "Anna");
  CHECK(json.at("community_id") == 4);
  CHECK(json.at("institution_name") == "Institute");
  CHECK(json.at("weighted_degree") == 12);
  CHECK(json.at("articles") ==
        Json::array(
            {{{"id", "W1"}, {"title", "Publication W1"}, {"year", 2025}},
             {{"id", "W2"}, {"title", "Publication W2"}, {"year", 2025}}}));
}

TEST_CASE(
    "author card preserves missing optional fields and an empty article list") {
  FakeAuthors authors;
  FakeGraph graph;
  FakeCommunities communities;
  AuthorCard card{};
  card.author = MakeAuthor(7, "Anna");
  authors.card_result = card;
  schools::service::QueryService query{authors, graph, communities};

  const auto result = query.GetAuthorCardJson(7);

  REQUIRE(result.has_value());
  const Json json = Json::parse(*result);
  CHECK(json.at("community_id").is_null());
  CHECK(json.at("institution_name").is_null());
  CHECK(json.at("articles") == Json::array());
}

TEST_CASE("query lists serialize empty repository results as JSON arrays") {
  FakeAuthors authors;
  FakeGraph graph;
  FakeCommunities communities;
  schools::service::QueryService query{authors, graph, communities};
  Result<std::string> result;
  SECTION("authors") { result = query.ListAuthorsJson(); }
  SECTION("search") { result = query.SearchAuthorsJson("unknown author"); }
  SECTION("edges") { result = query.ListEdgesJson(); }
  SECTION("communities") { result = query.ListCommunitiesJson("bigclam"); }
  SECTION("community topics") {
    result = query.ListCommunityTopicsJson("bigclam", 4);
  }
  SECTION("all topics") { result = query.ListAllTopicsJson(); }
  SECTION("metadata") { result = query.ListClusterMetadataJson("leiden"); }
  SECTION("clusters by topic") {
    result = query.ListClustersByTopicJson("bigclam", "T1");
  }

  REQUIRE(result.has_value());
  CHECK(Json::parse(*result) == Json::array());
}

TEST_CASE("empty full graph contains arrays and the requested algorithm") {
  FakeAuthors authors;
  FakeGraph graph;
  FakeCommunities communities;
  schools::service::QueryService query{authors, graph, communities};

  const auto result = query.GetGraphJson("bigclam");

  REQUIRE(result.has_value());
  CHECK(Json::parse(*result) == Json{{"algorithm", "bigclam"},
                                     {"nodes", Json::array()},
                                     {"links", Json::array()}});
}

TEST_CASE("query methods propagate errors from each repository operation") {
  FakeAuthors authors;
  FakeGraph graph;
  FakeCommunities communities;
  schools::service::QueryService query{authors, graph, communities};
  const schools::Error error{.code = Errc::kDatabase, .message = "read failed"};
  Result<std::string> result;
  SECTION("author list") {
    authors.list_result = std::unexpected(error);
    result = query.ListAuthorsJson();
  }
  SECTION("author card") {
    authors.card_result = std::unexpected(error);
    result = query.GetAuthorCardJson(7);
  }
  SECTION("edge list") {
    graph.edges_result = std::unexpected(error);
    result = query.ListEdgesJson();
  }
  SECTION("full graph") {
    graph.graph_result = std::unexpected(error);
    result = query.GetGraphJson("bigclam");
  }
  SECTION("neighborhood") {
    graph.graph_result = std::unexpected(error);
    result = query.GetNeighborhoodJson("bigclam", 7, 1, 100);
  }
  SECTION("communities") {
    communities.communities_result = std::unexpected(error);
    result = query.ListCommunitiesJson("leiden");
  }
  SECTION("community topics") {
    communities.topics_result = std::unexpected(error);
    result = query.ListCommunityTopicsJson("bigclam", 4);
  }
  SECTION("all topics") {
    communities.all_topics_result = std::unexpected(error);
    result = query.ListAllTopicsJson();
  }
  SECTION("metadata") {
    communities.metadata_result = std::unexpected(error);
    result = query.ListClusterMetadataJson("leiden");
  }
  SECTION("clusters by topic") {
    communities.clusters_result = std::unexpected(error);
    result = query.ListClustersByTopicJson("bigclam", "T1");
  }
  SECTION("cluster content") {
    communities.content_result = std::unexpected(error);
    result = query.GetClusterContentJson("bigclam", 4);
  }

  REQUIRE(!result.has_value());
  CHECK(result.error().code == error.code);
  CHECK(result.error().message == error.message);
}

GraphData NeighborhoodGraph() {
  return {.nodes = {MakeAuthor(1, "Anna"), MakeAuthor(2, "Boris"),
                    MakeAuthor(3, "Clara"), MakeAuthor(4, "David"),
                    MakeAuthor(5, "Eva"), MakeAuthor(6, "Isolated")},
          .links = {{.source = 1, .target = 2, .weight = 2},
                    {.source = 1, .target = 3, .weight = 3},
                    {.source = 2, .target = 3, .weight = 1},
                    {.source = 3, .target = 4, .weight = 1},
                    {.source = 4, .target = 5, .weight = 1}},
          .memberships = {{.author_id = 1, .community_id = 10},
                          {.author_id = 1, .community_id = 11},
                          {.author_id = 2, .community_id = 10},
                          {.author_id = 4, .community_id = 12},
                          {.author_id = 5, .community_id = 13},
                          {.author_id = 6, .community_id = 20}}};
}

TEST_CASE("cluster queries forward filters and serialize authors and topics") {
  FakeAuthors authors;
  FakeGraph graph;
  FakeCommunities communities;
  const std::vector<schools::domain::AuthorInCluster> members{
      {.author_id = 7, .openalex_id = "A7", .name = "Anna"}};
  communities.clusters_result = std::vector<ClusterByTopic>{
      {.community_id = 4, .member_count = 1, .authors = members}};
  communities.content_result = ClusterContent{
      .community_id = 4,
      .member_count = 1,
      .authors = members,
      .topics = {
          {.topic_id = "T1", .topic_name = "Vision", .article_count = 2}}};
  schools::service::QueryService query{authors, graph, communities};
  Result<std::string> result;
  Json json;
  SECTION("clusters by topic") {
    result = query.ListClustersByTopicJson("bigclam", "T1");
    REQUIRE(result.has_value());
    const Json clusters = Json::parse(*result);
    REQUIRE(clusters.size() == 1);
    json = clusters.at(0);
    CHECK(communities.last_topic_id == "T1");
  }
  SECTION("cluster content") {
    result = query.GetClusterContentJson("bigclam", 4);
    REQUIRE(result.has_value());
    json = Json::parse(*result);
    CHECK(communities.last_community_id == 4);
    CHECK(json.at("topics") == Json::array({{{"topic_id", "T1"},
                                             {"topic_name", "Vision"},
                                             {"article_count", 2}}}));
  }

  CHECK(communities.last_algorithm == "bigclam");
  CHECK(json.at("community_id") == 4);
  CHECK(json.at("member_count") == 1);
  CHECK(json.at("authors") ==
        Json::array(
            {{{"author_id", 7}, {"openalex_id", "A7"}, {"name", "Anna"}}}));
}

std::set<std::string> CheckNeighborhood(const Json& json) {
  const std::map<std::string, std::set<std::int32_t>> expected_memberships{
      {"1", {10, 11}}, {"2", {10}}, {"3", {}},
      {"4", {12}},     {"5", {13}}, {"6", {20}}};
  std::set<std::string> nodes;
  for (const auto& node : json.at("nodes")) {
    REQUIRE(node.at("id").is_string());
    const auto id = node.at("id").get<std::string>();
    CHECK(nodes.insert(id).second);
    std::set<std::int32_t> memberships;
    for (const auto& membership : node.at("communities")) {
      CHECK(
          memberships.insert(membership.at("community_id").get<std::int32_t>())
              .second);
    }
    REQUIRE(expected_memberships.contains(id));
    CHECK(memberships == expected_memberships.at(id));
  }
  for (const auto& link : json.at("links")) {
    CHECK(nodes.contains(link.at("source").get<std::string>()));
    CHECK(nodes.contains(link.at("target").get<std::string>()));
  }
  return nodes;
}

TEST_CASE("successful neighborhood respects depth and keeps all memberships") {
  FakeAuthors authors;
  FakeGraph graph;
  FakeCommunities communities;
  graph.graph_result = NeighborhoodGraph();
  schools::service::QueryService query{authors, graph, communities};
  int depth = 0;
  std::set<std::string> expected_nodes;
  std::size_t expected_edges = 0;
  SECTION("depth zero") { expected_nodes = {"1"}; }
  SECTION("depth one includes edges between neighbors") {
    depth = 1;
    expected_nodes = {"1", "2", "3"};
    expected_edges = 3;
  }
  SECTION("depth two") {
    depth = 2;
    expected_nodes = {"1", "2", "3", "4"};
    expected_edges = 4;
  }
  SECTION("depth three excludes disconnected authors") {
    depth = 3;
    expected_nodes = {"1", "2", "3", "4", "5"};
    expected_edges = 5;
  }

  const auto result = query.GetNeighborhoodJson("bigclam", 1, depth, 100);

  REQUIRE(result.has_value());
  CHECK(graph.graph_calls == 1);
  CHECK(graph.last_algorithm == "bigclam");
  const Json json = Json::parse(*result);
  CHECK(json.at("algorithm") == "bigclam");
  CHECK(CheckNeighborhood(json) == expected_nodes);
  CHECK(json.at("links").size() == expected_edges);
  if (depth == 1) {
    std::set<std::tuple<std::string, std::string, std::int64_t>> links;
    for (const auto& link : json.at("links")) {
      links.emplace(link.at("source").get<std::string>(),
                    link.at("target").get<std::string>(),
                    link.at("weight").get<std::int64_t>());
    }
    CHECK(links == std::set<std::tuple<std::string, std::string, std::int64_t>>{
                       {"1", "2", 2}, {"1", "3", 3}, {"2", "3", 1}});
  }
}

TEST_CASE(
    "neighborhood cap keeps the root and consistent edges and memberships") {
  FakeAuthors authors;
  FakeGraph graph;
  FakeCommunities communities;
  graph.graph_result = NeighborhoodGraph();
  schools::service::QueryService query{authors, graph, communities};
  std::size_t cap = 1;
  SECTION("root only") {}
  SECTION("root and one neighbor") { cap = 2; }

  const auto result = query.GetNeighborhoodJson("bigclam", 1, 3, cap);

  REQUIRE(result.has_value());
  const Json json = Json::parse(*result);
  const auto nodes = CheckNeighborhood(json);
  CHECK(nodes.size() == cap);
  CHECK(nodes.contains("1"));
  CHECK(json.at("links").size() == cap - 1);
}

TEST_CASE("isolated author has a valid neighborhood without links") {
  FakeAuthors authors;
  FakeGraph graph;
  FakeCommunities communities;
  graph.graph_result = NeighborhoodGraph();
  schools::service::QueryService query{authors, graph, communities};

  const auto result = query.GetNeighborhoodJson("bigclam", 6, 3, 100);

  REQUIRE(result.has_value());
  const Json json = Json::parse(*result);
  CHECK(CheckNeighborhood(json) == std::set<std::string>{"6"});
  CHECK(json.at("links") == Json::array());
}

TEST_CASE("cluster neighborhood passes scope and serializes the graph") {
  FakeAuthors authors;
  FakeGraph graph;
  FakeCommunities communities;
  graph.graph_result = NeighborhoodGraph();
  schools::service::QueryService query{authors, graph, communities};

  const auto result =
      query.GetClusterNeighborhoodJson("leiden", 4, 2, 250);

  REQUIRE(result.has_value());
  CHECK(graph.graph_calls == 1);
  CHECK(graph.last_algorithm == "leiden");
  CHECK(graph.last_community_id == 4);
  CHECK(graph.last_depth == 2);
  CHECK(graph.last_cap == 250);
  CHECK(Json::parse(*result).at("algorithm") == "leiden");
}

TEST_CASE("cluster neighborhood rejects invalid parameters") {
  FakeAuthors authors;
  FakeGraph graph;
  FakeCommunities communities;
  schools::service::QueryService query{authors, graph, communities};

  std::string_view algorithm = "leiden";
  std::int32_t community_id = 4;
  int depth = 1;
  std::size_t cap = 500;
  SECTION("unknown algorithm") { algorithm = "unknown"; }
  SECTION("negative community ID") { community_id = -1; }
  SECTION("negative depth") { depth = -1; }
  SECTION("zero cap") { cap = 0; }
  SECTION("cap above maximum") { cap = 3001; }

  const auto result = query.GetClusterNeighborhoodJson(
      algorithm, community_id, depth, cap);

  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().code == Errc::kInvalidArgument);
  CHECK(graph.graph_calls == 0);
}

TEST_CASE("cluster neighborhood reports missing community") {
  FakeAuthors authors;
  FakeGraph graph;
  FakeCommunities communities;
  schools::service::QueryService query{authors, graph, communities};

  const auto result =
      query.GetClusterNeighborhoodJson("graphchi", 99, 1, 500);

  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().code == Errc::kNotFound);
}

}  // namespace
