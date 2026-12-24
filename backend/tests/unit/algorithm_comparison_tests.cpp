#include <algorithm>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <map>
#include <set>
#include <string_view>
#include <utility>
#include <vector>

#include "domain/db/edge.hpp"
#include "graph_engine/bigclam_wrapper.hpp"
#include "graph_engine/leiden_wrapper.hpp"

namespace {

using schools::domain::Edge;
using Memberships = std::vector<std::set<std::int32_t>>;

struct Scenario {
  std::string_view name;
  std::int32_t vertices;
  std::int32_t expected_communities;
  std::vector<Edge> edges;
  Memberships truth;
};

struct Metrics {
  // Counts the distinct communities returned by the algorithm.
  std::size_t communities{0};
  // Counts authors assigned to at least one community.
  std::size_t covered{0};
  // Counts authors assigned to more than one community.
  std::size_t multiple{0};
  // Measures the fraction of predicted author pairs confirmed by ground truth.
  double pair_precision{0.0};
  // Measures how many ground-truth same-community pairs were recovered.
  double pair_recall{0.0};
  // Balances precision and recall to penalize false merges and missed pairs.
  double pair_f1{0.0};
  // Scores the best one-to-one Jaccard matching, penalizing unmatched groups.
  double community_match{0.0};
  // Records runtime in milliseconds without enforcing a time limit.
  double elapsed_ms{0.0};
};

void AddEdge(Scenario& scenario, std::int32_t first, std::int32_t second,
             std::int32_t weight = 1) {
  scenario.edges.push_back(
      {.source = first, .target = second, .weight = weight});
}

void AddClique(Scenario& scenario, std::int32_t first, std::int32_t last,
               std::int32_t community, std::int32_t weight = 1) {
  for (auto vertex = first; vertex < last; ++vertex) {
    scenario.truth[vertex].insert(community);
    for (auto other = vertex + 1; other < last; ++other) {
      AddEdge(scenario, vertex, other, weight);
    }
  }
}

Scenario TwoCliques() {
  Scenario scenario{.name = "two cliques with one bridge",
                    .vertices = 16,
                    .expected_communities = 2,
                    .edges = {},
                    .truth = Memberships(16)};
  AddClique(scenario, 0, 8, 0);
  AddClique(scenario, 8, 16, 1);
  AddEdge(scenario, 7, 8);
  return scenario;
}

Scenario SharedAuthor() {
  Scenario scenario{.name = "two cliques with one shared author",
                    .vertices = 15,
                    .expected_communities = 2,
                    .edges = {},
                    .truth = Memberships(15)};
  AddClique(scenario, 0, 8, 0);
  AddClique(scenario, 7, 15, 1);
  return scenario;
}

Scenario CrossLinks() {
  Scenario scenario{.name = "three groups with cross links",
                    .vertices = 24,
                    .expected_communities = 3,
                    .edges = {},
                    .truth = Memberships(24)};
  for (std::int32_t group = 0; group < 3; ++group) {
    AddClique(scenario, group * 8, (group * 8) + 8, group, 3);
  }
  for (std::int32_t vertex = 0; vertex < 6; ++vertex) {
    AddEdge(scenario, vertex, vertex + 8);
    AddEdge(scenario, vertex + 8, vertex + 16);
  }
  return scenario;
}

Scenario UnequalGroups() {
  Scenario scenario{.name = "large and small group",
                    .vertices = 21,
                    .expected_communities = 2,
                    .edges = {},
                    .truth = Memberships(21)};
  AddClique(scenario, 0, 16, 0);
  AddClique(scenario, 16, 21, 1);
  AddEdge(scenario, 15, 16);
  return scenario;
}

bool SharesCommunity(const std::set<std::int32_t>& first,
                     const std::set<std::int32_t>& second) {
  return std::ranges::any_of(
      first, [&](const auto community) { return second.contains(community); });
}

double CommunityMatch(const Scenario& scenario, const Memberships& predicted) {
  std::vector<std::set<std::size_t>> expected_groups(
      scenario.expected_communities);
  std::map<std::int32_t, std::set<std::size_t>> predicted_groups;
  for (std::size_t vertex = 0; vertex < predicted.size(); ++vertex) {
    for (const auto community : scenario.truth[vertex]) {
      expected_groups[community].insert(vertex);
    }
    for (const auto community : predicted[vertex]) {
      predicted_groups[community].insert(vertex);
    }
  }

  const std::size_t states = std::size_t{1} << expected_groups.size();
  std::vector<double> best(states, -1.0);
  best[0] = 0.0;
  for (const auto& [community, members] : predicted_groups) {
    (void)community;
    auto next = best;
    for (std::size_t mask = 0; mask < states; ++mask) {
      if (best[mask] < 0.0) {
        continue;
      }
      for (std::size_t target = 0; target < expected_groups.size(); ++target) {
        const std::size_t bit = std::size_t{1} << target;
        if ((mask & bit) != 0) {
          continue;
        }
        std::size_t intersection = 0;
        for (const auto member : members) {
          intersection += static_cast<std::size_t>(
              expected_groups[target].contains(member));
        }
        const std::size_t union_size =
            members.size() + expected_groups[target].size() - intersection;
        const double jaccard = union_size == 0
                                   ? 0.0
                                   : static_cast<double>(intersection) /
                                         static_cast<double>(union_size);
        next[mask | bit] = std::max(next[mask | bit], best[mask] + jaccard);
      }
    }
    best = std::move(next);
  }
  return *std::ranges::max_element(best) /
         static_cast<double>(
             std::max(predicted_groups.size(), expected_groups.size()));
}

Metrics Evaluate(const Scenario& scenario, const Memberships& predicted,
                 double elapsed_ms) {
  std::set<std::int32_t> communities;
  Metrics metrics{.elapsed_ms = elapsed_ms};
  for (const auto& memberships : predicted) {
    metrics.covered += static_cast<std::size_t>(!memberships.empty());
    metrics.multiple += static_cast<std::size_t>(memberships.size() > 1);
    communities.insert(memberships.begin(), memberships.end());
  }
  metrics.communities = communities.size();

  std::size_t true_positive = 0;
  std::size_t false_positive = 0;
  std::size_t false_negative = 0;
  for (std::size_t first = 0; first < predicted.size(); ++first) {
    for (std::size_t second = first + 1; second < predicted.size(); ++second) {
      const bool expected =
          SharesCommunity(scenario.truth[first], scenario.truth[second]);
      const bool actual = SharesCommunity(predicted[first], predicted[second]);
      true_positive += static_cast<std::size_t>(expected && actual);
      false_positive += static_cast<std::size_t>(!expected && actual);
      false_negative += static_cast<std::size_t>(expected && !actual);
    }
  }
  metrics.pair_precision =
      true_positive + false_positive == 0
          ? 0.0
          : static_cast<double>(true_positive) /
                static_cast<double>(true_positive + false_positive);
  metrics.pair_recall =
      true_positive + false_negative == 0
          ? 0.0
          : static_cast<double>(true_positive) /
                static_cast<double>(true_positive + false_negative);
  metrics.pair_f1 = metrics.pair_precision + metrics.pair_recall == 0.0
                        ? 0.0
                        : 2.0 * metrics.pair_precision * metrics.pair_recall /
                              (metrics.pair_precision + metrics.pair_recall);
  metrics.community_match = CommunityMatch(scenario, predicted);
  return metrics;
}

Metrics RunLeiden(const Scenario& scenario, double resolution = 1.0) {
  std::vector<schools::graph::CoauthorshipEdge> edges;
  edges.reserve(scenario.edges.size());
  for (const auto& edge : scenario.edges) {
    edges.push_back({.source_id = static_cast<std::uint32_t>(edge.source),
                     .target_id = static_cast<std::uint32_t>(edge.target),
                     .weight = 1});
  }
  const auto started = std::chrono::steady_clock::now();
  const auto labels =
      schools::graph::LeidenWrapper::RunLeiden(edges, resolution);
  const auto elapsed = std::chrono::steady_clock::now() - started;
  REQUIRE(labels.size() == static_cast<std::size_t>(scenario.vertices));
  Memberships predicted(scenario.vertices);
  for (std::size_t vertex = 0; vertex < labels.size(); ++vertex) {
    predicted[vertex].insert(static_cast<std::int32_t>(labels[vertex]));
  }
  return Evaluate(scenario, predicted,
                  std::chrono::duration<double, std::milli>(elapsed).count());
}

Metrics RunBigClam(const Scenario& scenario, int communities) {
  const auto started = std::chrono::steady_clock::now();
  const auto result =
      schools::graph::BigClamWrapper::Run(scenario.edges, communities, 1);
  const auto elapsed = std::chrono::steady_clock::now() - started;
  REQUIRE(result.has_value());
  Memberships predicted(scenario.vertices);
  for (const auto& membership : *result) {
    REQUIRE(membership.author_id >= 0);
    REQUIRE(membership.author_id < scenario.vertices);
    predicted[membership.author_id].insert(membership.community_id);
  }
  return Evaluate(scenario, predicted,
                  std::chrono::duration<double, std::milli>(elapsed).count());
}

void Log(std::string_view scenario, std::string_view algorithm,
         const Metrics& metrics) {
  std::cerr << std::fixed << std::setprecision(3) << "scenario=" << scenario
            << " algorithm=" << algorithm
            << " communities=" << metrics.communities
            << " covered=" << metrics.covered
            << " multiple=" << metrics.multiple
            << " pair_precision=" << metrics.pair_precision
            << " pair_recall=" << metrics.pair_recall
            << " pair_f1=" << metrics.pair_f1
            << " community_match=" << metrics.community_match
            << " elapsed_ms=" << metrics.elapsed_ms << '\n';
}

void CheckBaseline(const Scenario& scenario, const Metrics& metrics,
                   double minimum_pair_f1, double minimum_community_match) {
  // The thresholds allow limited heuristic variation on planted groups.
  // They are independent of numeric community IDs and measured runtimes.
  INFO("scenario=" << scenario.name << " pair_f1=" << metrics.pair_f1
                   << " community_match=" << metrics.community_match);
  CHECK(metrics.covered == static_cast<std::size_t>(scenario.vertices));
  CHECK(metrics.communities ==
        static_cast<std::size_t>(scenario.expected_communities));
  CHECK(metrics.pair_f1 >= minimum_pair_f1);
  CHECK(metrics.community_match >= minimum_community_match);
}

TEST_CASE("both algorithms recover two groups connected by one bridge",
          "[algorithm][comparison]") {
  const auto scenario = TwoCliques();
  const auto leiden = RunLeiden(scenario);
  const auto bigclam = RunBigClam(scenario, scenario.expected_communities);
  Log(scenario.name, "Leiden", leiden);
  Log(scenario.name, "BigCLAM", bigclam);

  CheckBaseline(scenario, leiden, 0.95, 0.95);
  CheckBaseline(scenario, bigclam, 0.95, 0.95);
  CHECK(leiden.multiple == 0);
  CHECK(bigclam.multiple == 0);
}

TEST_CASE("BigCLAM recovers a shared author on the same graph as Leiden",
          "[algorithm][comparison]") {
  const auto scenario = SharedAuthor();
  const auto leiden = RunLeiden(scenario);
  const auto bigclam = RunBigClam(scenario, scenario.expected_communities);
  Log(scenario.name, "Leiden", leiden);
  Log(scenario.name, "BigCLAM", bigclam);

  CheckBaseline(scenario, leiden, 0.90, 0.90);
  CheckBaseline(scenario, bigclam, 0.95, 0.95);
  CHECK(leiden.multiple == 0);
  CHECK(bigclam.multiple == 1);
}

TEST_CASE("both algorithms recover groups despite cross links",
          "[algorithm][comparison]") {
  const auto scenario = CrossLinks();
  const auto leiden = RunLeiden(scenario);
  const auto bigclam = RunBigClam(scenario, scenario.expected_communities);
  Log(scenario.name, "Leiden", leiden);
  Log(scenario.name, "BigCLAM", bigclam);

  CheckBaseline(scenario, leiden, 0.90, 0.90);
  CheckBaseline(scenario, bigclam, 0.90, 0.90);
}

TEST_CASE("both algorithms recover groups of unequal sizes",
          "[algorithm][comparison]") {
  const auto scenario = UnequalGroups();
  const auto leiden = RunLeiden(scenario);
  const auto bigclam = RunBigClam(scenario, scenario.expected_communities);
  Log(scenario.name, "Leiden", leiden);
  Log(scenario.name, "BigCLAM", bigclam);

  CheckBaseline(scenario, leiden, 0.90, 0.90);
  CheckBaseline(scenario, bigclam, 0.90, 0.90);
}

TEST_CASE("community match penalizes a duplicate predicted group",
          "[algorithm][comparison]") {
  const auto scenario = SharedAuthor();
  auto predicted = scenario.truth;
  for (auto& memberships : predicted) {
    if (memberships.contains(0)) {
      memberships.insert(2);
    }
  }

  const auto metrics = Evaluate(scenario, predicted, 0.0);

  CHECK(metrics.pair_f1 == Catch::Approx(1.0));
  CHECK(metrics.communities == 3);
  CHECK(metrics.community_match == Catch::Approx(2.0 / 3.0));
}

TEST_CASE("comparison metrics ignore arbitrary community IDs",
          "[algorithm][comparison]") {
  const auto scenario = TwoCliques();
  Memberships predicted(scenario.vertices);
  for (std::size_t vertex = 0; vertex < predicted.size(); ++vertex) {
    predicted[vertex].insert(scenario.truth[vertex].contains(0) ? 20 : 10);
  }

  const auto metrics = Evaluate(scenario, predicted, 0.0);

  CHECK(metrics.pair_f1 == Catch::Approx(1.0));
  CHECK(metrics.community_match == Catch::Approx(1.0));
}

TEST_CASE("configured Leiden resolution on the shared author graph",
          "[algorithm][comparison][diagnostic]") {
  const auto scenario = SharedAuthor();
  const auto leiden = RunLeiden(scenario, 1.25);
  Log(scenario.name, "Leiden resolution=1.25", leiden);

  CHECK(leiden.covered == static_cast<std::size_t>(scenario.vertices));
  CHECK(leiden.communities >= 1);
  CHECK(leiden.communities <= static_cast<std::size_t>(scenario.vertices));
  CHECK(leiden.multiple == 0);
  CHECK(std::isfinite(leiden.pair_f1));
  CHECK(std::isfinite(leiden.community_match));
}

TEST_CASE("configured Leiden resolution on unequal groups",
          "[algorithm][comparison][diagnostic]") {
  const auto scenario = UnequalGroups();
  const auto leiden = RunLeiden(scenario, 1.25);
  Log(scenario.name, "Leiden resolution=1.25", leiden);

  CHECK(leiden.covered == static_cast<std::size_t>(scenario.vertices));
  CHECK(leiden.communities >= 1);
  CHECK(leiden.communities <= static_cast<std::size_t>(scenario.vertices));
  CHECK(leiden.multiple == 0);
  CHECK(std::isfinite(leiden.pair_f1));
  CHECK(std::isfinite(leiden.community_match));
}

}  // namespace
