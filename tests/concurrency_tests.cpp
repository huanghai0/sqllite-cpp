#include "sqllite/database.hpp"

#include <cassert>
#include <chrono>
#include <filesystem>
#include <string>
#include <thread>

namespace {

std::filesystem::path makeTestDatabasePath()
{
  const auto suffix = std::chrono::steady_clock::now().time_since_epoch().count();
  return std::filesystem::temp_directory_path() / ("sqllite_concurrency_test_" + std::to_string(suffix) + ".db");
}

void singleThreadedWritesSucceed()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::TableDefinition table{
    "users",
    { {
      { "id", sqllite::DataType::Integer },
      { "name", sqllite::DataType::Text },
    } }
  };
  assert(database.value().createTable(std::move(table)).isOk());
  assert(database.value().insert("users", { { std::int64_t{1}, std::string("alice") } }).isOk());
  assert(database.value().insert("users", { { std::int64_t{2}, std::string("bob") } }).isOk());

  auto rows = database.value().selectAll("users");
  assert(rows.isOk());
  assert(rows.value().size() == 2);

  std::filesystem::remove(path);
  std::filesystem::remove(path.string() + ".lock");
}

void commitReleasesLockForSubsequentWriter()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  {
    auto db1 = sqllite::Database::open(path);
    assert(db1.isOk());

    sqllite::TableDefinition table{
      "users",
      { {
        { "id", sqllite::DataType::Integer },
      } }
    };
    assert(db1.value().createTable(std::move(table)).isOk());

    assert(db1.value().beginTransaction().isOk());
    assert(db1.value().insert("users", { { std::int64_t{1} } }).isOk());
    assert(db1.value().commitTransaction().isOk());
  }

  {
    auto db2 = sqllite::Database::open(path);
    assert(db2.isOk());

    auto status = db2.value().insert("users", { { std::int64_t{2} } });
    assert(status.isOk());

    auto rows = db2.value().selectAll("users");
    assert(rows.isOk());
    assert(rows.value().size() == 2);
  }

  std::filesystem::remove(path);
  std::filesystem::remove(path.string() + ".lock");
}

void rollbackReleasesLockForSubsequentWriter()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  {
    auto db1 = sqllite::Database::open(path);
    assert(db1.isOk());

    sqllite::TableDefinition table{
      "users",
      { {
        { "id", sqllite::DataType::Integer },
      } }
    };
    assert(db1.value().createTable(std::move(table)).isOk());
    assert(db1.value().insert("users", { { std::int64_t{1} } }).isOk());

    assert(db1.value().beginTransaction().isOk());
    assert(db1.value().insert("users", { { std::int64_t{2} } }).isOk());
    assert(db1.value().rollbackTransaction().isOk());
  }

  {
    auto db2 = sqllite::Database::open(path);
    assert(db2.isOk());

    auto status = db2.value().insert("users", { { std::int64_t{3} } });
    assert(status.isOk());

    auto rows = db2.value().selectAll("users");
    assert(rows.isOk());
    assert(rows.value().size() == 2);
  }

  std::filesystem::remove(path);
  std::filesystem::remove(path.string() + ".lock");
}

void concurrentThreadedWritesNoDataCorruption()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  auto db = sqllite::Database::open(path);
  assert(db.isOk());

  sqllite::TableDefinition table{
    "counter",
    { {
      { "value", sqllite::DataType::Integer },
    } }
  };
  assert(db.value().createTable(std::move(table)).isOk());

  std::thread t1([&db]() {
    for (int i = 0; i < 50; ++i) {
      db.value().insert("counter", { { std::int64_t{i * 2} } });
    }
  });

  std::thread t2([&db]() {
    for (int i = 0; i < 50; ++i) {
      db.value().insert("counter", { { std::int64_t{i * 2 + 1} } });
    }
  });

  t1.join();
  t2.join();

  auto rows = db.value().selectAll("counter");
  assert(rows.isOk());
  assert(rows.value().size() == 100);

  std::filesystem::remove(path);
  std::filesystem::remove(path.string() + ".lock");
}

} // namespace

void runConcurrencyTests()
{
  singleThreadedWritesSucceed();
  commitReleasesLockForSubsequentWriter();
  rollbackReleasesLockForSubsequentWriter();
  concurrentThreadedWritesNoDataCorruption();
}
