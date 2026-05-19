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

// Unique row identifier, auto-assigned on insert.
using RowId = uint64_t;

/**
 * Returns -1 if left < right, 0 if left == right, 1 if left > right.
 * Assumes both values have compatible types (same variant index).
 */
[[nodiscard]] int compareValues(const Value& left, const Value& right);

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
