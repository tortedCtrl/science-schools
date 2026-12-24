#include "graph_engine/graphchi_wrapper.hpp"

#include <spawn.h>
#include <sys/wait.h>

#include <array>
#include <cerrno>
#include <string>
#include <system_error>

extern char** environ;

namespace schools::graph {

Status GraphChiWrapper::Run(const std::filesystem::path& edges,
                            const GraphChiOptions& options) {
  std::string worker = GRAPHCHI_WORKER_PATH;
  if (!std::filesystem::exists(worker)) {
    worker = "/usr/local/bin/graphchi_worker";
  }
  auto input = edges.string();
  auto workers = std::to_string(options.threads);
  auto memory = std::to_string(options.memory_mb);
  std::string mode = options.force_disk ? "disk" : "auto";
  std::array<char*, 6> args{worker.data(), input.data(), workers.data(),
                            memory.data(), mode.data(), nullptr};
  pid_t pid{};
  const int error = posix_spawn(&pid, worker.c_str(), nullptr, nullptr, args.data(),
                                environ);
  if (error != 0) {
    return MakeError(Errc::kInternal, "cannot start GraphChi: {}",
                     std::generic_category().message(error));
  }
  int status{};
  while (waitpid(pid, &status, 0) == -1) {
    if (errno != EINTR) {
      return MakeError(Errc::kInternal, "cannot wait for GraphChi: {}",
                       std::generic_category().message(errno));
    }
  }
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0 ||
      !std::filesystem::exists(input + ".labels")) {
    return MakeError(Errc::kInternal, "GraphChi failed (wait status {})", status);
  }
  return {};
}

}  // namespace schools::graph
