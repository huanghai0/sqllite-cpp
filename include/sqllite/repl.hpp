#pragma once

#include "sqllite/connection.hpp"
#include "sqllite/executor.hpp"

#include <cstddef>
#include <iosfwd>
#include <string>

namespace sqllite {

class Repl {
public:
  Repl(Connection& connection, std::istream& input, std::ostream& output);

  int run();

private:
  enum class MetaCommandResult {
    Continue,
    Exit,
    Unrecognized
  };

  [[nodiscard]] MetaCommandResult handleMetaCommand(const std::string& line);
  void printQueryResult(const QueryResult& result);

  Connection& connection_;
  std::istream& input_;
  std::ostream& output_;
};

} // namespace sqllite
