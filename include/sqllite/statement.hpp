#pragma once

#include "sqllite/types.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <variant>
#include <vector>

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
  GreaterEqual,
  // Pattern matching with % wildcard.
  Like
};

struct WhereCondition {
  std::string columnName;
  ComparisonOperator op;
  Value value;
};

enum class SortOrder {
  Ascending,
  Descending
};

struct SelectStatement {
  std::string tableName;
  std::vector<WhereCondition> whereConditions;
  std::string orderByColumn;
  SortOrder orderByDirection { SortOrder::Ascending };
  std::optional<std::size_t> limit;
  std::optional<std::size_t> offset;
};

struct DeleteStatement {
  std::string tableName;
  std::vector<WhereCondition> whereConditions;
};

struct Assignment {
  std::string columnName;
  Value value;
};

struct UpdateStatement {
  std::string tableName;
  std::vector<Assignment> assignments;
  std::vector<WhereCondition> whereConditions;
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
