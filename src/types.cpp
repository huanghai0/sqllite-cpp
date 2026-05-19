#include "sqllite/types.hpp"

#include <cstdint>

namespace sqllite {

std::string toString(DataType type)
{
  switch (type) {
  case DataType::Integer:
    return "INTEGER";
  case DataType::Text:
    return "TEXT";
  case DataType::Date:
    return "DATE";
  }

  return "UNKNOWN";
}

std::string valueToString(const Value& value)
{
  if (std::holds_alternative<std::int64_t>(value)) {
    return std::to_string(std::get<std::int64_t>(value));
  }

  if (std::holds_alternative<DateValue>(value)) {
    return std::get<DateValue>(value).text;
  }

  return std::get<std::string>(value);
}

} // namespace sqllite
