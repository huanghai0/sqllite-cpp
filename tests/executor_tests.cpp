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

void returnsEmptyRowsWhenIntegerConditionDoesNotMatch()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());
  executeSql(parser, executor, "CREATE TABLE table_name (column_name INT, other_column TEXT, created_at DATE);");
  executeSql(parser, executor, "INSERT INTO table_name VALUES (1, 'text value', '2026-05-19 15:43:00');");

  auto statement = parser.parseStatement("SELECT * FROM table_name WHERE column_name >= 2;    ");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(result.success);
  assert(result.rows.empty());
  assert(result.message == "0 row(s)");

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

void createsUniqueIndexAndRejectsDuplicate()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());
  executeSql(parser, executor, "CREATE TABLE users (id INT, name TEXT);");
  executeSql(parser, executor, "CREATE UNIQUE INDEX idx_users_id ON users(id);");
  executeSql(parser, executor, "INSERT INTO users VALUES (1, 'alice');");

  auto insertDuplicate = parser.parseStatement("INSERT INTO users VALUES (1, 'bob');");
  assert(insertDuplicate.isOk());
  const auto result = executor.execute(insertDuplicate.value());
  assert(!result.success);

  std::filesystem::remove(path);
}

void selectUsesIndexForEquality()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());
  executeSql(parser, executor, "CREATE TABLE users (id INT, name TEXT);");
  executeSql(parser, executor, "CREATE UNIQUE INDEX idx_users_id ON users(id);");
  executeSql(parser, executor, "INSERT INTO users VALUES (1, 'alice');");
  executeSql(parser, executor, "INSERT INTO users VALUES (2, 'bob');");

  auto statement = parser.parseStatement("SELECT * FROM users WHERE id = 1;");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(result.success);
  assert(result.rows.size() == 1);
  assert(std::get<std::string>(result.rows[0].values[1]) == "alice");

  std::filesystem::remove(path);
}

void selectEmptyResultWithIndex()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());
  executeSql(parser, executor, "CREATE TABLE users (id INT, name TEXT);");
  executeSql(parser, executor, "CREATE UNIQUE INDEX idx_users_id ON users(id);");
  executeSql(parser, executor, "INSERT INTO users VALUES (1, 'alice');");

  auto statement = parser.parseStatement("SELECT * FROM users WHERE id = 999;");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(result.success);
  assert(result.rows.empty());
  assert(result.message == "0 row(s)");

  std::filesystem::remove(path);
}

void deletesAllRowsWithoutWhere()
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

  auto statement = parser.parseStatement("DELETE FROM users;");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(result.success);
  assert(result.message == "2 row(s) deleted");

  std::filesystem::remove(path);
}

void deletesRowsWithWhereCondition()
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
  executeSql(parser, executor, "INSERT INTO users VALUES (3, 'charlie');");

  auto statement = parser.parseStatement("DELETE FROM users WHERE id > 1;");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(result.success);
  assert(result.message == "2 row(s) deleted");

  auto selectStmt = parser.parseStatement("SELECT * FROM users;");
  assert(selectStmt.isOk());
  const auto selectResult = executor.execute(selectStmt.value());
  assert(selectResult.success);
  assert(selectResult.rows.size() == 1);
  assert(std::get<std::string>(selectResult.rows[0].values[1]) == "alice");

  std::filesystem::remove(path);
}

void deletesRowsByTextCondition()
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

  auto statement = parser.parseStatement("DELETE FROM users WHERE name = 'alice';");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(result.success);
  assert(result.message == "1 row(s) deleted");

  auto selectStmt = parser.parseStatement("SELECT * FROM users;");
  assert(selectStmt.isOk());
  const auto selectResult = executor.execute(selectStmt.value());
  assert(selectResult.success);
  assert(selectResult.rows.size() == 1);
  assert(std::get<std::string>(selectResult.rows[0].values[1]) == "bob");

  std::filesystem::remove(path);
}

void deleteNonExistentTableFails()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());

  auto statement = parser.parseStatement("DELETE FROM no_such_table;");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(!result.success);

  std::filesystem::remove(path);
}

void deleteWithUnknownColumnFails()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());
  executeSql(parser, executor, "CREATE TABLE users (id INT, name TEXT);");

  auto statement = parser.parseStatement("DELETE FROM users WHERE missing = 1;");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(!result.success);

  std::filesystem::remove(path);
}

void updatesSingleRowWithWhere()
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

  auto statement = parser.parseStatement("UPDATE users SET name = 'alice_updated' WHERE id = 1;");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(result.success);
  assert(result.message == "1 row(s) updated");

  auto selectStmt = parser.parseStatement("SELECT * FROM users WHERE id = 1;");
  assert(selectStmt.isOk());
  const auto selectResult = executor.execute(selectStmt.value());
  assert(selectResult.success);
  assert(selectResult.rows.size() == 1);
  assert(std::get<std::string>(selectResult.rows[0].values[1]) == "alice_updated");

  std::filesystem::remove(path);
}

void updatesMultipleRowsWithoutWhere()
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

  auto statement = parser.parseStatement("UPDATE users SET name = 'anonymous';");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(result.success);
  assert(result.message == "2 row(s) updated");

  auto selectStmt = parser.parseStatement("SELECT * FROM users;");
  assert(selectStmt.isOk());
  const auto selectResult = executor.execute(selectStmt.value());
  assert(selectResult.success);
  assert(selectResult.rows.size() == 2);
  assert(std::get<std::string>(selectResult.rows[0].values[1]) == "anonymous");
  assert(std::get<std::string>(selectResult.rows[1].values[1]) == "anonymous");

  std::filesystem::remove(path);
}

void updateZeroRowsWhenWhereDoesNotMatch()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());
  executeSql(parser, executor, "CREATE TABLE users (id INT, name TEXT);");
  executeSql(parser, executor, "INSERT INTO users VALUES (1, 'alice');");

  auto statement = parser.parseStatement("UPDATE users SET name = 'bob' WHERE id = 999;");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(result.success);
  assert(result.message == "0 row(s) updated");

  std::filesystem::remove(path);
}

void updateNonExistentTableFails()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());

  auto statement = parser.parseStatement("UPDATE no_such_table SET name = 'x';");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(!result.success);

  std::filesystem::remove(path);
}

void updateWithUnknownColumnFails()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());
  executeSql(parser, executor, "CREATE TABLE users (id INT, name TEXT);");

  auto statement = parser.parseStatement("UPDATE users SET missing = 1 WHERE id = 1;");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(!result.success);

  std::filesystem::remove(path);
}

void updateTypeMismatchFails()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());
  executeSql(parser, executor, "CREATE TABLE users (id INT, name TEXT);");
  executeSql(parser, executor, "INSERT INTO users VALUES (1, 'alice');");

  auto statement = parser.parseStatement("UPDATE users SET id = 'not a number' WHERE name = 'alice';");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(!result.success);

  std::filesystem::remove(path);
}

void updatePreservesDataAfterReopen()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  {
    auto database = sqllite::Database::open(path);
    assert(database.isOk());

    sqllite::Parser parser;
    sqllite::Executor executor(database.value());
    executeSql(parser, executor, "CREATE TABLE users (id INT, name TEXT);");
    executeSql(parser, executor, "INSERT INTO users VALUES (1, 'alice');");

    auto statement = parser.parseStatement("UPDATE users SET name = 'bob' WHERE id = 1;");
    assert(statement.isOk());
    const auto result = executor.execute(statement.value());
    assert(result.success);
  }

  {
    auto database = sqllite::Database::open(path);
    assert(database.isOk());

    auto rows = database.value().selectAll("users");
    assert(rows.isOk());
    assert(rows.value().size() == 1);
    assert(std::get<std::string>(rows.value()[0].values[1]) == "bob");
  }

  std::filesystem::remove(path);
}

void executeBeginTransactionSucceeds()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());
  executeSql(parser, executor, "CREATE TABLE users (id INT, name TEXT);");

  auto statement = parser.parseStatement("BEGIN;");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(result.success);

  std::filesystem::remove(path);
}

void executeCommitOutsideTransactionFails()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());

  auto statement = parser.parseStatement("COMMIT;");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(!result.success);

  std::filesystem::remove(path);
}

void executeRollbackOutsideTransactionFails()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());

  auto statement = parser.parseStatement("ROLLBACK;");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(!result.success);

  std::filesystem::remove(path);
}

void executeTransactionRollbackViaExecutor()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());
  executeSql(parser, executor, "CREATE TABLE users (id INT, name TEXT);");
  executeSql(parser, executor, "INSERT INTO users VALUES (1, 'alice');");

  executeSql(parser, executor, "BEGIN;");
  executeSql(parser, executor, "INSERT INTO users VALUES (2, 'bob');");

  auto rollbackStmt = parser.parseStatement("ROLLBACK;");
  assert(rollbackStmt.isOk());
  const auto rollbackResult = executor.execute(rollbackStmt.value());
  assert(rollbackResult.success);

  auto selectStmt = parser.parseStatement("SELECT * FROM users;");
  assert(selectStmt.isOk());
  const auto selectResult = executor.execute(selectStmt.value());
  assert(selectResult.success);
  assert(selectResult.rows.size() == 1);

  std::filesystem::remove(path);
}

void executeTransactionCommitViaExecutorPersists()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  {
    auto database = sqllite::Database::open(path);
    assert(database.isOk());

    sqllite::Parser parser;
    sqllite::Executor executor(database.value());
    executeSql(parser, executor, "CREATE TABLE users (id INT, name TEXT);");

    executeSql(parser, executor, "BEGIN;");
    executeSql(parser, executor, "INSERT INTO users VALUES (1, 'alice');");

    auto commitStmt = parser.parseStatement("COMMIT;");
    assert(commitStmt.isOk());
    const auto commitResult = executor.execute(commitStmt.value());
    assert(commitResult.success);
  }

  {
    auto database = sqllite::Database::open(path);
    assert(database.isOk());

    auto rows = database.value().selectAll("users");
    assert(rows.isOk());
    assert(rows.value().size() == 1);
  }

  std::filesystem::remove(path);
}

void executeNestedBeginFailsViaExecutor()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());
  executeSql(parser, executor, "BEGIN;");

  auto nestedStmt = parser.parseStatement("BEGIN;");
  assert(nestedStmt.isOk());
  const auto result = executor.execute(nestedStmt.value());
  assert(!result.success);

  std::filesystem::remove(path);
}

void selectWithLikePrefix()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());
  executeSql(parser, executor, "CREATE TABLE books (id INT, title TEXT);");
  executeSql(parser, executor, "INSERT INTO books VALUES (1, 'Database Systems');");
  executeSql(parser, executor, "INSERT INTO books VALUES (2, 'Database Design');");
  executeSql(parser, executor, "INSERT INTO books VALUES (3, 'C++ Primer');");

  auto statement = parser.parseStatement("SELECT * FROM books WHERE title LIKE 'Database%';");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(result.success);
  assert(result.rows.size() == 2);

  std::filesystem::remove(path);
}

void selectWithLikeSuffix()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());
  executeSql(parser, executor, "CREATE TABLE books (id INT, title TEXT);");
  executeSql(parser, executor, "INSERT INTO books VALUES (1, 'Database Systems');");
  executeSql(parser, executor, "INSERT INTO books VALUES (2, 'C++ Programming');");
  executeSql(parser, executor, "INSERT INTO books VALUES (3, 'C++ Primer');");

  auto statement = parser.parseStatement("SELECT * FROM books WHERE title LIKE '%Primer';");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(result.success);
  assert(result.rows.size() == 1);
  assert(std::get<std::string>(result.rows[0].values[1]) == "C++ Primer");

  std::filesystem::remove(path);
}

void selectWithLikeContains()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());
  executeSql(parser, executor, "CREATE TABLE books (id INT, title TEXT);");
  executeSql(parser, executor, "INSERT INTO books VALUES (1, 'Database Systems');");
  executeSql(parser, executor, "INSERT INTO books VALUES (2, 'C++ Programming');");
  executeSql(parser, executor, "INSERT INTO books VALUES (3, 'C++ Primer');");

  auto statement = parser.parseStatement("SELECT * FROM books WHERE title LIKE '%Program%';");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(result.success);
  assert(result.rows.size() == 1);
  assert(std::get<std::string>(result.rows[0].values[1]) == "C++ Programming");

  std::filesystem::remove(path);
}

void selectWithLikeNoMatch()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());
  executeSql(parser, executor, "CREATE TABLE books (id INT, title TEXT);");
  executeSql(parser, executor, "INSERT INTO books VALUES (1, 'abc');");

  auto statement = parser.parseStatement("SELECT * FROM books WHERE title LIKE 'xyz%';");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(result.success);
  assert(result.rows.empty());

  std::filesystem::remove(path);
}

void selectOrderByIntegerAsc()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());
  executeSql(parser, executor, "CREATE TABLE users (id INT, name TEXT);");
  executeSql(parser, executor, "INSERT INTO users VALUES (3, 'charlie');");
  executeSql(parser, executor, "INSERT INTO users VALUES (1, 'alice');");
  executeSql(parser, executor, "INSERT INTO users VALUES (2, 'bob');");

  auto statement = parser.parseStatement("SELECT * FROM users ORDER BY id ASC;");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(result.success);
  assert(result.rows.size() == 3);
  assert(std::get<std::int64_t>(result.rows[0].values[0]) == 1);
  assert(std::get<std::int64_t>(result.rows[1].values[0]) == 2);
  assert(std::get<std::int64_t>(result.rows[2].values[0]) == 3);

  std::filesystem::remove(path);
}

void selectOrderByTextDesc()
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
  executeSql(parser, executor, "INSERT INTO users VALUES (3, 'charlie');");

  auto statement = parser.parseStatement("SELECT * FROM users ORDER BY name DESC;");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(result.success);
  assert(result.rows.size() == 3);
  assert(std::get<std::string>(result.rows[0].values[1]) == "charlie");
  assert(std::get<std::string>(result.rows[1].values[1]) == "bob");
  assert(std::get<std::string>(result.rows[2].values[1]) == "alice");

  std::filesystem::remove(path);
}

void selectLimitOnly()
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
  executeSql(parser, executor, "INSERT INTO users VALUES (3, 'charlie');");

  auto statement = parser.parseStatement("SELECT * FROM users LIMIT 2;");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(result.success);
  assert(result.rows.size() == 2);

  std::filesystem::remove(path);
}

void selectLimitOffset()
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
  executeSql(parser, executor, "INSERT INTO users VALUES (3, 'charlie');");
  executeSql(parser, executor, "INSERT INTO users VALUES (4, 'dave');");

  auto statement = parser.parseStatement("SELECT * FROM users LIMIT 2 OFFSET 1;");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(result.success);
  assert(result.rows.size() == 2);
  assert(std::get<std::string>(result.rows[0].values[1]) == "bob");
  assert(std::get<std::string>(result.rows[1].values[1]) == "charlie");

  std::filesystem::remove(path);
}

void selectOffsetBeyondRowCount()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());
  executeSql(parser, executor, "CREATE TABLE users (id INT, name TEXT);");
  executeSql(parser, executor, "INSERT INTO users VALUES (1, 'alice');");

  auto statement = parser.parseStatement("SELECT * FROM users LIMIT 10 OFFSET 100;");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(result.success);
  assert(result.rows.empty());

  std::filesystem::remove(path);
}

void selectOrderByWithWhereAndLimit()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());
  executeSql(parser, executor, "CREATE TABLE books (id INT, title TEXT, category TEXT);");
  executeSql(parser, executor, "INSERT INTO books VALUES (1, 'C++ Primer', 'programming');");
  executeSql(parser, executor, "INSERT INTO books VALUES (2, 'Database Systems', 'database');");
  executeSql(parser, executor, "INSERT INTO books VALUES (3, 'Database Design', 'database');");
  executeSql(parser, executor, "INSERT INTO books VALUES (4, 'C++ Programming', 'programming');");

  auto statement = parser.parseStatement("SELECT * FROM books WHERE category = 'database' ORDER BY title DESC LIMIT 10;");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(result.success);
  assert(result.rows.size() == 2);
  assert(std::get<std::string>(result.rows[0].values[1]) == "Database Systems");
  assert(std::get<std::string>(result.rows[1].values[1]) == "Database Design");

  std::filesystem::remove(path);
}

void selectOrderByUnknownColumnFails()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());
  executeSql(parser, executor, "CREATE TABLE users (id INT, name TEXT);");

  auto statement = parser.parseStatement("SELECT * FROM users ORDER BY missing_col;");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(!result.success);

  std::filesystem::remove(path);
}

void selectOffsetOnly()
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
  executeSql(parser, executor, "INSERT INTO users VALUES (3, 'charlie');");

  auto statement = parser.parseStatement("SELECT * FROM users OFFSET 2;");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(result.success);
  assert(result.rows.size() == 1);
  assert(std::get<std::string>(result.rows[0].values[1]) == "charlie");

  std::filesystem::remove(path);
}

void selectOrderByDateDesc()
{
  const auto path = makeExecutorDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::Parser parser;
  sqllite::Executor executor(database.value());
  executeSql(parser, executor, "CREATE TABLE events (id INT, happened_at DATE);");
  executeSql(parser, executor, "INSERT INTO events VALUES (1, '2026-05-19');");
  executeSql(parser, executor, "INSERT INTO events VALUES (2, '2026-05-21');");
  executeSql(parser, executor, "INSERT INTO events VALUES (3, '2026-05-20');");

  auto statement = parser.parseStatement("SELECT * FROM events ORDER BY happened_at DESC;");
  assert(statement.isOk());

  const auto result = executor.execute(statement.value());
  assert(result.success);
  assert(result.rows.size() == 3);
  assert(std::get<std::int64_t>(result.rows[0].values[0]) == 2);
  assert(std::get<std::int64_t>(result.rows[1].values[0]) == 3);
  assert(std::get<std::int64_t>(result.rows[2].values[0]) == 1);

  std::filesystem::remove(path);
}


} // namespace

void runExecutorTests()
{
  selectsRowsByIntegerCondition();
  returnsEmptyRowsWhenIntegerConditionDoesNotMatch();
  selectsRowsByTextCondition();
  selectsRowsByDateCondition();
  rejectsUnknownWhereColumn();
  createsUniqueIndexAndRejectsDuplicate();
  selectUsesIndexForEquality();
  selectEmptyResultWithIndex();
  deletesAllRowsWithoutWhere();
  deletesRowsWithWhereCondition();
  deletesRowsByTextCondition();
  deleteNonExistentTableFails();
  deleteWithUnknownColumnFails();
  updatesSingleRowWithWhere();
  updatesMultipleRowsWithoutWhere();
  updateZeroRowsWhenWhereDoesNotMatch();
  updateNonExistentTableFails();
  updateWithUnknownColumnFails();
  updateTypeMismatchFails();
  updatePreservesDataAfterReopen();
  executeBeginTransactionSucceeds();
  executeCommitOutsideTransactionFails();
  executeRollbackOutsideTransactionFails();
  executeTransactionRollbackViaExecutor();
  executeTransactionCommitViaExecutorPersists();
  executeNestedBeginFailsViaExecutor();
  selectWithLikePrefix();
  selectWithLikeSuffix();
  selectWithLikeContains();
  selectWithLikeNoMatch();
  selectOrderByIntegerAsc();
  selectOrderByTextDesc();
  selectLimitOnly();
  selectLimitOffset();
  selectOffsetBeyondRowCount();
  selectOrderByWithWhereAndLimit();
  selectOrderByUnknownColumnFails();
  selectOffsetOnly();
  selectOrderByDateDesc();
}
