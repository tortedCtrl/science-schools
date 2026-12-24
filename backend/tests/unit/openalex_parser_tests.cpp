#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>
#include <set>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>
#include <filesystem>
#include <fstream>
#include <chrono>

#include "common/error.hpp"
#include "openalex/parser.hpp"
#include "openalex/snapshot_manifest.hpp"

namespace {

using Json = nlohmann::json;
using schools::Errc;
using schools::openalex::ParseAuthors;
using schools::openalex::ParseWorkRecord;
using schools::openalex::ParseWorks;

const std::string kAnnaId = "https://openalex.org/A1";
const std::string kBorisId = "https://openalex.org/A2";

Json WorkWithAuthor() {
  return {{"id", "https://openalex.org/W1"},
          {"authorships", Json::array({{{"author", {{"id", kAnnaId}}}}})}};
}

std::string Page(const Json& records) {
  return Json{{"results", records}}.dump();
}

TEST_CASE("both OpenAlex parsers reject invalid JSON and response envelopes") {
  std::string_view body;
  SECTION("invalid syntax") { body = R"({"results":[)"; }
  SECTION("empty body") { body = ""; }
  SECTION("null root") { body = "null"; }
  SECTION("array root") { body = "[]"; }
  SECTION("missing results") { body = R"({"meta":{"count":0}})"; }
  SECTION("null results") { body = R"({"results":null})"; }
  SECTION("object results") { body = R"({"results":{}})"; }
  SECTION("string results") { body = R"({"results":"invalid"})"; }

  const auto authors = ParseAuthors(body);
  const auto works = ParseWorks(body, {kAnnaId});

  REQUIRE(!authors.has_value());
  CHECK(authors.error().code == Errc::kParse);
  CHECK(!authors.error().message.empty());
  REQUIRE(!works.has_value());
  CHECK(works.error().code == Errc::kParse);
  CHECK(!works.error().message.empty());
}

TEST_CASE("empty OpenAlex result arrays are successful empty pages") {
  const auto authors = ParseAuthors(R"({"results":[]})");
  const auto works = ParseWorks(R"({"results":[]})", {kAnnaId});

  REQUIRE(authors.has_value());
  CHECK(authors->empty());
  REQUIRE(works.has_value());
  CHECK(works->empty());
}

TEST_CASE("author parser prefers SPbU among multiple affiliations") {
  const auto result{ParseAuthors(R"({"results":[{
    "id":"A1",
    "last_known_institutions":[
      {"id":"I1","display_name":"Other"},
      {"id":"https://openalex.org/I172901346","display_name":"St Petersburg University"}
    ]
  }]})")};
  REQUIRE(result);
  REQUIRE(result->size() == 1);
  CHECK(result->front().institution_name == "St Petersburg University");
}

TEST_CASE("author parser preserves identifiers Unicode names and institution") {
  const auto result = ParseAuthors(R"({"results":[{
    "id":"https://openalex.org/A1",
    "display_name":"Анна Петрова",
    "last_known_institutions":[{
      "id":"https://openalex.org/I1", "display_name":"Университет"
    }]
  }]})");

  REQUIRE(result.has_value());
  REQUIRE(result->size() == 1);
  CHECK(result->at(0).openalex_id == kAnnaId);
  CHECK(result->at(0).name == "Анна Петрова");
  CHECK(result->at(0).institution_name == "Университет");
}

TEST_CASE("author parser tolerates absent or malformed optional metadata") {
  Json author{{"id", kAnnaId}};
  SECTION("missing metadata") {}
  SECTION("null metadata") {
    author["display_name"] = nullptr;
    author["last_known_institutions"] = nullptr;
  }
  SECTION("incorrect field types") {
    author["display_name"] = 42;
    author["last_known_institutions"] = "unknown";
  }
  SECTION("empty institutions") {
    author["last_known_institutions"] = Json::array();
  }
  SECTION("null institution entry") {
    author["last_known_institutions"] = Json::array({nullptr});
  }
  SECTION("institution without a name") {
    author["last_known_institutions"] = Json::array({{{"id", "I1"}}});
  }

  const auto result = ParseAuthors(Page(Json::array({author})));

  REQUIRE(result.has_value());
  REQUIRE(result->size() == 1);
  CHECK(result->at(0).openalex_id == kAnnaId);
  CHECK(result->at(0).name.empty());
  CHECK(result->at(0).institution_name.empty());
}

TEST_CASE(
    "author parser skips invalid records without losing valid neighbors") {
  const auto result = ParseAuthors(
      Page(Json::array({nullptr,
                        42,
                        "invalid",
                        Json::array(),
                        Json::object(),
                        {{"id", ""}},
                        {{"id", nullptr}},
                        {{"id", 42}},
                        {{"id", kAnnaId}, {"display_name", "Anna"}},
                        {{"id", kBorisId}, {"display_name", "Boris"}}})));

  REQUIRE(result.has_value());
  REQUIRE(result->size() == 2);
  std::set<std::string> ids;
  for (const auto& author : *result) {
    ids.insert(author.openalex_id);
  }
  CHECK(ids == std::set<std::string>{kAnnaId, kBorisId});
}

TEST_CASE("work parser preserves publication metadata") {
  Json work = WorkWithAuthor();
  work["title"] = "Компьютерное зрение";
  work["publication_year"] = 2025;
  work["updated_date"] = "2026-10-14T16:39:01.820Z";

  const auto result = ParseWorks(Page(Json::array({work})), {kAnnaId});

  REQUIRE(result.has_value());
  REQUIRE(result->size() == 1);
  CHECK(result->at(0).openalex_id == "https://openalex.org/W1");
  CHECK(result->at(0).title == "Компьютерное зрение");
  CHECK(result->at(0).year == 2025);
  CHECK(result->at(0).updated_date ==
        "2026-10-14T16:39:01.820Z");
  CHECK(result->at(0).author_ids == std::vector<std::string>{kAnnaId});
  CHECK(result->at(0).topics.empty());
}

TEST_CASE("work parsers reconstruct repeated words in OpenAlex abstracts") {
  Json work = WorkWithAuthor();
  work["abstract_inverted_index"] = {{"Vision", Json::array({1, 3})},
                                     {"Computer", Json::array({0})},
                                     {"and", Json::array({2})}};

  const auto api = ParseWorks(Page(Json::array({work})), {kAnnaId});
  const auto snapshot = ParseWorkRecord(work);

  REQUIRE(api.has_value());
  REQUIRE(api->size() == 1);
  CHECK(api->front().abstract == "Computer Vision and Vision");
  REQUIRE(snapshot.has_value());
  CHECK(snapshot->work.abstract == api->front().abstract);
}

TEST_CASE("work parser keeps publications without a usable abstract") {
  Json work = WorkWithAuthor();
  SECTION("missing") {}
  SECTION("null") { work["abstract_inverted_index"] = nullptr; }
  SECTION("invalid positions") {
    work["abstract_inverted_index"] = {{"Word", Json::array({"zero"})}};
  }
  SECTION("duplicate positions") {
    work["abstract_inverted_index"] = {{"First", Json::array({0})},
                                       {"Second", Json::array({0})}};
  }

  const auto result = ParseWorks(Page(Json::array({work})), {kAnnaId});

  REQUIRE(result.has_value());
  REQUIRE(result->size() == 1);
  CHECK(result->front().abstract.empty());
}

TEST_CASE(
    "work parser keeps only selected authors and removes repeated authors") {
  Json work = WorkWithAuthor();
  work["authorships"] =
      Json::array({{{"author", {{"id", kBorisId}}}},
                   {{"author", {{"id", "https://openalex.org/A3"}}}},
                   {{"author", {{"id", kAnnaId}}}},
                   {{"author", {{"id", kBorisId}}}},
                   nullptr,
                   42,
                   Json::object(),
                   {{"author", nullptr}},
                   {{"author", {{"id", nullptr}}}},
                   {{"author", {{"id", 42}}}}});

  const auto result =
      ParseWorks(Page(Json::array({work})), {kAnnaId, kBorisId});

  REQUIRE(result.has_value());
  REQUIRE(result->size() == 1);
  const auto& ids = result->at(0).author_ids;
  REQUIRE(ids.size() == 2);
  CHECK(std::set<std::string>(ids.begin(), ids.end()) ==
        std::set<std::string>{kAnnaId, kBorisId});
}

TEST_CASE("work parser omits publications without selected authors") {
  Json work = WorkWithAuthor();
  std::unordered_set<std::string> selected{kAnnaId};
  SECTION("no selected authors") { selected.clear(); }
  SECTION("only an unselected author") { selected = {kBorisId}; }
  SECTION("missing authorships") { work.erase("authorships"); }
  SECTION("null authorships") { work["authorships"] = nullptr; }
  SECTION("incorrect authorships type") { work["authorships"] = "unknown"; }
  SECTION("empty authorships") { work["authorships"] = Json::array(); }

  const auto result = ParseWorks(Page(Json::array({work})), selected);

  REQUIRE(result.has_value());
  CHECK(result->empty());
}

TEST_CASE("work parser skips invalid IDs and retains the valid publication") {
  Json missing_id = WorkWithAuthor();
  missing_id.erase("id");
  Json null_id = WorkWithAuthor();
  null_id["id"] = nullptr;
  Json empty_id = WorkWithAuthor();
  empty_id["id"] = "";
  Json numeric_id = WorkWithAuthor();
  numeric_id["id"] = 42;

  const auto result = ParseWorks(
      Page(Json::array({nullptr, 42, "invalid", Json::array(), missing_id,
                        null_id, empty_id, numeric_id, WorkWithAuthor()})),
      {kAnnaId});

  REQUIRE(result.has_value());
  REQUIRE(result->size() == 1);
  CHECK(result->at(0).openalex_id == "https://openalex.org/W1");
}

TEST_CASE("work parser tolerates absent or malformed optional metadata") {
  Json work = WorkWithAuthor();
  SECTION("missing metadata") {}
  SECTION("null metadata") {
    work["title"] = nullptr;
    work["publication_year"] = nullptr;
    work["topics"] = nullptr;
  }
  SECTION("incorrect field types") {
    work["title"] = 42;
    work["publication_year"] = "2025";
    work["topics"] = Json::object();
  }

  const auto result = ParseWorks(Page(Json::array({work})), {kAnnaId});

  REQUIRE(result.has_value());
  REQUIRE(result->size() == 1);
  CHECK(result->at(0).title.empty());
  CHECK(result->at(0).year == 0);
  CHECK(result->at(0).topics.empty());
}

TEST_CASE(
    "work parser preserves topic scores hierarchy and primary topic by ID") {
  const auto result = ParseWorks(R"({"results":[{
    "id":"https://openalex.org/W1",
    "authorships":[{"author":{"id":"https://openalex.org/A1"}}],
    "primary_topic":{"id":"https://openalex.org/T2"},
    "topics":[
      {"id":"https://openalex.org/T1","display_name":"Vision","score":0.8,
       "subfield":{"id":"S1","display_name":"Artificial Intelligence"},
       "field":{"id":"F1","display_name":"Computer Science"},
       "domain":{"id":"D1","display_name":"Physical Sciences"}},
      {"id":"https://openalex.org/T2","display_name":"Biology","score":0.2}
    ]
  }]})",
                                 {kAnnaId});

  REQUIRE(result.has_value());
  REQUIRE(result->size() == 1);
  const auto& topics = result->at(0).topics;
  REQUIRE(topics.size() == 2);
  std::set<std::string> topic_ids;
  for (const auto& topic : topics) {
    CHECK(topic_ids.insert(topic.topic_id).second);
    if (topic.topic_id == "https://openalex.org/T1") {
      CHECK(topic.name == "Vision");
      CHECK(topic.score == Catch::Approx(0.8));
      CHECK(!topic.is_primary);
      CHECK(topic.subfield.id == "S1");
      CHECK(topic.subfield.name == "Artificial Intelligence");
      CHECK(topic.field.id == "F1");
      CHECK(topic.field.name == "Computer Science");
      CHECK(topic.domain.id == "D1");
      CHECK(topic.domain.name == "Physical Sciences");
    } else {
      CHECK(topic.topic_id == "https://openalex.org/T2");
      CHECK(topic.name == "Biology");
      CHECK(topic.score == Catch::Approx(0.2));
      CHECK(topic.is_primary);
      CHECK(topic.subfield.id.empty());
      CHECK(topic.field.id.empty());
      CHECK(topic.domain.id.empty());
    }
  }
  CHECK(topic_ids == std::set<std::string>{"https://openalex.org/T1",
                                           "https://openalex.org/T2"});
}

TEST_CASE(
    "work parser does not infer a primary topic when its ID is unavailable") {
  Json work = WorkWithAuthor();
  work["topics"] = Json::array({{{"id", "T1"}, {"score", 0.9}}});
  SECTION("missing primary topic") {}
  SECTION("null primary topic") { work["primary_topic"] = nullptr; }
  SECTION("different primary ID") { work["primary_topic"] = {{"id", "T2"}}; }

  const auto result = ParseWorks(Page(Json::array({work})), {kAnnaId});

  REQUIRE(result.has_value());
  REQUIRE(result->size() == 1);
  REQUIRE(result->at(0).topics.size() == 1);
  CHECK(!result->at(0).topics.at(0).is_primary);
}

TEST_CASE(
    "work parser skips invalid topics and tolerates missing topic metadata") {
  Json work = WorkWithAuthor();
  work["topics"] = Json::array({nullptr,
                                42,
                                "invalid",
                                Json::object(),
                                {{"id", ""}},
                                {{"id", nullptr}},
                                {{"id", 42}},
                                {{"id", "T1"},
                                 {"display_name", nullptr},
                                 {"score", "unknown"},
                                 {"subfield", nullptr},
                                 {"field", 42},
                                 {"domain", "unknown"}}});

  const auto result = ParseWorks(Page(Json::array({work})), {kAnnaId});

  REQUIRE(result.has_value());
  REQUIRE(result->size() == 1);
  const auto& topics = result->at(0).topics;
  REQUIRE(topics.size() == 1);
  CHECK(topics.at(0).topic_id == "T1");
  CHECK(topics.at(0).name.empty());
  CHECK(topics.at(0).score == Catch::Approx(0.0));
  CHECK(topics.at(0).subfield.id.empty());
  CHECK(topics.at(0).field.id.empty());
  CHECK(topics.at(0).domain.id.empty());
}

TEST_CASE("publications by the same authors retain their own topic scores") {
  Json first = WorkWithAuthor();
  first["topics"] = Json::array({{{"id", "T1"}, {"score", 0.8}}});
  Json second = WorkWithAuthor();
  second["id"] = "https://openalex.org/W2";
  second["topics"] = Json::array({{{"id", "T1"}, {"score", 0.2}}});

  const auto result = ParseWorks(Page(Json::array({first, second})), {kAnnaId});

  REQUIRE(result.has_value());
  REQUIRE(result->size() == 2);
  std::set<std::string> ids;
  for (const auto& work : *result) {
    CHECK(ids.insert(work.openalex_id).second);
    REQUIRE(work.topics.size() == 1);
    CHECK(work.topics.at(0).topic_id == "T1");
    const double expected =
        work.openalex_id == "https://openalex.org/W1" ? 0.8 : 0.2;
    CHECK(work.topics.at(0).score == Catch::Approx(expected));
  }
  CHECK(ids == std::set<std::string>{"https://openalex.org/W1",
                                     "https://openalex.org/W2"});
}

TEST_CASE("snapshot archive resolver reads local gzip files without a manifest") {
  const auto root =
      std::filesystem::temp_directory_path() /
      ("science-schools-archive-" + std::to_string(
          std::chrono::steady_clock::now().time_since_epoch().count()));
  const auto date_dir = root / "2026-10-14";
  std::filesystem::create_directories(date_dir);

  for (const auto& name : {"2.gz", "10.gz", "1.gz"}) {
    std::ofstream file{date_dir / name, std::ios::binary};
    file << "x";
  }

  const auto result =
      schools::openalex::ResolveSnapshotArchiveFiles(
          root, "2026-10-14", 50.0);

  REQUIRE(result.has_value());
  CHECK(result->release_date == "2026-10-14");
  CHECK(result->manifest_files == 3);
  REQUIRE(result->files.size() == 2);
  CHECK(result->files.at(0).url == (date_dir / "1.gz").string());
  CHECK(result->files.at(1).url == (date_dir / "2.gz").string());

  std::error_code ec;
  std::filesystem::remove_all(root, ec);
}

TEST_CASE("snapshot archive resolver preserves part partition file names") {
  const auto root =
      std::filesystem::temp_directory_path() /
      ("science-schools-partitions-" + std::to_string(
          std::chrono::steady_clock::now().time_since_epoch().count()));
  const auto date_dir = root / "updated_date=2026-10-14";
  std::filesystem::create_directories(date_dir);

  for (const auto& name : {"part_0092.gz", "part_0000.gz"}) {
    std::ofstream file{date_dir / name, std::ios::binary};
    file << "x";
  }

  const auto result =
      schools::openalex::ResolveSnapshotArchiveFiles(
          root, "updated_date=2026-10-14", 100.0);

  REQUIRE(result.has_value());
  REQUIRE(result->files.size() == 2);
  CHECK(result->files.at(0).url ==
        (date_dir / "part_0000.gz").string());
  CHECK(result->files.at(1).url ==
        (date_dir / "part_0092.gz").string());

  std::error_code ec;
  std::filesystem::remove_all(root, ec);
}

TEST_CASE("snapshot archive resolver recursively reads every updated-date directory") {
  const auto root =
      std::filesystem::temp_directory_path() /
      ("science-schools-all-dates-" + std::to_string(
          std::chrono::steady_clock::now().time_since_epoch().count()));
  const auto old_dir = root / "updated_date=2014-06-01";
  const auto new_dir = root / "updated_date=2026-10-14";
  std::filesystem::create_directories(old_dir);
  std::filesystem::create_directories(new_dir);

  std::ofstream old_file{old_dir / "part_0000.gz", std::ios::binary};
  old_file << "old";
  std::ofstream new_file{new_dir / "part_0000.gz", std::ios::binary};
  new_file << "new";
  std::ofstream deleted_file{root / "deleted_ids.csv.gz", std::ios::binary};
  deleted_file << "work_id,deleted_date";

  const auto result =
      schools::openalex::ResolveSnapshotArchiveFiles(root, "", 100.0);

  REQUIRE(result.has_value());
  CHECK(result->release_date == "2026-10-14");
  CHECK(result->manifest_files == 2);
  REQUIRE(result->files.size() == 2);
  CHECK(result->files.at(0).url ==
        (old_dir / "part_0000.gz").string());
  CHECK(result->files.at(1).url ==
        (new_dir / "part_0000.gz").string());

  std::error_code ec;
  std::filesystem::remove_all(root, ec);
}

}  // namespace
