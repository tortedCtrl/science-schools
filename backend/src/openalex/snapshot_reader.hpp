#pragma once

#include <string_view>
#include <vector>

#include "common/error.hpp"
#include "openalex/parser.hpp"

namespace schools::openalex {

Result<std::vector<ParsedWork>> ReadSnapshotWorksFile(std::string_view url);

}  // namespace schools::openalex
