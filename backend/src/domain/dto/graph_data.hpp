#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>
#include "domain/db/edge.hpp"
#include "domain/db/membership.hpp"
#include "domain/dto/author_summary.hpp"

namespace schools::domain {

struct GraphScope {
    std::optional<std::int32_t> root;
    int depth{};
    std::size_t cap{};  // Zero requests the complete graph.
    std::optional<std::int32_t> community_id;
};

struct GraphData {
    std::vector<AuthorSummary> nodes;
    std::vector<Edge> links;
    std::vector<Membership> memberships;
};

}  // namespace schools::domain
