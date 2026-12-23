#include "repository/schema.hpp"
namespace schools::repository {
Status EnsureSchema(Database& db) {
  for (const auto* query : {
    "CREATE CONSTRAINT author_id IF NOT EXISTS FOR (a:Author) REQUIRE a.id IS UNIQUE",
    "CREATE CONSTRAINT article_id IF NOT EXISTS FOR (a:Article) REQUIRE a.id IS UNIQUE",
    "CREATE CONSTRAINT topic_id IF NOT EXISTS FOR (a:Topic) REQUIRE a.id IS UNIQUE",
    "CREATE CONSTRAINT cluster_id IF NOT EXISTS FOR (c:Cluster) REQUIRE (c.algorithm,c.id) IS UNIQUE",
    "CREATE CONSTRAINT run_id IF NOT EXISTS FOR (r:Run) REQUIRE r.algorithm IS UNIQUE",
    "CREATE CONSTRAINT state_id IF NOT EXISTS FOR (s:ScienceState) REQUIRE s.id IS UNIQUE"}) {
    auto result=Execute<void>(db,[&](Transaction& tx){tx.Run(query);});
    if (!result) return result;
  }
  return {};
}
}
