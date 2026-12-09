#include "sqllite/executor.hpp"
#include "sqllite/database.hpp"
#include "sqllite/index.hpp"
#include "sqllite/logger.hpp"

#include "sqllite/date.hpp"
#include "sqllite/result.hpp"
#include "sqllite/statement.hpp"
#include "sqllite/types.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace sqllite {
namespace {

[[nodiscard]] QueryResult ok(std::string message)
{
  return QueryResult { true, std::move(message), {}, {}, 0 };
}

[[nodiscard]] QueryResult fail(std::string message)
{
  return QueryResult { false, std::move(message), {}, {}, 0 };
}

[[nodiscard]] Result<std::size_t> findColumnIndex(const TableDefinition& table, const std::string& columnName)
{
  for (std::size_t index = 0; index < table.schema.columns.size(); ++index) {
    if (table.schema.columns[index].name == columnName) {
      return Result<std::size_t>::success(index);
    }
  }

  return Result<std::size_t>::failure("unknown WHERE column");
}

[[nodiscard]] std::string_view comparisonOpToString(ComparisonOperator op)
{
  switch (op) {
  case ComparisonOperator::Equal: return "=";
  case ComparisonOperator::NotEqual: return "!=";
  case ComparisonOperator::Less: return "<";
  case ComparisonOperator::LessEqual: return "<=";
  case ComparisonOperator::Greater: return ">";
  case ComparisonOperator::GreaterEqual: return ">=";
  case ComparisonOperator::Like: return "LIKE";
  }
  return "?";
}

[[nodiscard]] Result<Value> normalizeConditionValue(DataType type, Value value)
{
  if (type == DataType::Integer) {
    if (!std::holds_alternative<std::int64_t>(value)) {
      return Result<Value>::failure("integer WHERE column requires integer value");
    }

    return Result<Value>::success(std::move(value));
  }

  if (type == DataType::Text) {
    if (!std::holds_alternative<std::string>(value)) {
      return Result<Value>::failure("text WHERE column requires text value");
    }

    return Result<Value>::success(std::move(value));
  }

  if (std::holds_alternative<DateValue>(value)) {
    return Result<Value>::success(std::move(value));
  }

  if (!std::holds_alternative<std::string>(value)) {
    return Result<Value>::failure("date WHERE column requires date value");
  }

  auto parsed = parseDateLiteral(std::get<std::string>(value));
  if (!parsed.isOk()) {
    return Result<Value>::failure(parsed.error());
  }

  return Result<Value>::success(std::move(parsed.value()));
}

[[nodiscard]] bool matchesComparison(int comparison, ComparisonOperator op)
{
  switch (op) {
  case ComparisonOperator::Equal:
    return comparison == 0;
  case ComparisonOperator::NotEqual:
    return comparison != 0;
  case ComparisonOperator::Less:
    return comparison < 0;
  case ComparisonOperator::LessEqual:
    return comparison <= 0;
  case ComparisonOperator::Greater:
    return comparison > 0;
  case ComparisonOperator::GreaterEqual:
    return comparison >= 0;
  case ComparisonOperator::Like:
    // LIKE is handled separately via matchesLikePattern.
    return false;
  }

  return false;
}

// Matches a SQL LIKE pattern with % wildcard support.
// Handles multiple % wildcards by treating them as ordered subsequence segments.
[[nodiscard]] bool matchesLikePattern(const std::string& text, const std::string& pattern)
{
  // Split pattern by % into segments, tracking leading/trailing wildcards.
  std::vector<std::string_view> segments;
  bool startsWithWildcard = false;
  bool endsWithWildcard = false;
  bool hasWildcard = false;

  std::size_t segStart = 0;
  for (std::size_t i = 0; i < pattern.size(); ++i) {
    if (pattern[i] == '%') {
      hasWildcard = true;
      if (i == segStart) {
        if (segments.empty()) {
          startsWithWildcard = true;
        }
      } else {
        segments.push_back(std::string_view(pattern.data() + segStart, i - segStart));
      }
      segStart = i + 1;
    }
  }

  // Handle the trailing segment after the last %.
  if (segStart < pattern.size()) {
    segments.push_back(std::string_view(pattern.data() + segStart, pattern.size() - segStart));
  } else if (hasWildcard && pattern.size() > 0 && pattern.back() == '%') {
    endsWithWildcard = true;
  }

  if (!hasWildcard) {
    return text == pattern;
  }

  if (segments.empty()) {
    // Pattern is all %: matches everything.
    return true;
  }

  std::size_t pos = 0;

  // First segment: must match at start if pattern doesn't start with %.
  if (!startsWithWildcard) {
    if (text.size() < segments[0].size() ||
        text.compare(0, segments[0].size(), segments[0]) != 0) {
      return false;
    }
    pos = segments[0].size();
  }

  // Middle segments: must appear in order after current position.
  for (std::size_t segIndex = startsWithWildcard ? 0 : 1; segIndex < segments.size(); ++segIndex) {
    const auto found = text.find(segments[segIndex], pos);
    if (found == std::string::npos) {
      return false;
    }
    pos = found + segments[segIndex].size();
  }

  // Last segment: must match at end if pattern doesn't end with %.
  if (!endsWithWildcard) {
    const auto& last = segments.back();
    if (text.size() < last.size() ||
        text.compare(text.size() - last.size(), last.size(), last) != 0) {
      return false;
    }
  }

  return true;
}

} // namespace

Executor::Executor(Database& database)
  : database_(database)
{
}

QueryResult Executor::execute(const Statement& statement)
{
  return std::visit(
    [this](const auto& typedStatement) {
      using StatementType = std::decay_t<decltype(typedStatement)>;

      if constexpr (std::is_same_v<StatementType, CreateTableStatement>) {
        return executeCreateTable(typedStatement);
      } else if constexpr (std::is_same_v<StatementType, InsertStatement>) {
        return executeInsert(typedStatement);
      } else if constexpr (std::is_same_v<StatementType, SelectStatement>) {
        return executeSelect(typedStatement);
      } else if constexpr (std::is_same_v<StatementType, DeleteStatement>) {
        return executeDelete(typedStatement);
      } else if constexpr (std::is_same_v<StatementType, UpdateStatement>) {
        return executeUpdate(typedStatement);
      } else if constexpr (std::is_same_v<StatementType, CreateIndexStatement>) {
        return executeCreateIndex(typedStatement);
      } else if constexpr (std::is_same_v<StatementType, BeginTransactionStatement>) {
        return executeBeginTransaction(typedStatement);
      } else if constexpr (std::is_same_v<StatementType, CommitStatement>) {
        return executeCommit(typedStatement);
      } else if constexpr (std::is_same_v<StatementType, RollbackStatement>) {
        return executeRollback(typedStatement);
      }
    },
    statement);
}

QueryResult Executor::executeCreateTable(const CreateTableStatement& statement)
{
  SQLLITE_LOG_DEBUG("executing CreateTable: table={}", statement.table.name);
  auto table = statement.table;
  const auto status = database_.createTable(std::move(table));
  if (!status.isOk()) {
    SQLLITE_LOG_WARN("CreateTable failed: {}", status.message());
    return fail(status.message());
  }

  SQLLITE_LOG_INFO("table created: {}", statement.table.name);
  return ok("table created");
}

QueryResult Executor::executeCreateIndex(const CreateIndexStatement& statement)
{
  SQLLITE_LOG_DEBUG("executing CreateIndex: index={} table={} column={}",
    statement.indexName, statement.tableName, statement.columnName);
  auto tableResult = database_.tableDefinition(statement.tableName);
  if (!tableResult.isOk()) {
    SQLLITE_LOG_WARN("CreateIndex failed: table not found: {}", statement.tableName);
    return fail(tableResult.error());
  }

  auto status = database_.createIndex(
    IndexDefinition { statement.indexName, statement.tableName, statement.columnName },
    tableResult.value()
  );

  if (!status.isOk()) {
    SQLLITE_LOG_WARN("CreateIndex failed: {}", status.message());
    return fail(status.message());
  }

  SQLLITE_LOG_INFO("index created: {}", statement.indexName);
  return ok("index created");
}

QueryResult Executor::executeInsert(const InsertStatement& statement)
{
  SQLLITE_LOG_DEBUG("executing Insert: table={}", statement.tableName);
  auto row = statement.row;
  const auto status = database_.insert(statement.tableName, std::move(row));
  if (!status.isOk()) {
    SQLLITE_LOG_WARN("Insert failed: {}", status.message());
    return fail(status.message());
  }

  QueryResult qr = ok("1 row inserted");
  qr.affected_rows = 1;
  return qr;
}

QueryResult Executor::executeSelect(const SelectStatement& statement)
{
  SQLLITE_LOG_DEBUG("executing Select: table={}", statement.tableName);
  auto table = database_.tableDefinition(statement.tableName);
  if (!table.isOk()) {
    return fail(table.error());
  }

  auto rows = database_.selectAll(statement.tableName);
  if (!rows.isOk()) {
    return fail(rows.error());
  }

  auto selectedRows = std::move(rows.value());
  if (!statement.whereConditions.empty()) {
    // Validate all WHERE columns exist before scanning.
    for (const auto& cond : statement.whereConditions) {
      const auto columnIndex = findColumnIndex(table.value(), cond.columnName);
      if (!columnIndex.isOk()) {
        return fail(columnIndex.error());
      }
    }

    std::vector<Row> filteredRows;
    for (const auto& row : selectedRows) {
      bool allMatch = true;
      for (const auto& cond : statement.whereConditions) {
        const auto columnIndex = findColumnIndex(table.value(), cond.columnName);
        if (!columnIndex.isOk()) {
          return fail(columnIndex.error());
        }

        const auto columnType = table.value().schema.columns[columnIndex.value()].type;
        auto conditionValue = normalizeConditionValue(columnType, cond.value);
        if (!conditionValue.isOk()) {
          return fail(conditionValue.error());
        }

        bool matches = false;
        if (cond.op == ComparisonOperator::Like) {
          // LIKE only works on text columns.
          if (!std::holds_alternative<std::string>(row.values[columnIndex.value()]) ||
              !std::holds_alternative<std::string>(conditionValue.value())) {
            return fail("LIKE operator requires text column and text pattern");
          }
          matches = matchesLikePattern(
            std::get<std::string>(row.values[columnIndex.value()]),
            std::get<std::string>(conditionValue.value())
          );
        } else {
          const auto comparison = compareValues(row.values[columnIndex.value()], conditionValue.value());
          matches = matchesComparison(comparison, cond.op);
        }
        if (!matches) {
          allMatch = false;
          break;
        }
      }
      if (allMatch) {
        filteredRows.push_back(row);
      }
    }

    selectedRows = std::move(filteredRows);
    SQLLITE_LOG_DEBUG("full table scan with {} AND conditions: {} rows matched",
      statement.whereConditions.size(), selectedRows.size());
  }

  // ORDER BY: sort in memory.
  if (!statement.orderByColumn.empty()) {
    const auto columnIndex = findColumnIndex(table.value(), statement.orderByColumn);
    if (!columnIndex.isOk()) {
      return fail(columnIndex.error());
    }

    const auto colIndex = columnIndex.value();
    const bool ascending = statement.orderByDirection == SortOrder::Ascending;

    std::ranges::sort(selectedRows, [colIndex, ascending](const Row& a, const Row& b) {
      const int cmp = compareValues(a.values[colIndex], b.values[colIndex]);
      return ascending ? (cmp < 0) : (cmp > 0);
    });

    SQLLITE_LOG_DEBUG("sorted by {} column ({}): {} rows",
      statement.orderByColumn, ascending ? "ASC" : "DESC", selectedRows.size());
  }

  // Apply OFFSET and LIMIT.
  const std::size_t offset = statement.offset.value_or(0);
  if (offset >= selectedRows.size()) {
    selectedRows.clear();
  } else {
    std::vector<Row> pagedRows;
    std::size_t start = offset;
    std::size_t end = selectedRows.size();
    if (statement.limit.has_value()) {
      end = std::min(end, start + statement.limit.value());
    }
    pagedRows.insert(pagedRows.end(),
      std::make_move_iterator(selectedRows.begin() + static_cast<std::ptrdiff_t>(start)),
      std::make_move_iterator(selectedRows.begin() + static_cast<std::ptrdiff_t>(end)));
    selectedRows = std::move(pagedRows);
  }

  QueryResult result;
  result.success = true;
  result.message = std::to_string(selectedRows.size()) + " row(s)";
  result.affected_rows = selectedRows.size();
  result.rows = std::move(selectedRows);
  result.columns.reserve(table.value().schema.columns.size());

  for (const auto& column : table.value().schema.columns) {
    result.columns.push_back(column.name);
  }

  return result;
}

QueryResult Executor::executeDelete(const DeleteStatement& statement)
{
  SQLLITE_LOG_DEBUG("executing Delete: table={}", statement.tableName);
  auto tableResult = database_.tableDefinition(statement.tableName);
  if (!tableResult.isOk()) {
    return fail(tableResult.error());
  }

  auto result = database_.deleteRows(statement.tableName, statement.whereConditions);
  if (!result.isOk()) {
    SQLLITE_LOG_WARN("Delete failed: {}", result.error());
    return fail(result.error());
  }

  SQLLITE_LOG_INFO("deleted {} row(s) from {}", result.value(), statement.tableName);
  QueryResult qr = ok(std::to_string(result.value()) + " row(s) deleted");
  qr.affected_rows = result.value();
  return qr;
}

QueryResult Executor::executeUpdate(const UpdateStatement& statement)
{
  SQLLITE_LOG_DEBUG("executing Update: table={}", statement.tableName);
  auto tableResult = database_.tableDefinition(statement.tableName);
  if (!tableResult.isOk()) {
    return fail(tableResult.error());
  }

  auto result = database_.updateRows(statement.tableName, statement.assignments, statement.whereConditions);
  if (!result.isOk()) {
    SQLLITE_LOG_WARN("Update failed: {}", result.error());
    return fail(result.error());
  }

  SQLLITE_LOG_INFO("updated {} row(s) in {}", result.value(), statement.tableName);
  QueryResult qr = ok(std::to_string(result.value()) + " row(s) updated");
  qr.affected_rows = result.value();
  return qr;
}

QueryResult Executor::executeBeginTransaction(const BeginTransactionStatement&)
{
  SQLLITE_LOG_DEBUG("executing BeginTransaction");
  const auto status = database_.beginTransaction();
  if (!status.isOk()) {
    SQLLITE_LOG_WARN("BeginTransaction failed: {}", status.message());
    return fail(status.message());
  }
  return ok("transaction started");
}

QueryResult Executor::executeCommit(const CommitStatement&)
{
  SQLLITE_LOG_DEBUG("executing Commit");
  const auto status = database_.commitTransaction();
  if (!status.isOk()) {
    SQLLITE_LOG_WARN("Commit failed: {}", status.message());
    return fail(status.message());
  }
  return ok("transaction committed");
}

QueryResult Executor::executeRollback(const RollbackStatement&)
{
  SQLLITE_LOG_DEBUG("executing Rollback");
  const auto status = database_.rollbackTransaction();
  if (!status.isOk()) {
    SQLLITE_LOG_WARN("Rollback failed: {}", status.message());
    return fail(status.message());
  }
  return ok("transaction rolled back");
}

} // namespace sqllite
