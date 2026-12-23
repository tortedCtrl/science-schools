#include "repository/community_write.hpp"
namespace schools::repository {
using namespace domain;
std::int64_t WriteRun(Transaction& tx,std::string_view alg,std::span<const Membership> members,
                      std::span<const CommunityTopic> topics) {
  tx.Run("MATCH (c:Cluster {algorithm:$alg}) DETACH DELETE c",{{"alg",alg}});
  auto run=tx.Run(R"(MERGE (s:ScienceState {id:1}) SET s.seq=coalesce(s.seq,0)+1
    MERGE (r:Run {algorithm:$alg}) SET r.id=s.seq,r.created=datetime() RETURN r.id)",{{"alg",alg}});
  Batch(tx,R"(UNWIND $rows AS row MATCH (a:Author {id:row[0]})
    MERGE (c:Cluster {algorithm:row[1],id:row[2]}) MERGE (a)-[:MEMBER_OF]->(c))",
    members,[&](auto& m,auto){return Json::array({m.author_id,alg,m.community_id});});
  Batch(tx,R"(UNWIND $rows AS row MATCH (c:Cluster {algorithm:row[0],id:row[1]})
    MERGE (t:Topic {id:row[2]}) SET t.name=row[3]
    MERGE (c)-[e:FOCUS]->(t) SET e.weight=row[4],e.articles=row[5])",
    topics,[&](auto& t,auto){return Json::array({alg,t.community_id,t.topic_id,t.topic_name,t.weight,t.article_count});});
  return run.at(0).at(0);
}
Result<RunId> CommunityRepository::SaveLeidenResults(std::span<const Membership> m,std::span<const CommunityTopic> t) {
  return Execute<RunId>(database_,[&](Transaction& tx){return WriteRun(tx,"leiden",m,t);});
}
Result<RunId> CommunityRepository::SaveBigClamResults(std::span<const Membership> m,std::span<const CommunityTopic> t) {
  return Execute<RunId>(database_,[&](Transaction& tx){return WriteRun(tx,"bigclam",m,t);});
}
template<class T>
Result<std::vector<T>> Summaries(Database& db,std::string_view alg) {
  return Execute<std::vector<T>>(db,[&](Transaction& tx){
    std::vector<T> out;
    for (auto& r:tx.Run("MATCH (a:Author)-[:MEMBER_OF]->(c:Cluster {algorithm:$alg}) RETURN c.id,count(a) ORDER BY c.id",{{"alg",alg}}))
      out.push_back({r[0],r[1]});
    return out;
  });
}
Result<std::vector<CommunitySummary>> CommunityRepository::ListCommunities(std::string_view alg) {
  return Summaries<CommunitySummary>(database_,alg);
}
Result<std::vector<ClusterMetadata>> CommunityRepository::ListClusterMetadata(std::string_view alg) {
  return Summaries<ClusterMetadata>(database_,alg);
}
Result<std::vector<CommunityTopic>> CommunityRepository::ListCommunityTopics(std::string_view alg,int id) {
  return Execute<std::vector<CommunityTopic>>(database_,[&](Transaction& tx){
    std::vector<CommunityTopic> out;
    for (auto& r:tx.Run(R"(MATCH (:Cluster {algorithm:$alg,id:$id})-[e:FOCUS]->(t:Topic)
        RETURN t.id,t.name,e.weight,e.articles ORDER BY e.weight DESC,t.id LIMIT 5)",{{"alg",alg},{"id",id}}))
      out.push_back({.community_id=id,.topic_id=r[0],.topic_name=r[1],.weight=r[2],.article_count=r[3]});
    return out;
  });
}
Result<std::vector<TopicInfo>> CommunityRepository::ListAllTopics() {
  return Execute<std::vector<TopicInfo>>(database_,[](Transaction& tx){
    std::vector<TopicInfo> out;
    for (auto& r:tx.Run("MATCH (w:Article)-[:HAS_TOPIC]->(t:Topic) RETURN t.id,t.name,count(w) AS n ORDER BY n DESC,t.id"))
      out.push_back({r[0],r[1],r[2]});
    return out;
  });
}
Result<std::vector<ClusterByTopic>> CommunityRepository::ListClustersByTopic(std::string_view alg,std::string_view topic,const ClusterTopicFilters& filters) {
  return Execute<std::vector<ClusterByTopic>>(database_,[&](Transaction& tx){
    std::vector<ClusterByTopic> out;
    for (auto& r:tx.Run(R"(MATCH (a:Author)-[:MEMBER_OF]->(c:Cluster {algorithm:$alg})-[e:FOCUS]->(:Topic {id:$topic})
         WHERE e.weight >= $weight
         WITH c,e,a ORDER BY a.id
         WITH c,e,collect(a) AS members WHERE size(members) >= $minimum
         UNWIND members AS person
         RETURN c.id,e.weight,e.articles,person.id,person.openalex,person.name
         ORDER BY CASE $sort WHEN 'size' THEN size(members) WHEN 'weight' THEN e.weight END DESC,c.id,person.id)",
         {{"alg",alg},{"topic",topic},{"weight",filters.min_topic_weight},{"minimum",filters.min_members},{"sort",filters.sort}})) {
      if (out.empty() || out.back().community_id!=r[0]) out.push_back({r[0],0,r[1],r[2],{}});
      ++out.back().member_count;
      out.back().authors.push_back({r[3],r[4],r[5]});
    }
    return out;
  });
}
Result<ClusterContent> CommunityRepository::GetClusterContent(std::string_view alg,int id) {
  auto result=Execute<ClusterContent>(database_,[&](Transaction& tx){
    ClusterContent out{id,0,{},{}};
    Json params={{"alg",alg},{"id",id}};
    for (auto& r:tx.Run("MATCH (a:Author)-[:MEMBER_OF]->(:Cluster {algorithm:$alg,id:$id}) RETURN a.id,a.openalex,a.name ORDER BY a.name,a.id",params))
      out.authors.push_back({r[0],r[1],r[2]});
    out.member_count=static_cast<int>(out.authors.size());
    for (auto& r:tx.Run("MATCH (:Cluster {algorithm:$alg,id:$id})-[e:FOCUS]->(t:Topic) RETURN t.id,t.name,e.articles ORDER BY e.articles DESC,t.name",params))
      out.topics.push_back({r[0],r[1],r[2]});
    return out;
  });
  if (result && result->authors.empty()) return MakeError(Errc::kNotFound,"cluster not found");
  return result;
}
}
