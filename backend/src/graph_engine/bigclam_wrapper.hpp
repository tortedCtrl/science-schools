#pragma once

#include <span>
#include <vector>

#include "common/error.hpp"
#include "domain/db/edge.hpp"
#include "domain/db/membership.hpp"

namespace schools::graph {

struct BigClamOptions {
  int communities{10};
  int threads{1};
  int seed{10};
};

// Calls Stanford SNAP BigCLAM on an unweighted, undirected graph in memory.
// The algorithm can assign one author to multiple communities.
class BigClamWrapper {
 public:
  static Result<std::vector<domain::Membership>> Run(
      std::span<const domain::Edge> edges,
      const BigClamOptions& options);
};

}  // namespace schools::graph
