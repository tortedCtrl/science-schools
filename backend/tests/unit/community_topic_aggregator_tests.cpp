#include <algorithm>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <vector>

#include "domain/models.hpp"
#include "service/community_topic_aggregator.hpp"

namespace {

using schools::domain::ArticleTopicInput;
using schools::domain::CommunityAlgorithm;
using schools::domain::Membership;
using schools::service::ComputeCommunityTopics;

TEST_CASE("community topics sum scores from separate articles") {
  const std::vector<Membership> memberships{
      {.author_id = 1, .community_id = 10}};
  const std::vector<ArticleTopicInput> articles{
      {.article =
           {.openalex_id = "W1",
            .topics = {{.topic_id = "T1", .name = "Vision", .score = 0.8}}},
       .author_ids = {1}},
      {.article =
           {.openalex_id = "W2",
            .topics = {{.topic_id = "T1", .name = "Vision", .score = 0.5}}},
       .author_ids = {1}}};

  const auto topics = ComputeCommunityTopics(memberships, articles,
                                             CommunityAlgorithm::kLeiden);

  REQUIRE(topics.size() == 1);
  CHECK(topics[0].algorithm == CommunityAlgorithm::kLeiden);
  CHECK(topics[0].community_id == 10);
  CHECK(topics[0].topic_id == "T1");
  CHECK(topics[0].weight == Catch::Approx(1.3));
  CHECK(topics[0].article_count == 2);
}

TEST_CASE("community topics keep an overlapping author in both communities") {
  const std::vector<Membership> memberships{
      {.author_id = 1, .community_id = 10},
      {.author_id = 1, .community_id = 20}};
  const std::vector<ArticleTopicInput> articles{
      {.article =
           {.openalex_id = "W1",
            .topics = {{.topic_id = "T1", .name = "Vision", .score = 0.8}}},
       .author_ids = {1}}};

  const auto topics = ComputeCommunityTopics(memberships, articles,
                                             CommunityAlgorithm::kBigClam);

  REQUIRE(topics.size() == 2);
  CHECK(std::count_if(topics.begin(), topics.end(), [](const auto& topic) {
          return topic.community_id == 10;
        }) == 1);
  CHECK(std::count_if(topics.begin(), topics.end(), [](const auto& topic) {
          return topic.community_id == 20;
        }) == 1);
  for (const auto& topic : topics) {
    CHECK(topic.algorithm == CommunityAlgorithm::kBigClam);
    CHECK(topic.weight == Catch::Approx(0.8));
    CHECK(topic.article_count == 1);
  }
}

TEST_CASE("community topics ignore duplicate topic IDs within one article") {
  const std::vector<Membership> memberships{
      {.author_id = 1, .community_id = 10}};
  const std::vector<ArticleTopicInput> articles{
      {.article =
           {.openalex_id = "W1",
            .topics = {{.topic_id = "T1", .name = "Vision", .score = 0.8},
                       {.topic_id = "T1", .name = "Vision", .score = 0.8}}},
       .author_ids = {1}}};

  const auto topics = ComputeCommunityTopics(memberships, articles,
                                             CommunityAlgorithm::kLeiden);

  REQUIRE(topics.size() == 1);
  CHECK(topics[0].weight == Catch::Approx(0.8));
  CHECK(topics[0].article_count == 1);
}

TEST_CASE("articles by the same coauthors contribute their own topic scores") {
  const std::vector<Membership> memberships{
      {.author_id = 1, .community_id = 10},
      {.author_id = 2, .community_id = 10}};
  const std::vector<ArticleTopicInput> articles{
      {.article =
           {.openalex_id = "W1",
            .topics =
                {{.topic_id = "ML", .name = "Machine learning", .score = 0.8},
                 {.topic_id = "BIO", .name = "Biology", .score = 0.2}}},
       .author_ids = {1, 2}},
      {.article =
           {.openalex_id = "W2",
            .topics =
                {{.topic_id = "ML", .name = "Machine learning", .score = 0.2},
                 {.topic_id = "BIO", .name = "Biology", .score = 0.8}}},
       .author_ids = {1, 2}}};

  const auto topics = ComputeCommunityTopics(memberships, articles,
                                             CommunityAlgorithm::kLeiden);

  REQUIRE(topics.size() == 2);
  CHECK(std::count_if(topics.begin(), topics.end(), [](const auto& topic) {
          return topic.topic_id == "BIO";
        }) == 1);
  CHECK(std::count_if(topics.begin(), topics.end(), [](const auto& topic) {
          return topic.topic_id == "ML";
        }) == 1);
  for (const auto& topic : topics) {
    CHECK(topic.weight == Catch::Approx(1.0));
    CHECK(topic.article_count == 2);
  }
}

}  // namespace
