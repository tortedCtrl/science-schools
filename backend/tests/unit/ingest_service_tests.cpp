#include <algorithm>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <limits>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common/config.hpp"
#include "common/error.hpp"
#include "domain/models.hpp"
#include "service/ingest_service.hpp"

namespace {

using schools::Errc;
using schools::Result;
using schools::Status;
using schools::domain::Article;
using schools::domain::ArticleTopic;
using schools::domain::ArticleTopicInput;
using schools::domain::Author;
using schools::domain::AuthorArticle;
using schools::domain::ClusterByTopic;
using schools::domain::ClusterContent;
using schools::domain::ClusterMetadata;
using schools::domain::CommunityAlgorithm;
using schools::domain::CommunitySummary;
using schools::domain::CommunityTopic;
using schools::domain::Edge;
using schools::domain::GraphData;
using schools::domain::IngestResult;
using schools::domain::Membership;
using schools::domain::TopicInfo;
using schools::domain::Work;

struct FakeIngestRepository {
  explicit FakeIngestRepository(std::vector<std::string>& events)
      : calls{events} {}

  std::vector<std::string>& calls;
  Status clear_result;
  Status save_result;
  std::vector<Author> authors;
  std::vector<Edge> edges;
  std::vector<Article> articles;
  std::vector<AuthorArticle> links;

  Status ClearImportData() {
    calls.emplace_back("clear");
    return clear_result;
  }
  Status SaveGraph(std::span<const Author> input_authors,
                   std::span<const Edge> input_edges,
                   std::span<const Article> input_articles,
                   std::span<const AuthorArticle> input_links) {
    calls.emplace_back("save_graph");
    authors.assign(input_authors.begin(), input_authors.end());
    edges.assign(input_edges.begin(), input_edges.end());
    articles.assign(input_articles.begin(), input_articles.end());
    links.assign(input_links.begin(), input_links.end());
    return save_result;
  }
};

struct FakeGraphRepository {
  explicit FakeGraphRepository(std::vector<std::string>& events)
      : calls{events} {}

  std::vector<std::string>& calls;
  Result<std::vector<Edge>> edges{std::vector<Edge>{}};
  Result<std::vector<ArticleTopicInput>> articles{
      std::vector<ArticleTopicInput>{}};

  Result<std::vector<Edge>> ListEdges() {
    calls.emplace_back("list_edges");
    return edges;
  }
  Result<std::vector<ArticleTopicInput>> GetArticleTopicInputs() {
    calls.emplace_back("list_articles");
    return articles;
  }
  Result<GraphData> GetGraph(std::string_view /*algorithm*/) {
    FAIL("ingest must not read the API graph");
    return GraphData{};
  }
};

struct FakeCommunities {
  explicit FakeCommunities(std::vector<std::string>& events) : calls{events} {}

  std::vector<std::string>& calls;
  Result<std::int64_t> leiden_result{11};
  Result<std::int64_t> bigclam_result{12};
  std::vector<Membership> leiden_memberships;
  std::vector<Membership> bigclam_memberships;
  std::vector<CommunityTopic> leiden_topics;
  std::vector<CommunityTopic> bigclam_topics;

  Result<std::int64_t> SaveLeidenResults(
      std::span<const Membership> memberships,
      std::span<const CommunityTopic> topics) {
    calls.emplace_back("save_leiden");
    leiden_memberships.assign(memberships.begin(), memberships.end());
    leiden_topics.assign(topics.begin(), topics.end());
    return leiden_result;
  }
  Result<std::int64_t> SaveBigClamResults(
      std::span<const Membership> memberships,
      std::span<const CommunityTopic> topics) {
    calls.emplace_back("save_bigclam");
    bigclam_memberships.assign(memberships.begin(), memberships.end());
    bigclam_topics.assign(topics.begin(), topics.end());
    return bigclam_result;
  }
  Result<std::vector<CommunitySummary>> ListCommunities(
      std::string_view /*algorithm*/) {
    FAIL("unexpected community query during ingest");
    return std::vector<CommunitySummary>{};
  }
  Result<std::vector<CommunityTopic>> ListCommunityTopics(
      std::string_view /*algorithm*/, std::int32_t /*community_id*/) {
    FAIL("unexpected community query during ingest");
    return std::vector<CommunityTopic>{};
  }
  Result<std::vector<TopicInfo>> ListAllTopics() {
    FAIL("unexpected community query during ingest");
    return std::vector<TopicInfo>{};
  }
  Result<std::vector<ClusterMetadata>> ListClusterMetadata(
      std::string_view /*algorithm*/) {
    FAIL("unexpected community query during ingest");
    return std::vector<ClusterMetadata>{};
  }
  Result<std::vector<ClusterByTopic>> ListClustersByTopic(
      std::string_view /*algorithm*/, std::string_view /*algorithm*/) {
    FAIL("unexpected community query during ingest");
    return std::vector<ClusterByTopic>{};
  }
  Result<ClusterContent> GetClusterContent(std::string_view /*algorithm*/,
                                           std::int32_t /*community_id*/) {
    FAIL("unexpected community query during ingest");
    return ClusterContent{};
  }
};

Work MakeWork(std::string id, std::vector<std::string> authors) {
  Work work{};
  work.openalex_id = std::move(id);
  work.title = "Shared publication";
  work.year = 2025;
  work.author_ids = std::move(authors);
  ArticleTopic topic{};
  topic.topic_id = "T1";
  topic.name = "Vision";
  topic.score = 0.8;
  work.topics.push_back(std::move(topic));
  return work;
}

struct Fixture {
  Fixture() {
    config.bigclam_communities = 1;
    config.pipeline_parallelism = 2;
  }

  schools::Config config{};
  std::vector<std::string> calls;
  FakeIngestRepository repository{calls};
  FakeGraphRepository graph{calls};
  FakeCommunities communities{calls};
  Result<std::vector<Author>> authors{std::vector<Author>{
      {.openalex_id = "A1", .name = "Anna", .institution_name = "Institute"},
      {.openalex_id = "A2", .name = "Boris", .institution_name = "Institute"},
      {.openalex_id = "A3", .name = "Clara", .institution_name = "Institute"}}};
  Result<std::vector<Work>> works{
      std::vector<Work>{MakeWork("W1", {"A1", "A2", "A3"})}};
  Result<std::vector<Author>> LoadAuthors() {
    calls.emplace_back("load_authors");
    return authors;
  }
  Result<std::vector<Work>> LoadWorks(std::span<const Author> input) {
    calls.emplace_back("load_works");
    REQUIRE(authors.has_value());
    REQUIRE(input.size() == authors->size());
    for (std::size_t index = 0; index < input.size(); ++index) {
      CHECK(input[index].openalex_id == (*authors)[index].openalex_id);
    }
    return works;
  }
  schools::service::IngestService Service() {
    return {config, repository, communities, graph, *this};
  }
};

void CheckError(const Result<IngestResult>& result, Errc code) {
  REQUIRE(!result.has_value());
  CHECK(result.error().code == code);
  CHECK(result.error().message == "injected error");
}

TEST_CASE(
    "ingest builds coauthorship weights and saves both algorithm results") {
  Fixture fixture;
  fixture.works->push_back(MakeWork("W2", {"A3", "A2", "A1"}));
  auto service = fixture.Service();

  const auto result = service.Run();

  REQUIRE(result.has_value());
  CHECK(result->authors == 3);
  CHECK(result->works == 2);
  CHECK(result->edges == 3);
  CHECK(result->articles == 2);
  CHECK(fixture.calls ==
        std::vector<std::string>{"clear", "load_authors", "load_works",
                                 "save_graph", "save_leiden", "save_bigclam"});
  REQUIRE(fixture.repository.edges.size() == 3);
  CHECK(fixture.repository.edges[0].source == 0);
  CHECK(fixture.repository.edges[0].target == 1);
  CHECK(fixture.repository.edges[0].weight == 2);
  for (const auto* memberships : {&fixture.communities.leiden_memberships,
                                  &fixture.communities.bigclam_memberships}) {
    REQUIRE(!memberships->empty());
    std::set<std::int32_t> covered;
    for (const auto& membership : *memberships) {
      CHECK(membership.author_id >= 0);
      CHECK(membership.author_id < 3);
      CHECK(membership.community_id >= 0);
      covered.insert(membership.author_id);
    }
    CHECK(covered == std::set<std::int32_t>{0, 1, 2});
  }
  REQUIRE(fixture.communities.leiden_topics.size() == 1);
  CHECK(fixture.communities.leiden_topics[0].algorithm ==
        CommunityAlgorithm::kLeiden);
  CHECK(fixture.communities.leiden_topics[0].community_id ==
        fixture.communities.leiden_memberships[0].community_id);
  CHECK(fixture.communities.leiden_topics[0].weight == Catch::Approx(1.6));
  REQUIRE(!fixture.communities.bigclam_topics.empty());
  CHECK(std::ranges::all_of(
      fixture.communities.bigclam_topics, [](const auto& topic) {
        return topic.algorithm == CommunityAlgorithm::kBigClam;
      }));
}

TEST_CASE("ingest creates every coauthor pair and consistent article links") {
  Fixture fixture;
  fixture.works = std::vector<Work>{MakeWork("W1", {"A1", "A2", "A3"})};
  auto service = fixture.Service();

  REQUIRE(service.Run().has_value());

  std::set<std::pair<std::int32_t, std::int32_t>> pairs;
  for (const auto& edge : fixture.repository.edges) {
    pairs.emplace(edge.source, edge.target);
    CHECK(edge.weight == 1);
  }
  CHECK(pairs == std::set<std::pair<std::int32_t, std::int32_t>>{
                     {0, 1}, {0, 2}, {1, 2}});
  REQUIRE(fixture.repository.articles.size() == 1);
  CHECK(fixture.repository.articles[0].openalex_id == "W1");
  CHECK(fixture.repository.articles[0].title == "Shared publication");
  CHECK(fixture.repository.articles[0].year == 2025);
  REQUIRE(fixture.repository.articles[0].topics.size() == 1);
  CHECK(fixture.repository.articles[0].topics[0].score == Catch::Approx(0.8));
  REQUIRE(fixture.repository.links.size() == 3);
  for (const auto& link : fixture.repository.links) {
    CHECK(link.article_id == "W1");
    REQUIRE(link.author_id >= 0);
    REQUIRE(static_cast<std::size_t>(link.author_id) <
            fixture.repository.authors.size());
    CHECK(fixture.repository.authors[link.author_id].openalex_id ==
          "A" + std::to_string(link.author_id + 1));
  }
}

TEST_CASE("ingest stops when the source has no authors") {
  Fixture fixture;
  fixture.authors = std::vector<Author>{};
  auto service = fixture.Service();

  const auto result = service.Run();

  REQUIRE(result.has_value());
  CHECK(result->authors == 0);
  CHECK(result->works == 0);
  CHECK(result->edges == 0);
  CHECK(result->articles == 0);
  CHECK(fixture.calls == std::vector<std::string>{"clear", "load_authors"});
}

TEST_CASE("ingest handles authors with no downloaded works") {
  Fixture fixture;
  fixture.works = std::vector<Work>{};
  auto service = fixture.Service();

  const auto result = service.Run();

  REQUIRE(result.has_value());
  CHECK(result->works == 0);
  CHECK(result->edges == 0);
  CHECK(result->articles == 0);
  CHECK(fixture.repository.edges.empty());
  CHECK(fixture.repository.articles.empty());
  CHECK(fixture.repository.links.empty());
  CHECK(fixture.calls ==
        std::vector<std::string>{"clear", "load_authors", "load_works",
                                 "save_graph", "save_leiden", "save_bigclam"});
}

TEST_CASE(
    "ingest retains a connected author's solo article without extra edges") {
  Fixture fixture;
  fixture.works->push_back(MakeWork("W2", {"A1"}));
  auto service = fixture.Service();

  const auto result = service.Run();

  REQUIRE(result.has_value());
  CHECK(result->works == 2);
  CHECK(result->articles == 2);
  REQUIRE(fixture.repository.edges.size() == 3);
  CHECK(fixture.repository.edges[0].weight == 1);
  CHECK(fixture.repository.links.size() == 4);
  CHECK(std::ranges::count_if(fixture.repository.links, [](const auto& link) {
          return link.article_id == "W2" && link.author_id == 0;
        }) == 1);
}

TEST_CASE("ingest propagates errors and stops subsequent operations") {
  Fixture fixture;
  std::vector<std::string> expected;
  Errc code = Errc::kInternal;
  SECTION("clear database") {
    code = Errc::kDatabase;
    fixture.repository.clear_result =
        schools::MakeError(code, "injected error");
    expected = {"clear"};
  }
  SECTION("load authors") {
    code = Errc::kNetwork;
    fixture.authors = schools::MakeError(code, "injected error");
    expected = {"clear", "load_authors"};
  }
  SECTION("load works") {
    code = Errc::kNetwork;
    fixture.works = schools::MakeError(code, "injected error");
    expected = {"clear", "load_authors", "load_works"};
  }
  SECTION("save graph") {
    code = Errc::kDatabase;
    fixture.repository.save_result = schools::MakeError(code, "injected error");
    expected = {"clear", "load_authors", "load_works", "save_graph"};
  }
  SECTION("save Leiden") {
    code = Errc::kDatabase;
    fixture.communities.leiden_result =
        schools::MakeError(code, "injected error");
    expected = {"clear", "load_authors", "load_works", "save_graph",
                "save_leiden"};
  }
  SECTION("save BigCLAM") {
    code = Errc::kDatabase;
    fixture.communities.bigclam_result =
        schools::MakeError(code, "injected error");
    expected = {"clear",      "load_authors", "load_works",
                "save_graph", "save_leiden",  "save_bigclam"};
  }
  auto service = fixture.Service();

  CheckError(service.Run(), code);
  CHECK(fixture.calls == expected);
}

TEST_CASE(
    "database ingest reuses stored edges and articles without downloading") {
  Fixture fixture;
  fixture.graph.edges =
      std::vector<Edge>{{.source = 0, .target = 1, .weight = 3},
                        {.source = 0, .target = 2, .weight = 3},
                        {.source = 1, .target = 2, .weight = 3}};
  ArticleTopicInput article{};
  article.article.openalex_id = "W1";
  article.author_ids = {0, 1, 2};
  fixture.graph.articles = std::vector<ArticleTopicInput>{article};
  auto service = fixture.Service();

  const auto result = service.RunFromDatabase();

  REQUIRE(result.has_value());
  CHECK(result->authors == 3);
  CHECK(result->edges == 3);
  CHECK(result->articles == 1);
  CHECK(result->works == 1);
  CHECK(fixture.calls == std::vector<std::string>{"list_edges", "list_articles",
                                                  "save_leiden",
                                                  "save_bigclam"});
}

TEST_CASE("database ingest propagates read errors before running algorithms") {
  Fixture fixture;
  std::vector<std::string> expected;
  SECTION("read edges") {
    fixture.graph.edges = schools::MakeError(Errc::kDatabase, "injected error");
    expected = {"list_edges"};
  }
  SECTION("read article topics") {
    fixture.graph.articles =
        schools::MakeError(Errc::kDatabase, "injected error");
    expected = {"list_edges", "list_articles"};
  }
  auto service = fixture.Service();

  CheckError(service.RunFromDatabase(), Errc::kDatabase);
  CHECK(fixture.calls == expected);
}

TEST_CASE("database ingest handles empty data using production algorithms") {
  Fixture fixture;
  schools::service::IngestService service{fixture.config, fixture.repository,
                                          fixture.communities, fixture.graph,
                                          fixture};

  const auto result = service.RunFromDatabase();

  REQUIRE(result.has_value());
  CHECK(result->authors == 0);
  CHECK(result->edges == 0);
  CHECK(result->communities == 0);
  CHECK(fixture.communities.leiden_memberships.empty());
  CHECK(fixture.communities.bigclam_memberships.empty());
  CHECK(fixture.calls == std::vector<std::string>{"list_edges", "list_articles",
                                                  "save_leiden",
                                                  "save_bigclam"});
}

TEST_CASE("database ingest rejects an edge outside the Leiden weight range") {
  Fixture fixture;
  fixture.graph.edges = std::vector<Edge>{
      {.source = 0,
       .target = 1,
       .weight =
           static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::max()) +
           1}};
  schools::service::IngestService service{fixture.config, fixture.repository,
                                          fixture.communities, fixture.graph,
                                          fixture};

  const auto result = service.RunFromDatabase();

  REQUIRE(!result.has_value());
  CHECK(result.error().code == Errc::kInvalidArgument);
  CHECK(fixture.calls ==
        std::vector<std::string>{"list_edges", "list_articles"});
}

TEST_CASE(
    "ingest stops before saving BigCLAM when its parameters are invalid") {
  Fixture fixture;
  fixture.config.bigclam_communities = 0;
  auto service = fixture.Service();

  const auto result = service.Run();

  REQUIRE(!result.has_value());
  CHECK(result.error().code == Errc::kInvalidArgument);
  CHECK(fixture.calls == std::vector<std::string>{"clear", "load_authors",
                                                  "load_works", "save_graph",
                                                  "save_leiden"});
  CHECK(fixture.communities.bigclam_memberships.empty());
}

}  // namespace
