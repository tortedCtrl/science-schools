#pragma once
#include "repository/community_repository.hpp"
namespace schools::repository {
std::vector<domain::ArticleTopicInput> ReadInputs(Transaction&);
std::int64_t WriteRun(Transaction&,std::string_view,std::span<const domain::Membership>,
                      std::span<const domain::CommunityTopic>);
template<class Range,class Convert>
void Batch(Transaction& tx,std::string_view query,const Range& data,Convert convert) {
  Json rows=Json::array();
  std::size_t index{};
  for (auto& value:data) {
    rows.push_back(convert(value,index++));
    if (rows.size()==2000) {
      tx.Run(query,{{"rows",rows}});
      rows.clear();
    }
  }
  if (!rows.empty()) tx.Run(query,{{"rows",rows}});
}
}
