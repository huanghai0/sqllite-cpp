#include "sqllite/database.hpp"
#include "sqllite/file_lock.hpp"
#include "sqllite/index.hpp"
#include "sqllite/logger.hpp"

#include "sqllite/date.hpp"
#include "sqllite/result.hpp"
#include "sqllite/statement.hpp"
#include "sqllite/types.hpp"
#include "storage/serializer.hpp"

#include <cstddef>
#include <fcntl.h>
#include <filesystem>
#include <ios>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <system_error>
#include <unistd.h>

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <memory>
#include <utility>
#include <variant>
#include <vector>

namespace sqllite {
namespace {

// Binary file format: a fixed magic followed by a 1-byte version, then a
// sequence of table segments. The on-disk layout is documented in
// docs/file-format.md. Writes are still full-file (atomic temp + rename).
const std::string kMagic = "SQLLITE_DB_BIN1";
constexpr std::uint8_t kFormatVersion = 1;

} // namespace

Database::Database(std::filesystem::path path)
  : path_(std::move(path)),
    writeMutex_(std::make_unique<std::mutex>()),
    fileLock_(std::make_unique<FileLock>(path))
{
}

Status Database::beginTransaction()
{
  std::lock_guard<std::mutex> lock(*writeMutex_);
  if (inTransaction_) {
    return Status::error("cannot start a transaction while one is already active");
  }

  auto lockStatus = fileLock_->tryLock();
  if (!lockStatus.isOk()) {
    return lockStatus;
  }

  TransactionState snapshot;
  snapshot.rows = rows_;
  snapshot.nextRowId = nextRowId_;
  snapshot.catalog = catalog_;
  snapshot.indexManager = std::make_unique<IndexManager>(indexManager_.clone());

  inTransaction_ = true;
  transactionState_ = std::move(snapshot);
  return Status::ok();
}

Status Database::commitTransaction()
{
  std::lock_guard<std::mutex> lock(*writeMutex_);
  if (!inTransaction_) {
    return Status::error("no active transaction");
  }

  const auto saveStatus = save();
  transactionState_.reset();
  inTransaction_ = false;
  fileLock_->unlock();
  return saveStatus;
}

Status Database::rollbackTransaction()
{
  std::lock_guard<std::mutex> lock(*writeMutex_);
  if (!inTransaction_ || !transactionState_.has_value()) {
    return Status::error("no active transaction");
  }

  rows_ = std::move(transactionState_->rows);
  nextRowId_ = std::move(transactionState_->nextRowId);
  catalog_ = std::move(transactionState_->catalog);
  indexManager_.setFromClone(*transactionState_->indexManager);
  transactionState_.reset();
  inTransaction_ = false;
  fileLock_->unlock();
  return Status::ok();
}

Result<Database> Database::open(std::filesystem::path path)
{
  Database database(std::move(path));
  const auto status = database.load();
  if (!status.isOk()) {
    return Result<Database>::failure(status.message());
  }

  return Result<Database>::success(std::move(database));
}

Status Database::createTable(TableDefinition table)
{
  std::lock_guard<std::mutex> lock(*writeMutex_);
  SQLLITE_LOG_DEBUG("Database::createTable: table={}", table.name);
  const auto tableName = table.name;
  const auto status = catalog_.createTable(std::move(table));
  if (!status.isOk()) {
    SQLLITE_LOG_WARN("createTable failed: {}", status.message());
    return status;
  }

  rows_[tableName] = {};
  nextRowId_[tableName] = 1;
  if (inTransaction_) {
    return Status::ok();
  }
  FileLockGuard fileLock(*fileLock_);
  if (!fileLock.acquired()) {
    return Status::error("database is locked");
  }
  return save();
}

Status Database::insert(std::string tableName, Row row)
{
  std::lock_guard<std::mutex> lock(*writeMutex_);
  const auto* table = catalog_.findTable(tableName);
  if (table == nullptr) {
    SQLLITE_LOG_WARN("insert failed: table '{}' not found", tableName);
    return Status::error("table does not exist");
  }

  const auto normalized = normalizeRow(*table, std::move(row));
  if (!normalized.isOk()) {
    SQLLITE_LOG_WARN("insert failed: {}", normalized.error());
    return Status::error(normalized.error());
  }

  const auto validation = validateRow(*table, normalized.value());
  if (!validation.isOk()) {
    SQLLITE_LOG_WARN("insert validation failed: {}", validation.message());
    return validation;
  }

  auto indexes = indexManager_.indexesForTable(tableName);
  for (const auto& index : indexes) {
    std::size_t colIndex = 0;
    bool found = false;
    for (std::size_t i = 0; i < table->schema.columns.size(); ++i) {
      if (table->schema.columns[i].name == index.columnName) {
        colIndex = i;
        found = true;
        break;
      }
    }

    if (!found) continue;

    const auto& value = normalized.value().values[colIndex];
    if (indexManager_.contains(index.name, value)) {
      SQLLITE_LOG_WARN("insert failed: duplicate key violates index constraint '{}'", index.name);
      return Status::error("duplicate key value violates unique index constraint");
    }
  }

  auto rowIdResult = assignRowId(tableName);
  if (!rowIdResult.isOk()) {
    return Status::error(rowIdResult.error());
  }

  RowId rowId = rowIdResult.value();
  SQLLITE_LOG_DEBUG("insert: table={} rowId={}", tableName, rowId);
  rows_[tableName][rowId] = std::move(normalized.value());

  for (const auto& index : indexes) {
    std::size_t colIndex = 0;
    for (std::size_t i = 0; i < table->schema.columns.size(); ++i) {
      if (table->schema.columns[i].name == index.columnName) {
        colIndex = i;
        break;
      }
    }

    auto insertStatus = indexManager_.insert(index.name, rows_[tableName][rowId].values[colIndex], rowId);
    if (!insertStatus.isOk()) {
      return insertStatus;
    }
  }

  if (inTransaction_) {
    return Status::ok();
  }
  FileLockGuard fileLock(*fileLock_);
  if (!fileLock.acquired()) {
    return Status::error("database is locked");
  }
  return save();
}

Result<std::vector<Row>> Database::selectAll(const std::string& tableName) const
{
  if (!catalog_.hasTable(tableName)) {
    return Result<std::vector<Row>>::failure("table does not exist");
  }

  const auto iter = rows_.find(tableName);
  if (iter == rows_.end()) {
    return Result<std::vector<Row>>::success({});
  }

  std::vector<Row> result;
  result.reserve(iter->second.size());
  for (const auto& [_, row] : iter->second) {
    result.push_back(row);
  }

  return Result<std::vector<Row>>::success(std::move(result));
}

Result<Row> Database::selectByRowId(const std::string& tableName, RowId rowId) const
{
  if (!catalog_.hasTable(tableName)) {
    return Result<Row>::failure("table does not exist");
  }

  const auto tableIter = rows_.find(tableName);
  if (tableIter == rows_.end()) {
    return Result<Row>::failure("row not found");
  }

  const auto rowIter = tableIter->second.find(rowId);
  if (rowIter == tableIter->second.end()) {
    return Result<Row>::failure("row not found");
  }

  return Result<Row>::success(rowIter->second);
}

Result<TableDefinition> Database::tableDefinition(const std::string& tableName) const
{
  const auto* table = catalog_.findTable(tableName);
  if (table == nullptr) {
    return Result<TableDefinition>::failure("table does not exist");
  }

  return Result<TableDefinition>::success(*table);
}

std::vector<std::string> Database::tableNames() const
{
  return catalog_.tableNames();
}

Status Database::createIndex(IndexDefinition definition, const TableDefinition& table)
{
  std::lock_guard<std::mutex> lock(*writeMutex_);
  SQLLITE_LOG_DEBUG("Database::createIndex: index={} table={} column={}",
    definition.name, definition.tableName, definition.columnName);
  bool columnExists = false;
  std::size_t colIndex = 0;
  for (std::size_t i = 0; i < table.schema.columns.size(); ++i) {
    if (table.schema.columns[i].name == definition.columnName) {
      columnExists = true;
      colIndex = i;
      break;
    }
  }

  if (!columnExists) {
    SQLLITE_LOG_WARN("createIndex failed: column '{}' not found", definition.columnName);
    return Status::error("column does not exist");
  }

  auto status = indexManager_.createIndex(std::move(definition));
  if (!status.isOk()) {
    return status;
  }

  const auto& def = *indexManager_.getDefinition(indexManager_.indexNames().back());
  const auto tableName = def.tableName;

  auto tableRowsIter = rows_.find(tableName);
  if (tableRowsIter == rows_.end() || tableRowsIter->second.empty()) {
    SQLLITE_LOG_DEBUG("createIndex: table has no existing rows to index");
    if (inTransaction_) {
      return Status::ok();
    }
    FileLockGuard fileLock(*fileLock_);
    if (!fileLock.acquired()) {
      return Status::error("database is locked");
    }
    return save();
  }

  for (const auto& [rowId, row] : tableRowsIter->second) {
    auto insertStatus = indexManager_.insert(def.name, row.values[colIndex], rowId);
    if (!insertStatus.isOk()) {
      indexManager_.dropIndex(def.name);
      SQLLITE_LOG_WARN("createIndex failed: duplicate values exist");
      return Status::error("cannot create unique index: duplicate values exist");
    }
  }

  SQLLITE_LOG_DEBUG("createIndex: rebuilt index from {} existing rows", tableRowsIter->second.size());
  if (inTransaction_) {
    return Status::ok();
  }
  FileLockGuard fileLock(*fileLock_);
  if (!fileLock.acquired()) {
    return Status::error("database is locked");
  }
  return save();
}

std::optional<IndexDefinition> Database::findIndexOnColumn(
  const std::string& tableName,
  const std::string& columnName
) const
{
  return indexManager_.findIndexOnColumn(tableName, columnName);
}

Result<std::size_t> Database::deleteRows(const std::string& tableName, const std::vector<WhereCondition>& whereConditions)
{
  std::lock_guard<std::mutex> lock(*writeMutex_);
  SQLLITE_LOG_DEBUG("Database::deleteRows: table={}", tableName);
  const auto* table = catalog_.findTable(tableName);
  if (table == nullptr) {
    return Result<std::size_t>::failure("table does not exist");
  }

  auto tableRowsIter = rows_.find(tableName);
  if (tableRowsIter == rows_.end()) {
    return Result<std::size_t>::success(0);
  }

  struct ConditionInfo {
    std::size_t columnIndex;
    DataType columnType;
    Value value;
    ComparisonOperator op;
  };

  std::vector<ConditionInfo> conditions;
  for (const auto& cond : whereConditions) {
    const auto columnIndexResult = [&]() -> Result<std::size_t> {
      for (std::size_t i = 0; i < table->schema.columns.size(); ++i) {
        if (table->schema.columns[i].name == cond.columnName) {
          return Result<std::size_t>::success(i);
        }
      }
      return Result<std::size_t>::failure("unknown WHERE column: " + cond.columnName);
    }();

    if (!columnIndexResult.isOk()) {
      return Result<std::size_t>::failure(columnIndexResult.error());
    }

    const auto columnIndex = columnIndexResult.value();
    const auto columnType = table->schema.columns[columnIndex].type;

    auto normalizedValue = [&]() -> Result<Value> {
      if (columnType == DataType::Integer) {
        if (!std::holds_alternative<std::int64_t>(cond.value)) {
          return Result<Value>::failure("integer WHERE column requires integer value");
        }
        return Result<Value>::success(cond.value);
      }
      if (columnType == DataType::Text) {
        if (!std::holds_alternative<std::string>(cond.value)) {
          return Result<Value>::failure("text WHERE column requires text value");
        }
        return Result<Value>::success(cond.value);
      }
      if (columnType == DataType::Date) {
        if (std::holds_alternative<DateValue>(cond.value)) {
          return Result<Value>::success(cond.value);
        }
        if (!std::holds_alternative<std::string>(cond.value)) {
          return Result<Value>::failure("date WHERE column requires date value");
        }
        auto parsed = parseDateLiteral(std::get<std::string>(cond.value));
        if (!parsed.isOk()) {
          return Result<Value>::failure(parsed.error());
        }
        return Result<Value>::success(std::move(parsed.value()));
      }
      return Result<Value>::failure("unsupported column type for WHERE");
    }();

    if (!normalizedValue.isOk()) {
      return Result<std::size_t>::failure(normalizedValue.error());
    }

    conditions.push_back({ columnIndex, columnType, std::move(normalizedValue.value()), cond.op });
  }

  auto rowMatches = [&](const Row& row) -> bool {
    for (const auto& cond : conditions) {
      const auto comparison = compareValues(row.values[cond.columnIndex], cond.value);
      bool matches = false;
      switch (cond.op) {
      case ComparisonOperator::Equal: matches = comparison == 0; break;
      case ComparisonOperator::NotEqual: matches = comparison != 0; break;
      case ComparisonOperator::Less: matches = comparison < 0; break;
      case ComparisonOperator::LessEqual: matches = comparison <= 0; break;
      case ComparisonOperator::Greater: matches = comparison > 0; break;
      case ComparisonOperator::GreaterEqual: matches = comparison >= 0; break;
      }
      if (!matches) {
        return false;
      }
    }
    return true;
  };

  std::vector<RowId> toDelete;

  if (whereConditions.empty()) {
    for (const auto& [rowId, _] : tableRowsIter->second) {
      toDelete.push_back(rowId);
    }
  } else {
    for (const auto& [rowId, row] : tableRowsIter->second) {
      if (rowMatches(row)) {
        toDelete.push_back(rowId);
      }
    }
  }

  auto indexes = indexManager_.indexesForTable(tableName);
  for (const auto rowId : toDelete) {
    for (const auto& index : indexes) {
      std::size_t colIndex = 0;
      for (std::size_t i = 0; i < table->schema.columns.size(); ++i) {
        if (table->schema.columns[i].name == index.columnName) {
          colIndex = i;
          break;
        }
      }
      [[maybe_unused]] auto removeStatus = indexManager_.remove(index.name, tableRowsIter->second[rowId].values[colIndex]);
    }
    tableRowsIter->second.erase(rowId);
  }

  Status saveStatus = Status::ok();
  if (!inTransaction_) {
    FileLockGuard fileLock(*fileLock_);
    if (!fileLock.acquired()) {
      return Result<std::size_t>::failure("database is locked");
    }
    saveStatus = save();
  }
  if (!saveStatus.isOk()) {
    return Result<std::size_t>::failure(saveStatus.message());
  }

  return Result<std::size_t>::success(toDelete.size());
}

Result<std::size_t> Database::updateRows(const std::string& tableName, const std::vector<Assignment>& assignments, const std::vector<WhereCondition>& whereConditions)
{
  std::lock_guard<std::mutex> lock(*writeMutex_);
  SQLLITE_LOG_DEBUG("Database::updateRows: table={}", tableName);
  const auto* table = catalog_.findTable(tableName);
  if (table == nullptr) {
    return Result<std::size_t>::failure("table does not exist");
  }

  auto tableRowsIter = rows_.find(tableName);
  if (tableRowsIter == rows_.end()) {
    return Result<std::size_t>::success(0);
  }

  std::vector<std::size_t> assignmentColumnIndices;
  for (const auto& assignment : assignments) {
    bool found = false;
    for (std::size_t i = 0; i < table->schema.columns.size(); ++i) {
      if (table->schema.columns[i].name == assignment.columnName) {
        assignmentColumnIndices.push_back(i);
        found = true;
        break;
      }
    }
    if (!found) {
      return Result<std::size_t>::failure("unknown column: " + assignment.columnName);
    }
  }

  std::vector<Value> normalizedAssignmentValues;
  for (std::size_t i = 0; i < assignments.size(); ++i) {
    const auto& columnType = table->schema.columns[assignmentColumnIndices[i]].type;
    auto normalized = [&]() -> Result<Value> {
      if (columnType == DataType::Integer) {
        if (!std::holds_alternative<std::int64_t>(assignments[i].value)) {
          return Result<Value>::failure("integer column requires integer value");
        }
        return Result<Value>::success(assignments[i].value);
      }
      if (columnType == DataType::Text) {
        if (!std::holds_alternative<std::string>(assignments[i].value)) {
          return Result<Value>::failure("text column requires text value");
        }
        return Result<Value>::success(assignments[i].value);
      }
      if (columnType == DataType::Date) {
        if (std::holds_alternative<DateValue>(assignments[i].value)) {
          return Result<Value>::success(assignments[i].value);
        }
        if (!std::holds_alternative<std::string>(assignments[i].value)) {
          return Result<Value>::failure("date column requires date value");
        }
        auto parsed = parseDateLiteral(std::get<std::string>(assignments[i].value));
        if (!parsed.isOk()) {
          return Result<Value>::failure(parsed.error());
        }
        return Result<Value>::success(std::move(parsed.value()));
      }
      return Result<Value>::failure("unsupported column type for assignment");
    }();
    if (!normalized.isOk()) {
      return Result<std::size_t>::failure(normalized.error());
    }
    normalizedAssignmentValues.push_back(std::move(normalized.value()));
  }

  auto indexes = indexManager_.indexesForTable(tableName);

  struct ConditionInfo {
    std::size_t columnIndex;
    DataType columnType;
    Value value;
    ComparisonOperator op;
  };

  std::vector<ConditionInfo> conditions;
  for (const auto& cond : whereConditions) {
    const auto whereColumnIter = std::find_if(
      table->schema.columns.begin(),
      table->schema.columns.end(),
      [&](const ColumnDefinition& col) { return col.name == cond.columnName; }
    );
    if (whereColumnIter == table->schema.columns.end()) {
      return Result<std::size_t>::failure("unknown WHERE column: " + cond.columnName);
    }

    const auto whereColumnIndex = static_cast<std::size_t>(whereColumnIter - table->schema.columns.begin());
    const auto whereColumnType = whereColumnIter->type;

    auto normalizedWhereValue = [&]() -> Result<Value> {
      if (whereColumnType == DataType::Integer) {
        if (!std::holds_alternative<std::int64_t>(cond.value)) {
          return Result<Value>::failure("integer WHERE column requires integer value");
        }
        return Result<Value>::success(cond.value);
      }
      if (whereColumnType == DataType::Text) {
        if (!std::holds_alternative<std::string>(cond.value)) {
          return Result<Value>::failure("text WHERE column requires text value");
        }
        return Result<Value>::success(cond.value);
      }
      if (whereColumnType == DataType::Date) {
        if (std::holds_alternative<DateValue>(cond.value)) {
          return Result<Value>::success(cond.value);
        }
        if (!std::holds_alternative<std::string>(cond.value)) {
          return Result<Value>::failure("date WHERE column requires date value");
        }
        auto parsed = parseDateLiteral(std::get<std::string>(cond.value));
        if (!parsed.isOk()) {
          return Result<Value>::failure(parsed.error());
        }
        return Result<Value>::success(std::move(parsed.value()));
      }
      return Result<Value>::failure("unsupported column type for WHERE");
    }();

    if (!normalizedWhereValue.isOk()) {
      return Result<std::size_t>::failure(normalizedWhereValue.error());
    }

    conditions.push_back({ whereColumnIndex, whereColumnType, std::move(normalizedWhereValue.value()), cond.op });
  }

  auto rowMatches = [&](const Row& row) -> bool {
    for (const auto& cond : conditions) {
      const auto comparison = compareValues(row.values[cond.columnIndex], cond.value);
      bool matches = false;
      switch (cond.op) {
      case ComparisonOperator::Equal: matches = comparison == 0; break;
      case ComparisonOperator::NotEqual: matches = comparison != 0; break;
      case ComparisonOperator::Less: matches = comparison < 0; break;
      case ComparisonOperator::LessEqual: matches = comparison <= 0; break;
      case ComparisonOperator::Greater: matches = comparison > 0; break;
      case ComparisonOperator::GreaterEqual: matches = comparison >= 0; break;
      }
      if (!matches) {
        return false;
      }
    }
    return true;
  };

  std::vector<RowId> toUpdate;
  if (whereConditions.empty()) {
    for (const auto& [rowId, _] : tableRowsIter->second) {
      toUpdate.push_back(rowId);
    }
  } else {
    for (const auto& [rowId, row] : tableRowsIter->second) {
      if (rowMatches(row)) {
        toUpdate.push_back(rowId);
      }
    }
  }

  if (toUpdate.empty()) {
    return Result<std::size_t>::success(0);
  }

  for (const auto& index : indexes) {
    std::size_t indexedColIndex = 0;
    bool indexCoversUpdatedColumn = false;
    for (std::size_t i = 0; i < table->schema.columns.size(); ++i) {
      if (table->schema.columns[i].name == index.columnName) {
        indexedColIndex = i;
        for (std::size_t j = 0; j < assignmentColumnIndices.size(); ++j) {
          if (assignmentColumnIndices[j] == i) {
            indexCoversUpdatedColumn = true;
            break;
          }
        }
        break;
      }
    }

    if (!indexCoversUpdatedColumn) {
      continue;
    }

    for (const auto rowId : toUpdate) {
      auto newRow = tableRowsIter->second[rowId];
      for (std::size_t j = 0; j < assignmentColumnIndices.size(); ++j) {
        newRow.values[assignmentColumnIndices[j]] = normalizedAssignmentValues[j];
      }

      const auto& newValue = newRow.values[indexedColIndex];
      if (indexManager_.contains(index.name, newValue)) {
        auto lookupResult = indexManager_.lookup(index.name, newValue);
        if (lookupResult.isOk() && lookupResult.value() != rowId) {
          return Result<std::size_t>::failure("duplicate key value violates unique index constraint");
        }
      }
    }
  }

  for (const auto rowId : toUpdate) {
    auto& row = tableRowsIter->second[rowId];
    for (const auto& index : indexes) {
      std::size_t colIndex = 0;
      for (std::size_t i = 0; i < table->schema.columns.size(); ++i) {
        if (table->schema.columns[i].name == index.columnName) {
          colIndex = i;
          break;
        }
      }

      const auto& oldValue = row.values[colIndex];
      [[maybe_unused]] auto removeStatus = indexManager_.remove(index.name, oldValue);
    }

    for (std::size_t j = 0; j < assignmentColumnIndices.size(); ++j) {
      row.values[assignmentColumnIndices[j]] = normalizedAssignmentValues[j];
    }

    for (const auto& index : indexes) {
      std::size_t colIndex = 0;
      for (std::size_t i = 0; i < table->schema.columns.size(); ++i) {
        if (table->schema.columns[i].name == index.columnName) {
          colIndex = i;
          break;
        }
      }

      auto insertStatus = indexManager_.insert(index.name, row.values[colIndex], rowId);
      if (!insertStatus.isOk()) {
        return Result<std::size_t>::failure("failed to update index: " + index.name);
      }
    }
  }

  Status saveStatus = Status::ok();
  if (!inTransaction_) {
    FileLockGuard fileLock(*fileLock_);
    if (!fileLock.acquired()) {
      return Result<std::size_t>::failure("database is locked");
    }
    saveStatus = save();
  }
  if (!saveStatus.isOk()) {
    return Result<std::size_t>::failure(saveStatus.message());
  }

  return Result<std::size_t>::success(toUpdate.size());
}

Result<RowId> Database::assignRowId(const std::string& tableName)
{
  auto iter = nextRowId_.find(tableName);
  if (iter == nextRowId_.end()) {
    return Result<RowId>::failure("table does not exist");
  }

  RowId rowId = iter->second;
  ++iter->second;
  return Result<RowId>::success(rowId);
}

Status Database::load()
{
  SQLLITE_LOG_DEBUG("Database::load: path={}", path_.string());
  if (!std::filesystem::exists(path_)) {
    SQLLITE_LOG_DEBUG("load: file does not exist, starting with empty database");
    return Status::ok();
  }

  std::ifstream input(path_, std::ios::binary);
  if (!input.is_open()) {
    SQLLITE_LOG_WARN("load: failed to open database file");
    return Status::error("failed to open database file");
  }

  const std::string content((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
  if (content.empty()) {
    return Status::ok();
  }

  storage::ByteReader reader(content.data(), content.size());

  auto magic = reader.readBytes(kMagic.size());
  if (!magic.isOk() || magic.value() != kMagic) {
    return Status::error("unsupported database file format");
  }

  auto version = reader.readU8();
  if (!version.isOk() || version.value() != kFormatVersion) {
    return Status::error("unsupported database file version");
  }

  auto tableCount = reader.readVarint();
  if (!tableCount.isOk()) {
    return Status::error(tableCount.error());
  }

  for (std::uint64_t t = 0; t < tableCount.value(); ++t) {
    TableDefinition table;

    auto tableName = reader.readString();
    if (!tableName.isOk()) {
      return Status::error(tableName.error());
    }
    table.name = tableName.value();

    auto columnCount = reader.readVarint();
    if (!columnCount.isOk()) {
      return Status::error(columnCount.error());
    }

    for (std::uint64_t c = 0; c < columnCount.value(); ++c) {
      auto columnName = reader.readString();
      if (!columnName.isOk()) {
        return Status::error(columnName.error());
      }

      auto typeByte = reader.readU8();
      if (!typeByte.isOk()) {
        return Status::error(typeByte.error());
      }

      auto type = storage::columnTypeFromByte(typeByte.value());
      if (!type.isOk()) {
        return Status::error(type.error());
      }

      table.schema.columns.push_back({ std::move(columnName.value()), type.value() });
    }

    auto indexCount = reader.readVarint();
    if (!indexCount.isOk()) {
      return Status::error(indexCount.error());
    }

    std::vector<IndexDefinition> tableIndexes;
    for (std::uint64_t idx = 0; idx < indexCount.value(); ++idx) {
      auto indexName = reader.readString();
      if (!indexName.isOk()) {
        return Status::error(indexName.error());
      }

      auto columnName = reader.readString();
      if (!columnName.isOk()) {
        return Status::error(columnName.error());
      }

      tableIndexes.push_back({ std::move(indexName.value()), table.name, std::move(columnName.value()) });
    }

    auto rowCount = reader.readVarint();
    if (!rowCount.isOk()) {
      return Status::error(rowCount.error());
    }

    std::map<RowId, Row> tableRows;
    RowId maxRowId = 0;
    for (std::uint64_t r = 0; r < rowCount.value(); ++r) {
      auto result = storage::deserializeRow(reader);
      if (!result.isOk()) {
        return Status::error(result.error());
      }

      auto [rowId, row] = std::move(result.value());
      if (rowId > maxRowId) {
        maxRowId = rowId;
      }
      tableRows[rowId] = std::move(row);
    }

    for (const auto& idx : tableIndexes) {
      auto status = indexManager_.createIndex(IndexDefinition { idx.name, idx.tableName, idx.columnName });
      if (!status.isOk()) {
        return status;
      }
    }

    auto indexDataCount = reader.readVarint();
    if (!indexDataCount.isOk()) {
      return Status::error(indexDataCount.error());
    }

    for (std::uint64_t d = 0; d < indexDataCount.value(); ++d) {
      auto indexName = reader.readString();
      if (!indexName.isOk()) {
        return Status::error(indexName.error());
      }

      auto blob = reader.readString();
      if (!blob.isOk()) {
        return Status::error(blob.error());
      }

      auto loadStatus = indexManager_.loadIndexData(indexName.value(), blob.value());
      if (!loadStatus.isOk()) {
        return loadStatus;
      }
    }

    nextRowId_[table.name] = maxRowId + 1;

    const auto tableName2 = table.name;
    const auto rowsLoaded = tableRows.size();
    const auto status = catalog_.createTable(std::move(table));
    if (!status.isOk()) {
      return status;
    }

    rows_[tableName2] = std::move(tableRows);
    SQLLITE_LOG_DEBUG("loaded table: {} ({} rows)", tableName2, rowsLoaded);
  }

  SQLLITE_LOG_INFO("database loaded from {}", path_.string());
  return Status::ok();
}

Status Database::save() const
{
  SQLLITE_LOG_DEBUG("Database::save: path={}", path_.string());

  const auto tmpPath = std::filesystem::path(path_.string() + ".tmp");

  std::string content;
  content.append(kMagic);
  storage::putU8(content, kFormatVersion);

  const auto tableNames = catalog_.tableNames();
  storage::putVarint(content, tableNames.size());

  for (const auto& tableName : tableNames) {
    auto table = tableDefinition(tableName);
    if (!table.isOk()) {
      return Status::error(table.error());
    }
    const auto& definition = table.value();

    storage::putString(content, definition.name);

    storage::putVarint(content, definition.schema.columns.size());
    for (const auto& column : definition.schema.columns) {
      storage::putString(content, column.name);
      storage::putU8(content, storage::columnTypeToByte(column.type));
    }

    auto indexes = indexManager_.indexesForTable(tableName);
    storage::putVarint(content, indexes.size());
    for (const auto& index : indexes) {
      storage::putString(content, index.name);
      storage::putString(content, index.columnName);
    }

    const auto rowIter = rows_.find(tableName);
    const std::size_t rowCount = rowIter != rows_.end() ? rowIter->second.size() : 0;
    storage::putVarint(content, rowCount);
    if (rowIter != rows_.end()) {
      for (const auto& [rowId, row] : rowIter->second) {
        storage::serializeRow(content, rowId, row);
      }
    }

    std::vector<std::pair<std::string, std::string>> indexBlobs;
    for (const auto& index : indexes) {
      const auto* tree = indexManager_.getTree(index.name);
      if (tree != nullptr) {
        indexBlobs.emplace_back(index.name, tree->serialize());
      }
    }

    storage::putVarint(content, indexBlobs.size());
    for (const auto& [name, blob] : indexBlobs) {
      storage::putString(content, name);
      storage::putString(content, blob);
    }
  }

  const int fd = ::open(tmpPath.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0) {
    return Status::error("failed to write database file");
  }

  const char* ptr = content.data();
  std::size_t remaining = content.size();
  while (remaining > 0) {
    const ssize_t written = ::write(fd, ptr, remaining);
    if (written < 0) {
      ::close(fd);
      return Status::error("failed to write database file");
    }
    ptr += written;
    remaining -= static_cast<std::size_t>(written);
  }

  if (::fsync(fd) != 0) {
    ::close(fd);
    return Status::error("failed to fsync database file");
  }

  ::close(fd);

  std::error_code ec;
  std::filesystem::rename(tmpPath, path_, ec);
  if (ec) {
    return Status::error("failed to atomically replace database file: " + ec.message());
  }

  const auto parentDir = path_.parent_path().empty() ? std::filesystem::path(".") : path_.parent_path();
  const auto dirFd = ::open(parentDir.c_str(), O_RDONLY);
  if (dirFd >= 0) {
    ::fsync(dirFd);
    ::close(dirFd);
  }

  return Status::ok();
}

Result<Row> Database::normalizeRow(const TableDefinition& table, Row row) const
{
  if (row.values.size() != table.schema.columns.size()) {
    return Result<Row>::failure("column count does not match value count");
  }

  for (std::size_t index = 0; index < row.values.size(); ++index) {
    if (table.schema.columns[index].type != DataType::Date) {
      continue;
    }

    if (std::holds_alternative<DateValue>(row.values[index])) {
      continue;
    }

    if (!std::holds_alternative<std::string>(row.values[index])) {
      return Result<Row>::failure("date column received non-date value");
    }

    auto parsed = parseDateLiteral(std::get<std::string>(row.values[index]));
    if (!parsed.isOk()) {
      return Result<Row>::failure(parsed.error());
    }

    row.values[index] = std::move(parsed.value());
  }

  return Result<Row>::success(std::move(row));
}

Status Database::validateRow(const TableDefinition& table, const Row& row) const
{
  if (row.values.size() != table.schema.columns.size()) {
    return Status::error("column count does not match value count");
  }

  for (std::size_t index = 0; index < row.values.size(); ++index) {
    const auto expected = table.schema.columns[index].type;
    const auto& value = row.values[index];

    if (expected == DataType::Integer && !std::holds_alternative<std::int64_t>(value)) {
      return Status::error("integer column received non-integer value");
    }

    if (expected == DataType::Text && !std::holds_alternative<std::string>(value)) {
      return Status::error("text column received non-text value");
    }

    if (expected == DataType::Date && !std::holds_alternative<DateValue>(value)) {
      return Status::error("date column received non-date value");
    }
  }

  return Status::ok();
}

} // namespace sqllite
