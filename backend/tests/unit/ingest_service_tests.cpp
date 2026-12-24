#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cstdlib>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>
#include <unordered_set>
#include <httplib.h>
#include <zlib.h>
#include <iterator>
#include <thread>
#include <unordered_map>

#include "common/config.hpp"
#include "common/error.hpp"
#include "domain/models.hpp"
#include "openalex/snapshot_manifest.hpp"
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
  Status save_result;
  std::vector<Author> authors;
  std::vector<Edge> edges;
  std::vector<Article> articles;
  std::vector<AuthorArticle> links;
  std::string release_date;
  double download_percent{0.0};
  std::size_t workers{};
  std::vector<Membership> snapshot_leiden;
  std::vector<Membership> snapshot_bigclam;
  std::vector<CommunityTopic> snapshot_leiden_topics;
  std::vector<CommunityTopic> snapshot_bigclam_topics;
  Result<IngestResult> graphchi_result{IngestResult{}};
  Result<schools::domain::SnapshotImportResult> streamed_snapshot{
      schools::domain::SnapshotImportResult{}};
  schools::graph::GraphChiOptions graphchi_options{};

  Result<IngestResult> ClusterGraphChi(
      const schools::graph::GraphChiOptions& options) {
    calls.emplace_back("cluster_graphchi");
    graphchi_options = options;
    return graphchi_result;
  }

  Result<schools::domain::SnapshotImportResult> ReplaceGraphFromSnapshot(
       const schools::openalex::SnapshotSelection& selection,
    std::span<const std::filesystem::path> local_files,
    bool filter_russian_authors,
    const std::unordered_set<std::string>& russian_author_ids,
    double input_percent,
    const schools::graph::GraphChiOptions& options,
    std::size_t worker_count) {
  workers = worker_count;
  calls.emplace_back("stream_snapshot");
  release_date = selection.release_date;
  download_percent = input_percent;
  graphchi_options = options;
  return streamed_snapshot;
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
  Status PublishSnapshot(std::string_view input_release_date,
                         double input_percent,
                         std::span<const Author> input_authors,
                         std::span<const Edge> input_edges,
                         std::span<const Article> input_articles,
                         std::span<const AuthorArticle> input_links,
                         std::span<const Membership> leiden,
                         std::span<const CommunityTopic> leiden_topics,
                         std::span<const Membership> bigclam,
                         std::span<const CommunityTopic> bigclam_topics,
                         const schools::graph::GraphChiOptions& options,
                         schools::Algorithms) {
    graphchi_options = options;
    calls.emplace_back("publish_snapshot");
    release_date = input_release_date;
    download_percent = input_percent;
    authors.assign(input_authors.begin(), input_authors.end());
    edges.assign(input_edges.begin(), input_edges.end());
    articles.assign(input_articles.begin(), input_articles.end());
    links.assign(input_links.begin(), input_links.end());
    snapshot_leiden.assign(leiden.begin(), leiden.end());
    snapshot_bigclam.assign(bigclam.begin(), bigclam.end());
    snapshot_leiden_topics.assign(leiden_topics.begin(), leiden_topics.end());
    snapshot_bigclam_topics.assign(bigclam_topics.begin(),
                                   bigclam_topics.end());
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

  Result<std::vector<Edge>> ListEdges(std::size_t) {
    calls.emplace_back("list_edges");
    return edges;
  }
  Result<std::vector<ArticleTopicInput>> GetArticleTopicInputs() {
    calls.emplace_back("list_articles");
    return articles;
  }
  Result<GraphData> GetGraph(std::string_view, schools::domain::GraphScope) {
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
      std::string_view /*algorithm*/, std::string_view /*topic_id*/,
      const schools::domain::ClusterTopicFilters& /*filters*/) {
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
  work.abstract = "Computer vision for medical images";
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
    static std::atomic<unsigned int> next_directory{0};
    snapshot_storage_dir =
        std::filesystem::temp_directory_path() /
        ("science-schools-ingest-test-" + std::to_string(getpid()) + "-" +
         std::to_string(next_directory.fetch_add(1)));
    config.snapshot_storage_dir = snapshot_storage_dir.string();
    config.bigclam_communities = 1;
    config.pipeline_parallelism = 2;
  }

  ~Fixture() {
    std::error_code ignored;
    std::filesystem::remove_all(snapshot_storage_dir, ignored);
  }

  schools::Config config{};
  std::filesystem::path snapshot_storage_dir;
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

class ScopedEnvironmentVariable {
 public:
  ScopedEnvironmentVariable(std::string name, std::string value)
      : name_{std::move(name)} {
    if (const char* previous = std::getenv(name_.c_str())) {
      previous_ = previous;
    }
    setenv(name_.c_str(), value.c_str(), 1);
  }

  ~ScopedEnvironmentVariable() {
    if (previous_) {
      setenv(name_.c_str(), previous_->c_str(), 1);
    } else {
      unsetenv(name_.c_str());
    }
  }

 private:
  std::string name_;
  std::optional<std::string> previous_;
};

TEST_CASE("configuration accepts an empty pipeline algorithm list") {
  const auto config_path = std::filesystem::temp_directory_path() /
      ("science-schools-config-test-" + std::to_string(getpid()) + ".json");
  const auto cleanup = [&config_path](const std::filesystem::path*) {
    std::error_code error;
    std::filesystem::remove(config_path, error);
  };
  const std::unique_ptr<const std::filesystem::path, decltype(cleanup)> owner{
      &config_path, cleanup};
  {
    std::ofstream file{config_path};
    REQUIRE(file);
    file << R"json({
      "db_pool_size": 8,
      "log_level": "info",
      "show_timer_logs": false,
      "backend_host": "127.0.0.1",
      "backend_port": 8080,
      "frontend_port": "5173",
      "ingest_max_authors": 100,
      "ingest_author_page_size": 20,
      "ingest_work_page_size": 20,
      "ingest_work_pages": 1,
      "ingest_work_batch_size": 20,
      "ingest_concurrency": 1,
      "ingestion": {"source": "database"},
      "pipeline": {"algorithms": []},
      "bigclam_communities": 1,
      "openalex_rps": 1.0,
      "openalex_max_retries": 1
    })json";
  }
  ScopedEnvironmentVariable connection{
      "ConnectionStrings__DefaultConnection", "host=127.0.0.1"};
  ScopedEnvironmentVariable config{"CONFIG_PATH", config_path.string()};

  const auto loaded = schools::Config::Load();

  REQUIRE(loaded);
  CHECK_FALSE(loaded->algorithms.leiden);
  CHECK_FALSE(loaded->algorithms.bigclam);
  CHECK_FALSE(loaded->algorithms.graphchi);
}

std::string GzipCompress(const std::string& input) {
  z_stream stream{};
  REQUIRE(deflateInit2(&stream, Z_DEFAULT_COMPRESSION, Z_DEFLATED,
                      MAX_WBITS + 16, 8, Z_DEFAULT_STRATEGY) == Z_OK);

  std::string output;
  output.resize(deflateBound(
      &stream, static_cast<uLong>(input.size())));

  stream.next_in = reinterpret_cast<Bytef*>(
      const_cast<char*>(input.data()));
  stream.avail_in = static_cast<uInt>(input.size());
  stream.next_out = reinterpret_cast<Bytef*>(output.data());
  stream.avail_out = static_cast<uInt>(output.size());

  const int result = deflate(&stream, Z_FINISH);
  REQUIRE(result == Z_STREAM_END);

  output.resize(stream.total_out);
  deflateEnd(&stream);
  return output;
}

class LocalSnapshotHttpServer {
 public:
    explicit LocalSnapshotHttpServer(
      const std::vector<std::pair<std::string, std::string>>& files,
      const std::vector<std::string>& failing_paths = {}) {
    for (const auto& [path, jsonl] : files) {
      files_[path] = GzipCompress(jsonl);
      const auto body = files_[path];

      server_.Get(path, [body](const httplib::Request&,
                               httplib::Response& response) {
        response.set_content(body, "application/gzip");
      });
    }

    for (const auto& path : failing_paths) {
      server_.Get(path, [](const httplib::Request&,
                           httplib::Response& response) {
        response.status = 404;
        response.set_content("not found", "text/plain");
      });
    }

    const int port = server_.bind_to_any_port("127.0.0.1");
    REQUIRE(port > 0);

    base_url_ = "http://127.0.0.1:" + std::to_string(port);
    listener_ = std::jthread([this] {
      server_.listen_after_bind();
    });
    server_.wait_until_ready();
  }

  ~LocalSnapshotHttpServer() {
    server_.stop();
  }

  std::string Url(const std::string& path) const {
    return base_url_ + path;
  }

  std::size_t ContentLength(const std::string& path) const {
    return files_.at(path).size();
  }

 private:
  httplib::Server server_;
  std::jthread listener_;
  std::string base_url_;
  std::unordered_map<std::string, std::string> files_;
};

struct TemporarySnapshotStorage {
  TemporarySnapshotStorage() {
    static std::atomic<unsigned int> next_id{0};
    path = std::filesystem::temp_directory_path() /
           ("science-snapshot-storage-" + std::to_string(getpid()) + "-" +
            std::to_string(next_id.fetch_add(1)));
    std::filesystem::create_directories(path);
  }

  TemporarySnapshotStorage(const TemporarySnapshotStorage&) = delete;
  TemporarySnapshotStorage& operator=(const TemporarySnapshotStorage&) = delete;

  ~TemporarySnapshotStorage() {
    std::error_code ignored;
    std::filesystem::remove_all(path, ignored);
  }

  std::filesystem::path path;
};

TEST_CASE(
    "mixed ingest uses pairs for Leiden and BigCLAM without storing them") {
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
        std::vector<std::string>{"load_authors", "load_works",
                                 "save_graph", "save_leiden", "save_bigclam",
                                 "cluster_graphchi"});
  CHECK(fixture.repository.edges.empty());
  CHECK(fixture.repository.links.size() == 6);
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

TEST_CASE("ingest without GraphChi persists weighted coauthor pairs") {
  Fixture fixture;
  fixture.config.algorithms.graphchi = false;
  fixture.works->push_back(MakeWork("W2", {"A3", "A2", "A1"}));
  auto service = fixture.Service();

  REQUIRE(service.Run());
  REQUIRE(fixture.repository.edges.size() == 3);
  CHECK(fixture.repository.edges[0].source == 0);
  CHECK(fixture.repository.edges[0].target == 1);
  CHECK(fixture.repository.edges[0].weight == 2);
}

TEST_CASE("ingest creates every coauthor pair and consistent article links") {
  Fixture fixture;
  fixture.config.algorithms.graphchi = false;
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
  CHECK(fixture.repository.articles[0].abstract ==
        "Computer vision for medical images");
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
  CHECK(fixture.calls == std::vector<std::string>{"load_authors"});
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
  CHECK(fixture.calls == std::vector<std::string>{"load_authors", "load_works"});
}

TEST_CASE(
    "ingest retains a connected author's solo article without extra edges") {
  Fixture fixture;
  fixture.config.algorithms.graphchi = false;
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
  SECTION("load authors") {
    code = Errc::kNetwork;
    fixture.authors = schools::MakeError(code, "injected error");
    expected = {"load_authors"};
  }
  SECTION("load works") {
    code = Errc::kNetwork;
    fixture.works = schools::MakeError(code, "injected error");
    expected = {"load_authors", "load_works"};
  }
  SECTION("save graph") {
    code = Errc::kDatabase;
    fixture.repository.save_result = schools::MakeError(code, "injected error");
    expected = {"load_authors", "load_works", "save_graph"};
  }
  SECTION("save Leiden") {
    code = Errc::kDatabase;
    fixture.communities.leiden_result =
        schools::MakeError(code, "injected error");
    expected = {"load_authors", "load_works", "save_graph",
                "save_leiden"};
  }
  SECTION("save BigCLAM") {
    code = Errc::kDatabase;
    fixture.communities.bigclam_result =
        schools::MakeError(code, "injected error");
    expected = {"load_authors", "load_works",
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
                                                  "save_bigclam",
                                                  "cluster_graphchi"});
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
                                                  "save_bigclam",
                                                  "cluster_graphchi"});
}

TEST_CASE("database ingest skips all reads when no algorithms are selected") {
  Fixture fixture;
  fixture.config.algorithms = {false, false, false};
  auto service = fixture.Service();

  const auto result = service.RunFromDatabase();

  REQUIRE(result);
  CHECK(fixture.calls.empty());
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
  CHECK(fixture.calls == std::vector<std::string>{"load_authors",
                                                  "load_works", "save_graph",
                                                  "save_leiden"});
  CHECK(fixture.communities.bigclam_memberships.empty());
}

TEST_CASE("snapshot ingest publishes the prepared graph and both results once") {
  const std::string snapshot_json =
      R"json({"id":"W1","title":"Shared work","publication_year":2025,"authorships":[{"author":{"id":"A1","display_name":"Anna"}},{"author":{"id":"A2","display_name":"Boris"}},{"author":{"id":"A3","display_name":"Clara"}}],"topics":[{"id":"T1","display_name":"Vision","score":0.8}]})json";

  LocalSnapshotHttpServer server{{
      {"/snapshot", snapshot_json + "\n"},
  }};

  schools::openalex::SnapshotSelection selection{};
  selection.release_date = "2026-10-14";
  selection.files.push_back({
      .url = server.Url("/snapshot"),
      .content_length = server.ContentLength("/snapshot"),
  });
  selection.manifest_files = 1;

  TemporarySnapshotStorage snapshot_storage;

  Fixture fixture;
  fixture.config.filter_russian_authors = false;
  fixture.config.snapshot_storage_dir = snapshot_storage.path;
  fixture.config.snapshot_download_percent = 0.1;
  auto service = fixture.Service();
  const auto result = service.RunSnapshot(selection);

  REQUIRE(result.has_value());
  CHECK(result->authors == 3);
  CHECK(result->works == 1);
  CHECK(result->edges == 3);
  CHECK(fixture.calls == std::vector<std::string>{"publish_snapshot"});
  CHECK(fixture.repository.release_date == selection.release_date);
  CHECK(fixture.repository.download_percent == Catch::Approx(0.1));
  REQUIRE(fixture.repository.authors.size() == 3);
  CHECK(fixture.repository.edges.empty());
  REQUIRE(fixture.repository.articles.size() == 1);
  CHECK(fixture.repository.articles[0].openalex_id == "W1");
  CHECK(fixture.repository.links.size() == 3);
  CHECK_FALSE(fixture.repository.snapshot_leiden.empty());
  CHECK_FALSE(fixture.repository.snapshot_bigclam.empty());
  CHECK_FALSE(fixture.repository.snapshot_leiden_topics.empty());
  CHECK_FALSE(fixture.repository.snapshot_bigclam_topics.empty());
}

TEST_CASE("incomplete snapshot download never publishes partial data") {
  LocalSnapshotHttpServer server{{}, {"/invalid"}};

  schools::openalex::SnapshotSelection selection{};
  selection.release_date = "2026-10-14";
  selection.files.push_back({
      .url = server.Url("/invalid"),
      .content_length = 0,
  });
  selection.manifest_files = 1;

  TemporarySnapshotStorage snapshot_storage;

  Fixture fixture;
  fixture.config.filter_russian_authors = false;
  fixture.config.snapshot_storage_dir = snapshot_storage.path;
  auto service = fixture.Service();
  const auto result = service.RunSnapshot(selection);

  REQUIRE_FALSE(result.has_value());
  CHECK(result.error().code == Errc::kUnavailable);
  CHECK(fixture.calls.empty());
}

TEST_CASE("GraphChi-only database ingest skips in-memory graph reads and other algorithms") {
  Fixture fixture;
  fixture.config.algorithms = {false, false, true};
  fixture.config.pipeline_parallelism = 1;
  fixture.config.graphchi_memory_mb = 64;
  fixture.repository.graphchi_result = IngestResult{.authors = 42};
  auto service = fixture.Service();

  const auto result = service.RunFromDatabase();

  REQUIRE(result.has_value());
  CHECK(result->authors == 42);
  CHECK(fixture.calls == std::vector<std::string>{"cluster_graphchi"});
  CHECK(fixture.repository.graphchi_options.threads == 1);
  CHECK(fixture.repository.graphchi_options.memory_mb == 64);
  CHECK_FALSE(fixture.repository.graphchi_options.force_disk);
}

TEST_CASE("GraphChi-only snapshot uses the streaming import") {
  Fixture fixture;
  fixture.config.algorithms = {false, false, true};
  fixture.config.filter_russian_authors = false;
  fixture.config.ingestion_source = schools::IngestionSource::kSnapshot;
  fixture.config.ingest_concurrency = 16;
  fixture.config.snapshot_download_percent = 15.0;
  LocalSnapshotHttpServer server{{
    {"/first", "{}\n"},
    {"/second", "{}\n"},
  }};
  fixture.repository.streamed_snapshot = schools::domain::SnapshotImportResult{
      .graph = {.authors = 3, .works = 2, .edges = 3},
      .successful_files = 2, .imported_authors = 3};
  const schools::openalex::SnapshotSelection selection{
      .release_date = "2026-10-14", .files = {
            {.url = server.Url("/first"), .content_length = server.ContentLength("/first")},
            {.url = server.Url("/second"), .content_length = server.ContentLength("/second")},
        },
      .manifest_files = 2};
  auto service = fixture.Service();

  const auto result = service.RunSnapshot(selection);

  REQUIRE(result.has_value());
  CHECK(result->works == 2);
  CHECK(fixture.calls == std::vector<std::string>{"stream_snapshot"});
  CHECK(fixture.repository.release_date == selection.release_date);
  CHECK(fixture.repository.download_percent == 15.0);
  CHECK(fixture.repository.graphchi_options.force_disk);
  CHECK(fixture.repository.workers == 2);
}

TEST_CASE("snapshot reuse runs only the missing algorithm") {
  Fixture fixture;
  auto service = fixture.Service();
  const auto result = service.RunFromDatabase({true, false, false});
  REQUIRE(result);
  CHECK(fixture.calls == std::vector<std::string>{"list_edges", "list_articles", "save_leiden"});
}

TEST_CASE("API imports in memory and runs only the configured algorithm") {
  Fixture fixture;
  fixture.config.algorithms = {false, false, true};
  auto service = fixture.Service();
  REQUIRE(service.Run());
  CHECK(fixture.calls == std::vector<std::string>{"load_authors", "load_works",
                                                  "save_graph", "cluster_graphchi"});
  CHECK(fixture.repository.edges.empty());
  CHECK_FALSE(fixture.repository.links.empty());
  CHECK_FALSE(fixture.repository.graphchi_options.force_disk);
}

}  // namespace
