#pragma once

#include <anyany/anyany.hpp>
#include <anyany/anyany_macro.hpp>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "common/error.hpp"
#include "domain/dto/author_card.hpp"
#include "domain/dto/author_by_topic.hpp"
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
anyany_method_n(
    ListAuthorsByTopicMethod, ListAuthorsByTopic,
    (&self,
     std::string_view topic_id,
     std::string_view organization,
     std::string_view author_name,
     std::int32_t min_articles,
     std::int32_t limit,
     std::int32_t offset,
     std::int32_t year_from,
     std::int32_t year_to,
     double min_score,
     std::int32_t min_collaborators,
     std::string_view sort)
        requires(self.ListAuthorsByTopic(
            topic_id, organization, author_name, min_articles, limit, offset,
            year_from, year_to, min_score, min_collaborators, sort))
            ->Result<std::vector<domain::AuthorByTopic>>);
anyany_method_n(GetAuthorCardMethod, GetAuthorCard,
                (&self,
                 std::int32_t author_id) requires(self.GetAuthorCard(author_id))
                    ->Result<std::optional<domain::AuthorCard>>);

// NOLINTEND(bugprone-crtp-constructor-accessibility)

using AnyAuthorRepository =
    aa::any_with<SearchAuthorsMethod,
                 ListAuthorsMethod,
                 ListAuthorsByTopicMethod,
                 GetAuthorCardMethod>;

}  // namespace schools::repository
