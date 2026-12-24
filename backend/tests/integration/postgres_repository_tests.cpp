#include <httplib.h>
#include <soci/soci.h>
#include <zlib.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <future>
#include <thread>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <system_error>
#include <iostream>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <unordered_set>
#include <fstream>
#include <iterator>

#include "service/ingest_service.hpp"
#include "common/error.hpp"
#include "domain/models.hpp"
#include "openalex/snapshot_reader.hpp"
#include "repository/article_search_repository.hpp"
#include "repository/author_repository.hpp"
#include "repository/bulk_insert.hpp"
#include "repository/community_repository.hpp"
#include "repository/database.hpp"
#include "repository/graph_repository.hpp"
#include "repository/ingest_repository.hpp"
#include "repository/schema.hpp"

namespace {

using schools::Errc;
using schools::domain::Article;
using schools::domain::ArticleTopic;
using schools::domain::Author;
using schools::domain::AuthorArticle;
using schools::domain::CommunityTopic;
using schools::domain::Edge;
using schools::domain::Membership;

template <typename T>
void RequireSuccess(const schools::Result<T>& result) {
  INFO((result.has_value() ? "" : result.error().message));
  REQUIRE(result.has_value());
}

// Every test owns a separate schema, including when CTest runs in parallel.
class TestSchema {
 public:
  TestSchema() {
    const char* connection = std::getenv("SCIENCE_TEST_DATABASE");
    if (connection == nullptr || *connection == '\0') {
      SKIP("Set SCIENCE_TEST_DATABASE to run PostgreSQL integration tests");
    }
    connection_ = connection;
    static std::atomic<unsigned int> next_schema{0};
    name_ = "science_test_" + std::to_string(getpid()) + "_" +
            std::to_string(next_schema.fetch_add(1));
    admin_.open(soci::postgresql, connection_);
    admin_ << "CREATE SCHEMA " + name_;
  }

  TestSchema(const TestSchema&) = delete;
  TestSchema& operator=(const TestSchema&) = delete;
  TestSchema(TestSchema&&) = delete;
  TestSchema& operator=(TestSchema&&) = delete;

  ~TestSchema() {
    try {
      admin_ << "DROP SCHEMA " + name_ + " CASCADE";
    } catch (const std::exception&) {
      std::cerr << "Could not remove test schema " << name_ << '\n';
    }
  }

  [[nodiscard]] const std::string& Connection() const { return connection_; }
  [[nodiscard]] const std::string& Name() const { return name_; }

 private:
  std::string connection_;
  std::string name_;
  soci::session admin_;
};

struct EmptySnapshotSource {
  schools::Result<std::vector<Author>> LoadAuthors() {
    return std::vector<Author>{};
  }

  schools::Result<std::vector<schools::domain::Work>> LoadWorks(
      std::span<const Author>) {
    return std::vector<schools::domain::Work>{};
  }
};

struct Fixture {
  TestSchema schema;
  schools::repository::Database database;
  schools::repository::IngestRepository ingest{database};
  schools::repository::AuthorRepository authors{database};
  schools::repository::GraphRepository graph{database};
  schools::repository::CommunityRepository communities{database};

  Fixture() {
    const auto opened = database.Open(schema.Connection(), 2);
    RequireSuccess(opened);
    // Hold both leases so every connection receives the same search_path.
    std::vector<std::unique_ptr<soci::session>> sessions;
    for (int index = 0; index < 2; ++index) {
      auto session = database.Acquire();
      RequireSuccess(session);
      **session << "SET search_path TO " + schema.Name();
      sessions.push_back(std::move(*session));
    }
    sessions.clear();
    const auto initialized = schools::repository::EnsureSchema(database);
    RequireSuccess(initialized);
  }

  void Execute(std::string_view statement) {
    auto session = database.Acquire();
    RequireSuccess(session);
    **session << std::string(statement);
  }

  std::int64_t Count(std::string_view table) {
    auto session = database.Acquire();
    RequireSuccess(session);
    std::int64_t count{0};
    **session << "SELECT COUNT(*) FROM " + std::string(table),
        soci::into(count);
    return count;
  }

  void Seed() {
    const std::vector<Author> input_authors{
        {.openalex_id = "A0", .name = "Anna", .institution_name = "Institute"},
        {.openalex_id = "A1", .name = "Boris", .institution_name = "Institute"},
        {.openalex_id = "A2", .name = "Clara", .institution_name = ""}};
    const std::vector<Edge> edges{{.source = 0, .target = 1, .weight = 3},
                                  {.source = 0, .target = 2, .weight = 1}};
    ArticleTopic vision{};
    vision.topic_id = "T1";
    vision.name = "Vision";
    vision.score = 0.8;
    vision.is_primary = true;
    vision.subfield = {.id = "S1", .name = "Artificial Intelligence"};
    vision.field = {.id = "F1", .name = "Computer Science"};
    vision.domain = {.id = "D1", .name = "Physical Sciences"};
    ArticleTopic biology{};
    biology.topic_id = "T2";
    biology.name = "Biology";
    biology.score = 0.2;
    const Article first{.openalex_id = "W1",
                        .title = "First publication",
                        .abstract = "Computer vision for medical images",
                        .year = 2020,
                        .topics = {vision, biology}};
    vision.score = 0.4;
    const Article second{.openalex_id = "W2",
                         .title = "Recent publication",
                         .year = 2025,
                         .topics = {vision}};
    const std::vector<Article> articles{first, second};
    const std::vector<AuthorArticle> links{
        {.author_id = 0, .article_id = "W1"},
        {.author_id = 1, .article_id = "W1"},
        {.author_id = 0, .article_id = "W2"},
        {.author_id = 2, .article_id = "W2"}};
    const auto saved = ingest.SaveGraph(input_authors, edges, articles, links);
    RequireSuccess(saved);
  }
};

std::vector<std::int32_t> AuthorIds(
    const std::vector<schools::domain::AuthorSummary>& authors) {
  std::vector<std::int32_t> ids;
  ids.reserve(authors.size());
  for (const auto& author : authors) {
    ids.push_back(author.id);
  }
  return ids;
}

TEST_CASE("empty PostgreSQL repositories return empty results",
          "[integration]") {
  Fixture fixture;
  const auto authors = fixture.authors.ListAuthors();
  const auto edges = fixture.graph.ListEdges();
  const auto graph = fixture.graph.GetGraph("bigclam");
  const auto inputs = fixture.graph.GetArticleTopicInputs();
  const auto communities = fixture.communities.ListCommunities("leiden");
  const auto topics = fixture.communities.ListAllTopics();
  const auto card = fixture.authors.GetAuthorCard(99);

  RequireSuccess(authors);
  CHECK(authors->empty());
  RequireSuccess(edges);
  CHECK(edges->empty());
  RequireSuccess(graph);
  CHECK(graph->nodes.empty());
  CHECK(graph->links.empty());
  CHECK(graph->memberships.empty());
  RequireSuccess(inputs);
  CHECK(inputs->empty());
  RequireSuccess(communities);
  CHECK(communities->empty());
  RequireSuccess(topics);
  CHECK(topics->empty());
  RequireSuccess(card);
  CHECK(!card->has_value());
}

TEST_CASE("snapshot publication replaces graph and algorithm results atomically",
          "[integration]") {
  Fixture fixture;
  fixture.Seed();
  const std::vector<Membership> old_memberships{
      {.author_id = 0, .community_id = 7}};
  RequireSuccess(fixture.communities.SaveLeidenResults(old_memberships, {}));
  RequireSuccess(fixture.communities.SaveBigClamResults(old_memberships, {}));

  const std::vector<Author> replacement{
      {.openalex_id = "A0", .name = "New author", .institution_name = ""}};
  const std::vector<Membership> new_memberships{
      {.author_id = 0, .community_id = 3}};
  const std::vector<AuthorArticle> invalid_links{
      {.author_id = 0, .article_id = "missing"}};
  const auto failed = fixture.ingest.PublishSnapshot(
      "2026-10-14", 0.1, replacement, {}, {}, invalid_links, new_memberships,
      {}, new_memberships, {});
  CHECK_FALSE(failed.has_value());
  CHECK(fixture.Count("authors") == 3);
  CHECK(fixture.Count("clustering_runs") == 2);
  auto date = fixture.ingest.GetPublishedSnapshotDate(0.1);
  RequireSuccess(date);
  CHECK_FALSE(date->has_value());

  RequireSuccess(fixture.ingest.PublishSnapshot("2026-10-14", 0.1, replacement,
                                                {}, {}, {}, new_memberships, {},
                                                new_memberships, {}));
  CHECK(fixture.Count("authors") == 1);
  CHECK(fixture.Count("clustering_runs") == 3);
  CHECK(fixture.Count("author_communities") == 2);
  date = fixture.ingest.GetPublishedSnapshotDate(0.1);
  RequireSuccess(date);
  CHECK(*date == std::optional<std::string>{"2026-10-14"});
  auto other_percent = fixture.ingest.GetPublishedSnapshotDate(0.2);
  RequireSuccess(other_percent);
  CHECK_FALSE(other_percent->has_value());
}

TEST_CASE("GraphChi parallel snapshot import discards partial files and preserves manifest order",
          "[integration]") {
  Fixture fixture;
  fixture.Seed();

  const auto directory =
      std::filesystem::temp_directory_path() / fixture.schema.Name();
  REQUIRE(std::filesystem::create_directory(directory));
  const auto cleanup = [&directory](const std::filesystem::path*) {
    std::error_code error{};
    std::filesystem::remove_all(directory, error);
  };
  const std::unique_ptr<const std::filesystem::path, decltype(cleanup)> owner{
      &directory, cleanup};
  const auto good = directory / "good.jsonl.gz";
  const auto broken = directory / "broken.jsonl.gz";
  const auto write_gzip = [](const std::filesystem::path& path,
                             const std::string& data) {
    auto* file = gzopen(path.c_str(), "wb");
    REQUIRE(file != nullptr);
    const int written = gzwrite(file, data.data(),
                                static_cast<unsigned int>(data.size()));
    const int closed = gzclose(file);
    REQUIRE(written == static_cast<int>(data.size()));
    REQUIRE(closed == Z_OK);
  };
  const std::string coauthored =
      R"json({"id":"W1","title":"Shared","abstract_inverted_index":{"Medical":[0],"images":[1]},"authorships":[{"author":{"id":"A1","display_name":"Alpha"}},{"author":{"id":"A2","display_name":"Beta"}}],"topics":[{"id":"T1","display_name":"Topic","score":0.8}]})json";
  const std::string second =
      R"json({"id":"W2","title":"Second","authorships":[{"author":{"id":"A1"}},{"author":{"id":"A2"}}]})json";
  const std::string solo =
      R"json({"id":"W3","title":"Solo","authorships":[{"author":{"id":"A3"}}]})json";
  write_gzip(good, coauthored + '\n' + second + '\n' + coauthored + '\n' + solo);
  write_gzip(broken, R"json({"id":"W1","title":")json" +
                         std::string(5 * 1024 * 1024, 'x') +
                         R"json("})json" + '\n' + second + "\n{invalid");
  std::atomic<std::uint64_t> received{};
  RequireSuccess(schools::openalex::StreamSnapshotWorksFile(
      "file://" + good.string(),
      [](schools::openalex::ParsedWork&&) { return schools::Status{}; }, &received));
  CHECK(received.load() == std::filesystem::file_size(good));

  schools::openalex::SnapshotSelection selection{
      .release_date = "2026-10-14",
      .files = {{.url = "file://" + broken.string()},
                {.url = "file://" + good.string()}},
      .manifest_files = 2};
  const std::vector<std::filesystem::path> local_files{
      broken,
      good,
  };
  const std::unordered_set<std::string> russian_author_ids{};

  const auto incomplete = fixture.ingest.ReplaceGraphFromSnapshot(
      selection, local_files, false, russian_author_ids, 1.0, {.threads = 1, .memory_mb = 32, .force_disk = true}, 2);
  REQUIRE_FALSE(incomplete);
  CHECK(incomplete.error().code == Errc::kUnavailable);
  CHECK(fixture.Count("authors") == 3);

  const auto duplicate = directory / "duplicate.jsonl.gz";
  write_gzip(duplicate, R"json({"id":"W1","title":"Later copy","authorships":[]})json");
  // Three files exercise reuse of the two download slots.
  const auto last = directory / "last.jsonl.gz";
  write_gzip(last, R"json({"id":"W4","title":"Last","authorships":[{"author":{"id":"A1"}},{"author":{"id":"A2"}}]})json");
  selection.files = {{.url = "file://" + good.string()},
                     {.url = "file://" + duplicate.string()},
                     {.url = "file://" + last.string()}};
  selection.manifest_files = selection.files.size();
  const std::vector<std::filesystem::path> published_files{
      good,
      duplicate,
      last,
  };
  const auto published = fixture.ingest.ReplaceGraphFromSnapshot(
      selection, published_files, false, russian_author_ids, 1.0, {.threads = 1, .memory_mb = 32, .force_disk = true}, 2);

  RequireSuccess(published);
  CHECK(published->successful_files == 3);
  CHECK(published->skipped_files == 0);
  CHECK(published->graph.works == 4);
  CHECK(published->graph.articles == 3);
  CHECK(fixture.Count("author_meta_articles WHERE abstract_text = 'Medical images'") == 1);
  CHECK(published->graph.authors == 2);
  CHECK(published->graph.edges == 6);
  CHECK(fixture.Count("coauthorship_edges") == 0);
  CHECK(published->graph.communities == 1);
  const auto graph = fixture.graph.GetGraph("graphchi");
  RequireSuccess(graph);
  REQUIRE(graph->links.size() == 1);
  CHECK(graph->links.front().weight == 3);
  CHECK(graph->nodes.front().weighted_degree == 3);
  const auto neighborhood = fixture.graph.GetGraph("graphchi", {0, 1, 2});
  RequireSuccess(neighborhood);
  CHECK(neighborhood->nodes.size() == 2);
  REQUIRE(neighborhood->links.size() == 1);
  CHECK(neighborhood->links.front().weight == 3);
  const auto edges = fixture.graph.ListEdges();
  RequireSuccess(edges);
  REQUIRE(edges->size() == 1);
  CHECK(edges->front().weight == 3);
  const auto card = fixture.authors.GetAuthorCard(0);
  RequireSuccess(card);
  REQUIRE(card->has_value());
  CHECK((*card)->author.weighted_degree == 3);
  REQUIRE(graph->memberships.size() == 2);
  CHECK(graph->memberships[0].community_id == graph->memberships[1].community_id);
  CHECK(fixture.Count("clustering_runs") == 1);
  const auto topics = fixture.communities.ListCommunityTopics(
      "graphchi", graph->memberships.front().community_id);
  RequireSuccess(topics);
  REQUIRE(topics->size() == 1);
  CHECK(topics->front().weight == Catch::Approx(0.8));
  CHECK(topics->front().article_count == 1);
  auto date = fixture.ingest.GetPublishedSnapshotDate(1.0);
  RequireSuccess(date);
  CHECK(*date == std::optional<std::string>{"2026-10-14"});
  const auto missing = fixture.ingest.MissingAlgorithms({});
  RequireSuccess(missing);
  CHECK(missing->leiden);
  CHECK(missing->bigclam);
  CHECK_FALSE(missing->graphchi);

  const auto resumed = fixture.ingest.ReplaceGraphFromSnapshot(
      selection, published_files, false, russian_author_ids, 1.0,
      {.threads = 1, .memory_mb = 32, .force_disk = true}, 2);
  RequireSuccess(resumed);
  CHECK(resumed->graph.authors == published->graph.authors);
  CHECK(resumed->graph.works == published->graph.works);
  CHECK(resumed->graph.edges == published->graph.edges);
  CHECK(resumed->graph.communities == published->graph.communities);
  CHECK(fixture.Count("clustering_runs") == 1);
}

TEST_CASE("GraphChi can start a third file while the first is still downloading",
          "[integration]") {
  Fixture fixture;

  const auto directory =
      std::filesystem::temp_directory_path() /
      (fixture.schema.Name() + "_download_test");

  const auto fixtures_dir = directory / "fixtures";
  const auto storage_dir = directory / "snapshot";

  REQUIRE(std::filesystem::create_directories(fixtures_dir));
  REQUIRE(std::filesystem::create_directories(storage_dir));

  const auto cleanup = [&directory](const std::filesystem::path*) {
    std::error_code error{};
    std::filesystem::remove_all(directory, error);
  };

  const std::unique_ptr<const std::filesystem::path, decltype(cleanup)>
      owner{&directory, cleanup};

  // Create actual gzip responses for the HTTP server.
  const auto write_gzip = [](const std::filesystem::path& path,
                             const std::string& data) {
    auto* file = gzopen(path.c_str(), "wb");
    REQUIRE(file != nullptr);

    const int written = gzwrite(
        file,
        data.data(),
        static_cast<unsigned int>(data.size()));

    const int closed = gzclose(file);

    REQUIRE(written == static_cast<int>(data.size()));
    REQUIRE(closed == Z_OK);
  };

  const auto read_binary = [](const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
      return std::string{};
    }

    return std::string{
        std::istreambuf_iterator<char>{input},
        std::istreambuf_iterator<char>{}};
  };

  const auto first_file = fixtures_dir / "first.jsonl.gz";
  const auto second_file = fixtures_dir / "second.jsonl.gz";
  const auto last_file = fixtures_dir / "last.jsonl.gz";

  write_gzip(
      first_file,
      R"json({"id":"W1","title":"Original","authorships":[{"author":{"id":"A1","display_name":"Alpha"}},{"author":{"id":"A2","display_name":"Beta"}}]})json");

  write_gzip(
      second_file,
      R"json({"id":"W1","title":"Duplicate","authorships":[]})json"
      "\n"
      R"json({"id":"W2","authorships":[{"author":{"id":"A1","display_name":"Later name"}}]})json");

  write_gzip(
      last_file,
      R"json({"id":"W3","authorships":[]})json");

  const std::string first_body = read_binary(first_file);
  const std::string second_body = read_binary(second_file);
  const std::string last_body = read_binary(last_file);

  REQUIRE_FALSE(first_body.empty());
  REQUIRE_FALSE(second_body.empty());
  REQUIRE_FALSE(last_body.empty());

  std::promise<void> first_started;
  std::promise<void> last_started;

  const auto first_started_future = first_started.get_future().share();
  const auto last_started_future = last_started.get_future().share();

  std::atomic<bool> overlapped{false};

  httplib::Server server;

  server.Get(
      "/first",
      [&](const httplib::Request&, httplib::Response& response) {
        first_started.set_value();

        const bool third_started =
            last_started_future.wait_for(std::chrono::seconds{10}) ==
            std::future_status::ready;

        overlapped.store(third_started);

        response.set_content(first_body, "application/gzip");
      });

  server.Get(
      "/second",
      [&](const httplib::Request&, httplib::Response& response) {
        // Do not let the second request finish before the first has started.
        if (first_started_future.wait_for(std::chrono::seconds{10}) !=
            std::future_status::ready) {
          response.status = 500;
          return;
        }

        response.set_content(second_body, "application/gzip");
      });

  server.Get(
      "/last",
      [&](const httplib::Request&, httplib::Response& response) {
        last_started.set_value();
        response.set_content(last_body, "application/gzip");
      });

  const int port = server.bind_to_any_port("127.0.0.1");
  REQUIRE(port > 0);

  std::jthread listener{[&] {
    server.listen_after_bind();
  }};

  server.wait_until_ready();

  const std::string base =
      "http://127.0.0.1:" + std::to_string(port);

  const schools::openalex::SnapshotSelection selection{
      .release_date = "2026-10-14",
      .files = {
          {.url = base + "/first"},
          {.url = base + "/second"},
          {.url = base + "/last"},
      },
      .manifest_files = 3};

  schools::Config config{};
  config.ingestion_source = schools::IngestionSource::kSnapshot;
  config.ingest_concurrency = 2;
  config.snapshot_storage_dir = storage_dir.string();
  config.snapshot_download_percent = 1.0;
  config.filter_russian_authors = false;

  config.algorithms.graphchi = true;
  config.algorithms.leiden = false;
  config.algorithms.bigclam = false;

  config.pipeline_parallelism = 1;
  config.graphchi_memory_mb = 32;

  EmptySnapshotSource source;

  schools::service::IngestService service{
      config,
      fixture.ingest,
      fixture.communities,
      fixture.graph,
      source};

  const auto published = service.RunSnapshot(selection);

  server.stop();

  RequireSuccess(published);

  CHECK(overlapped.load());

  CHECK(published->edges == 3);

  const auto graph = fixture.graph.GetGraph("graphchi");
  RequireSuccess(graph);

  REQUIRE(graph->nodes.size() == 2);
  CHECK(graph->nodes.front().name == "Alpha");
}

TEST_CASE("GraphChi exports multiple cursor batches and restores sparse author IDs",
          "[integration]") {
  Fixture fixture;
  fixture.Execute(R"sql(
      INSERT INTO authors (id, openalex_id, name)
      SELECT 2 * n, 'A' || n, 'Author ' || n
      FROM generate_series(1, 4102) AS n
      )sql");
  fixture.Execute(R"sql(
      INSERT INTO author_meta_articles (id, title) VALUES ('W1', 'A shared article')
      )sql");
  fixture.Execute(R"sql(
      INSERT INTO author_to_article (author_id, article_id)
      SELECT id, 'W1' FROM authors
      )sql");
  fixture.Execute("INSERT INTO authors (id, openalex_id, name) VALUES (1, 'Isolated', 'Isolated')");

  const auto clustered = fixture.ingest.ClusterGraphChi(
      {.threads = 1, .memory_mb = 32});

  RequireSuccess(clustered);
  CHECK(clustered->authors == 4102);
  CHECK(clustered->edges == 4102);
  CHECK(clustered->articles == 1);
  CHECK(fixture.Count("author_communities") == 4102);
  CHECK(fixture.Count("coauthorship_edges") == 0);
  const auto graph = fixture.graph.GetGraph("graphchi", {8204, 1, 2});
  RequireSuccess(graph);
  REQUIRE(graph->memberships.size() == 2);
  CHECK(graph->memberships.front().author_id == 2);
  CHECK(graph->memberships.back().author_id == 8204);
  REQUIRE(graph->nodes.size() == 2);
  CHECK(graph->nodes.front().weighted_degree == 4101);
  REQUIRE(graph->links.size() == 1);
  CHECK(graph->links.front().weight == 1);
}

TEST_CASE("PostgreSQL graph round trip preserves authors weights and articles",
          "[integration]") {
  Fixture fixture;
  fixture.Seed();
  fixture.Execute("UPDATE authors SET institution_name = NULL WHERE id = 2");

  const auto authors = fixture.authors.ListAuthors();
  const auto edges = fixture.graph.ListEdges();
  const auto graph = fixture.graph.GetGraph("leiden");
  const auto card = fixture.authors.GetAuthorCard(0);

  RequireSuccess(authors);
  REQUIRE(authors->size() == 3);
  CHECK(AuthorIds(*authors) == std::vector<std::int32_t>{0, 1, 2});
  CHECK(authors->at(0).openalex_id == "A0");
  CHECK(authors->at(0).name == "Anna");
  CHECK(authors->at(0).weighted_degree == 4);
  CHECK(authors->at(1).weighted_degree == 3);
  CHECK(authors->at(2).weighted_degree == 1);
  CHECK(!authors->at(2).institution_name.has_value());
  CHECK(!authors->at(0).community_id.has_value());
  RequireSuccess(edges);
  REQUIRE(edges->size() == 2);
  CHECK(edges->at(0).source == 0);
  CHECK(edges->at(0).target == 1);
  CHECK(edges->at(0).weight == 3);
  CHECK(edges->at(1).source == 0);
  CHECK(edges->at(1).target == 2);
  CHECK(edges->at(1).weight == 1);
  RequireSuccess(graph);
  CHECK(graph->nodes.size() == 3);
  CHECK(graph->links.size() == 2);
  CHECK(graph->memberships.empty());
  RequireSuccess(card);
  const auto& optional_card = *card;
  if (!optional_card.has_value()) {
    FAIL("Expected the stored author card");
    return;
  }
  const auto& author_card = optional_card.value();
  CHECK(author_card.author.openalex_id == "A0");
  REQUIRE(author_card.articles.size() == 2);
  CHECK(author_card.articles.at(0).openalex_id == "W2");
  CHECK(author_card.articles.at(0).year == 2025);
  CHECK(author_card.articles.at(1).openalex_id == "W1");
  CHECK(author_card.articles.at(1).title == "First publication");
  CHECK(author_card.articles.at(1).abstract ==
        "Computer vision for medical images");
  CHECK(author_card.articles.at(0).abstract.empty());
}

TEST_CASE("PostgreSQL article topic join does not multiply authors or topics",
          "[integration]") {
  Fixture fixture;
  fixture.Seed();

  const auto inputs = fixture.graph.GetArticleTopicInputs();
  const auto topics = fixture.communities.ListAllTopics();

  RequireSuccess(inputs);
  REQUIRE(inputs->size() == 2);
  const auto& first = inputs->at(0);
  CHECK(first.article.openalex_id == "W1");
  CHECK(first.author_ids == std::vector<std::int32_t>{0, 1});
  REQUIRE(first.article.topics.size() == 2);
  CHECK(first.article.topics.at(0).topic_id == "T1");
  CHECK(first.article.topics.at(0).score == Catch::Approx(0.8));
  CHECK(first.article.topics.at(1).topic_id == "T2");
  CHECK(first.article.topics.at(1).score == Catch::Approx(0.2));
  CHECK(inputs->at(1).author_ids == std::vector<std::int32_t>{0, 2});
  REQUIRE(inputs->at(1).article.topics.size() == 1);
  CHECK(inputs->at(1).article.topics.at(0).score == Catch::Approx(0.4));
  RequireSuccess(topics);
  REQUIRE(topics->size() == 2);
  CHECK(topics->at(0).topic_id == "T2");
  CHECK(topics->at(0).article_count == 1);
  CHECK(topics->at(1).topic_id == "T1");
  CHECK(topics->at(1).article_count == 2);

  auto session = fixture.database.Acquire();
  RequireSuccess(session);
  soci::row topic;
  **session
      << "SELECT is_primary::INTEGER, subfield_id, field_id, domain_id "
         "FROM article_topics WHERE article_id = 'W1' AND topic_id = 'T1'",
      soci::into(topic);
  CHECK(topic.get<std::int32_t>(0) == 1);
  CHECK(topic.get<std::string>(1) == "S1");
  CHECK(topic.get<std::string>(2) == "F1");
  CHECK(topic.get<std::string>(3) == "D1");
}

TEST_CASE("semantic index ranks nonblank passages and rejects stale embeddings",
          "[integration]") {
  Fixture fixture{};
  fixture.Seed();
  {
    auto first = fixture.database.Acquire();
    RequireSuccess(first);
    const auto path = "SET search_path TO " + fixture.schema.Name() + ", public";
    **first << path;
    fixture.Execute(path);
  }
  schools::repository::ArticleSearchRepository search{fixture.database};
  RequireSuccess(search.EnsureVectorIndex());
  RequireSuccess(search.EnsureVectorIndex());
  const auto pending = search.PendingPassages();
  RequireSuccess(pending);
  REQUIRE(pending->size() == 1);
  CHECK(pending->front().article_id == "W1");

  std::array<float, 384> query{};
  CHECK_FALSE(search.FindSimilarArticles(query, 1));
  query.front() = 1.0F;
  fixture.Execute("UPDATE author_meta_articles SET abstract_text = 'Changed' "
                  "WHERE id = 'W1'");
  RequireSuccess(search.StoreEmbedding(pending->front(), query));
  CHECK(fixture.Count("author_meta_articles WHERE embedding IS NOT NULL") == 0);

  fixture.Execute("UPDATE author_meta_articles SET abstract_text = 'Biology' "
                  "WHERE id = 'W2'");
  const auto passages = search.PendingPassages();
  RequireSuccess(passages);
  REQUIRE(passages->size() == 2);
  std::array<float, 384> other{};
  other.back() = 1.0F;
  for (const auto& passage : *passages) {
    RequireSuccess(search.StoreEmbedding(
        passage, passage.article_id == "W1" ? query : other));
  }
  const auto matches = search.FindSimilarArticles(query, 100);
  RequireSuccess(matches);
  REQUIRE(matches->size() == 2);
  CHECK(matches->front().abstract == "Changed");
  CHECK(matches->front().similarity == Catch::Approx(1.0));
  CHECK(matches->back().similarity == Catch::Approx(0.0));
  const auto limited = search.FindSimilarArticles(query, 1);
  RequireSuccess(limited);
  REQUIRE(limited->size() == 1);
  CHECK(limited->front().article_id == "W1");
  REQUIRE(limited->front().authors.size() == 2);
  CHECK(limited->front().authors.front().id == 0);
  CHECK(limited->front().authors.back().name == "Boris");
  REQUIRE(matches->back().authors.size() == 2);
  CHECK(matches->back().authors.back().name == "Clara");

  fixture.Execute("DELETE FROM author_to_article WHERE article_id = 'W1'");
  const auto orphan{search.FindSimilarArticles(query, 1)};
  RequireSuccess(orphan);
  REQUIRE(orphan->size() == 1);
  CHECK(orphan->front().authors.empty());
}

TEST_CASE("semantic article matches map to current Leiden and BigCLAM runs",
          "[integration]") {
  Fixture fixture;
  fixture.Seed();
  schools::repository::ArticleSearchRepository search{fixture.database};
  const std::vector<schools::repository::SimilarArticle> matches{
      {.article_id = "W1", .similarity = 0.9},
      {.article_id = "W2", .similarity = 0.8},
      {.article_id = "W1", .similarity = 0.7}};

  const std::vector<Membership> leiden{{.author_id = 0, .community_id = 7},
                                       {.author_id = 1, .community_id = 7},
                                       {.author_id = 2, .community_id = 8}};
  const std::vector<Membership> bigclam{{.author_id = 0, .community_id = 7},
                                        {.author_id = 0, .community_id = 8},
                                        {.author_id = 1, .community_id = 7},
                                        {.author_id = 2, .community_id = 8}};
  RequireSuccess(fixture.communities.SaveLeidenResults(leiden, {}));
  RequireSuccess(fixture.communities.SaveBigClamResults(bigclam, {}));

  const auto leiden_result = search.MapToCommunities(matches, "leiden");
  RequireSuccess(leiden_result);
  REQUIRE(leiden_result->size() == 2);
  CHECK(leiden_result->at(0).community_id == 7);
  CHECK(leiden_result->at(0).matched_author_ids ==
        std::vector<std::int32_t>{0, 1});
  CHECK(leiden_result->at(0).matched_article_count == 2);
  CHECK(leiden_result->at(1).community_id == 8);
  CHECK(leiden_result->at(1).matched_author_ids ==
        std::vector<std::int32_t>{2});
  CHECK(leiden_result->at(1).matched_article_count == 1);

  const auto bigclam_result = search.MapToCommunities(matches, "bigclam");
  RequireSuccess(bigclam_result);
  REQUIRE(bigclam_result->size() == 2);
  CHECK(bigclam_result->at(0).matched_author_ids ==
        std::vector<std::int32_t>{0, 1});
  CHECK(bigclam_result->at(1).matched_author_ids ==
        std::vector<std::int32_t>{0, 2});
  CHECK(bigclam_result->at(0).matched_article_count == 2);
  CHECK(bigclam_result->at(1).matched_article_count == 2);

  const std::vector<Membership> newer_leiden{
      {.author_id = 2, .community_id = 9}};
  RequireSuccess(fixture.communities.SaveLeidenResults(newer_leiden, {}));
  const auto latest = search.MapToCommunities(matches, "leiden");
  RequireSuccess(latest);
  REQUIRE(latest->size() == 1);
  CHECK(latest->front().community_id == 9);
  CHECK(latest->front().matched_author_ids == std::vector<std::int32_t>{2});
  CHECK(latest->front().matched_article_count == 1);
}

TEST_CASE(
    "PostgreSQL keeps overlapping memberships and independent algorithm runs",
    "[integration]") {
  Fixture fixture;
  fixture.Seed();
  const std::vector<Membership> leiden{{.author_id = 0, .community_id = 7},
                                       {.author_id = 1, .community_id = 7},
                                       {.author_id = 2, .community_id = 8}};
  const std::vector<Membership> bigclam{{.author_id = 0, .community_id = 7},
                                        {.author_id = 0, .community_id = 8},
                                        {.author_id = 1, .community_id = 7},
                                        {.author_id = 2, .community_id = 8}};
  const std::vector<CommunityTopic> leiden_topics{{.community_id = 7,
                                                   .topic_id = "T1",
                                                   .topic_name = "Vision",
                                                   .weight = 1.2,
                                                   .article_count = 2}};
  const std::vector<CommunityTopic> bigclam_topics{{.community_id = 7,
                                                    .topic_id = "T2",
                                                    .topic_name = "Biology",
                                                    .weight = 0.7,
                                                    .article_count = 1}};
  const auto leiden_run =
      fixture.communities.SaveLeidenResults(leiden, leiden_topics);
  const auto bigclam_run =
      fixture.communities.SaveBigClamResults(bigclam, bigclam_topics);
  RequireSuccess(leiden_run);
  RequireSuccess(bigclam_run);
  CHECK(*leiden_run != *bigclam_run);

  const auto graph = fixture.graph.GetGraph("bigclam");
  RequireSuccess(graph);
  REQUIRE(graph->nodes.size() == 3);
  CHECK(graph->memberships.size() == 4);
  std::set<std::int32_t> anna_communities;
  for (const auto& membership : graph->memberships) {
    CHECK(membership.run_id == *bigclam_run);
    if (membership.author_id == 0) {
      anna_communities.insert(membership.community_id);
    }
  }
  CHECK(anna_communities == std::set<std::int32_t>{7, 8});
  const auto topics = fixture.communities.ListCommunityTopics("leiden", 7);
  const auto other_topics =
      fixture.communities.ListCommunityTopics("bigclam", 7);
  RequireSuccess(topics);
  REQUIRE(topics->size() == 1);
  CHECK(topics->at(0).run_id == *leiden_run);
  CHECK(topics->at(0).topic_id == "T1");
  CHECK(topics->at(0).weight == Catch::Approx(1.2));
  RequireSuccess(other_topics);
  REQUIRE(other_topics->size() == 1);
  CHECK(other_topics->at(0).topic_id == "T2");

  const std::vector<Membership> replacement{
      {.author_id = 0, .community_id = 70}};
  const auto latest = fixture.communities.SaveLeidenResults(replacement, {});
  RequireSuccess(latest);
  const auto current = fixture.graph.GetGraph("leiden");
  RequireSuccess(current);
  REQUIRE(current->memberships.size() == 1);
  CHECK(current->memberships.at(0).run_id == *latest);
  CHECK(current->memberships.at(0).community_id == 70);
  const auto unchanged = fixture.graph.GetGraph("bigclam");
  RequireSuccess(unchanged);
  CHECK(unchanged->memberships.size() == 4);
  CHECK(fixture.Count("clustering_runs") == 3);
  CHECK(fixture.Count("author_communities") == 8);
}

TEST_CASE("PostgreSQL cluster neighborhood starts at all community members",
          "[integration]") {
  Fixture fixture;
  fixture.Seed();
  const std::vector<Membership> memberships{
      {.author_id = 0, .community_id = 7},
      {.author_id = 1, .community_id = 7},
  };
  RequireSuccess(fixture.communities.SaveLeidenResults(memberships, {}));

  const auto neighborhood = fixture.graph.GetGraph(
      "leiden", {.depth = 1, .cap = 3, .community_id = 7});

  RequireSuccess(neighborhood);
  REQUIRE(neighborhood->nodes.size() == 3);
  CHECK(neighborhood->nodes[0].id == 0);
  CHECK(neighborhood->nodes[1].id == 1);
  CHECK(neighborhood->nodes[2].id == 2);
  CHECK(neighborhood->links.size() == 2);
  CHECK(neighborhood->memberships.size() == 2);
}

TEST_CASE("PostgreSQL community queries return members and matching topics",
          "[integration]") {
  Fixture fixture;
  fixture.Seed();
  const std::vector<Membership> memberships{
      {.author_id = 0, .community_id = 7},
      {.author_id = 1, .community_id = 7},
      {.author_id = 2, .community_id = 8}};
  const std::vector<CommunityTopic> topics{{.community_id = 7,
                                            .topic_id = "T1",
                                            .topic_name = "Vision",
                                            .weight = 1.2,
                                            .article_count = 2}};
  REQUIRE(
      fixture.communities.SaveLeidenResults(memberships, topics).has_value());

  const auto summaries = fixture.communities.ListCommunities("leiden");
  const auto metadata = fixture.communities.ListClusterMetadata("leiden");
  const auto matching = fixture.communities.ListClustersByTopic("leiden", "T1");
  const auto content = fixture.communities.GetClusterContent("leiden", 7);
  RequireSuccess(summaries);
  REQUIRE(summaries->size() == 2);
  CHECK(summaries->at(0).community_id == 7);
  CHECK(summaries->at(0).member_count == 2);
  RequireSuccess(metadata);
  REQUIRE(metadata->size() == 2);
  CHECK(metadata->at(0).member_count == 2);
  RequireSuccess(matching);
  REQUIRE(matching->size() == 1);
  CHECK(matching->at(0).community_id == 7);
  CHECK(matching->at(0).member_count == 2);
  REQUIRE(matching->at(0).authors.size() == 2);
  CHECK(matching->at(0).authors.at(0).author_id == 0);
  CHECK(matching->at(0).authors.at(1).author_id == 1);
  RequireSuccess(content);
  CHECK(content->member_count == 2);
  REQUIRE(content->authors.size() == 2);
  CHECK(content->authors.at(0).name == "Anna");
  REQUIRE(content->topics.size() == 1);
  CHECK(content->topics.at(0).topic_id == "T1");
  const auto missing = fixture.communities.GetClusterContent("leiden", 99);
  REQUIRE(!missing.has_value());
  CHECK(missing.error().code == Errc::kNotFound);
}

TEST_CASE(
    "PostgreSQL author search ranks exact names and escapes wildcard "
    "characters",
    "[integration]") {
  Fixture fixture;
  const std::vector<Author> authors{
      {.openalex_id = "A0", .name = "Anna Z", .institution_name = ""},
      {.openalex_id = "A1", .name = "Joanna", .institution_name = ""},
      {.openalex_id = "A2", .name = "Anna", .institution_name = ""},
      {.openalex_id = "A3", .name = "Annabelle", .institution_name = ""},
      {.openalex_id = "A4", .name = "Ann_100%!", .institution_name = ""}};
  REQUIRE(fixture.ingest.SaveGraph(authors, {}, {}, {}).has_value());

  const auto ranked = fixture.authors.SearchAuthors("ANNA");
  RequireSuccess(ranked);
  REQUIRE(!ranked->empty());
  CHECK(ranked->front().id == 2);
  const std::vector<std::int32_t> expected_ids{0, 1, 2, 3};
  const auto ranked_ids = AuthorIds(*ranked);
  CHECK(std::ranges::is_permutation(ranked_ids, expected_ids));
  for (const std::string_view query : {"_", "%", "!"}) {
    const auto literal = fixture.authors.SearchAuthors(query);
    RequireSuccess(literal);
    CHECK(AuthorIds(*literal) == std::vector<std::int32_t>{4});
  }
  const auto by_id = fixture.authors.SearchAuthors("2");
  RequireSuccess(by_id);
  CHECK(AuthorIds(*by_id) == std::vector<std::int32_t>{2});
  const auto injection = fixture.authors.SearchAuthors("' OR '1'='1");
  RequireSuccess(injection);
  CHECK(injection->empty());
}

TEST_CASE(
    "PostgreSQL repeated graph save and schema setup do not duplicate data",
    "[integration]") {
  Fixture fixture;
  fixture.Seed();
  fixture.Seed();
  REQUIRE(schools::repository::EnsureSchema(fixture.database).has_value());
  CHECK(fixture.Count("authors") == 3);
  CHECK(fixture.Count("coauthorship_edges") == 2);
  CHECK(fixture.Count("author_meta_articles") == 2);
  CHECK(fixture.Count("author_to_article") == 4);
  CHECK(fixture.Count("article_topics") == 3);
}

TEST_CASE("PostgreSQL rolls back graph writes when a later insert fails",
          "[integration]") {
  Fixture fixture;
  fixture.Execute("INSERT INTO authors (id, openalex_id, name) VALUES (9, 'A9', 'old')");
  const std::vector<Author> authors{
      {.openalex_id = "A0", .name = "Anna", .institution_name = ""}};
  const std::vector<Article> articles{{.openalex_id = "W1",
                                       .title = "Publication",
                                       .year = 2025,
                                       .topics = {}}};
  const std::vector<AuthorArticle> invalid_links{
      {.author_id = 0, .article_id = "missing"}};

  const auto result =
      fixture.ingest.SaveGraph(authors, {}, articles, invalid_links);

  REQUIRE(!result.has_value());
  CHECK(result.error().code == Errc::kDatabase);
  CHECK(fixture.Count("authors") == 1);
  CHECK(fixture.Count("author_meta_articles") == 0);
  CHECK(fixture.Count("author_to_article") == 0);
}

TEST_CASE(
    "PostgreSQL rolls back a failed community run and preserves previous "
    "results",
    "[integration]") {
  Fixture fixture;
  fixture.Seed();
  const std::vector<Membership> valid{{.author_id = 0, .community_id = 7}};
  const auto previous = fixture.communities.SaveBigClamResults(valid, {});
  RequireSuccess(previous);
  const std::vector<Membership> invalid{{.author_id = 99, .community_id = 8}};

  const auto result = fixture.communities.SaveBigClamResults(invalid, {});

  REQUIRE(!result.has_value());
  CHECK(result.error().code == Errc::kDatabase);
  CHECK(fixture.Count("clustering_runs") == 1);
  CHECK(fixture.Count("author_communities") == 1);
  const auto graph = fixture.graph.GetGraph("bigclam");
  RequireSuccess(graph);
  REQUIRE(graph->memberships.size() == 1);
  CHECK(graph->memberships.at(0).run_id == *previous);
}

TEST_CASE("PostgreSQL clears graph data and clustering runs together",
          "[integration]") {
  Fixture fixture;
  fixture.Seed();
  const std::vector<Membership> memberships{
      {.author_id = 0, .community_id = 7}};
  const std::vector<CommunityTopic> topics{{.community_id = 7,
                                            .topic_id = "T1",
                                            .topic_name = "Vision",
                                            .weight = 0.8,
                                            .article_count = 1}};
  REQUIRE(
      fixture.communities.SaveLeidenResults(memberships, topics).has_value());
  REQUIRE(
      fixture.communities.SaveBigClamResults(memberships, topics).has_value());

  REQUIRE(fixture.ingest.ClearImportData().has_value());

  for (const std::string_view table :
       {"authors", "coauthorship_edges", "author_meta_articles",
        "author_to_article", "article_topics", "clustering_runs",
        "author_communities", "community_topics"}) {
    INFO("table=" << table);
    CHECK(fixture.Count(table) == 0);
  }
}

TEST_CASE("PostgreSQL bulk insert writes across the chunk boundary",
          "[integration]") {
  Fixture fixture;
  const std::size_t count = schools::repository::kBulkChunkSize + 2;
  std::vector<Author> authors;
  authors.reserve(count);
  std::vector<Edge> edges;
  edges.reserve(count - 1);
  for (std::size_t index = 0; index < count; ++index) {
    authors.push_back({.openalex_id = "A" + std::to_string(index),
                       .name = "Author " + std::to_string(index),
                       .institution_name = ""});
    if (index != 0) {
      edges.push_back({.source = 0,
                       .target = static_cast<std::int32_t>(index),
                       .weight = 1});
    }
  }

  REQUIRE(fixture.ingest.SaveGraph(authors, edges, {}, {}).has_value());

  CHECK(fixture.Count("authors") == static_cast<std::int64_t>(count));
  CHECK(fixture.Count("coauthorship_edges") ==
        static_cast<std::int64_t>(count - 1));
  const auto stored = fixture.graph.ListEdges();
  RequireSuccess(stored);
  REQUIRE(stored->size() == count - 1);
  CHECK(stored->back().target == static_cast<std::int32_t>(count - 1));
}

TEST_CASE(
    "PostgreSQL search limits results and orders equal names by author ID",
    "[integration]") {
  Fixture fixture;
  std::vector<Author> authors;
  authors.reserve(25);
  for (int index = 0; index < 25; ++index) {
    authors.push_back({.openalex_id = "A" + std::to_string(index),
                       .name = "Anna",
                       .institution_name = ""});
  }
  RequireSuccess(fixture.ingest.SaveGraph(authors, {}, {}, {}));

  const auto found = fixture.authors.SearchAuthors("Anna");

  RequireSuccess(found);
  REQUIRE(found->size() == 20);
  for (std::size_t index = 0; index < found->size(); ++index) {
    CHECK(found->at(index).id == static_cast<std::int32_t>(index));
  }
}

TEST_CASE("PostgreSQL author card returns the five most recent publications",
          "[integration]") {
  Fixture fixture;
  const std::vector<Author> authors{
      {.openalex_id = "A0", .name = "Anna", .institution_name = ""}};
  std::vector<Article> articles;
  articles.reserve(6);
  std::vector<AuthorArticle> links;
  links.reserve(6);
  for (int year = 2020; year <= 2025; ++year) {
    const std::string id = "W" + std::to_string(year);
    articles.push_back({.openalex_id = id,
                        .title = "Publication",
                        .year = year,
                        .topics = {}});
    links.push_back({.author_id = 0, .article_id = id});
  }
  RequireSuccess(fixture.ingest.SaveGraph(authors, {}, articles, links));

  const auto card = fixture.authors.GetAuthorCard(0);

  RequireSuccess(card);
  const auto& optional_card = *card;
  if (!optional_card.has_value()) {
    FAIL("Expected the stored author card");
    return;
  }
  const auto& author_card = optional_card.value();
  REQUIRE(author_card.articles.size() == 5);
  for (std::size_t index = 0; index < 5; ++index) {
    CHECK(author_card.articles.at(index).year ==
          2025 - static_cast<std::int32_t>(index));
  }
}

TEST_CASE("PostgreSQL community topics return the top five with stable ties",
          "[integration]") {
  Fixture fixture;
  fixture.Seed();
  const std::vector<Membership> memberships{
      {.author_id = 0, .community_id = 7}};
  const std::vector<double> weights{0.5, 1.0, 1.0, 0.9, 0.8, 0.2, 0.1};
  std::vector<CommunityTopic> topics;
  topics.reserve(weights.size());
  for (std::size_t index = 0; index < weights.size(); ++index) {
    topics.push_back({.community_id = 7,
                      .topic_id = "T" + std::to_string(index),
                      .topic_name = "Topic " + std::to_string(index),
                      .weight = weights.at(index),
                      .article_count = 1});
  }
  RequireSuccess(fixture.communities.SaveLeidenResults(memberships, topics));

  const auto stored = fixture.communities.ListCommunityTopics("leiden", 7);

  RequireSuccess(stored);
  REQUIRE(stored->size() == 5);
  std::vector<std::string> ids;
  for (const auto& topic : *stored) {
    ids.push_back(topic.topic_id);
  }
  CHECK(ids == std::vector<std::string>{"T1", "T2", "T3", "T4", "T0"});
}

}  // namespace

TEST_CASE("bounded graph retains global degree and follows both edge directions",
          "[integration]") {
  Fixture fixture;
  fixture.Seed();
  const auto graph = fixture.graph.GetGraph("graphchi", {2, 2, 2});
  RequireSuccess(graph);
  CHECK(AuthorIds(graph->nodes) == std::vector<std::int32_t>{0, 2});
  REQUIRE(graph->links.size() == 1);
  CHECK(graph->nodes.front().weighted_degree == 4);
  const auto preview = fixture.graph.GetGraph("leiden", {{}, 0, 2});
  RequireSuccess(preview);
  CHECK(AuthorIds(preview->nodes) == std::vector<std::int32_t>{0, 1});
  const auto full = fixture.graph.GetGraph("leiden", {2, 2, 100});
  RequireSuccess(full);
  CHECK(full->nodes.size() == 3);
}

TEST_CASE("article titles are truncated at a UTF-8 character boundary", "[integration]") {
  Fixture fixture;
  const std::string title = std::string(511, 'a') + "Я";
  const std::vector<Article> articles{{.openalex_id = "W1", .title = title + "Z",
                                       .year = 2025, .topics = {}}};
  RequireSuccess(fixture.ingest.SaveGraph({}, {}, articles, {}));
  auto session = fixture.database.Acquire();
  RequireSuccess(session);
  std::string saved;
  **session << "SELECT title FROM author_meta_articles", soci::into(saved);
  CHECK(saved == title);
}
