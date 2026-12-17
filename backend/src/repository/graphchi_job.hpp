#pragma once

#include <soci/soci.h>

#include <cstdint>

#include "common/error.hpp"
#include "domain/internal/ingest_result.hpp"
#include "graph_engine/graphchi_wrapper.hpp"

namespace schools::repository {

enum class AuthorIds : std::uint8_t { kArbitrary, kDenseSnapshot };

Result<domain::IngestResult> RunGraphChiJob(
    soci::session& sql, const graph::GraphChiOptions& options,
    AuthorIds ids = AuthorIds::kArbitrary);

}  // namespace schools::repository
