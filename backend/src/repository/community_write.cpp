#include "repository/community_write.hpp"

#include <soci/soci.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "repository/bulk_insert.hpp"

namespace schools::repository {
namespace {

void InsertCommunityTopics(soci::session& sql,
                           std::span<const domain::CommunityTopic> topics,
                           std::int64_t run_id) {
  std::vector<std::int64_t> run_ids;
  std::vector<std::int32_t> community_ids;
  std::vector<std::string> topic_ids;
  std::vector<std::string> topic_names;
  std::vector<double> weights;
  std::vector<std::int32_t> article_counts;
  run_ids.reserve(topics.size());
  community_ids.reserve(topics.size());
  topic_ids.reserve(topics.size());
  topic_names.reserve(topics.size());
  weights.reserve(topics.size());
  article_counts.reserve(topics.size());
  for (const domain::CommunityTopic& topic : topics) {
    run_ids.push_back(run_id);
    community_ids.push_back(topic.community_id);
    topic_ids.push_back(topic.topic_id);
    topic_names.push_back(topic.topic_name);
    weights.push_back(topic.weight);
    article_counts.push_back(topic.article_count);
  }

  for (std::size_t offset = 0; offset < community_ids.size();
       offset += kBulkChunkSize) {
    const std::size_t end =
        std::min(offset + kBulkChunkSize, community_ids.size());
    auto run_id_chunk = Slice(run_ids, offset, end);
    auto community_chunk = Slice(community_ids, offset, end);
    auto topic_id_chunk = Slice(topic_ids, offset, end);
    auto topic_name_chunk = Slice(topic_names, offset, end);
    auto weight_chunk = Slice(weights, offset, end);
    auto article_count_chunk = Slice(article_counts, offset, end);
    soci::statement statement =
        (sql.prepare << "INSERT INTO community_topics "
                        "(run_id, community_id, topic_id, topic_name, "
                        "weight, article_count) "
                        "VALUES (:run_id, :community_id, :topic_id, "
                        ":topic_name, :weight, :article_count)",
         soci::use(run_id_chunk), soci::use(community_chunk),
         soci::use(topic_id_chunk), soci::use(topic_name_chunk),
         soci::use(weight_chunk), soci::use(article_count_chunk));
    statement.execute(true);
  }
}

void InsertMemberships(soci::session& sql,
                       std::span<const domain::Membership> memberships,
                       std::int64_t run_id) {
  std::vector<std::int64_t> run_ids;
  std::vector<std::int32_t> author_ids;
  std::vector<std::int32_t> community_ids;
  run_ids.reserve(memberships.size());
  author_ids.reserve(memberships.size());
  community_ids.reserve(memberships.size());
  for (const domain::Membership& membership : memberships) {
    run_ids.push_back(run_id);
    author_ids.push_back(membership.author_id);
    community_ids.push_back(membership.community_id);
  }

  for (std::size_t offset = 0; offset < author_ids.size();
       offset += kBulkChunkSize) {
    const std::size_t end =
        std::min(offset + kBulkChunkSize, author_ids.size());
    auto run_id_chunk = Slice(run_ids, offset, end);
    auto author_chunk = Slice(author_ids, offset, end);
    auto community_chunk = Slice(community_ids, offset, end);
    soci::statement statement =
        (sql.prepare << "INSERT INTO author_communities "
                        "(run_id, author_id, community_id) "
                        "VALUES (:run_id, :author_id, :community_id) "
                        "ON CONFLICT DO NOTHING",
         soci::use(run_id_chunk), soci::use(author_chunk),
         soci::use(community_chunk));
    statement.execute(true);
  }
}

}  // namespace

std::int64_t SaveCommunityResults(
    soci::session& sql, std::string_view algorithm,
    std::span<const domain::Membership> memberships,
    std::span<const domain::CommunityTopic> topics) {
  const std::string algorithm_name(algorithm);
  std::int64_t run_id{0};
  sql << "INSERT INTO clustering_runs (algorithm) VALUES (:algorithm) "
         "RETURNING id",
      soci::use(algorithm_name), soci::into(run_id);
  InsertMemberships(sql, memberships, run_id);
  InsertCommunityTopics(sql, topics, run_id);
  return run_id;
}

}  // namespace schools::repository
