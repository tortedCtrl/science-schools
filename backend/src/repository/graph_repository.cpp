#include "repository/graph_repository.hpp"
namespace schools::repository {
using namespace domain;
namespace {
std::vector<Edge> Edges(Transaction& tx,const std::vector<int>* ids) {
  std::vector<Edge> edges;
  auto rows=ids ? tx.Run(R"(UNWIND $ids AS src MATCH (a:Author {id:src})-[e:COAUTHOR]->(b:Author)
      WHERE b.id IN $ids RETURN a.id,b.id,e.weight ORDER BY a.id,b.id)",{{"ids",*ids}})
      : tx.Run("MATCH (a:Author)-[e:COAUTHOR]->(b:Author) RETURN a.id,b.id,e.weight ORDER BY a.id,b.id");
  for (auto& r:rows) edges.push_back({r[0],r[1],r[2]});
  return edges;
}
}
Result<std::vector<Edge>> GraphRepository::ListEdges() {
  return Execute<std::vector<Edge>>(database_,[](Transaction& tx){return Edges(tx,nullptr);});
}
Result<GraphData> GraphRepository::GetGraph(std::string_view algorithm,GraphScope scope) {
  return Execute<GraphData>(database_,[&](Transaction& tx){
    GraphData out;
    std::vector<int> ids;
    if (scope.root) {
      ids.push_back(*scope.root);
      auto layer=ids;
      for (int k=0;k<scope.depth && !layer.empty() && ids.size()<scope.cap;++k) {
        auto rows=tx.Run(R"(
          UNWIND range(0,size($layer)-1) AS pos
          WITH pos,$layer[pos] AS parent
          MATCH (:Author {id:parent})-[:COAUTHOR]-(b:Author)
          WHERE NOT b.id IN $seen
          RETURN b.id AS neighbor,min(pos) AS firstParent
          ORDER BY firstParent,neighbor LIMIT $remaining)",
          {{"layer",layer},{"seen",ids},{"remaining",scope.cap-ids.size()}});
        layer.clear();
        for (auto& r:rows) layer.push_back(r[0]);
        ids.insert(ids.end(),layer.begin(),layer.end());
      }
    } else {
      auto rows=tx.Run("MATCH (a:Author) RETURN a.id ORDER BY a.id LIMIT $cap",
                       {{"cap",scope.cap?scope.cap:2147483647}});
      for (auto& r:rows) ids.push_back(r[0]);
    }
    auto rows=tx.Run(R"(UNWIND $ids AS aid MATCH (a:Author {id:aid})
      OPTIONAL MATCH (a)-[:MEMBER_OF]->(c:Cluster {algorithm:$alg})
      WITH a,c ORDER BY c.id
      RETURN a.id,a.openalex,a.name,a.org,a.degree,collect(c.id) ORDER BY a.id)",
      {{"ids",ids},{"alg",algorithm}});
    for (auto& r:rows) {
      AuthorSummary a{r[0],r[1],r[2],{},{},r[4]};
      if (!r[3].is_null()) a.institution_name=r[3].get<std::string>();
      for (auto& cid:r[5]) {
        if (!a.community_id) a.community_id=cid.get<int>();
        out.memberships.push_back({0,a.id,cid});
      }
      out.nodes.push_back(std::move(a));
    }
    out.links=Edges(tx,scope.root || scope.cap?&ids:nullptr);
    return out;
  });
}
std::vector<ArticleTopicInput> ReadInputs(Transaction& tx) {
  std::vector<ArticleTopicInput> inputs;
  for (auto& r:tx.Run(R"(MATCH (a:Author)-[:WROTE]->(w:Article)
    WITH w,collect(a.id) AS ids OPTIONAL MATCH (w)-[s:HAS_TOPIC]->(t:Topic)
    RETURN w.id,w.title,w.year,ids,collect(s.payload) ORDER BY w.id)")) {
    ArticleTopicInput input{{r[0],r[1],r[2],{}},r[3].get<std::vector<int>>()};
    for (auto& value:r[4]) {
      auto t=Json::parse(value.get<std::string>());
      input.article.topics.push_back({t[0],t[1],t[2],t[3],{t[4],t[5]},{t[6],t[7]},{t[8],t[9]}});
    }
    inputs.push_back(std::move(input));
  }
  return inputs;
}
Result<std::vector<ArticleTopicInput>> GraphRepository::GetArticleTopicInputs() {
  return Execute<std::vector<ArticleTopicInput>>(database_,ReadInputs);
}
}
