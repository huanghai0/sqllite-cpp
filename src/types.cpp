#include "sqllite/types.hpp"
#include "sqllite/date.hpp"

#include <cstdint>
#include <string>
#include <variant>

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

int compareValues(const Value& left, const Value& right)
{
  if (std::holds_alternative<std::int64_t>(left)) {
    const auto lhs = std::get<std::int64_t>(left);
    const auto rhs = std::get<std::int64_t>(right);
    return (lhs > rhs) - (lhs < rhs);
  }

  if (std::holds_alternative<DateValue>(left)) {
    const auto& lhs = std::get<DateValue>(left).text;
    const auto& rhs = std::get<DateValue>(right).text;
    return (lhs > rhs) - (lhs < rhs);
  }

  const auto& lhs = std::get<std::string>(left);
  const auto& rhs = std::get<std::string>(right);
  return (lhs > rhs) - (lhs < rhs);
}

} // namespace sqllite
