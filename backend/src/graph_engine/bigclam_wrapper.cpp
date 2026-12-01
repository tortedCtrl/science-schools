#include "graph_engine/bigclam_wrapper.hpp"

#include <utility>

#include "graph_engine/snap_bigclam_bridge.hpp"

namespace schools::graph {

Result<std::vector<domain::Membership>> BigClamWrapper::Run(
    std::span<const domain::Edge> edges, const BigClamOptions& options) {
  auto result = snap_bridge::Run(
      edges.data(), edges.size(),
      {.communities = options.communities,
       .threads = options.threads,
       .seed = options.seed});
  switch (result.failure) {
    case snap_bridge::Failure::kNone:
      return std::move(result.memberships);
    case snap_bridge::Failure::kInvalidArgument:
      return MakeError(Errc::kInvalidArgument, "BigCLAM: {}", result.message);
    case snap_bridge::Failure::kNoMemberships:
      return MakeError(Errc::kParse, "BigCLAM: {}", result.message);
    case snap_bridge::Failure::kInternal:
      return MakeError(Errc::kInternal, "BigCLAM: {}", result.message);
  }
  return MakeError(Errc::kInternal, "unknown BigCLAM failure");
}

}  // namespace schools::graph
