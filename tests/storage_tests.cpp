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

void updateRowsBasic()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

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
  assert(database.value().insert("users", { { std::int64_t { 2 }, std::string("bob") } }).isOk());

  auto result = database.value().updateRows(
    "users",
    { { "name", std::string("alice_updated") } },
    sqllite::WhereCondition { "id", sqllite::ComparisonOperator::Equal, std::int64_t { 1 } }
  );
  assert(result.isOk());
  assert(result.value() == 1);

  auto rows = database.value().selectAll("users");
  assert(rows.isOk());
  assert(rows.value().size() == 2);
  assert(std::get<std::string>(rows.value()[0].values[1]) == "alice_updated");
  assert(std::get<std::string>(rows.value()[1].values[1]) == "bob");

  std::filesystem::remove(path);
}

void updateRowsNoMatch()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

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

  auto result = database.value().updateRows(
    "users",
    { { "name", std::string("bob") } },
    sqllite::WhereCondition { "id", sqllite::ComparisonOperator::Equal, std::int64_t { 999 } }
  );
  assert(result.isOk());
  assert(result.value() == 0);

  std::filesystem::remove(path);
}

void updateRowsUnknownColumn()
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

  auto result = database.value().updateRows(
    "users",
    { { "missing", std::int64_t { 1 } } },
    std::nullopt
  );
  assert(!result.isOk());

  std::filesystem::remove(path);
}

void updateRowsWithUniqueIndexConflict()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::TableDefinition table {
    "users",
    { {
      { "id", sqllite::DataType::Integer },
      { "email", sqllite::DataType::Text },
    } }
  };

  assert(database.value().createTable(table).isOk());
  assert(database.value().createIndex(
    sqllite::IndexDefinition { "idx_users_id", "users", "id" },
    table
  ).isOk());

  assert(database.value().insert("users", { { std::int64_t { 1 }, std::string("alice@example.com") } }).isOk());
  assert(database.value().insert("users", { { std::int64_t { 2 }, std::string("bob@example.com") } }).isOk());

  auto result = database.value().updateRows(
    "users",
    { { "id", std::int64_t { 1 } } },
    sqllite::WhereCondition { "id", sqllite::ComparisonOperator::Equal, std::int64_t { 2 } }
  );
  assert(!result.isOk());

  auto rows = database.value().selectAll("users");
  assert(rows.isOk());
  assert(rows.value().size() == 2);
  assert(std::get<std::int64_t>(rows.value()[1].values[0]) == 2);

  std::filesystem::remove(path);
}

void updateRowsPersistsAfterReopen()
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

    auto result = database.value().updateRows(
      "users",
      { { "name", std::string("bob") } },
      std::nullopt
    );
    assert(result.isOk());
    assert(result.value() == 1);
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

void beginTransactionSetsInTransaction()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::TableDefinition table{
    "users",
    { {
      { "id", sqllite::DataType::Integer },
    } }
  };
  assert(database.value().createTable(std::move(table)).isOk());

  auto status = database.value().beginTransaction();
  assert(status.isOk());

  std::filesystem::remove(path);
}

void nestedBeginFails()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::TableDefinition table{
    "users",
    { {
      { "id", sqllite::DataType::Integer },
    } }
  };
  assert(database.value().createTable(std::move(table)).isOk());
  assert(database.value().beginTransaction().isOk());

  auto status = database.value().beginTransaction();
  assert(!status.isOk());

  std::filesystem::remove(path);
}

void noSaveDuringTransaction()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  {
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

    assert(database.value().beginTransaction().isOk());
    assert(database.value().insert("users", { { std::int64_t{2}, std::string("bob") } }).isOk());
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

void rollbackRestoresSnapshot()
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

  assert(database.value().beginTransaction().isOk());
  assert(database.value().insert("users", { { std::int64_t{2}, std::string("bob") } }).isOk());
  assert(database.value().insert("users", { { std::int64_t{3}, std::string("charlie") } }).isOk());

  auto status = database.value().rollbackTransaction();
  assert(status.isOk());

  auto rows = database.value().selectAll("users");
  assert(rows.isOk());
  assert(rows.value().size() == 1);
  assert(std::get<std::string>(rows.value()[0].values[1]) == "alice");

  std::filesystem::remove(path);
}

void commitPersistsChanges()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  {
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

    assert(database.value().beginTransaction().isOk());
    assert(database.value().insert("users", { { std::int64_t{1}, std::string("alice") } }).isOk());
    assert(database.value().insert("users", { { std::int64_t{2}, std::string("bob") } }).isOk());

    assert(database.value().commitTransaction().isOk());
  }

  {
    auto database = sqllite::Database::open(path);
    assert(database.isOk());

    auto rows = database.value().selectAll("users");
    assert(rows.isOk());
    assert(rows.value().size() == 2);
  }

  std::filesystem::remove(path);
}

void commitOutsideTransactionFails()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  auto status = database.value().commitTransaction();
  assert(!status.isOk());

  std::filesystem::remove(path);
}

void rollbackOutsideTransactionFails()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  auto status = database.value().rollbackTransaction();
  assert(!status.isOk());

  std::filesystem::remove(path);
}

void rollbackRestoresIndexState()
{
  const auto path = makeTestDatabasePath();
  std::filesystem::remove(path);

  auto database = sqllite::Database::open(path);
  assert(database.isOk());

  sqllite::TableDefinition table{
    "users",
    { {
      { "id", sqllite::DataType::Integer },
    } }
  };
  assert(database.value().createTable(table).isOk());
  assert(database.value().createIndex(
    sqllite::IndexDefinition{"idx_users_id", "users", "id"},
    table
  ).isOk());
  assert(database.value().insert("users", { { std::int64_t{1} } }).isOk());

  assert(database.value().beginTransaction().isOk());
  assert(!database.value().insert("users", { { std::int64_t{1} } }).isOk());

  assert(database.value().rollbackTransaction().isOk());

  auto rows = database.value().selectAll("users");
  assert(rows.isOk());
  assert(rows.value().size() == 1);

  std::filesystem::remove(path);
}

void rollbackAfterDeleteRestoresDeletedRows()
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

  assert(database.value().beginTransaction().isOk());
  auto deleteResult = database.value().deleteRows(
    "users",
    sqllite::WhereCondition{"id", sqllite::ComparisonOperator::Equal, std::int64_t{1}}
  );
  assert(deleteResult.isOk());
  assert(deleteResult.value() == 1);

  assert(database.value().rollbackTransaction().isOk());

  auto rows = database.value().selectAll("users");
  assert(rows.isOk());
  assert(rows.value().size() == 2);

  std::filesystem::remove(path);
}

} // namespace

void runStorageTests()
{
  persistsInsertedRows();
  rejectsMismatchedRows();
  persistsDateValues();
  rejectsInvalidDateValues();
  updateRowsBasic();
  updateRowsNoMatch();
  updateRowsUnknownColumn();
  updateRowsWithUniqueIndexConflict();
  updateRowsPersistsAfterReopen();
  beginTransactionSetsInTransaction();
  nestedBeginFails();
  noSaveDuringTransaction();
  rollbackRestoresSnapshot();
  commitPersistsChanges();
  commitOutsideTransactionFails();
  rollbackOutsideTransactionFails();
  rollbackRestoresIndexState();
  rollbackAfterDeleteRestoresDeletedRows();
}
