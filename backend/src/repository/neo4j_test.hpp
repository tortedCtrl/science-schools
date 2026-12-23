#pragma once
#include "repository/author_repository.hpp"
#include "repository/community_repository.hpp"
#include "repository/graph_repository.hpp"
#include "repository/ingest_repository.hpp"
#include <iostream>

namespace schools::repository {
inline int TestNeo(Database& db) {
  using namespace domain;
  try {
    auto check=[](const auto& result) {
      if (!result) throw std::runtime_error(result.error().message);
      return *result;
    };
    auto expect=[](bool pass,const char* message) {
      if (!pass) throw std::runtime_error(message);
    };
    auto empty=check(Execute<bool>(db,[](Transaction& tx){
      return tx.Run("MATCH (n) RETURN n LIMIT 1").empty();
    }));
    expect(empty,"Use a separate empty Neo4j volume for this test");
    IngestRepository ingest(db);
    AuthorRepository authors(db);
    CommunityRepository clusters(db);
    GraphRepository graph_db(db);
    std::vector<Author> people={{"A0","Anna","SPbU"},{"A1","Boris","SPbU"},{"A2","Elena","MSU"}};
    ArticleTopic topic{"T1","Graphs",0.9,true,{},{},{}};
    std::vector<Article> works={{"W1","First",2024,{topic}},{"W2","Second",2025,{topic}}};
    std::vector<AuthorArticle> links={{0,"W1"},{1,"W1"},{1,"W2"},{2,"W2"}};
    std::vector<Membership> groups={{0,0,1},{0,1,1},{0,2,2}};
    std::vector<CommunityTopic> topics={{.community_id=1,.topic_id="T1",.topic_name="Graphs",.weight=1.5,.article_count=2}};
    auto overlapping=groups;
    overlapping.push_back({0,1,2});
    check(ingest.PublishSnapshot("fixture",0.001,people,{},works,links,groups,topics,overlapping,topics,{},{}));
    expect(check(ingest.GetPublishedSnapshotDate(0.001))=="fixture","snapshot");
    expect(check(authors.ListAuthors()).size()==3,"authors");
    expect(check(authors.SearchAuthors("anna")).size()==1,"name");
    expect(check(authors.SearchAuthors("0")).size()==1,"id");
    expect(check(authors.GetAuthorCard(1))->articles.size()==2,"card");
    expect(check(authors.ListAuthorsByTopic("T1","SPbU","",2,50,0,0,0,0,2,"recent")).size()==1,"author topic filters");
    expect(check(graph_db.ListEdges()).size()==2,"edges");
    expect(check(graph_db.GetGraph("leiden",{0,1,10})).nodes.size()==2,"depth 1");
    expect(check(graph_db.GetGraph("leiden",{0,2,10})).links.size()==2,"depth 2");
    expect(check(graph_db.GetGraph("leiden",{0,2,2})).nodes.size()==2,"cap");
    expect(check(graph_db.GetGraph("bigclam")).memberships.size()==4,"overlap");
    expect(check(graph_db.GetArticleTopicInputs()).size()==2,"articles");
    expect(check(clusters.ListCommunities("graphchi")).size()>0,"GraphChi");
    expect(check(clusters.ListCommunityTopics("leiden",1)).size()==1,"topics");
    expect(check(clusters.ListAllTopics()).size()==1,"all topics");
    expect(check(clusters.ListClusterMetadata("leiden")).size()==2,"metadata");
    expect(check(clusters.ListClustersByTopic("leiden","T1")).size()==1,"cluster topic");
    expect(check(clusters.ListClustersByTopic("leiden","T1",{3,0,"size"})).empty(),"minimum size");
    expect(check(clusters.ListClustersByTopic("leiden","T1",{1,2,"weight"})).empty(),"minimum weight");
    expect(check(clusters.GetClusterContent("leiden",1)).authors.size()==2,"cluster");
    std::cout<<"Neo4j smoke test PASS"<<std::endl;
    return 0;
  } catch (const std::exception& e) {
    std::cerr<<"Neo4j smoke test FAIL: "<<e.what()<<std::endl;
    return 1;
  }
}
}
