#pragma once

#include <httplib.h>

namespace schools::semantic {
class E5Embedder;
}

namespace schools::repository {
class ArticleSearchRepository;
}

namespace schools::api {

void HandleSemanticSearch(const httplib::Request& request,
                          httplib::Response& response,
                          semantic::E5Embedder* embedder,
                          repository::ArticleSearchRepository& article_search);

void RegisterSemanticRoutes(
    httplib::Server& server, semantic::E5Embedder* embedder,
    repository::ArticleSearchRepository& article_search);

}  // namespace schools::api
