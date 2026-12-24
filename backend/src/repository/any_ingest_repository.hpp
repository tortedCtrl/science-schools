#pragma once

#include <anyany/anyany.hpp>
#include <anyany/anyany_macro.hpp>
#include <span>
#include <string_view>
#include <cstddef>
#include <filesystem>
#include <string>
#include <unordered_set>

#include "common/config.hpp"
#include "common/error.hpp"
#include "domain/db/article.hpp"
#include "domain/db/author.hpp"
#include "domain/db/author_article.hpp"
#include "domain/db/community_topic.hpp"
#include "domain/db/edge.hpp"
#include "domain/db/membership.hpp"
#include "domain/internal/ingest_result.hpp"
#include "graph_engine/graphchi_wrapper.hpp"
#include "openalex/snapshot_manifest.hpp"

namespace schools::repository {

// AnyAny generates CRTP plugins with public constructors.
// NOLINTBEGIN(bugprone-crtp-constructor-accessibility)
anyany_method_n(SaveGraphMethod, SaveGraph,
                (&self, std::span<const domain::Author> authors,
                 std::span<const domain::Edge> edges,
                 std::span<const domain::Article> articles,
                 std::span<const domain::AuthorArticle>
                     links) requires(self.SaveGraph(authors, edges, articles,
                                                    links))
                    ->Status);
anyany_method_n(
    PublishSnapshotMethod, PublishSnapshot,
    (&self, std::string_view release_date, double download_percent,
     std::span<const domain::Author> authors,
     std::span<const domain::Edge> edges,
     std::span<const domain::Article> articles,
     std::span<const domain::AuthorArticle> links,
     std::span<const domain::Membership> leiden,
     std::span<const domain::CommunityTopic> leiden_topics,
     std::span<const domain::Membership> bigclam,
     std::span<const domain::CommunityTopic> bigclam_topics,
     const graph::GraphChiOptions& options, Algorithms algorithms) requires(self.PublishSnapshot(release_date,
                                                       download_percent,
                                                       authors, edges, articles,
                                                       links, leiden,
                                                       leiden_topics, bigclam,
                                                       bigclam_topics, options, algorithms))
        ->Status);
anyany_method_n(
    ReplaceGraphFromSnapshotMethod, ReplaceGraphFromSnapshot,
    (&self,
     const openalex::SnapshotSelection& selection,
     std::span<const std::filesystem::path> local_files,
     bool filter_russian_authors,
     const std::unordered_set<std::string>& russian_author_ids,
     double percent,
     const graph::GraphChiOptions& options,
     std::size_t workers)
        requires(self.ReplaceGraphFromSnapshot(
            selection,
            local_files,
            filter_russian_authors,
            russian_author_ids,
            percent,
            options,
            workers))
        ->Result<domain::SnapshotImportResult>);
anyany_method_n(
    ClusterGraphChiMethod, ClusterGraphChi,
    (&self, const graph::GraphChiOptions& options)
        requires(self.ClusterGraphChi(options))
        ->Result<domain::IngestResult>);

// NOLINTEND(bugprone-crtp-constructor-accessibility)

using AnyIngestRepository =
    aa::any_with<SaveGraphMethod, PublishSnapshotMethod,
                 ReplaceGraphFromSnapshotMethod, ClusterGraphChiMethod>;

}  // namespace schools::repository
