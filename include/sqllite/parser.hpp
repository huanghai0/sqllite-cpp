#pragma once

#include "sqllite/result.hpp"
#include "sqllite/statement.hpp"

#include <string_view>

namespace sqllite {

class Parser {
public:
  [[nodiscard]] Result<Statement> parseStatement(std::string_view sql) const;
};

} // namespace sqllite
