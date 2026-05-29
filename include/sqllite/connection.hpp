#pragma once

#include "sqllite/database.hpp"
#include "sqllite/executor.hpp"
#include "sqllite/parser.hpp"
#include "sqllite/result.hpp"

#include <filesystem>
#include <memory>
#include <string_view>

namespace sqllite {

/// Connection is the public entry point for executing SQL against a database.
/// It owns a Database (via unique_ptr to maintain stable address), Parser, and
/// Executor, and provides a single execute() method that parses and runs a
/// statement, returning a QueryResult.
class Connection {
public:
  static Result<Connection> open(std::filesystem::path path);

  [[nodiscard]] QueryResult execute(std::string_view sql);

  /// Access the underlying Database for meta-operations (e.g., .tables).
  [[nodiscard]] const Database& database() const { return *database_; }

private:
  Connection(std::unique_ptr<Database> db, Parser parser, Executor executor);

  std::unique_ptr<Database> database_;
  Parser parser_;
  Executor executor_;
};

} // namespace sqllite
