#include "repository/author_repository.hpp"
#include <charconv>
namespace schools::repository {
using namespace domain;
namespace {
AuthorSummary Read(const Json& r) {
  AuthorSummary a{};
  a.id=r.at(0); a.openalex_id=r.at(1); a.name=r.at(2);
  if (!r.at(3).is_null()) a.institution_name=r.at(3).get<std::string>();
  if (r.size()>4) a.weighted_degree=r.at(4);
  if (r.size()>5 && !r.at(5).is_null()) a.community_id=r.at(5).get<int>();
  return a;
}
const std::string fields=R"(
 OPTIONAL MATCH (a)-[:MEMBER_OF]->(c:Cluster {algorithm:'leiden'})
 RETURN a.id,a.openalex,a.name,a.org,a.degree,min(c.id) ORDER BY a.id)";
}
Result<std::vector<AuthorSummary>> AuthorRepository::ListAuthors() {
  return Execute<std::vector<AuthorSummary>>(database_,[](Transaction& tx){
    std::vector<AuthorSummary> out;
    for (auto& r:tx.Run("MATCH (a:Author)"+fields)) out.push_back(Read(r));
    return out;
  });
}
Result<std::vector<AuthorSummary>> AuthorRepository::SearchAuthors(std::string_view q) {
  if (q.empty()) return MakeError(Errc::kInvalidArgument,"empty query");
  const bool numeric=q.find_first_not_of("0123456789")==q.npos;
  int id{};
  if (numeric && std::from_chars(q.data(),q.data()+q.size(),id).ec!=std::errc{})
    return MakeError(Errc::kInvalidArgument,"invalid author ID");
  return Execute<std::vector<AuthorSummary>>(database_,[&](Transaction& tx){
    std::vector<AuthorSummary> out;
    auto rows=tx.Run(numeric ? "MATCH (a:Author {id:$id}) RETURN a.id,a.openalex,a.name,a.org" :
      "MATCH (a:Author) WHERE toLower(a.name) CONTAINS toLower($q) RETURN a.id,a.openalex,a.name,a.org ORDER BY (toLower(a.name)=toLower($q)) DESC,a.name,a.id LIMIT 20",
      {{"id",id},{"q",q}});
    for (auto& r:rows) out.push_back(Read(r));
    return out;
  });
}
Result<std::optional<AuthorCard>> AuthorRepository::GetAuthorCard(int id) {
  return Execute<std::optional<AuthorCard>>(database_,[&](Transaction& tx)->std::optional<AuthorCard>{
    auto rows=tx.Run("MATCH (a:Author {id:$id})"+fields,{{"id",id}});
    if (rows.empty()) return {};
    AuthorCard card{};
    card.author=Read(rows[0]);
    for (auto& r:tx.Run("MATCH (:Author {id:$id})-[:WROTE]->(w:Article) RETURN w.id,w.title,w.year ORDER BY w.year DESC,w.id LIMIT 5",{{"id",id}}))
      card.articles.push_back({r[0],r[1],r[2],{}});
    return card;
  });
}
Result<std::vector<AuthorByTopic>> AuthorRepository::ListAuthorsByTopic(
    std::string_view topic,std::string_view org,std::string_view name,int minimum,
    int limit,int offset,int first,int last,double score,int collaborators,std::string_view sort) {
  return Execute<std::vector<AuthorByTopic>>(database_,[&](Transaction& tx){
    std::vector<AuthorByTopic> out;
    auto rows=tx.Run(R"(
      MATCH (a:Author)-[:WROTE]->(w:Article)-[s:HAS_TOPIC]->(:Topic {id:$topic})
      WHERE toLower(coalesce(a.org,'')) CONTAINS toLower($org)
      AND toLower(a.name) CONTAINS toLower($name)
      AND ($first=0 OR w.year >= $first) AND ($last=0 OR w.year <= $last)
      AND s.score >= $score AND a.collaborators >= $collab
      WITH a,count(DISTINCT w) AS n,max(w.year) AS yr WHERE n >= $minimum
      RETURN a.id,a.openalex,a.name,a.org,n,yr
      ORDER BY CASE WHEN $sort='name' THEN a.name END,
      CASE WHEN $sort='recent' THEN yr END DESC,
      CASE WHEN $sort<>'name' THEN n END DESC,a.id SKIP $offset LIMIT $limit)",
      {{"topic",topic},{"org",org},{"name",name},{"minimum",minimum},{"limit",limit},
       {"offset",offset},{"first",first},{"last",last},{"score",score},{"collab",collaborators},{"sort",sort}});
    for (auto& r:rows) {
      AuthorByTopic a{r[0],r[1],r[2],{},r[4],{}};
      if (!r[3].is_null()) a.institution_name=r[3].get<std::string>();
      if (!r[5].is_null() && r[5]!=0) a.last_year=r[5].get<int>();
      out.push_back(std::move(a));
    }
    return out;
  });
}
}
