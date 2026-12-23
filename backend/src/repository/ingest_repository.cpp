#include "repository/ingest_repository.hpp"
#include "repository/community_write.hpp"
#include "service/community_topic_aggregator.hpp"
#include <fstream>
#include <unordered_set>
#include <cstdlib>

namespace schools::repository {
using namespace domain;
namespace {
void Clear(Transaction& tx) {
  tx.Run("MATCH (n) WHERE n:Author OR n:Article OR n:Topic OR n:Run OR n:Cluster OR n:ScienceState DETACH DELETE n");
}
void Store(Transaction& tx,std::span<const Author> authors,std::span<const Edge> edges,
           std::span<const Article> articles,std::span<const AuthorArticle> links) {
  Clear(tx);
  Batch(tx,R"(UNWIND $rows AS row CREATE (:Author {id:row[0],openalex:row[1],name:row[2],org:row[3]}))",
    authors,[](auto& a,auto id){return Json::array({id,a.openalex_id,a.name,a.institution_name.empty()?Json(nullptr):Json(a.institution_name)});});
  Batch(tx,R"(UNWIND $rows AS row CREATE (:Article {id:row[0],title:row[1],year:row[2]}))",
    articles,[](auto& w,auto){return Json::array({w.openalex_id,w.title,w.year});});
  Batch(tx,R"(UNWIND $rows AS row MATCH (a:Author {id:row[0]}),(w:Article {id:row[1]})
    MERGE (a)-[:WROTE]->(w))",links,[](auto& l,auto){return Json::array({l.author_id,l.article_id});});
  Json topics=Json::array();
  auto flush=[&]{
    if (topics.empty()) return;
    tx.Run(R"(UNWIND $rows AS row MATCH (w:Article {id:row[0]})
      MERGE (t:Topic {id:row[1]}) SET t.name=row[2]
      MERGE (w)-[s:HAS_TOPIC]->(t) SET s.score=row[3],s.payload=row[4])",{{"rows",topics}});
    topics.clear();
  };
  for (auto& w:articles) for (auto& t:w.topics) {
    if (t.topic_id.empty()) continue;
    auto payload=Json::array({t.topic_id,t.name,t.score,t.is_primary,t.subfield.id,t.subfield.name,
                              t.field.id,t.field.name,t.domain.id,t.domain.name});
    topics.push_back(Json::array({w.openalex_id,t.topic_id,t.name,t.score,payload.dump()}));
    if (topics.size()==2000) flush();
  }
  flush();
  if (edges.empty()) {
    tx.Run(R"(MATCH (a:Author)-[:WROTE]->(w:Article)<-[:WROTE]-(b:Author)
      WHERE a.id<b.id WITH a,b,count(w) AS weight CREATE (a)-[:COAUTHOR {weight:weight}]->(b))");
  } else {
    Batch(tx,R"(UNWIND $rows AS row MATCH (a:Author {id:row[0]}),(b:Author {id:row[1]})
      CREATE (a)-[:COAUTHOR {weight:row[2]}]->(b))",edges,
      [](auto& e,auto){return Json::array({e.source,e.target,e.weight});});
  }
  tx.Run(R"(MATCH (a:Author) OPTIONAL MATCH (a)-[e:COAUTHOR]-()
    WITH a,count(e) AS n,sum(e.weight) AS degree SET a.degree=degree,a.collaborators=n)");
}
IngestResult Chi(Transaction& tx,const graph::GraphChiOptions& options) {
  auto inputs=ReadInputs(tx);
  auto rows=tx.Run("MATCH (a:Author) RETURN a.id ORDER BY a.id");
  IngestResult result{};
  result.authors=rows.size();
  result.articles=inputs.size();
  char path[]="/tmp/science-XXXXXX";
  if (!mkdtemp(path)) throw std::runtime_error("cannot create GraphChi directory");
  struct Cleanup {
    std::filesystem::path dir;
    ~Cleanup(){std::error_code ec;std::filesystem::remove_all(dir,ec);}
  } cleanup{path};
  const auto file=cleanup.dir/"edges.tsv";
  std::ofstream out(file);
  for (std::size_t i=0;i<inputs.size();++i) {
    for (auto id:inputs[i].author_ids) {
      out<<id<<' '<<rows.size()+i<<'\n';
      ++result.edges;
    }
  }
  out.close();
  if (!out) throw std::runtime_error("cannot write GraphChi input");
  std::vector<Membership> memberships;
  std::unordered_set<int> communities;
  if (result.edges) {
    auto status=graph::GraphChiWrapper::Run(file,options);
    if (!status) throw std::runtime_error(status.error().message);
    std::ifstream labels(file.string()+".labels",std::ios::binary);
    for (std::size_t i=0;i<rows.size();++i) {
      std::uint32_t label{};
      if (rows[i][0]!=i || !labels.read(reinterpret_cast<char*>(&label),sizeof(label)) ||
          label>=rows.size()+inputs.size()) throw std::runtime_error("invalid GraphChi data");
      memberships.push_back({0,static_cast<int>(i),static_cast<int>(label)});
      communities.insert(static_cast<int>(label));
    }
  }
  auto topics=service::ComputeCommunityTopics(memberships,inputs,CommunityAlgorithm::kGraphChi);
  WriteRun(tx,"graphchi",memberships,topics);
  result.communities=communities.size();
  return result;
}
}
Status IngestRepository::ClearImportData() {return Execute<void>(database_,Clear);}
Status IngestRepository::SaveGraph(std::span<const Author> a,std::span<const Edge> e,
    std::span<const Article> w,std::span<const AuthorArticle> l) {
  return Execute<void>(database_,[&](Transaction& tx){Store(tx,a,e,w,l);});
}
Result<IngestResult> IngestRepository::ClusterGraphChi(const graph::GraphChiOptions& options) {
  return Execute<IngestResult>(database_,[&](Transaction& tx){return Chi(tx,options);});
}
Result<std::optional<std::string>> IngestRepository::GetPublishedSnapshotDate(double percent) {
  return Execute<std::optional<std::string>>(database_,[&](Transaction& tx)->std::optional<std::string>{
    auto rows=tx.Run("MATCH (s:ScienceState {id:1,percent:$p}) RETURN s.release",{{"p",percent}});
    if (rows.empty()) return {};
    return rows[0][0].get<std::string>();
  });
}
Result<Algorithms> IngestRepository::MissingAlgorithms(Algorithms requested) {
  return Execute<Algorithms>(database_,[&](Transaction& tx){
    for (auto& row:tx.Run("MATCH (r:Run) RETURN r.algorithm")) {
      if (row[0]=="leiden") requested.leiden=false;
      if (row[0]=="bigclam") requested.bigclam=false;
      if (row[0]=="graphchi") requested.graphchi=false;
    }
    return requested;
  });
}
Status IngestRepository::PublishSnapshot(std::string_view date,double percent,
    std::span<const Author> a,std::span<const Edge> e,std::span<const Article> w,
    std::span<const AuthorArticle> l,std::span<const Membership> leiden,
    std::span<const CommunityTopic> lt,std::span<const Membership> big,
    std::span<const CommunityTopic> bt,const graph::GraphChiOptions& options,Algorithms alg) {
  return Execute<void>(database_,[&](Transaction& tx){
    Store(tx,a,e,w,l);
    if (alg.leiden) WriteRun(tx,"leiden",leiden,lt);
    if (alg.bigclam) WriteRun(tx,"bigclam",big,bt);
    if (alg.graphchi) Chi(tx,options);
    tx.Run("MERGE (s:ScienceState {id:1}) SET s.release=$date,s.percent=$p",{{"date",date},{"p",percent}});
  });
}
}
