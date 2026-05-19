#include "sqllite/date.hpp"

#include <charconv>
#include <cstdio>
#include <string>

namespace sqllite {
namespace {

[[nodiscard]] bool parseInt(std::string_view text, int& value)
{
  int parsed = 0;
  const auto* begin = text.data();
  const auto* end = text.data() + text.size();
  const auto result = std::from_chars(begin, end, parsed);
  if (result.ec != std::errc{} || result.ptr != end) {
    return false;
  }

  value = parsed;
  return true;
}

[[nodiscard]] bool isLeapYear(int year)
{
  if (year % 400 == 0) {
    return true;
  }

  if (year % 100 == 0) {
    return false;
  }

  return year % 4 == 0;
}

[[nodiscard]] bool isValidDate(int year, int month, int day)
{
  if (year < 1 || year > 9999 || month < 1 || month > 12 || day < 1) {
    return false;
  }

  static constexpr int kDaysInMonth[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
  int maxDay = kDaysInMonth[month - 1];
  if (month == 2 && isLeapYear(year)) {
    maxDay = 29;
  }

  return day <= maxDay;
}

[[nodiscard]] bool isValidTime(int hour, int minute, int second)
{
  return hour >= 0 && hour <= 23 && minute >= 0 && minute <= 59 && second >= 0 && second <= 59;
}

[[nodiscard]] Result<DateValue> buildDateValue(int year, int month, int day, int hour, int minute, int second)
{
  if (!isValidDate(year, month, day)) {
    return Result<DateValue>::failure("invalid date value");
  }

  if (!isValidTime(hour, minute, second)) {
    return Result<DateValue>::failure("invalid time value");
  }

  char buffer[20];
  std::snprintf(
    buffer,
    sizeof(buffer),
    "%04d-%02d-%02d %02d:%02d:%02d",
    year,
    month,
    day,
    hour,
    minute,
    second);

  return Result<DateValue>::success(DateValue { buffer });
}

[[nodiscard]] Result<DateValue> parseDateOnly(std::string_view text)
{
  if (text.size() != 10 || text[4] != '-' || text[7] != '-') {
    return Result<DateValue>::failure("invalid date format, expected YYYY-MM-DD or YYYY-MM-DD HH:mm:ss");
  }

  for (std::size_t index = 0; index < text.size(); ++index) {
    if (index == 4 || index == 7) {
      continue;
    }

    if (text[index] < '0' || text[index] > '9') {
      return Result<DateValue>::failure("invalid date format, expected YYYY-MM-DD or YYYY-MM-DD HH:mm:ss");
    }
  }

  int year = 0;
  int month = 0;
  int day = 0;
  if (!parseInt(text.substr(0, 4), year) || !parseInt(text.substr(5, 2), month) || !parseInt(text.substr(8, 2), day)) {
    return Result<DateValue>::failure("invalid date format, expected YYYY-MM-DD or YYYY-MM-DD HH:mm:ss");
  }

  return buildDateValue(year, month, day, 0, 0, 0);
}

[[nodiscard]] Result<DateValue> parseDateTime(std::string_view text)
{
  if (text.size() != 19 || text[4] != '-' || text[7] != '-' || text[10] != ' ' || text[13] != ':' || text[16] != ':') {
    return Result<DateValue>::failure("invalid date format, expected YYYY-MM-DD or YYYY-MM-DD HH:mm:ss");
  }

  for (std::size_t index = 0; index < text.size(); ++index) {
    if (index == 4 || index == 7 || index == 10 || index == 13 || index == 16) {
      continue;
    }

    if (text[index] < '0' || text[index] > '9') {
      return Result<DateValue>::failure("invalid date format, expected YYYY-MM-DD or YYYY-MM-DD HH:mm:ss");
    }
  }

  int year = 0;
  int month = 0;
  int day = 0;
  int hour = 0;
  int minute = 0;
  int second = 0;
  if (!parseInt(text.substr(0, 4), year) || !parseInt(text.substr(5, 2), month) || !parseInt(text.substr(8, 2), day)
    || !parseInt(text.substr(11, 2), hour) || !parseInt(text.substr(14, 2), minute)
    || !parseInt(text.substr(17, 2), second)) {
    return Result<DateValue>::failure("invalid date format, expected YYYY-MM-DD or YYYY-MM-DD HH:mm:ss");
  }

  return buildDateValue(year, month, day, hour, minute, second);
}

} // namespace

Result<DateValue> parseDateLiteral(std::string_view text)
{
  if (text.size() == 10) {
    return parseDateOnly(text);
  }

  if (text.size() == 19) {
    return parseDateTime(text);
  }

  return Result<DateValue>::failure("invalid date format, expected YYYY-MM-DD or YYYY-MM-DD HH:mm:ss");
}

bool isCanonicalDateTime(std::string_view text)
{
  return parseDateTime(text).isOk();
}

} // namespace sqllite
