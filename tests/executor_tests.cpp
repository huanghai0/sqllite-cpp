#include "sqllite/database.hpp"
#include "sqllite/executor.hpp"
#include "sqllite/parser.hpp"

#include <cassert>
#include <chrono>
#include <filesystem>
#include <string>

namespace {

std::filesystem::path makeExecutorDatabasePath()
{
  const auto suffix = std::chrono::steady_clock::now().time_since_epoch().count();
  return std::filesystem::temp_directory_path() / ("sqllite_executor_test_" + std::to_string(suffix) + ".db");
}

void executeSql(sqllite::Parser& parser, sqllite::Executor& executor, const std::string& sql)
{
  auto statement = parser.parseStatement(sql);
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(result.success);
}

void selectsRowsByIntegerCondition()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());
  executeSql(parser, executor, "CREATE TABLE users (id INT, name TEXT);");
  executeSql(parser, executor, "INSERT INTO users VALUES (1, 'alice');");
  executeSql(parser, executor, "INSERT INTO users VALUES (2, 'bob');");

  auto statement = parser.parseStatement("SELECT * FROM users WHERE id > 1;");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(result.success);
  assert(result.rows.size() == 1);
  assert(std::get<std::string>(result.rows[0].values[1]) == "bob");

  std::filesystem::remove(path);
}

void selectsRowsByTextCondition()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());
  executeSql(parser, executor, "CREATE TABLE users (id INT, name TEXT);");
  executeSql(parser, executor, "INSERT INTO users VALUES (1, 'alice');");
  executeSql(parser, executor, "INSERT INTO users VALUES (2, 'bob');");

  auto statement = parser.parseStatement("SELECT * FROM users WHERE name = 'alice';");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(result.success);
  assert(result.rows.size() == 1);
  assert(std::get<std::int64_t>(result.rows[0].values[0]) == 1);

  std::filesystem::remove(path);
}

void selectsRowsByDateCondition()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());
  executeSql(parser, executor, "CREATE TABLE events (id INT, happened_at DATE);");
  executeSql(parser, executor, "INSERT INTO events VALUES (1, '2026-05-19');");
  executeSql(parser, executor, "INSERT INTO events VALUES (2, '2026-05-20');");

  auto statement = parser.parseStatement("SELECT * FROM events WHERE happened_at >= '2026-05-20';");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(result.success);
  assert(result.rows.size() == 1);
  assert(std::get<std::int64_t>(result.rows[0].values[0]) == 2);

  std::filesystem::remove(path);
}

void rejectsUnknownWhereColumn()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());
  executeSql(parser, executor, "CREATE TABLE users (id INT, name TEXT);");

  auto statement = parser.parseStatement("SELECT * FROM users WHERE missing = 1;");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(!result.success);

  std::filesystem::remove(path);
}

} // namespace

void runExecutorTests()
{
  selectsRowsByIntegerCondition();
  selectsRowsByTextCondition();
  selectsRowsByDateCondition();
  rejectsUnknownWhereColumn();
}
