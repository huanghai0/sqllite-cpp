#include "sqllite/logger.hpp"
#include "sqllite/repl.hpp"

#include <algorithm>
#include <iostream>

namespace sqllite {
namespace {

[[nodiscard]] std::string_view getStatementType(const Statement& statement)
{
  return std::visit([](const auto& typedStatement) -> std::string_view {
    using T = std::decay_t<decltype(typedStatement)>;
    if constexpr (std::is_same_v<T, CreateTableStatement>) return "CreateTable";
    if constexpr (std::is_same_v<T, CreateIndexStatement>) return "CreateIndex";
    if constexpr (std::is_same_v<T, InsertStatement>) return "Insert";
    if constexpr (std::is_same_v<T, SelectStatement>) return "Select";
    if constexpr (std::is_same_v<T, DeleteStatement>) return "Delete";
    if constexpr (std::is_same_v<T, BeginTransactionStatement>) return "BeginTransaction";
    if constexpr (std::is_same_v<T, CommitStatement>) return "Commit";
    if constexpr (std::is_same_v<T, RollbackStatement>) return "Rollback";
    return "Unknown";
  }, statement);
}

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
  initLogger();
  SQLLITE_LOG_INFO("REPL started");

  std::string line;

  while (true) {
    output_ << "sqllite> ";
    if (!std::getline(input_, line)) {
      output_ << '\n';
      SQLLITE_LOG_INFO("REPL exited (EOF)");
      return 0;
    }

    line = trim(std::move(line));
    if (line.empty()) {
      continue;
    }

    if (line[0] == '.') {
      const auto result = handleMetaCommand(line);
      if (result == MetaCommandResult::Exit) {
        SQLLITE_LOG_INFO("REPL exited via .exit");
        return 0;
      }

      if (result == MetaCommandResult::Unrecognized) {
        output_ << "error: unrecognized command '" << line << "'\n";
      }
      continue;
    }

    SQLLITE_LOG_DEBUG("received SQL: {}", line);
    auto statement = parser_.parseStatement(line);
    if (!statement.isOk()) {
      output_ << "error: " << statement.error() << '\n';
      SQLLITE_LOG_DEBUG("parse error: {}", statement.error());
      continue;
    }

    SQLLITE_LOG_DEBUG("statement type: {}", getStatementType(statement.value()));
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
    output_ << "  UPDATE table SET col = val WHERE col = val;\n";
    output_ << "  CREATE UNIQUE INDEX idx_name ON table(col);\n";
    output_ << "  BEGIN;\n";
    output_ << "  COMMIT;\n";
    output_ << "  ROLLBACK;\n";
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
