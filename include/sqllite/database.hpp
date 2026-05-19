#pragma once

#include "sqllite/catalog.hpp"
#include "sqllite/result.hpp"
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
  [[nodiscard]] Result<TableDefinition> tableDefinition(const std::string& tableName) const;
  [[nodiscard]] std::vector<std::string> tableNames() const;

private:
  explicit Database(std::filesystem::path path);

  [[nodiscard]] Status load();
  [[nodiscard]] Status save() const;
  [[nodiscard]] Result<Row> normalizeRow(const TableDefinition& table, Row row) const;
  [[nodiscard]] Status validateRow(const TableDefinition& table, const Row& row) const;

  std::filesystem::path path_;
  Catalog catalog_;
  std::map<std::string, std::vector<Row>> rows_;
};

} // namespace sqllite
