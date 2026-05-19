#pragma once

#include "sqllite/date.hpp"

#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace sqllite {

enum class DataType {
  // Signed 64-bit integer value.
  Integer,
  // UTF-8 text value.
  Text,
  // Date/time value stored as YYYY-MM-DD HH:mm:ss.
  Date
};

using Value = std::variant<std::int64_t, std::string, DateValue>;

struct ColumnDefinition {
  std::string name;
  DataType type;
};

struct Schema {
  std::vector<ColumnDefinition> columns;
};

struct Row {
  std::vector<Value> values;
};

struct TableDefinition {
  std::string name;
  Schema schema;
};

[[nodiscard]] std::string toString(DataType type);
[[nodiscard]] std::string valueToString(const Value& value);

} // namespace sqllite
