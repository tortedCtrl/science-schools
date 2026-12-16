#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string_view>
#include <vector>

#include "common/error.hpp"
#include "openalex/parser.hpp"

namespace schools::openalex {

using SnapshotWorkSink = std::function<Status(ParsedWork&&)>;

Status StreamSnapshotWorksFile(std::string_view url,
                               const SnapshotWorkSink& sink,
                               std::atomic<std::uint64_t>* received = nullptr);

Result<std::vector<ParsedWork>> ReadSnapshotWorksFile(std::string_view url);

}  // namespace schools::openalex
