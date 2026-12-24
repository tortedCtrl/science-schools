#pragma once

#include <span>

namespace schools::graph {

class ClusteringBenchmark {
 public:
  // Arguments after --benchmark. Returns a process exit code.
  static int Run(std::span<char* const> args);
};

}  // namespace schools::graph
