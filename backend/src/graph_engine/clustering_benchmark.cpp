#include "graph_engine/clustering_benchmark.hpp"

#include <omp.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <map>
#include <numeric>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "graph_engine/bigclam_wrapper.hpp"
#include "graph_engine/leiden_wrapper.hpp"

namespace schools::graph {
namespace {
using Groups = std::vector<std::vector<int>>;
using Clock = std::chrono::steady_clock;
struct Sample {
  Groups truth;
  std::vector<domain::Edge> edges;
};

// Each vertex chooses distinct neighbours. Collapse reciprocal choices.
Sample Generate(int n, int k, int outside, int overlap, int seed, int neighbors) {
  std::mt19937 rng(seed);
  Groups labels(n), members(k);
  std::vector<int> order(n);
  std::iota(order.begin(), order.end(), 0);
  std::shuffle(order.begin(), order.end(), rng);
  for (int i = 0; i < n; ++i) {
    labels[order[i]].push_back(i % k);
    members[i % k].push_back(order[i]);
  }
  std::shuffle(order.begin(), order.end(), rng);
  for (int i = 0; i < n * overlap / 100; ++i) {
    int u = order[i];
    int c =
        (labels[u][0] + std::uniform_int_distribution<int>(1, k - 1)(rng)) % k;
    labels[u].push_back(c);
    members[c].push_back(u);
  }
  auto pick = [&](const auto& pool) {
    return pool[std::uniform_int_distribution<size_t>(0, pool.size() - 1)(rng)];
  };
  std::vector<std::pair<int, int>> pairs;
  pairs.reserve(static_cast<std::size_t>(neighbors) * n);
  for (int u = 0; u < n; ++u) {
    std::vector<int> chosen;
    for (int j = 0; j < neighbors; ++j) {
      int v = u;
      for (int tries = 0;; ++tries) {
        if (tries == 10000)
          throw std::runtime_error("Cannot sample neighbours");
        if (j < outside) {
          v = pick(order);
          bool shared = false;
          for (int c : labels[u])
            shared |= std::ranges::count(labels[v], c) > 0;
          if (shared) continue;
        } else {
          v = pick(members[labels[u][(j - outside) % labels[u].size()]]);
        }
        if (u != v && !std::ranges::count(chosen, v)) break;
      }
      chosen.push_back(v);
      pairs.emplace_back(std::min(u, v), std::max(u, v));
    }
  }
  std::ranges::sort(pairs);
  auto duplicates = std::ranges::unique(pairs);
  pairs.erase(duplicates.begin(), duplicates.end());
  Sample s{std::move(labels), {}};
  s.edges.reserve(pairs.size());
  for (auto [u, v] : pairs) s.edges.push_back({u, v, 1});
  return s;
}

struct Score {
  double f1, coverage, overlap_f1;
  size_t found;
};
Score Evaluate(const Groups& truth, const Groups& predicted) {
  if (truth.size() != predicted.size() || truth.empty())
    throw std::runtime_error("Bad labels");
  std::map<int, int> a, b;
  std::map<std::pair<int, int>, int> intersections;
  int covered = 0, actual = 0, detected = 0, correct = 0;
  for (size_t u = 0; u < truth.size(); ++u) {
    for (int x : truth[u]) {
      ++a[x];
      for (int y : predicted[u]) ++intersections[{x, y}];
    }
    for (int y : predicted[u]) ++b[y];
    covered += !predicted[u].empty();
    actual += truth[u].size() > 1;
    detected += predicted[u].size() > 1;
    correct += truth[u].size() > 1 && predicted[u].size() > 1;
  }
  std::map<int, double> left, right;
  for (auto [key, count] : intersections) {
    auto [x, y] = key;
    double f = 2.0 * count / (a.at(x) + b.at(y));
    left[x] = std::max(left[x], f);
    right[y] = std::max(right[y], f);
  }
  double f = 0;
  for (auto [x, v] : left) f += v / a.size();
  for (auto [y, v] : right) f += v / b.size();
  return {50 * f, 100.0 * covered / truth.size(),
          actual + detected ? 200.0 * correct / (actual + detected) : -1,
          b.size()};
}

template <typename T>
T Parse(std::string_view text) {
  T value{};
  auto end = text.data() + text.size();
  auto result = std::from_chars(text.data(), end, value);
  if (result.ec != std::errc{} || result.ptr != end)
    throw std::invalid_argument("Invalid number: " + std::string(text));
  return value;
}
}  // namespace

int ClusteringBenchmark::Run(std::span<char* const> args) try {
  int n = 200000, k = 200, outside = 2, overlap = 20, seed = 42, threads = 4;
  int count = 0;
  bool explicit_count = false;
  int neighbors{12};
  double threshold{BigClamWrapper::kDefaultThreshold};
  double gamma = 1.25;
  std::string csv;
  while (!args.empty()) {
    std::string_view flag = args.front();
    if (args.size() < 2)
      throw std::invalid_argument("Missing value for " + std::string(flag));
    std::string_view value = args[1];
    if (flag == "--vertices")
      n = Parse<int>(value);
    else if (flag == "--groups")
      k = Parse<int>(value);
    else if (flag == "--external")
      outside = Parse<int>(value);
    else if (flag == "--overlap")
      overlap = Parse<int>(value);
    else if (flag == "--seed")
      seed = Parse<int>(value);
    else if (flag == "--threads")
      threads = Parse<int>(value);
    else if (flag == "--neighbors")
      neighbors = Parse<int>(value);
    else if (flag == "--threshold")
      threshold = Parse<double>(value);
    else if (flag == "--gamma")
      gamma = Parse<double>(value);
    else if (flag == "--k") {
      count = Parse<int>(value);
      explicit_count = true;
    } else if (flag == "--csv")
      csv = value;
    else
      throw std::invalid_argument("Unknown option: " + std::string(flag));
    args = args.subspan(2);
  }
  if (!explicit_count) count = k;
  if (n < 100 || n > 1000000 || k < 4 || n / k < 30 || outside < 0 ||
      overlap < 0 || overlap > 100 || count < 1 || count > n ||
      threads < 1 || threads > 128 || !std::isfinite(gamma) || gamma <= 0)
    throw std::runtime_error("Invalid parameters");
  if (!std::isfinite(threshold) || threshold <= 0) {
    std::cerr << "--threshold must be positive and finite\n";
    return 1;
  }
  if (neighbors < 1 || neighbors >= n || outside > neighbors ||
      (overlap < 100 && neighbors - outside >= n / k + (n % k != 0))) {
    std::cerr << "Check --neighbors, --external and group size. "
                 "Each vertex must have enough distinct neighbors.\n";
    return 1;
  }
  omp_set_num_threads(threads);
  std::ofstream out;
  if (!csv.empty()) {
    constexpr std::string_view header{
        "n,edges,groups,external,overlap_pct,seed,gamma,K,threads,"
        "algorithm,found,community_f1_pct,coverage_pct,overlap_f1_pct,"
        "seconds,neighbors,threshold"};
    std::ifstream existing{csv};
    std::string first_line;
    if (std::getline(existing, first_line) && first_line != header) {
      std::cerr << "Incompatible CSV header. Choose a new --csv file.\n";
      return 1;
    }
    existing.close();
    out.open(csv, std::ios::app);
    out.exceptions(std::ios::badbit | std::ios::failbit);
    if (out.tellp() == 0) out << header << '\n';
  }
  const auto s = Generate(n, k, outside, overlap, seed, neighbors);
  auto report = [&](const char* name, const Groups& pred,
                    Clock::duration elapsed) {
    auto m = Evaluate(s.truth, pred);
    double seconds = std::chrono::duration<double>(elapsed).count();
    std::cerr << "\n"
              << name << " | groups " << m.found << " | F1 " << m.f1
              << "% | coverage " << m.coverage << "% | overlap F1 ";
    if (m.overlap_f1 >= 0)
      std::cerr << m.overlap_f1 << "%";
    else
      std::cerr << "n/a";
    std::cerr << " | " << seconds << " s\n";
    if (!out.is_open()) return;
    out << n << ',' << s.edges.size() << ',' << k << ',' << outside << ','
        << overlap << ',' << seed << ',' << gamma << ',' << count << ','
        << threads << ',' << name << ',' << m.found << ',' << m.f1 << ','
        << m.coverage << ',';
    if (m.overlap_f1 >= 0) out << m.overlap_f1;
    out << ',' << seconds << ',' << neighbors << ',' << threshold << std::endl;
  };
  std::cerr << "Vertices " << n << " | edges " << s.edges.size() << " | groups "
            << k << " | overlap " << overlap << "% | gamma " << gamma << " | K "
            << count << " | neighbors " << neighbors << " | external " << outside
            << " | threshold " << threshold << '\n';
  {
    std::vector<CoauthorshipEdge> edges;
    edges.reserve(s.edges.size());
    for (auto e : s.edges)
      edges.push_back({static_cast<uint32_t>(e.source),
                       static_cast<uint32_t>(e.target), 1});
    auto start = Clock::now();
    auto ids = LeidenWrapper::RunLeiden(edges, gamma);
    auto elapsed = Clock::now() - start;
    Groups pred(ids.size());
    for (size_t i = 0; i < ids.size(); ++i)
      pred[i].push_back(static_cast<int>(ids[i]));
    report("Leiden", pred, elapsed);
  }
  auto start = Clock::now();
  auto result = BigClamWrapper::Run(s.edges, count, threads, threshold);
  auto elapsed = Clock::now() - start;
  if (!result) throw std::runtime_error(result.error().message);
  Groups pred(n);
  for (auto m : *result) pred.at(m.author_id).push_back(m.community_id);
  report("BigCLAM", pred, elapsed);
  return 0;
} catch (const std::exception& e) {
  std::cerr << e.what() << '\n';
  return 1;
}

}  // namespace schools::graph
