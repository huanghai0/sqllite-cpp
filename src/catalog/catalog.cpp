#include "sqllite/catalog.hpp"
#include "sqllite/result.hpp"
#include "sqllite/types.hpp"

#include <string>
#include <utility>
#include <vector>

namespace sqllite {

Status Catalog::createTable(TableDefinition table)
{
  if (table.name.empty()) {
    return Status::error("table name cannot be empty");
  }

  if (table.schema.columns.empty()) {
    return Status::error("table must contain at least one column");
  }

  const auto [_, inserted] = tables_.emplace(table.name, std::move(table));
  if (!inserted) {
    return Status::error("table already exists");
  }

  return Status::ok();
}

const TableDefinition* Catalog::findTable(const std::string& name) const
{
  const auto iter = tables_.find(name);
  if (iter == tables_.end()) {
    return nullptr;
  }

  return &iter->second;
}

bool Catalog::hasTable(const std::string& name) const
{
  return tables_.contains(name);
}

std::vector<std::string> Catalog::tableNames() const
{
  std::vector<std::string> names;
  names.reserve(tables_.size());

  for (const auto& [name, _] : tables_) {
    names.push_back(name);
  }

  return names;
}

} // namespace sqllite
