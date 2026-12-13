#pragma once

#include <soci/soci.h>

#include <cstdint>
#include <span>
#include <string_view>

#include "domain/db/community_topic.hpp"
#include "domain/db/membership.hpp"

namespace schools::repository {

void InsertMemberships(soci::session& sql,
                       std::span<const domain::Membership> memberships,
                       std::int64_t run_id);

std::int64_t SaveCommunityResults(
    soci::session& sql, std::string_view algorithm,
    std::span<const domain::Membership> memberships,
    std::span<const domain::CommunityTopic> topics);

}  // namespace schools::repository
