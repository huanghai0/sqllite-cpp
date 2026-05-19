#include "serializer.hpp"

#include "sqllite/date.hpp"

#include <charconv>
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <string>

namespace sqllite::storage {
namespace {

[[nodiscard]] std::string percentEncode(const std::string& text)
{
  std::ostringstream output;
  output << std::uppercase << std::hex << std::setfill('0');

  for (const unsigned char ch : text) {
    if (std::isalnum(ch) != 0 || ch == '_' || ch == '-' || ch == '.') {
      output << static_cast<char>(ch);
      continue;
    }

    output << '%' << std::setw(2) << static_cast<int>(ch);
  }

  return output.str();
}

[[nodiscard]] Result<std::string> percentDecode(const std::string& text)
{
  std::string output;
  output.reserve(text.size());

  for (std::size_t index = 0; index < text.size(); ++index) {
    if (text[index] != '%') {
      output.push_back(text[index]);
      continue;
    }

    if (index + 2 >= text.size()) {
      return Result<std::string>::failure("invalid escaped text");
    }

    unsigned int value = 0;
    const auto hex = text.substr(index + 1, 2);
    std::istringstream input(hex);
    input >> std::hex >> value;
    if (input.fail()) {
      return Result<std::string>::failure("invalid escaped text");
    }

    output.push_back(static_cast<char>(value));
    index += 2;
  }

  return Result<std::string>::success(std::move(output));
}

} // namespace

std::string serializeValue(const Value& value)
{
  if (std::holds_alternative<std::int64_t>(value)) {
    return "i:" + std::to_string(std::get<std::int64_t>(value));
  }

  if (std::holds_alternative<DateValue>(value)) {
    return "d:" + percentEncode(std::get<DateValue>(value).text);
  }

  return "s:" + percentEncode(std::get<std::string>(value));
}

Result<Value> deserializeValue(const std::string& text)
{
  if (text.size() < 2 || text[1] != ':') {
    return Result<Value>::failure("invalid value encoding");
  }

  if (text[0] == 'i') {
    std::int64_t value = 0;
    const auto payload = text.substr(2);
    const auto* begin = payload.data();
    const auto* end = payload.data() + payload.size();
    const auto result = std::from_chars(begin, end, value);
    if (result.ec != std::errc{} || result.ptr != end) {
      return Result<Value>::failure("invalid integer value");
    }

    return Result<Value>::success(value);
  }

  if (text[0] == 's') {
    auto value = percentDecode(text.substr(2));
    if (!value.isOk()) {
      return Result<Value>::failure(value.error());
    }

    return Result<Value>::success(std::move(value.value()));
  }

  if (text[0] == 'd') {
    auto value = percentDecode(text.substr(2));
    if (!value.isOk()) {
      return Result<Value>::failure(value.error());
    }

    if (!isCanonicalDateTime(value.value())) {
      return Result<Value>::failure("invalid stored date value");
    }

    return Result<Value>::success(DateValue { std::move(value.value()) });
  }

  return Result<Value>::failure("unknown value encoding");
}

std::string serializeRow(const Row& row)
{
  std::ostringstream output;

  for (std::size_t index = 0; index < row.values.size(); ++index) {
    if (index > 0) {
      output << '\t';
    }
    output << serializeValue(row.values[index]);
  }

  return output.str();
}

Result<Row> deserializeRow(const std::string& text)
{
  Row row;
  std::size_t start = 0;

  while (start <= text.size()) {
    const auto separator = text.find('\t', start);
    const auto end = separator == std::string::npos ? text.size() : separator;
    auto value = deserializeValue(text.substr(start, end - start));
    if (!value.isOk()) {
      return Result<Row>::failure(value.error());
    }

    row.values.push_back(std::move(value.value()));
    if (separator == std::string::npos) {
      break;
    }
    start = separator + 1;
  }

  return Result<Row>::success(std::move(row));
}

} // namespace sqllite::storage
