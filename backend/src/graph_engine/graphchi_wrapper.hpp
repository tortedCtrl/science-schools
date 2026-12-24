#pragma once

#include <filesystem>

#include "common/error.hpp"

namespace schools::graph {

struct GraphChiOptions {
  int threads{2};
  int memory_mb{256};
  bool force_disk{};
};

class GraphChiWrapper {
 public:
  static Status Run(const std::filesystem::path& edges,
                    const GraphChiOptions& options);
};

}  // namespace schools::graph
