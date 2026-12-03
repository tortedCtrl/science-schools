#pragma once

#include <anyany/anyany.hpp>
#include <anyany/anyany_macro.hpp>
#include <span>

#include "common/error.hpp"
#include "domain/db/article.hpp"
#include "domain/db/author.hpp"
#include "domain/db/author_article.hpp"
#include "domain/db/edge.hpp"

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

// NOLINTEND(bugprone-crtp-constructor-accessibility)

using AnyIngestRepository =
    aa::any_with<ClearImportDataMethod, SaveGraphMethod>;

}  // namespace schools::repository
