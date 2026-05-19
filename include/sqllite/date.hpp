#pragma once

#include "sqllite/result.hpp"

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

} // namespace sqllite
