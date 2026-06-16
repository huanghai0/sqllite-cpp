#pragma once

#include "sqllite/result.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace sqllite {

struct DateValue {
  // Canonical storage format: YYYY-MM-DD HH:mm:ss
  std::string text;
};

/**
 * Parse and validate a date literal.
 * Accepts YYYY-MM-DD or YYYY-MM-DD HH:mm:ss and normalizes to the latter.
 */
[[nodiscard]] Result<DateValue> parseDateLiteral(std::string_view text);

/**
 * Returns true when text is already in canonical YYYY-MM-DD HH:mm:ss format.
 */
[[nodiscard]] bool isCanonicalDateTime(std::string_view text);

/**
 * Convert a canonical YYYY-MM-DD HH:mm:ss string into a UTC Unix timestamp
 * (seconds since 1970-01-01 00:00:00). The input must already be canonical;
 * failure indicates a malformed string.
 */
[[nodiscard]] Result<std::int64_t> dateTimeToUnix(std::string_view canonical);

/**
 * Convert a UTC Unix timestamp (seconds) back into the canonical
 * YYYY-MM-DD HH:mm:ss representation.
 */
[[nodiscard]] std::string unixToDateTime(std::int64_t seconds);

} // namespace sqllite
