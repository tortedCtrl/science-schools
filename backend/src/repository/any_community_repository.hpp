#pragma once

#include <anyany/anyany.hpp>
#include <anyany/anyany_macro.hpp>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "common/error.hpp"
#include "domain/db/community_topic.hpp"
#include "domain/db/membership.hpp"
#include "domain/dto/cluster_by_topic.hpp"
#include "domain/dto/cluster_content.hpp"
#include "domain/dto/cluster_metadata.hpp"
#include "domain/dto/community_summary.hpp"
#include "domain/dto/topic_info.hpp"

namespace schools::repository {

// AnyAny generates CRTP plugins with public constructors.
// NOLINTBEGIN(bugprone-crtp-constructor-accessibility)
anyany_method_n(SaveLeidenResultsMethod, SaveLeidenResults,
                (&self, std::span<const domain::Membership> memberships,
                 std::span<const domain::CommunityTopic>
                     topics) requires(self.SaveLeidenResults(memberships,
                                                             topics))
                    ->Result<std::int64_t>);
anyany_method_n(ListCommunitiesMethod, ListCommunities,
                (&self, std::string_view algorithm) requires(
                    self.ListCommunities(algorithm))
                    ->Result<std::vector<domain::CommunitySummary>>);
anyany_method_n(
    ListCommunityTopicsMethod, ListCommunityTopics,
    (&self, std::string_view algorithm,
     std::int32_t community_id) requires(self.ListCommunityTopics(algorithm,
                                                                  community_id))
        ->Result<std::vector<domain::CommunityTopic>>);
anyany_method_n(ListAllTopicsMethod, ListAllTopics,
                (&self) requires(self.ListAllTopics())
                    ->Result<std::vector<domain::TopicInfo>>);
anyany_method_n(ListClusterMetadataMethod, ListClusterMetadata,
                (&self, std::string_view algorithm) requires(
                    self.ListClusterMetadata(algorithm))
                    ->Result<std::vector<domain::ClusterMetadata>>);
anyany_method_n(
    ListClustersByTopicMethod, ListClustersByTopic,
    (&self, std::string_view algorithm,
     std::string_view topic_id) requires(self.ListClustersByTopic(algorithm,
                                                                  topic_id))
        ->Result<std::vector<domain::ClusterByTopic>>);
anyany_method_n(
    GetClusterContentMethod, GetClusterContent,
    (&self, std::string_view algorithm,
     std::int32_t community_id) requires(self.GetClusterContent(algorithm,
                                                                community_id))
        ->Result<domain::ClusterContent>);
anyany_method_n(SaveBigclamResultsMethod, SaveBigClamResults,
                (&self, std::span<const domain::Membership> memberships,
                 std::span<const domain::CommunityTopic>
                     topics) requires(self.SaveBigClamResults(memberships,
                                                              topics))
                    ->Result<std::int64_t>);

// NOLINTEND(bugprone-crtp-constructor-accessibility)

using AnyCommunityRepository =
    aa::any_with<SaveLeidenResultsMethod, ListCommunitiesMethod,
                 ListCommunityTopicsMethod, ListAllTopicsMethod,
                 ListClusterMetadataMethod, ListClustersByTopicMethod,
                 GetClusterContentMethod, SaveBigclamResultsMethod>;

}  // namespace schools::repository
