#include "api/routes.hpp"

#include <spdlog/spdlog.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <system_error>

#include "service/ai/ai_service.hpp"
#include "common/error.hpp"

namespace schools::api {
namespace {

constexpr const char* kJsonContentType = "application/json";
constexpr std::size_t kMaxSummaryGraphBytes = std::size_t{10} * 1024 * 1024;

void SendJson(httplib::Response& response, const std::string& body,
              int status = 200) {
  response.status = status;
  response.set_content(body, kJsonContentType);
}

int HttpStatus(Errc code) {
  switch (code) {
    case Errc::kInvalidArgument:
      return 400;
    case Errc::kNotFound:
      return 404;
    case Errc::kNotImplemented:
      return 501;
    case Errc::kUnavailable:
      return 503;
    default:
      return 500;
  }
}

void SendError(httplib::Response& response, const Error& error) {
  spdlog::error("API error: {}", error.message);
  SendJson(response, R"({"error":"internal server error"})",
           HttpStatus(error.code));
}

void SendBody(httplib::Response& response, const Result<std::string>& body) {
  if (!body) {
    SendError(response, body.error());
    return;
  }
  SendJson(response, *body);
}

}  // namespace

void RegisterRoutes(httplib::Server& server, service::QueryService& query,
                    service::AIService& ai, const Config& config) {
  nlohmann::json modes = nlohmann::json::array();
  if (config.algorithms.leiden) {
    modes.push_back("leiden");
  }
  if (config.algorithms.bigclam) {
    modes.push_back("bigclam");
  }
  if (config.algorithms.graphchi) {
    modes.push_back("graphchi");
  }
  const auto options = nlohmann::json{
      {"algorithms", modes},
      {"preview", config.ingestion_source == IngestionSource::kSnapshot}}.dump();
  server.Options("/graph/options", [](const httplib::Request&, httplib::Response& response) {
    response.status = 204;
  });
  server.Get("/graph/options", [options](const httplib::Request&, httplib::Response& response) {
    SendJson(response, options);
  });
  server.Get("/api/v1/health",
             [](const httplib::Request&, httplib::Response& response) {
               SendJson(response, R"({"status":"ok"})");
             });
  server.Get("/authors/search",
                [&query](const httplib::Request& request,
                        httplib::Response& response) {

                    if (!request.has_param("q")) {
                        SendJson(
                            response,
                            R"({"error":"q parameter is required"})",
                            400
                        );
                        return;
                    }

                    SendBody(
                        response,
                        query.SearchAuthorsJson(
                            request.get_param_value("q")
                        )
                    );
                });
  server.Post("/ai/summary",
            [&ai](const httplib::Request& request,
                          httplib::Response& response) {
              if (request.body.size() > kMaxSummaryGraphBytes) {
                SendJson(response, R"({"error":"graph payload is too large"})",
                         413);
                return;
              }
              spdlog::info("AI summary request body: {}", request.body);

              nlohmann::json graph;
              try {
                graph = nlohmann::json::parse(request.body);
              } catch (const nlohmann::json::exception&) {
                SendJson(response,
                         R"({"error":"invalid graph JSON"})",
                         400);
                return;
              }

              if (!graph.is_object() ||
                  !graph.contains("algorithm") ||
                  !graph["algorithm"].is_string() ||
                  !graph.contains("nodes") ||
                  !graph["nodes"].is_array() ||
                  !graph.contains("links") ||
                  !graph["links"].is_array()) {
                SendJson(response,
                         R"({"error":"graph must contain algorithm, nodes, and links"})",
                         400);
                return;
              }

              const std::string algorithm =
                  graph["algorithm"].get<std::string>();
              // if (algorithm != "leiden" && algorithm != "bigclam") {
              //   SendJson(response,
              //            R"({"error":"invalid algorithm"})",
              //            400);
              //   return;
              // }

              auto summary = ai.GenerateSummary(request.body);

              if (!summary) {
                SendError(response, summary.error());
                return;
              }

              const nlohmann::json result = {
                  {"summary", *summary}
              };

              SendJson(response, result.dump());
            });
  server.Options("/ai/summary",
               [](const httplib::Request&,
                  httplib::Response& response) {
                 response.status = 204;
               });

  server.Get("/authors/by-topic",
             [&query](const httplib::Request& request,
                      httplib::Response& response) {
               const std::string topic_id = request.has_param("topic_id")
                   ? request.get_param_value("topic_id") : "";
               const auto parse_optional = [&](const char* key,
                                               std::int32_t& result) {
                 if (!request.has_param(key)) {
                   return true;
                 }
                 const std::string text = request.get_param_value(key);
                 const auto [ptr, error] =
                     std::from_chars(text.data(), text.data() + text.size(),
                                     result);
                 return error == std::errc{} &&
                        ptr == text.data() + text.size();
               };
               std::int32_t min_articles = 1;
               std::int32_t limit = 50;
               std::int32_t offset = 0;
               std::int32_t year_from = 0;
               std::int32_t year_to = 0;
               std::int32_t min_collaborators = 0;
               if (!parse_optional("min_articles", min_articles) ||
                   !parse_optional("limit", limit) ||
                   !parse_optional("offset", offset) ||
                   !parse_optional("year_from", year_from) ||
                   !parse_optional("year_to", year_to) ||
                   !parse_optional("min_collaborators", min_collaborators)) {
                 SendJson(response, R"({"error":"invalid numeric parameter"})",
                          400);
                 return;
               }
               const std::string organization =
                   request.has_param("organization")
                       ? request.get_param_value("organization") : "";
               const std::string author_name =
                   request.has_param("name")
                       ? request.get_param_value("name") : "";
               double min_score = 0.0;
               if (!topic_id.empty() && request.has_param("min_score")) {
                 const std::string score = request.get_param_value("min_score");
                 char* end = nullptr;
                 min_score = std::strtod(score.c_str(), &end);
                 if (score.empty() || end != score.c_str() + score.size() ||
                     !std::isfinite(min_score)) {
                   SendJson(response, R"({"error":"invalid min_score"})", 400);
                   return;
                 }
               }
               const std::string sort = request.has_param("sort")
                   ? request.get_param_value("sort") : "articles";
               SendBody(response, query.ListAuthorsByTopicJson(
                                      topic_id,
                                      organization, author_name,
                                      min_articles, limit, offset,
                                      year_from, year_to, min_score,
                                      min_collaborators, sort));
             });

  server.Options("/authors",
                 [](const httplib::Request&, httplib::Response& response) {
                   response.status = 204;
                 });
  server.Options(R"(/authors/(\d+))",
                 [](const httplib::Request&, httplib::Response& response) {
                   response.status = 204;
                 });
  server.Options("/edges",
                 [](const httplib::Request&, httplib::Response& response) {
                   response.status = 204;
                 });
  server.Options("/graph",
                 [](const httplib::Request&, httplib::Response& response) {
                   response.status = 204;
                 });
  server.Options(R"(/communities/(leiden|bigclam|graphchi))",
                 [](const httplib::Request&, httplib::Response& response) {
                   response.status = 204;
                 });
  server.Options(R"(/communities/(leiden|bigclam|graphchi)/(\d+)/topics)",
                 [](const httplib::Request&, httplib::Response& response) {
                   response.status = 204;
                 });
  server.Options("/authors/by-topic",
                 [](const httplib::Request&, httplib::Response& response) {
                   response.status = 204;
                 });
  server.Options("/authors/search",
                [](const httplib::Request&,
                  httplib::Response& response) {
                    response.status = 204;
                });
  server.Options("/topics",
                [](const httplib::Request&, httplib::Response& response) {
                  response.status = 204;
                });
  server.Options("/graph/neighborhood",
                [](const httplib::Request&,
                  httplib::Response& response) {
                  response.status = 204;
                });
  server.Options("/graph/cluster-neighborhood",
                [](const httplib::Request&,
                  httplib::Response& response) {
                  response.status = 204;
                });
  server.Options(R"(/clusters/(leiden|bigclam|graphchi))",
                [](const httplib::Request&, httplib::Response& response) {
                  response.status = 204;
                });

  server.Options(R"(/clusters/(leiden|bigclam|graphchi)/topics)",
               [](const httplib::Request&, httplib::Response& response) {
                 response.status = 204;
               });

  server.Options(R"(/clusters/(leiden|bigclam|graphchi)/\d+)",
                [](const httplib::Request&, httplib::Response& response) {
                  response.status = 204;
                });

  server.Get("/authors",
             [&query](const httplib::Request&, httplib::Response& response) {
               SendBody(response, query.ListAuthorsJson());
             });

  server.Get(R"(/authors/(\d+))", [&query](const httplib::Request& request,
                                           httplib::Response& response) {
    const std::string text = request.matches[1].str();
    std::int32_t id{0};
    const char* begin = text.data();
    const char* end = begin + text.size();
    const auto [ptr, error] = std::from_chars(begin, end, id);
    if (error != std::errc{} || ptr != end) {
      SendJson(response, R"({"error":"invalid author id"})", 400);
      return;
    }
    SendBody(response, query.GetAuthorCardJson(id));
  });

  server.Get("/edges",
             [&query](const httplib::Request& request,
                      httplib::Response& response) {
               std::size_t max_edges = service::kMaxGraphEdges;
               if (request.has_param("max_edges")) {
                 const std::string text =
                     request.get_param_value("max_edges");
                 std::size_t parsed{};
                 const auto [end, error] =
                     std::from_chars(text.data(), text.data() + text.size(),
                                     parsed);
                 if (error != std::errc{} || end != text.data() + text.size() ||
                     parsed == 0) {
                   SendJson(response,
                            R"({"error":"max_edges must be a positive integer"})",
                            400);
                   return;
                 }
                 max_edges = parsed;
               }
               SendBody(response, query.ListEdgesJson(max_edges));
             });

  server.Get("/graph",
             [&query](const httplib::Request& request,
                      httplib::Response& response) {
               const std::string algorithm =
                   request.has_param("algorithm")
                       ? request.get_param_value("algorithm")
                       : "leiden";
               if (algorithm != "leiden" && algorithm != "bigclam" &&
                   algorithm != "graphchi") {
                 SendJson(response,
                          R"({"error":"algorithm must be leiden, bigclam or graphchi"})",
                          400);
                 return;
               }
               std::int64_t requested_authors =
                   static_cast<std::int64_t>(service::kMaxGraphAuthors);
               if (request.has_param("max_authors")) {
                 const std::string text = request.get_param_value("max_authors");
                 const auto [ptr, error] = std::from_chars(
                     text.data(), text.data() + text.size(), requested_authors);
                 if (error != std::errc{} ||
                     ptr != text.data() + text.size() ||
                     requested_authors <= 0) {
                   SendJson(response,
                            R"({"error":"max_authors must be a positive integer"})",
                            400);
                   return;
                 }
               }
               std::size_t max_authors = static_cast<std::size_t>(
                   std::min<std::int64_t>(requested_authors,
                                          service::kMaxGraphAuthors));
               if (request.get_param_value("preview") == "1") {
                 max_authors = std::min(max_authors, std::size_t{1000});
               }
               SendBody(response, query.GetGraphJson(algorithm, max_authors));
             });
  
  server.Get(
      "/graph/neighborhood",
      [&query](const httplib::Request& request,
              httplib::Response& response) {

        auto parse_number = [&](const char* name,
                                std::int32_t& value) -> bool {
          if (!request.has_param(name)) {
            return false;
          }

          const std::string text = request.get_param_value(name);

          const auto [ptr, error] = std::from_chars(
              text.data(),
              text.data() + text.size(),
              value
          );

          return error == std::errc{} &&
                ptr == text.data() + text.size();
        };

        std::int32_t author_id = 0;
        std::int32_t depth = 0;
        std::int32_t v_cap = 0;

        const std::string algorithm =
            request.has_param("algorithm")
                ? request.get_param_value("algorithm")
                : "leiden";

        if ((algorithm != "leiden" &&
            algorithm != "bigclam" && algorithm != "graphchi") ||
            !parse_number("author_id", author_id) ||
            !parse_number("depth", depth) ||
            !parse_number("v_cap", v_cap) ||
            author_id < 0 ||
            depth < 0 || depth > 3 ||
            v_cap < 1 || v_cap > 3000) {

          SendJson(
              response,
              R"({"error":"invalid neighborhood parameters"})",
              400
          );
          return;
        }

        SendBody(
            response,
            query.GetNeighborhoodJson(
                algorithm,
                author_id,
                depth,
                static_cast<std::size_t>(v_cap)
            )
        );
      }
  );

  server.Get("/graph/cluster-neighborhood",
             [&query](const httplib::Request& request,
                      httplib::Response& response) {
               const auto parse_integer = [&](const char* name,
                                              std::int32_t& value) {
                 if (!request.has_param(name)) return false;
                 const std::string text = request.get_param_value(name);
                 const auto [ptr, error] = std::from_chars(
                     text.data(), text.data() + text.size(), value);
                 return error == std::errc{} &&
                        ptr == text.data() + text.size();
               };

               if (!request.has_param("algorithm")) {
                 SendJson(response,
                          R"({"error":"algorithm parameter is required"})",
                          400);
                 return;
               }
               const std::string algorithm =
                   request.get_param_value("algorithm");
               std::int32_t community_id{};
               std::int32_t depth = 1;
               std::int32_t v_cap = 500;
               if ((algorithm != "leiden" && algorithm != "bigclam" &&
                    algorithm != "graphchi") ||
                   !parse_integer("community_id", community_id) ||
                   community_id < 0 ||
                   (request.has_param("depth") &&
                    !parse_integer("depth", depth)) ||
                   (request.has_param("v_cap") &&
                    !parse_integer("v_cap", v_cap)) ||
                   depth < 0 || v_cap < 1 || v_cap > 3000) {
                 SendJson(response,
                          R"({"error":"invalid cluster neighborhood parameters"})",
                          400);
                 return;
               }

               SendBody(response, query.GetClusterNeighborhoodJson(
                                      algorithm, community_id, depth,
                                      static_cast<std::size_t>(v_cap)));
             });

  server.Get(R"(/communities/(leiden|bigclam|graphchi))",
             [&query](const httplib::Request& request,
                      httplib::Response& response) {
               SendBody(response,
                        query.ListCommunitiesJson(request.matches[1].str()));
             });
  server.Get(R"(/communities/(leiden|bigclam|graphchi)/(\d+)/topics)",
             [&query](const httplib::Request& request,
                      httplib::Response& response) {
               const std::string algorithm = request.matches[1].str();
               const std::string text = request.matches[2].str();
               std::int32_t community_id{0};
               const char* begin = text.data();
               const char* end = begin + text.size();
               const auto [ptr, error] =
                   std::from_chars(begin, end, community_id);
               if (error != std::errc{} || ptr != end || community_id < 0) {
                 SendJson(response,
                          R"({"error":"invalid community id"})", 400);
                 return;
               }
               SendBody(response,
                        query.ListCommunityTopicsJson(algorithm, community_id));
             });
  // All available topics.
  server.Get("/topics",
            [&query](const httplib::Request&, httplib::Response& response) {
              SendBody(response, query.ListAllTopicsJson());
            });

  // Cluster metadata.
  server.Get(R"(/clusters/(leiden|bigclam|graphchi))",
            [&query](const httplib::Request& request,
                      httplib::Response& response) {
              const std::string algorithm = request.matches[1].str();
              SendBody(response, query.ListClusterMetadataJson(algorithm));
            });

  // Clusters containing a particular topic.
  server.Get(R"(/clusters/(leiden|bigclam|graphchi)/topics)",
            [&query](const httplib::Request& request,
                      httplib::Response& response) {
              const std::string algorithm = request.matches[1].str();

              if (!request.has_param("topic_id")) {
                SendJson(response,
                          R"({"error":"topic_id parameter is required"})",
                          400);
                return;
              }

              const std::string topic_id =
                  request.get_param_value("topic_id");

              domain::ClusterTopicFilters filters;
              const auto read_number = [&](const char* key, auto& value) {
                if (!request.has_param(key)) return true;
                const auto text = request.get_param_value(key);
                const auto end = text.data() + text.size();
                const auto [ptr, ec] = std::from_chars(text.data(), end, value);
                return ec == std::errc{} && ptr == end;
              };
              if (request.has_param("sort")) {
                filters.sort = request.get_param_value("sort");
              }
              if (!read_number("min_members", filters.min_members) ||
                  filters.min_members < 1 ||
                  !read_number("min_topic_weight", filters.min_topic_weight) ||
                  !std::isfinite(filters.min_topic_weight) ||
                  filters.min_topic_weight < 0 ||
                  (filters.sort != "id" && filters.sort != "size" &&
                   filters.sort != "weight")) {
                SendJson(response, R"({"error":"invalid cluster filters"})", 400);
                return;
              }
              SendBody(response, query.ListClustersByTopicJson(
                                     algorithm, topic_id, filters));
            });

  // Full cluster content.
  server.Get(R"(/clusters/(leiden|bigclam|graphchi)/(\d+))",
            [&query](const httplib::Request& request,
                      httplib::Response& response) {
              const std::string algorithm = request.matches[1].str();
              const std::string text = request.matches[2].str();

              std::int32_t community_id{0};
              const char* begin = text.data();
              const char* end = begin + text.size();

              const auto [ptr, error] =
                  std::from_chars(begin, end, community_id);

              if (error != std::errc{} || ptr != end) {
                SendJson(response,
                          R"({"error":"invalid community id"})", 400);
                return;
              }

              SendBody(response,
                        query.GetClusterContentJson(algorithm, community_id));
            });         
}

}  // namespace schools::api
