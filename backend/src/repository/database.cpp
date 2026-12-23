#include "repository/database.hpp"
#include <httplib.h>
#include <cstdlib>

namespace schools::repository {
Status Database::Open(std::string_view connection, int) {
  url = connection;
  const auto* secret = std::getenv("NEO4J_PASSWORD");
  if (!secret || !*secret) return MakeError(Errc::kInvalidArgument,"missing NEO4J_PASSWORD");
  password = secret;
  return {};
}
namespace {
Json Post(Database& db, const std::string& path, const Json& statements) {
  httplib::Client client(db.url);
  client.set_basic_auth("neo4j",db.password);
  client.set_connection_timeout(10,0);
  client.set_read_timeout(600,0);
  auto res = client.Post(path,Json{{"statements",statements}}.dump(),"application/json");
  if (!res) throw std::runtime_error(httplib::to_string(res.error()));
  if (res->status != 200 && res->status != 201)
    throw std::runtime_error("HTTP "+std::to_string(res->status));
  auto body = Json::parse(res->body);
  if (!body.at("errors").empty())
    throw std::runtime_error(body["errors"][0].at("message").get<std::string>());
  return body;
}
}
Json Transaction::Run(std::string_view query, const Json& params) {
  auto body = Post(db_,path_.empty()?"/db/neo4j/tx":path_,
      Json::array({Json{{"statement",query},{"parameters",params}}}));
  if (path_.empty()) {
    auto link = body.at("commit").get<std::string>();
    auto start = link.find("/db/neo4j/tx/");
    if (start==std::string::npos || !link.ends_with("/commit"))
      throw std::runtime_error("invalid transaction URL");
    path_ = link.substr(start,link.size()-start-7);
  }
  Json rows=Json::array();
  for (auto& item:body.at("results").at(0).at("data"))
    rows.push_back(std::move(item.at("row")));
  return rows;
}
void Transaction::Commit() {
  if (!path_.empty()) Post(db_,path_+"/commit",Json::array());
  path_.clear();
}
Transaction::~Transaction() {
  if (path_.empty()) return;
  try {
    httplib::Client client(db_.url);
    client.set_basic_auth("neo4j",db_.password);
    client.Delete(path_);
  } catch (...) {}
}
}
