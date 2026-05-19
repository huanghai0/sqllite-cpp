#pragma once

#include "sqllite/database.hpp"
#include "sqllite/executor.hpp"
#include "sqllite/parser.hpp"

#include <iosfwd>
#include <string>

namespace sqllite {

class Repl {
public:
  Repl(Database& database, std::istream& input, std::ostream& output);

  int run();

private:
  enum class MetaCommandResult {
    // The command was handled and the REPL should continue.
    Continue,
    // The command requested a graceful REPL shutdown.
    Exit,
    // The input was not a known meta command.
    Unrecognized
  };

  [[nodiscard]] MetaCommandResult handleMetaCommand(const std::string& line);
  void printExecutionResult(const ExecutionResult& result);

  Database& database_;
  std::istream& input_;
  std::ostream& output_;
  Parser parser_;
  Executor executor_;
};

} // namespace sqllite
