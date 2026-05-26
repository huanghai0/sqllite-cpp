#pragma once

#include "sqllite/database.hpp"
#include "sqllite/statement.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace sqllite {

struct QueryResult {
  bool success { false };
  std::string message;
  std::vector<std::string> columns;
  std::vector<Row> rows;
  std::size_t affected_rows { 0 };
};

/// Backward-compatible alias for existing code.
using ExecutionResult = QueryResult;

class Executor {
public:
  explicit Executor(Database& database);

  [[nodiscard]] ExecutionResult execute(const Statement& statement);

private:
  [[nodiscard]] ExecutionResult executeCreateTable(const CreateTableStatement& statement);
  [[nodiscard]] ExecutionResult executeCreateIndex(const CreateIndexStatement& statement);
  [[nodiscard]] ExecutionResult executeInsert(const InsertStatement& statement);
  [[nodiscard]] ExecutionResult executeSelect(const SelectStatement& statement);
  [[nodiscard]] ExecutionResult executeDelete(const DeleteStatement& statement);
  [[nodiscard]] ExecutionResult executeUpdate(const UpdateStatement& statement);

  [[nodiscard]] ExecutionResult executeBeginTransaction(const BeginTransactionStatement& statement);
  [[nodiscard]] ExecutionResult executeCommit(const CommitStatement& statement);
  [[nodiscard]] ExecutionResult executeRollback(const RollbackStatement& statement);

  Database& database_;
};

} // namespace sqllite
