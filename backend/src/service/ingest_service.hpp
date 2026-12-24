#pragma once

#include <span>
#include <vector>

#include "common/config.hpp"
#include "common/error.hpp"
#include "domain/models.hpp"
#include "openalex/snapshot_manifest.hpp"
#include "repository/any_community_repository.hpp"
#include "repository/any_graph_repository.hpp"
#include "repository/any_ingest_repository.hpp"
#include "service/any_ingest_source.hpp"

namespace schools::service {

// Coordinates data loading, graph construction, clustering and storage.
class IngestService {
 public:
  IngestService(const Config& config,
                repository::AnyIngestRepository::ref repository,
                repository::AnyCommunityRepository::ref communities,
                repository::AnyGraphRepository::ref graph,
                AnyIngestSource::ref source);

  Result<domain::IngestResult> Run();
  Result<domain::IngestResult> RunSnapshot(
      const openalex::SnapshotSelection& selection);
  Result<domain::IngestResult> RunFromDatabase();
  Result<domain::IngestResult> RunFromDatabase(Algorithms selected);

 private:
  const Config& config_;
  repository::AnyIngestRepository::ref repository_;
  repository::AnyCommunityRepository::ref communities_;
  repository::AnyGraphRepository::ref graph_;
  AnyIngestSource::ref source_;
};

}  // namespace schools::service
