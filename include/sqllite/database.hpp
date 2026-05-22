#pragma once

#include "sqllite/catalog.hpp"
#include "sqllite/index.hpp"
#include "sqllite/result.hpp"
#include "sqllite/statement.hpp"
#include "sqllite/types.hpp"

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace sqllite {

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

  [[nodiscard]] Result<std::size_t> deleteRows(const std::string& tableName, std::optional<WhereCondition> where);

  [[nodiscard]] Result<std::size_t> updateRows(const std::string& tableName, const std::vector<Assignment>& assignments, std::optional<WhereCondition> where);

  const IndexManager& indexManager() const { return indexManager_; }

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
};

} // namespace sqllite
