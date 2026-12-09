#include "sqllite/date.hpp"
#include "sqllite/result.hpp"

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <system_error>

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

// Days since 1970-01-01 for a proleptic Gregorian date (Howard Hinnant's algorithm).
[[nodiscard]] std::int64_t daysFromCivil(std::int64_t year, unsigned month, unsigned day)
{
  year -= month <= 2;
  const std::int64_t era = (year >= 0 ? year : year - 399) / 400;
  const auto yoe = static_cast<unsigned>(year - era * 400);
  const unsigned doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + static_cast<std::int64_t>(doe) - 719468;
}

// Inverse of daysFromCivil: split a day count into year/month/day.
void civilFromDays(std::int64_t days, int& year, int& month, int& day)
{
  days += 719468;
  const std::int64_t era = (days >= 0 ? days : days - 146096) / 146097;
  const auto doe = static_cast<unsigned>(days - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const std::int64_t y = static_cast<std::int64_t>(yoe) + era * 400;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  const unsigned d = doy - (153 * mp + 2) / 5 + 1;
  const unsigned m = mp + (mp < 10 ? 3 : -9);
  year = static_cast<int>(y + (m <= 2));
  month = static_cast<int>(m);
  day = static_cast<int>(d);
}

// Floor division that rounds towards negative infinity (for pre-1970 timestamps).
[[nodiscard]] std::int64_t floorDiv(std::int64_t numerator, std::int64_t denominator)
{
  const std::int64_t quotient = numerator / denominator;
  const std::int64_t remainder = numerator % denominator;
  return (remainder != 0 && ((remainder < 0) != (denominator < 0))) ? quotient - 1 : quotient;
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

Result<std::int64_t> dateTimeToUnix(std::string_view canonical)
{
  if (!parseDateTime(canonical).isOk()) {
    return Result<std::int64_t>::failure("invalid stored date value");
  }

  int year = 0;
  int month = 0;
  int day = 0;
  int hour = 0;
  int minute = 0;
  int second = 0;
  if (!parseInt(canonical.substr(0, 4), year) || !parseInt(canonical.substr(5, 2), month)
    || !parseInt(canonical.substr(8, 2), day) || !parseInt(canonical.substr(11, 2), hour)
    || !parseInt(canonical.substr(14, 2), minute) || !parseInt(canonical.substr(17, 2), second)) {
    return Result<std::int64_t>::failure("invalid stored date value");
  }

  const std::int64_t days = daysFromCivil(year, static_cast<unsigned>(month), static_cast<unsigned>(day));
  const std::int64_t seconds = days * 86400 + hour * 3600 + minute * 60 + second;
  return Result<std::int64_t>::success(seconds);
}

std::string unixToDateTime(std::int64_t seconds)
{
  const std::int64_t days = floorDiv(seconds, 86400);
  const std::int64_t secondsOfDay = seconds - days * 86400;

  int year = 0;
  int month = 0;
  int day = 0;
  civilFromDays(days, year, month, day);

  const int hour = static_cast<int>(secondsOfDay / 3600);
  const int minute = static_cast<int>((secondsOfDay % 3600) / 60);
  const int second = static_cast<int>(secondsOfDay % 60);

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

  return std::string(buffer);
}

} // namespace sqllite
