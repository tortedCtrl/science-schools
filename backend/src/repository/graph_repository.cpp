#include "repository/graph_repository.hpp"

#include <soci/soci.h>

#include <cstdint>
#include <exception>
#include <map>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace schools::repository {
namespace {

// GraphChi-only imports store authorship links. Derive coauthors on demand.
bool ProjectCoauthorship(soci::session& sql) {
  int project{};
  sql << "SELECT CASE WHEN EXISTS (SELECT 1 FROM author_to_article) "
         "AND NOT EXISTS (SELECT 1 FROM coauthorship_edges) THEN 1 ELSE 0 END",
      soci::into(project);
  return project != 0;
}

std::string EdgeQuery(bool project, std::string_view ids = {}) {
  if (project) {
    std::string query =
        "SELECT a.author_id, b.author_id, COUNT(*)::integer "
        "FROM author_to_article a JOIN author_to_article b "
        "ON a.article_id = b.article_id AND a.author_id < b.author_id";
    if (!ids.empty()) {
      query += " WHERE a.author_id IN (" + std::string(ids) +
               ") AND b.author_id IN (" + std::string(ids) + ")";
    }
    return query + " GROUP BY a.author_id, b.author_id ORDER BY a.author_id, b.author_id";
  }
  std::string query = "SELECT source_author_id, target_author_id, weight FROM coauthorship_edges";
  if (!ids.empty()) {
    query += " WHERE source_author_id IN (" + std::string(ids) +
             ") AND target_author_id IN (" + std::string(ids) + ")";
  }
  return query + " ORDER BY source_author_id, target_author_id";
}

// Keep only the next BFS layer in memory. Ordering by the first parent
// and then neighbor ID matches the traversal of the sorted edge list.
std::string AuthorIds(soci::session& sql, std::string_view algorithm,
                      const domain::GraphScope& scope, bool project) {
  if (!scope.root && !scope.community_id) {
    return "SELECT id FROM authors ORDER BY id LIMIT " + std::to_string(scope.cap);
  }
  std::string frontier;
  std::size_t count = 0;
  if (scope.community_id) {
    const std::string algorithm_name{algorithm};
    const auto cap = static_cast<int>(scope.cap);
    const soci::rowset<soci::row> seeds =
        (sql.prepare <<
             "SELECT ac.author_id FROM author_communities ac "
             "WHERE ac.run_id = (SELECT id FROM clustering_runs "
             "WHERE algorithm = :algorithm ORDER BY id DESC LIMIT 1) "
             "AND ac.community_id = :community_id "
             "ORDER BY ac.author_id LIMIT :cap",
         soci::use(algorithm_name), soci::use(*scope.community_id),
         soci::use(cap));
    for (const auto& row : seeds) {
      if (!frontier.empty()) frontier += ",";
      frontier += std::to_string(row.get<std::int32_t>(0));
      ++count;
    }
  } else {
    frontier = std::to_string(*scope.root);
    count = 1;
  }
  if (frontier.empty()) return "SELECT id FROM authors WHERE FALSE";
  std::string visited = frontier;
  const std::string neighbors = project
      ? "SELECT b.author_id AS neighbor FROM author_to_article a "
        "JOIN author_to_article b USING (article_id) WHERE a.author_id = f.id"
      : "SELECT target_author_id AS neighbor FROM coauthorship_edges "
        "WHERE source_author_id = f.id "
        "UNION ALL SELECT source_author_id FROM coauthorship_edges WHERE target_author_id = f.id";
  const std::string query =
      "SELECT neighbor FROM unnest(CAST(:layer AS integer[])) WITH ORDINALITY AS f(id, position) "
      "CROSS JOIN LATERAL (" + neighbors + ") edges "
      "WHERE neighbor <> ALL(CAST(:seen AS integer[])) "
      "GROUP BY neighbor ORDER BY MIN(f.position), neighbor LIMIT :remaining";
  for (int level = 0; level < scope.depth && count < scope.cap; ++level) {
    const auto remaining = static_cast<int>(scope.cap - count);
    const std::string layer = "{" + frontier + "}";
    const std::string seen = "{" + visited + "}";
    const soci::rowset<soci::row> rows =
        (sql.prepare << query, soci::use(layer), soci::use(seen), soci::use(remaining));
    frontier.clear();
    for (const auto& row : rows) {
      if (!frontier.empty()) {
        frontier += ",";
      }
      frontier += std::to_string(row.get<std::int32_t>(0));
      ++count;
    }
    if (frontier.empty()) {
      break;
    }
    visited += "," + frontier;
  }
  return visited;
}

domain::Edge ReadEdge(const soci::row& row) {
  domain::Edge edge{};
  edge.source = row.get<std::int32_t>(0);
  edge.target = row.get<std::int32_t>(1);
  edge.weight = row.get<std::int32_t>(2);
  return edge;
}

domain::AuthorSummary ReadNode(const soci::row& row) {
  domain::AuthorSummary author{};
  author.id = row.get<std::int32_t>(0);
  author.name = row.get<std::string>(1);
  if (row.get_indicator(2) != soci::i_null) {
    author.institution_name = row.get<std::string>(2);
  }
  author.weighted_degree = row.get<std::int64_t>(3);
  return author;
}

}  // namespace

Result<std::vector<domain::Edge>> GraphRepository::ListEdges(
    std::size_t max_edges) {
  auto session = database_.Acquire();
  if (!session) {
    return std::unexpected(session.error());
  }

  soci::session& sql = **session;
  try {
    soci::transaction transaction(sql);
    sql << "SET TRANSACTION ISOLATION LEVEL REPEATABLE READ READ ONLY";
    std::string query = EdgeQuery(ProjectCoauthorship(sql));
    query += " LIMIT " + std::to_string(max_edges);
    const soci::rowset<soci::row> rows = (sql.prepare << query);
    std::vector<domain::Edge> edges;
    for (const soci::row& row : rows) {
      edges.push_back(ReadEdge(row));
    }
    transaction.commit();
    return edges;
  } catch (const std::exception& error) {
    return MakeError(Errc::kDatabase, "list edges: {}", error.what());
  }
}

Result<domain::GraphData> GraphRepository::GetGraph(
    std::string_view algorithm, domain::GraphScope scope) {
  auto session = database_.Acquire();
  if (!session) {
    return std::unexpected(session.error());
  }

  soci::session& sql = **session;
  try {
    soci::transaction transaction(sql);
    sql << "SET TRANSACTION ISOLATION LEVEL REPEATABLE READ READ ONLY";
    const std::string algorithm_name{algorithm};
    const bool project = ProjectCoauthorship(sql);
    const std::string ids = scope.cap != 0
        ? AuthorIds(sql, algorithm, scope, project) : "";
    const auto filter = [&](std::string column, std::string prefix = " WHERE ") {
      return ids.empty() ? std::string{} : prefix + column + " IN (" + ids + ")";
    };
    const std::string degrees = project
        ? "WITH selected_links AS (SELECT author_id, article_id FROM author_to_article" +
              filter("author_id") +
              "), article_sizes AS (SELECT article_id, COUNT(*) - 1 AS coauthors "
              "FROM author_to_article WHERE article_id IN (SELECT article_id FROM selected_links) "
              "GROUP BY article_id), degrees AS (SELECT author_id AS id, SUM(coauthors)::bigint AS degree "
              "FROM selected_links JOIN article_sizes USING (article_id) GROUP BY author_id) "
        : "WITH incident AS ("
          " SELECT source_author_id AS id, weight FROM coauthorship_edges" +
              filter("source_author_id") +
              " UNION ALL SELECT target_author_id, weight FROM coauthorship_edges" +
              filter("target_author_id") +
              "), degrees AS (SELECT id, SUM(weight) AS degree FROM incident GROUP BY id) ";
    const std::string node_query = degrees +
        "SELECT a.id, a.name, a.institution_name, COALESCE(degree, 0) "
        "FROM authors a LEFT JOIN degrees USING (id)" +
        filter("a.id") + " ORDER BY a.id";
    domain::GraphData graph{};
    const soci::rowset<soci::row> nodes = (sql.prepare << node_query);
    for (const auto& row : nodes) {
      graph.nodes.push_back(ReadNode(row));
    }

    const soci::rowset<soci::row> memberships =
        (sql.prepare << "SELECT run_id, author_id, community_id "
                        "FROM author_communities "
                        "WHERE run_id = (SELECT id FROM clustering_runs "
                        "WHERE algorithm = :algorithm "
                        "ORDER BY id DESC LIMIT 1) "
                        + filter("author_id", " AND ") +
                        " ORDER BY author_id, community_id",
         soci::use(algorithm_name));
    for (const soci::row& row : memberships) {
      graph.memberships.push_back(
          {.run_id = row.get<std::int64_t>(0),
           .author_id = row.get<std::int32_t>(1),
           .community_id = row.get<std::int32_t>(2)});
    }

    // Both result sets are sorted by author ID. Leiden has one label per author.
    if (algorithm == "leiden") {
      auto member = graph.memberships.begin();
      for (auto& node : graph.nodes) {
        while (member != graph.memberships.end() && member->author_id < node.id) {
          ++member;
        }
        if (member != graph.memberships.end() && member->author_id == node.id) {
          node.community_id = member->community_id;
        }
      }
    }
    const auto edge_query = EdgeQuery(project, ids);
    const soci::rowset<soci::row> edges = (sql.prepare << edge_query);
    for (const soci::row& row : edges) {
      graph.links.push_back(ReadEdge(row));
    }
    transaction.commit();
    return graph;
  } catch (const std::exception& error) {
    return MakeError(Errc::kDatabase, "load graph: {}", error.what());
  }
}

Result<std::vector<domain::ArticleTopicInput>>
GraphRepository::GetArticleTopicInputs() {
  auto session = database_.Acquire();
  if (!session) {
    return std::unexpected(session.error());
  }

  soci::session& sql = **session;
  try {
    const soci::rowset<soci::row> rows =
        (sql.prepare << "SELECT art.id, art.title, COALESCE(art.year, 0), "
                        "ata.author_id, topic.topic_id, topic.topic_name, "
                        "topic.score "
                        "FROM author_meta_articles art "
                        "JOIN author_to_article ata ON ata.article_id = art.id "
                        "JOIN article_topics topic ON topic.article_id = art.id "
                        "ORDER BY art.id, ata.author_id, topic.topic_id");
    std::map<std::string, domain::ArticleTopicInput> inputs_by_article;
    std::map<std::string, std::unordered_set<std::int32_t>> authors_by_article;
    std::map<std::string, std::unordered_set<std::string>> topics_by_article;

    for (const soci::row& row : rows) {
      const auto article_id = row.get<std::string>(0);
      auto [input_it, inserted] = inputs_by_article.try_emplace(article_id);
      domain::ArticleTopicInput& input = input_it->second;
      if (inserted) {
        input.article.openalex_id = article_id;
        input.article.title = row.get<std::string>(1);
        input.article.year = row.get<std::int32_t>(2);
      }

      const auto author_id = row.get<std::int32_t>(3);
      if (authors_by_article[article_id].insert(author_id).second) {
        input.author_ids.push_back(author_id);
      }

      const auto topic_id = row.get<std::string>(4);
      if (topics_by_article[article_id].insert(topic_id).second) {
        input.article.topics.push_back(
            {.topic_id = topic_id,
             .name = row.get<std::string>(5),
             .score = row.get<double>(6),
             .is_primary = false,
             .subfield = {},
             .field = {},
             .domain = {}});
      }
    }

    std::vector<domain::ArticleTopicInput> inputs;
    inputs.reserve(inputs_by_article.size());
    for (auto& [article_id, input] : inputs_by_article) {
      (void)article_id;
      inputs.push_back(std::move(input));
    }
    return inputs;
  } catch (const std::exception& error) {
    return MakeError(Errc::kDatabase, "load article topic inputs: {}",
                     error.what());
  }
}

}  // namespace schools::repository
