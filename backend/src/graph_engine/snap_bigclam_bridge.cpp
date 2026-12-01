#include "graph_engine/snap_bigclam_bridge.hpp"

#include "Snap.h"
#include "agmfast.h"

#include <limits>
#include <mutex>

namespace schools::graph::snap_bridge {
namespace {

class OpenMpThreads {
 public:
  explicit OpenMpThreads(int threads) : previous_(omp_get_max_threads()) {
    omp_set_num_threads(threads);
  }
  ~OpenMpThreads() { omp_set_num_threads(previous_); }

  OpenMpThreads(const OpenMpThreads&) = delete;
  OpenMpThreads& operator=(const OpenMpThreads&) = delete;
  OpenMpThreads(OpenMpThreads&&) = delete;
  OpenMpThreads& operator=(OpenMpThreads&&) = delete;

 private:
  int previous_;
};

}  // namespace

Output Run(const domain::Edge* edges, std::size_t edge_count,
           const Options& options) {
  // SNAP has shared state and OpenMP settings. Serialize library invocations.
  static std::mutex bigclam_mutex;
  const std::scoped_lock lock(bigclam_mutex);
  if (edges == nullptr || edge_count == 0 || options.communities <= 0 ||
      options.threads <= 0 ||
      options.seed < 0) {
    return {{}, Failure::kInvalidArgument,
            "invalid BigCLAM input or options"};
  }

  const PUNGraph graph = TUNGraph::New();
  for (std::size_t index = 0; index < edge_count; ++index) {
    const domain::Edge& edge = edges[index];
    if (edge.source < 0 || edge.target < 0 || edge.source == edge.target ||
        edge.weight <= 0) {
      return {{}, Failure::kInvalidArgument, "invalid BigCLAM edge"};
    }
    if (!graph->IsNode(edge.source)) {
      graph->AddNode(edge.source);
    }
    if (!graph->IsNode(edge.target)) {
      graph->AddNode(edge.target);
    }
    if (!graph->IsEdge(edge.source, edge.target)) {
      graph->AddEdge(edge.source, edge.target);
    }
  }
  if (graph->GetNodes() > std::numeric_limits<int>::max() / 1000) {
    return {{}, Failure::kInvalidArgument,
            "BigCLAM graph exceeds the iteration limit"};
  }

  const OpenMpThreads thread_settings(options.threads);
  TAGMFast model(graph, 10, options.seed);
  model.NeighborComInit(options.communities);
  if (options.threads == 1 || graph->GetEdges() < 1000) {
    model.MLEGradAscent(0.0001, 1000 * graph->GetNodes(), "", 0.05, 0.3);
  } else {
    model.MLEGradAscentParallel(0.0001, 1000, options.threads, "", 0.05, 0.3);
  }

  TVec<TIntV> communities;
  model.GetCmtyVV(communities);
  Output output;
  for (int community = 0; community < communities.Len(); ++community) {
    for (int member = 0; member < communities[community].Len(); ++member) {
      const int node = communities[community][member];
      if (!graph->IsNode(node)) {
        return {{}, Failure::kInternal,
                "BigCLAM returned an invalid node ID"};
      }
      domain::Membership membership;
      membership.author_id = node;
      membership.community_id = community;
      output.memberships.push_back(membership);
    }
  }
  if (output.memberships.empty()) {
    return {{}, Failure::kNoMemberships,
            "BigCLAM returned no valid memberships"};
  }
  return output;
}

}  // namespace schools::graph::snap_bridge
