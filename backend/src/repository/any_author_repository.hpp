#pragma once

#include <anyany/anyany.hpp>
#include <anyany/anyany_macro.hpp>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "common/error.hpp"
#include "domain/dto/author_card.hpp"
#include "domain/dto/author_summary.hpp"

namespace schools::repository {

// AnyAny generates CRTP plugins with public constructors.
// NOLINTBEGIN(bugprone-crtp-constructor-accessibility)
anyany_method_n(SearchAuthorsMethod, SearchAuthors,
                (&self,
                 std::string_view query) requires(self.SearchAuthors(query))
                    ->Result<std::vector<domain::AuthorSummary>>);
anyany_method_n(ListAuthorsMethod, ListAuthors,
                (&self) requires(self.ListAuthors())
                    ->Result<std::vector<domain::AuthorSummary>>);
anyany_method_n(GetAuthorCardMethod, GetAuthorCard,
                (&self,
                 std::int32_t author_id) requires(self.GetAuthorCard(author_id))
                    ->Result<std::optional<domain::AuthorCard>>);

// NOLINTEND(bugprone-crtp-constructor-accessibility)

using AnyAuthorRepository =
    aa::any_with<SearchAuthorsMethod, ListAuthorsMethod, GetAuthorCardMethod>;

}  // namespace schools::repository
