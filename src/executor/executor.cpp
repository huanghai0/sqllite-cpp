#include "sqllite/executor.hpp"
#include "sqllite/logger.hpp"

#include "sqllite/date.hpp"

#include <cstdint>
#include <type_traits>
#include <utility>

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
  }

  return false;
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
  if (statement.where.has_value()) {
    const auto& where = statement.where.value();
    SQLLITE_LOG_DEBUG("Select with WHERE: {} {} value", where.columnName, comparisonOpToString(where.op));

    const auto columnIndex = findColumnIndex(table.value(), where.columnName);
    if (!columnIndex.isOk()) {
      return fail(columnIndex.error());
    }

    const auto columnType = table.value().schema.columns[columnIndex.value()].type;
    auto conditionValue = normalizeConditionValue(columnType, where.value);
    if (!conditionValue.isOk()) {
      return fail(conditionValue.error());
    }

    auto indexDef = database_.findIndexOnColumn(table.value().name, where.columnName);
    if (indexDef.has_value() && where.op == ComparisonOperator::Equal) {
      SQLLITE_LOG_DEBUG("using index lookup: index={}", indexDef->name);
      auto lookupResult = database_.indexManager().lookup(indexDef->name, conditionValue.value());
      if (!lookupResult.isOk()) {
        QueryResult result;
        result.success = true;
        result.message = "0 row(s)";
        result.columns.reserve(table.value().schema.columns.size());
        for (const auto& column : table.value().schema.columns) {
          result.columns.push_back(column.name);
        }
        return result;
      }

      auto rowResult = database_.selectByRowId(table.value().name, lookupResult.value());
      if (!rowResult.isOk()) {
        return fail(rowResult.error());
      }

      SQLLITE_LOG_DEBUG("index lookup returned 1 row");
      QueryResult result;
      result.success = true;
      result.rows.push_back(std::move(rowResult.value()));
      result.message = "1 row(s)";
      result.affected_rows = 1;
      result.columns.reserve(table.value().schema.columns.size());
      for (const auto& column : table.value().schema.columns) {
        result.columns.push_back(column.name);
      }
      return result;
    }

    if (!indexDef.has_value()) {
      SQLLITE_LOG_DEBUG("no index available, falling back to full table scan");
    }

    std::vector<Row> filteredRows;
    for (const auto& row : selectedRows) {
      const auto comparison = compareValues(row.values[columnIndex.value()], conditionValue.value());
      if (matchesComparison(comparison, where.op)) {
        filteredRows.push_back(row);
      }
    }

    selectedRows = std::move(filteredRows);
    SQLLITE_LOG_DEBUG("full table scan: {} rows matched", selectedRows.size());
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

  auto result = database_.deleteRows(statement.tableName, statement.where);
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

  auto result = database_.updateRows(statement.tableName, statement.assignments, statement.where);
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
