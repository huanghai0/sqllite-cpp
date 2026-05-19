#pragma once

#include "sqllite/result.hpp"
#include "sqllite/types.hpp"

#include <map>
#include <string>
#include <vector>

namespace sqllite {

class Catalog {
public:
  [[nodiscard]] Status createTable(TableDefinition table);
  [[nodiscard]] const TableDefinition* findTable(const std::string& name) const;
  [[nodiscard]] bool hasTable(const std::string& name) const;
  [[nodiscard]] std::vector<std::string> tableNames() const;

private:
  std::map<std::string, TableDefinition> tables_;
};

} // namespace sqllite
