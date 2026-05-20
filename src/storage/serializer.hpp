#pragma once

#include "sqllite/result.hpp"
#include "sqllite/types.hpp"

#include <string>
#include <vector>

namespace sqllite::storage {

[[nodiscard]] std::string serializeValue(const Value& value);
[[nodiscard]] Result<Value> deserializeValue(const std::string& text);
[[nodiscard]] std::string serializeRow(RowId rowId, const Row& row);
[[nodiscard]] Result<std::pair<RowId, Row>> deserializeRow(const std::string& text);

} // namespace sqllite::storage
