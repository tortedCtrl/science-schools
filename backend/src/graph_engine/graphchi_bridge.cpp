// Label propagation update adapted from GraphChi's communitydetection.cpp.
// Copyright 2012 Aapo Kyrola, Guy Blelloch, Carlos Guestrin / CMU.
// Licensed under the Apache License, Version 2.0.
#include "graph_engine/graphchi_bridge.hpp"

#include <algorithm>
#include <exception>
#include <cstdio>
#include <iostream>
#include <map>
#include <string>

#include "graphchi_basic_includes.hpp"

namespace {

// Adapted from GraphChi's Apache-2.0 example_apps/communitydetection.cpp.
// Each endpoint owns one label in the disk-backed edge record.
struct BidirectionalLabel {
  graphchi::vid_t lower;
  graphchi::vid_t upper;
};

graphchi::vid_t NeighborLabel(const BidirectionalLabel& labels,
                              graphchi::vid_t self, graphchi::vid_t neighbor) {
  return self < neighbor ? labels.upper : labels.lower;
}

void SetOwnLabel(BidirectionalLabel& labels, graphchi::vid_t self,
                 graphchi::vid_t neighbor, graphchi::vid_t label) {
  if (self < neighbor) {
    labels.lower = label;
  } else {
    labels.upper = label;
  }
}

}  // namespace

namespace schools_graphchi {
namespace {

class LabelPropagation final
    : public graphchi::GraphChiProgram<graphchi::vid_t, BidirectionalLabel> {
 public:
  void update(
      graphchi::graphchi_vertex<graphchi::vid_t, BidirectionalLabel>& vertex,
      graphchi::graphchi_context& context) override {
    const auto self = vertex.id();
    graphchi::vid_t label = self;
    if (context.iteration == 0) {
      vertex.set_data(self);
      context.scheduler->add_task(self);
    } else {
      if (vertex.num_edges() == 0) {
        return;
      }
      std::map<graphchi::vid_t, int> counts;
      int best_count = 0;
      for (int index = 0; index < vertex.num_edges(); ++index) {
        auto* edge = vertex.edge(index);
        const auto neighbor =
            NeighborLabel(edge->get_data(), self, edge->vertex_id());
        const int count = ++counts[neighbor];
        if (count > best_count || (count == best_count && neighbor > label)) {
          best_count = count;
          label = neighbor;
        }
      }
    }
    if (context.iteration != 0 && label == vertex.get_data()) {
      return;
    }
    vertex.set_data(label);
    for (int index = 0; index < vertex.num_edges(); ++index) {
      auto* edge = vertex.edge(index);
      auto labels = edge->get_data();
      SetOwnLabel(labels, self, edge->vertex_id(), label);
      edge->set_data(labels);
      if (context.iteration != 0) {
        context.scheduler->add_task(edge->vertex_id());
      }
    }
  }
};

class DiskGraphChiEngine final
    : public graphchi::graphchi_engine<graphchi::vid_t, BidirectionalLabel> {
 public:
  using graphchi_engine::graphchi_engine;

 protected:
  // NOLINTNEXTLINE(readability-identifier-naming): GraphChi virtual method.
  bool is_inmemory_mode() override { return false; }
};

}  // namespace

std::string RunGraphChiFile(const std::string& filename, int threads,
                            int memory_mb, bool force_disk) {
  try {
    graphchi::_argc = 0;
    graphchi::_argv = nullptr;
    graphchi::_cmd_configured = true;
    graphchi::conf.clear();
    graphchi::set_conf("filetype", "edgelist");
    graphchi::set_conf("membudget_mb", std::to_string(memory_mb));
    graphchi::set_conf("cachesize_mb", "0");
    graphchi::set_conf("execthreads", std::to_string(threads));
    graphchi::set_conf("loadthreads", "1");
    graphchi::set_conf("niothreads", "1");
    graphchi::set_conf("metrics.reporter", "console");

    const int shards =
        graphchi::convert_if_notexists<BidirectionalLabel>(filename, "auto");
    graphchi::metrics metrics("graphchi-label-propagation");
    LabelPropagation program_instance;
    if (force_disk) {
      DiskGraphChiEngine engine{filename, shards, true, metrics};
      engine.run(program_instance, 20);
    } else {
      graphchi::graphchi_engine<graphchi::vid_t, BidirectionalLabel> engine{
          filename, shards, true, metrics};
      engine.run(program_instance, 20);
    }
    return {};
  } catch (const std::exception& error) {
    return error.what();
  } catch (const char* error) {
    return error;
  }
}

}  // namespace schools_graphchi

// Publish the labels only after engine.run returns. GraphChi can call exit(0)
// on an I/O failure, so exit status alone cannot certify a complete run.
int main(int argc, char** argv) {
  if (argc != 5) {
    return 1;
  }
  try {
    const std::string input{argv[1]};
    const auto error = schools_graphchi::RunGraphChiFile(
        input, std::stoi(argv[2]), std::stoi(argv[3]),
        std::string{argv[4]} == "disk");
    if (!error.empty()) {
      std::cerr << error << std::endl;
      return 1;
    }
    return std::rename((input + ".4B.vout").c_str(),
                       (input + ".labels").c_str()) == 0 ? 0 : 1;
  } catch (const std::exception& error) {
    std::cerr << error.what() << std::endl;
    return 1;
  }
}
