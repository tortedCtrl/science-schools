#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace schools::domain {

struct AuthorInCluster {
    std::int32_t author_id{0};
    std::string openalex_id;
    std::string name;
};

struct ClusterTopicFilters {
    std::int32_t min_members{1};
    double min_topic_weight{0.0};
    std::string sort{"id"};
};

struct ClusterByTopic {
    std::int32_t community_id{0};
    std::int64_t member_count{0};
    double topic_weight{0.0};
    std::int64_t topic_article_count{0};
    std::vector<AuthorInCluster> authors;
};

}  // namespace schools::domain