#ifndef SCHOOLS_GRAPH_ENGINE_GRAPHCHI_BRIDGE_HPP_
#define SCHOOLS_GRAPH_ENGINE_GRAPHCHI_BRIDGE_HPP_

#include <string>

namespace schools_graphchi {

// C++14 adapter; GraphChi uses interfaces removed in newer C++ standards.
std::string RunGraphChiFile(const std::string& filename, int threads,
                            int memory_mb, bool force_disk);

}  // namespace schools_graphchi

#endif  // SCHOOLS_GRAPH_ENGINE_GRAPHCHI_BRIDGE_HPP_
