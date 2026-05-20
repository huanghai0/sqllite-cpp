#include "sqllite/executor.hpp"

#include "sqllite/date.hpp"

#include <cstdint>
#include <type_traits>
#include <utility>

namespace sqllite {
namespace {

[[nodiscard]] ExecutionResult ok(std::string message)
{
  return ExecutionResult { true, std::move(message), {}, {} };
}

[[nodiscard]] ExecutionResult fail(std::string message)
{
  return ExecutionResult { false, std::move(message), {}, {} };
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

ExecutionResult Executor::execute(const Statement& statement)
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
      } else if constexpr (std::is_same_v<StatementType, CreateIndexStatement>) {
        return executeCreateIndex(typedStatement);
      }
    },
    statement);
}

ExecutionResult Executor::executeCreateTable(const CreateTableStatement& statement)
{
  auto table = statement.table;
  const auto status = database_.createTable(std::move(table));
  if (!status.isOk()) {
    return fail(status.message());
  }

  return ok("table created");
}

ExecutionResult Executor::executeCreateIndex(const CreateIndexStatement& statement)
{
  auto tableResult = database_.tableDefinition(statement.tableName);
  if (!tableResult.isOk()) {
    return fail(tableResult.error());
  }

  auto status = database_.createIndex(
    IndexDefinition { statement.indexName, statement.tableName, statement.columnName },
    tableResult.value()
  );

  if (!status.isOk()) {
    return fail(status.message());
  }

  return ok("index created");
}

ExecutionResult Executor::executeInsert(const InsertStatement& statement)
{
  auto row = statement.row;
  const auto status = database_.insert(statement.tableName, std::move(row));
  if (!status.isOk()) {
    return fail(status.message());
  }

  return ok("1 row inserted");
}

ExecutionResult Executor::executeSelect(const SelectStatement& statement)
{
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
    const auto columnIndex = findColumnIndex(table.value(), statement.where->columnName);
    if (!columnIndex.isOk()) {
      return fail(columnIndex.error());
    }

    const auto columnType = table.value().schema.columns[columnIndex.value()].type;
    auto conditionValue = normalizeConditionValue(columnType, statement.where->value);
    if (!conditionValue.isOk()) {
      return fail(conditionValue.error());
    }

    auto indexDef = database_.findIndexOnColumn(table.value().name, statement.where->columnName);
    if (indexDef.has_value() && statement.where->op == ComparisonOperator::Equal) {
      auto lookupResult = database_.indexManager().lookup(indexDef->name, conditionValue.value());
      if (!lookupResult.isOk()) {
        ExecutionResult result;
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

      ExecutionResult result;
      result.success = true;
      result.rows.push_back(std::move(rowResult.value()));
      result.message = "1 row(s)";
      result.columns.reserve(table.value().schema.columns.size());
      for (const auto& column : table.value().schema.columns) {
        result.columns.push_back(column.name);
      }
      return result;
    }

    std::vector<Row> filteredRows;
    for (const auto& row : selectedRows) {
      const auto comparison = compareValues(row.values[columnIndex.value()], conditionValue.value());
      if (matchesComparison(comparison, statement.where->op)) {
        filteredRows.push_back(row);
      }
    }

    selectedRows = std::move(filteredRows);
  }

  ExecutionResult result;
  result.success = true;
  result.message = std::to_string(selectedRows.size()) + " row(s)";
  result.rows = std::move(selectedRows);
  result.columns.reserve(table.value().schema.columns.size());

  for (const auto& column : table.value().schema.columns) {
    result.columns.push_back(column.name);
  }

  return result;
}

ExecutionResult Executor::executeDelete(const DeleteStatement& statement)
{
  auto tableResult = database_.tableDefinition(statement.tableName);
  if (!tableResult.isOk()) {
    return fail(tableResult.error());
  }

  auto result = database_.deleteRows(statement.tableName, statement.where);
  if (!result.isOk()) {
    return fail(result.error());
  }

  return ok(std::to_string(result.value()) + " row(s) deleted");
}

} // namespace sqllite
