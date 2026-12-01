#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "domain/db/edge.hpp"
#include "domain/db/membership.hpp"

namespace schools::graph::snap_bridge {

struct Options {
  int communities;
  int threads;
  int seed;
};

enum class Failure : std::uint8_t {
  kNone,
  kInvalidArgument,
  kNoMemberships,
  kInternal
};

struct Output {
  std::vector<domain::Membership> memberships;
  Failure failure{Failure::kNone};
  std::string message;
};

Output Run(const domain::Edge* edges, std::size_t edge_count,
           const Options& options);

}  // namespace schools::graph::snap_bridge
