#pragma once

#include "sqllite/catalog.hpp"
#include "sqllite/index.hpp"
#include "sqllite/result.hpp"
#include "sqllite/statement.hpp"
#include "sqllite/types.hpp"
#include "sqllite/file_lock.hpp"

#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace sqllite {

struct TransactionState {
  std::map<std::string, std::map<RowId, Row>> rows;
  std::map<std::string, RowId> nextRowId;
  Catalog catalog;
  std::unique_ptr<IndexManager> indexManager;
};

class Database {
public:
  static Result<Database> open(std::filesystem::path path);

  [[nodiscard]] Status createTable(TableDefinition table);
  [[nodiscard]] Status insert(std::string tableName, Row row);
  [[nodiscard]] Result<std::vector<Row>> selectAll(const std::string& tableName) const;
  [[nodiscard]] Result<Row> selectByRowId(const std::string& tableName, RowId rowId) const;
  [[nodiscard]] Status createIndex(IndexDefinition definition, const TableDefinition& table);
  [[nodiscard]] std::optional<IndexDefinition> findIndexOnColumn(
    const std::string& tableName,
    const std::string& columnName
  ) const;
  [[nodiscard]] Result<TableDefinition> tableDefinition(const std::string& tableName) const;
  [[nodiscard]] std::vector<std::string> tableNames() const;

  [[nodiscard]] Result<std::size_t> deleteRows(const std::string& tableName, const std::vector<WhereCondition>& whereConditions);

  [[nodiscard]] Result<std::size_t> updateRows(const std::string& tableName, const std::vector<Assignment>& assignments, const std::vector<WhereCondition>& whereConditions);

  const IndexManager& indexManager() const { return indexManager_; }

  [[nodiscard]] Status beginTransaction();
  [[nodiscard]] Status commitTransaction();
  [[nodiscard]] Status rollbackTransaction();

private:
  explicit Database(std::filesystem::path path);

  [[nodiscard]] Status load();
  [[nodiscard]] Status save() const;
  [[nodiscard]] Result<Row> normalizeRow(const TableDefinition& table, Row row) const;
  [[nodiscard]] Status validateRow(const TableDefinition& table, const Row& row) const;
  [[nodiscard]] Result<RowId> assignRowId(const std::string& tableName);

  std::filesystem::path path_;
  Catalog catalog_;
  std::map<std::string, std::map<RowId, Row>> rows_;
  std::map<std::string, RowId> nextRowId_;
  IndexManager indexManager_;
  bool inTransaction_ = false;
  std::optional<TransactionState> transactionState_;
  std::unique_ptr<std::mutex> writeMutex_;
  std::unique_ptr<FileLock> fileLock_;
};

} // namespace sqllite
