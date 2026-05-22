#pragma once

#include "sqllite/types.hpp"

#include <optional>
#include <string>
#include <variant>

namespace sqllite {

struct CreateTableStatement {
  TableDefinition table;
};

struct InsertStatement {
  std::string tableName;
  Row row;
};

enum class ComparisonOperator {
  // Equality comparison.
  Equal,
  // Inequality comparison.
  NotEqual,
  // Strictly less-than comparison.
  Less,
  // Less-than or equal comparison.
  LessEqual,
  // Strictly greater-than comparison.
  Greater,
  // Greater-than or equal comparison.
  GreaterEqual
};

struct WhereCondition {
  std::string columnName;
  ComparisonOperator op;
  Value value;
};

struct SelectStatement {
  std::string tableName;
  std::optional<WhereCondition> where;
};

struct DeleteStatement {
  std::string tableName;
  std::optional<WhereCondition> where;
};

struct Assignment {
  std::string columnName;
  Value value;
};

struct UpdateStatement {
  std::string tableName;
  std::vector<Assignment> assignments;
  std::optional<WhereCondition> where;
};

struct BeginTransactionStatement {};
struct CommitStatement {};
struct RollbackStatement {};

struct CreateIndexStatement {
  std::string indexName;
  std::string tableName;
  std::string columnName;
};

using Statement = std::variant<CreateTableStatement, InsertStatement, SelectStatement, DeleteStatement, CreateIndexStatement, UpdateStatement, BeginTransactionStatement, CommitStatement, RollbackStatement>;

} // namespace sqllite
