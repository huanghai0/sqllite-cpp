#include "sqllite/repl.hpp"

#include <algorithm>
#include <iostream>

namespace sqllite {
namespace {

[[nodiscard]] std::string trim(std::string text)
{
  const auto isNotSpace = [](unsigned char ch) {
    return std::isspace(ch) == 0;
  };

  const auto begin = std::ranges::find_if(text, isNotSpace);
  const auto end = std::find_if(text.rbegin(), text.rend(), isNotSpace).base();

  if (begin >= end) {
    return {};
  }

  return std::string(begin, end);
}

} // namespace

Repl::Repl(Database& database, std::istream& input, std::ostream& output)
  : database_(database)
  , input_(input)
  , output_(output)
  , executor_(database)
{
}

int Repl::run()
{
  std::string line;

  while (true) {
    output_ << "sqllite> ";
    if (!std::getline(input_, line)) {
      output_ << '\n';
      return 0;
    }

    line = trim(std::move(line));
    if (line.empty()) {
      continue;
    }

    if (line[0] == '.') {
      const auto result = handleMetaCommand(line);
      if (result == MetaCommandResult::Exit) {
        return 0;
      }

      if (result == MetaCommandResult::Unrecognized) {
        output_ << "error: unrecognized command '" << line << "'\n";
      }
      continue;
    }

    auto statement = parser_.parseStatement(line);
    if (!statement.isOk()) {
      output_ << "error: " << statement.error() << '\n';
      continue;
    }

    printExecutionResult(executor_.execute(statement.value()));
  }
}

Repl::MetaCommandResult Repl::handleMetaCommand(const std::string& line)
{
  if (line == ".exit") {
    return MetaCommandResult::Exit;
  }

  if (line == ".help") {
    output_ << "Supported commands:\n";
    output_ << "  .exit\n";
    output_ << "  .help\n";
    output_ << "  .tables\n";
    output_ << "  .indexes\n";
    output_ << "Supported SQL:\n";
    output_ << "  CREATE TABLE name (id INT, name TEXT, created_at DATE);\n";
    output_ << "  INSERT INTO name VALUES (1, 'alice', '2026-05-19 15:43:00');\n";
    output_ << "  SELECT * FROM name;\n";
    output_ << "  SELECT * FROM name WHERE id >= 1;\n";
    output_ << "  DELETE FROM name WHERE id = 1;\n";
    return MetaCommandResult::Continue;
  }

  if (line == ".tables") {
    for (const auto& tableName : database_.tableNames()) {
      output_ << tableName << '\n';
    }
    return MetaCommandResult::Continue;
  }

  if (line == ".indexes") {
    auto indexes = database_.indexManager().indexNames();
    if (indexes.empty()) {
      output_ << "no indexes\n";
    } else {
      for (const auto& name : indexes) {
        auto def = database_.indexManager().getDefinition(name);
        if (def) {
          output_ << name << " ON " << def->tableName << "(" << def->columnName << ")\n";
        }
      }
    }
    return MetaCommandResult::Continue;
  }

  return MetaCommandResult::Unrecognized;
}

void Repl::printExecutionResult(const ExecutionResult& result)
{
  if (!result.success) {
    output_ << "error: " << result.message << '\n';
    return;
  }

  if (!result.columns.empty()) {
    for (std::size_t index = 0; index < result.columns.size(); ++index) {
      if (index > 0) {
        output_ << " | ";
      }
      output_ << result.columns[index];
    }
    output_ << '\n';

    for (const auto& row : result.rows) {
      for (std::size_t index = 0; index < row.values.size(); ++index) {
        if (index > 0) {
          output_ << " | ";
        }
        output_ << valueToString(row.values[index]);
      }
      output_ << '\n';
    }
  }

  output_ << result.message << '\n';
}

} // namespace sqllite
