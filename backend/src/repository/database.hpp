#pragma once
#include <nlohmann/json.hpp>
#include "common/error.hpp"

namespace schools::repository {
using Json = nlohmann::json;
class Database {
 public:
  Status Open(std::string_view connection, int pool_size);
  std::string url;
  std::string password;
};

class Transaction {
 public:
  explicit Transaction(Database& db) : db_(db) {}
  Transaction(const Transaction&) = delete;
  ~Transaction();
  Json Run(std::string_view statement, const Json& parameters = Json::object());
  void Commit();
 private:
  Database& db_;
  std::string path_;
};
template<class T, class Function>
Result<T> Execute(Database& db, Function f) {
  try {
    Transaction tx(db);
    if constexpr (std::is_void_v<T>) {
      f(tx);
      tx.Commit();
      return {};
    } else {
      auto value = f(tx);
      tx.Commit();
      return value;
    }
  } catch (const std::exception& e) {
    return MakeError(Errc::kDatabase, "Neo4j: {}", e.what());
  }
}
}
