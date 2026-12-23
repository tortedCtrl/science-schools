#pragma once

#include <anyany/anyany.hpp>
#include <anyany/anyany_macro.hpp>
#include <span>
#include <vector>

#include "common/error.hpp"
#include "domain/models.hpp"

namespace schools::service {

// AnyAny generates CRTP plugins with public constructors.
// NOLINTBEGIN(bugprone-crtp-constructor-accessibility)
anyany_method_n(
    LoadAuthorsMethod, LoadAuthors,
    (&self) requires(self.LoadAuthors())->Result<std::vector<domain::Author>>);
anyany_method_n(LoadWorksMethod, LoadWorks,
                (&self, std::span<const domain::Author> authors) requires(
                    self.LoadWorks(authors))
                    ->Result<std::vector<domain::Work>>);
// NOLINTEND(bugprone-crtp-constructor-accessibility)

using AnyIngestSource = aa::any_with<LoadAuthorsMethod, LoadWorksMethod>;

}  // namespace schools::service
