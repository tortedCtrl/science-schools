#pragma once

#include <anyany/anyany.hpp>
#include <anyany/anyany_macro.hpp>
#include <span>
#include <string_view>

#include "common/error.hpp"
#include "domain/db/article.hpp"
#include "domain/db/author.hpp"
#include "domain/db/author_article.hpp"
#include "domain/db/community_topic.hpp"
#include "domain/db/edge.hpp"
#include "domain/db/membership.hpp"

namespace schools::repository {

// AnyAny generates CRTP plugins with public constructors.
// NOLINTBEGIN(bugprone-crtp-constructor-accessibility)
anyany_method_n(ClearImportDataMethod, ClearImportData,
                (&self) requires(self.ClearImportData())->Status);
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
     std::span<const domain::CommunityTopic>
         bigclam_topics) requires(self.PublishSnapshot(release_date,
                                                       download_percent,
                                                       authors, edges, articles,
                                                       links, leiden,
                                                       leiden_topics, bigclam,
                                                       bigclam_topics))
        ->Status);

// NOLINTEND(bugprone-crtp-constructor-accessibility)

using AnyIngestRepository =
    aa::any_with<ClearImportDataMethod, SaveGraphMethod, PublishSnapshotMethod>;

}  // namespace schools::repository
