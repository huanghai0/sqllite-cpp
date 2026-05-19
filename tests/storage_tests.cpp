#include "sqllite/database.hpp"
#include "sqllite/date.hpp"

#include <cassert>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>

namespace {

std::filesystem::path makeTestDatabasePath()
{
  const auto suffix = std::chrono::steady_clock::now().time_since_epoch().count();
  return std::filesystem::temp_directory_path() / ("sqllite_storage_test_" + std::to_string(suffix) + ".db");
}

void persistsInsertedRows()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  {
    auto database = sqllite::Database::open(path);
    assert(database.isOk());

    sqllite::TableDefinition table {
      "users",
      { {
        { "id", sqllite::DataType::Integer },
        { "name", sqllite::DataType::Text },
      } }
    };

    assert(database.value().createTable(std::move(table)).isOk());
    assert(database.value().insert("users", { { std::int64_t { 1 }, std::string("alice") } }).isOk());
  }

  {
    auto database = sqllite::Database::open(path);
    assert(database.isOk());

    auto rows = database.value().selectAll("users");
    assert(rows.isOk());
    assert(rows.value().size() == 1);
    assert(std::get<std::int64_t>(rows.value()[0].values[0]) == 1);
    assert(std::get<std::string>(rows.value()[0].values[1]) == "alice");
  }

  std::filesystem::remove(path);
}

void rejectsMismatchedRows()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::TableDefinition table {
    "users",
    { {
      { "id", sqllite::DataType::Integer },
    } }
  };

  assert(database.value().createTable(std::move(table)).isOk());
  const auto status = database.value().insert("users", { { std::string("not an integer") } });
  assert(!status.isOk());

  std::filesystem::remove(path);
}

void persistsDateValues()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  {
    auto database = sqllite::Database::open(path);
    assert(database.isOk());

    sqllite::TableDefinition table {
      "events",
      { {
        { "id", sqllite::DataType::Integer },
        { "happened_at", sqllite::DataType::Date },
      } }
    };

    assert(database.value().createTable(std::move(table)).isOk());
    assert(database.value().insert("events", { { std::int64_t { 1 }, std::string("2026-05-19") } }).isOk());
  }

  {
    auto database = sqllite::Database::open(path);
    assert(database.isOk());

    auto rows = database.value().selectAll("events");
    assert(rows.isOk());
    assert(rows.value().size() == 1);
    assert(std::get<std::int64_t>(rows.value()[0].values[0]) == 1);
    assert(std::holds_alternative<sqllite::DateValue>(rows.value()[0].values[1]));
    assert(std::get<sqllite::DateValue>(rows.value()[0].values[1]).text == "2026-05-19 00:00:00");
  }

  std::filesystem::remove(path);
}

void rejectsInvalidDateValues()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::TableDefinition table {
    "events",
    { {
      { "happened_at", sqllite::DataType::Date },
    } }
  };

  assert(database.value().createTable(std::move(table)).isOk());
  const auto status = database.value().insert("events", { { std::string("2026/05/19") } });
  assert(!status.isOk());

  std::filesystem::remove(path);
}

} // namespace

void runStorageTests()
{
  persistsInsertedRows();
  rejectsMismatchedRows();
  persistsDateValues();
  rejectsInvalidDateValues();
}
