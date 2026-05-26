#include "sqllite/connection.hpp"

#include <cassert>
#include <chrono>
#include <filesystem>
#include <string>

namespace {

std::filesystem::path makeTestDatabasePath()
{
  const auto suffix = std::chrono::steady_clock::now().time_since_epoch().count();
  return std::filesystem::temp_directory_path() / ("sqllite_connection_test_" + std::to_string(suffix) + ".db");
}

void connectionOpenAndExecuteCreateInsertSelect()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  auto conn = sqllite::Connection::open(path);
  assert(conn.isOk());

  auto result = conn.value().execute("CREATE TABLE users (id INT, name TEXT);");
  assert(result.success);

  result = conn.value().execute("INSERT INTO users VALUES (1, 'alice');");
  assert(result.success);
  assert(result.affected_rows == 1);

  result = conn.value().execute("INSERT INTO users VALUES (2, 'bob');");
  assert(result.success);
  assert(result.affected_rows == 1);

  result = conn.value().execute("SELECT * FROM users WHERE name = 'alice';");
  assert(result.success);
  assert(result.rows.size() == 1);
  assert(result.affected_rows == 1);
  assert(std::get<std::string>(result.rows[0].values[1]) == "alice");

  std::filesystem::remove(path);
}

void connectionExecuteInvalidSqlReturnsError()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  auto conn = sqllite::Connection::open(path);
  assert(conn.isOk());

  const auto result = conn.value().execute("GARBAGE SQL STATEMENT;");
  assert(!result.success);
  assert(!result.message.empty());

  std::filesystem::remove(path);
}

void connectionExecuteSelectNonExistentTableReturnsError()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  auto conn = sqllite::Connection::open(path);
  assert(conn.isOk());

  const auto result = conn.value().execute("SELECT * FROM no_such_table;");
  assert(!result.success);

  std::filesystem::remove(path);
}

void connectionExecuteDeleteGetsAffectedRows()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  auto conn = sqllite::Connection::open(path);
  assert(conn.isOk());

  (void) conn.value().execute("CREATE TABLE users (id INT, name TEXT);");
  (void) conn.value().execute("INSERT INTO users VALUES (1, 'alice');");
  (void) conn.value().execute("INSERT INTO users VALUES (2, 'bob');");
  (void) conn.value().execute("INSERT INTO users VALUES (3, 'charlie');");

  const auto deleteResult = conn.value().execute("DELETE FROM users WHERE id > 1;");
  assert(deleteResult.success);
  assert(deleteResult.affected_rows == 2);

  std::filesystem::remove(path);
}

void connectionExecuteUpdateGetsAffectedRows()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  auto conn = sqllite::Connection::open(path);
  assert(conn.isOk());

  (void) conn.value().execute("CREATE TABLE users (id INT, name TEXT);");
  (void) conn.value().execute("INSERT INTO users VALUES (1, 'alice');");
  (void) conn.value().execute("INSERT INTO users VALUES (2, 'bob');");

  const auto updateResult = conn.value().execute("UPDATE users SET name = 'anonymous';");
  assert(updateResult.success);
  assert(updateResult.affected_rows == 2);

  std::filesystem::remove(path);
}

void connectionTransactionCommitPersists()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  {
    auto conn = sqllite::Connection::open(path);
    assert(conn.isOk());

    (void) conn.value().execute("CREATE TABLE users (id INT, name TEXT);");
    (void) conn.value().execute("BEGIN;");
    (void) conn.value().execute("INSERT INTO users VALUES (1, 'alice');");
    const auto result = conn.value().execute("COMMIT;");
    assert(result.success);
  }

  {
    auto conn = sqllite::Connection::open(path);
    assert(conn.isOk());

    const auto result = conn.value().execute("SELECT * FROM users;");
    assert(result.success);
    assert(result.rows.size() == 1);
  }

  std::filesystem::remove(path);
}

void connectionTransactionRollbackRestores()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  auto conn = sqllite::Connection::open(path);
  assert(conn.isOk());

  (void) conn.value().execute("CREATE TABLE users (id INT, name TEXT);");
  (void) conn.value().execute("INSERT INTO users VALUES (1, 'alice');");
  (void) conn.value().execute("BEGIN;");
  (void) conn.value().execute("INSERT INTO users VALUES (2, 'bob');");
  (void) conn.value().execute("ROLLBACK;");

  const auto rollbackResult = conn.value().execute("SELECT * FROM users;");
  assert(rollbackResult.success);
  assert(rollbackResult.rows.size() == 1);
  assert(std::get<std::string>(rollbackResult.rows[0].values[1]) == "alice");

  std::filesystem::remove(path);
}

void connectionReopenExistingDatabase()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  {
    auto conn = sqllite::Connection::open(path);
    assert(conn.isOk());

    (void) conn.value().execute("CREATE TABLE books (id INT, title TEXT);");
    (void) conn.value().execute("INSERT INTO books VALUES (1, 'Database Systems');");
  }

  {
    auto conn = sqllite::Connection::open(path);
    assert(conn.isOk());

    const auto result = conn.value().execute("SELECT * FROM books;");
    assert(result.success);
    assert(result.rows.size() == 1);
    assert(std::get<std::string>(result.rows[0].values[1]) == "Database Systems");
  }

  std::filesystem::remove(path);
}

void connectionDatabaseAccessorWorks()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  auto conn = sqllite::Connection::open(path);
  assert(conn.isOk());

  assert(conn.value().database().tableNames().empty());

  (void) conn.value().execute("CREATE TABLE users (id INT);");
  const auto names = conn.value().database().tableNames();
  assert(names.size() == 1);
  assert(names[0] == "users");

  std::filesystem::remove(path);
}

} // namespace

void runConnectionTests()
{
  connectionOpenAndExecuteCreateInsertSelect();
  connectionExecuteInvalidSqlReturnsError();
  connectionExecuteSelectNonExistentTableReturnsError();
  connectionExecuteDeleteGetsAffectedRows();
  connectionExecuteUpdateGetsAffectedRows();
  connectionTransactionCommitPersists();
  connectionTransactionRollbackRestores();
  connectionReopenExistingDatabase();
  connectionDatabaseAccessorWorks();
}
