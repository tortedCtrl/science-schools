#pragma once

#include <anyany/anyany.hpp>
#include <anyany/anyany_macro.hpp>
#include <string_view>
#include <vector>

#include "common/error.hpp"
#include "domain/db/edge.hpp"
#include "domain/dto/graph_data.hpp"
#include "domain/internal/article_topic_input.hpp"

namespace schools::repository {

// AnyAny generates CRTP plugins with public constructors.
// NOLINTBEGIN(bugprone-crtp-constructor-accessibility)
anyany_method_n(
    ListEdgesMethod, ListEdges,
    (&self, std::size_t max_edges) requires(self.ListEdges(max_edges))
        ->Result<std::vector<domain::Edge>>);
anyany_method_n(GetGraphMethod, GetGraph,
                (&self,
                 std::string_view algorithm, domain::GraphScope scope)
                    requires(self.GetGraph(algorithm, scope))
                    ->Result<domain::GraphData>);
anyany_method_n(GetArticleTopicInputsMethod, GetArticleTopicInputs,
                (&self) requires(self.GetArticleTopicInputs())
                    ->Result<std::vector<domain::ArticleTopicInput>>);

// NOLINTEND(bugprone-crtp-constructor-accessibility)

using AnyGraphRepository =
    aa::any_with<ListEdgesMethod, GetGraphMethod, GetArticleTopicInputsMethod>;

}  // namespace schools::repository
