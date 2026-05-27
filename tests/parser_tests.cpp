#include "sqllite/parser.hpp"
#include "sqllite/statement.hpp"

#include <cassert>
#include <cstdint>
#include <string>

namespace {

void parsesCreateTable()
{
  const sqllite::Parser parser;
  auto result = parser.parseStatement("CREATE TABLE users (id INT, name TEXT, created_at DATE);");

  assert(result.isOk());
  assert(std::holds_alternative<sqllite::CreateTableStatement>(result.value()));

  const auto& statement = std::get<sqllite::CreateTableStatement>(result.value());
  assert(statement.table.name == "users");
  assert(statement.table.schema.columns.size() == 3);
  assert(statement.table.schema.columns[0].name == "id");
  assert(statement.table.schema.columns[0].type == sqllite::DataType::Integer);
  assert(statement.table.schema.columns[1].name == "name");
  assert(statement.table.schema.columns[1].type == sqllite::DataType::Text);
  assert(statement.table.schema.columns[2].name == "created_at");
  assert(statement.table.schema.columns[2].type == sqllite::DataType::Date);
}

void parsesInsert()
{
  const sqllite::Parser parser;
  auto result = parser.parseStatement("INSERT INTO users VALUES (1, 'alice');");

  assert(result.isOk());
  assert(std::holds_alternative<sqllite::InsertStatement>(result.value()));

  const auto& statement = std::get<sqllite::InsertStatement>(result.value());
  assert(statement.tableName == "users");
  assert(statement.row.values.size() == 2);
  assert(std::get<std::int64_t>(statement.row.values[0]) == 1);
  assert(std::get<std::string>(statement.row.values[1]) == "alice");
}

void parsesSelect()
{
  const sqllite::Parser parser;
  auto result = parser.parseStatement("select * from users;");

  assert(result.isOk());
  assert(std::holds_alternative<sqllite::SelectStatement>(result.value()));
  assert(std::get<sqllite::SelectStatement>(result.value()).tableName == "users");
}

void parsesSelectWhere()
{
  const sqllite::Parser parser;
  auto result = parser.parseStatement("SELECT * FROM users WHERE id >= 10;    ");

  assert(result.isOk());
  assert(std::holds_alternative<sqllite::SelectStatement>(result.value()));

  const auto& statement = std::get<sqllite::SelectStatement>(result.value());
  assert(statement.tableName == "users");
  assert(statement.whereConditions.size() == 1);
  assert(statement.whereConditions[0].columnName == "id");
  assert(statement.whereConditions[0].op == sqllite::ComparisonOperator::GreaterEqual);
  assert(std::get<std::int64_t>(statement.whereConditions[0].value) == 10);
}

void parsesCreateIndex()
{
  const sqllite::Parser parser;
  auto result = parser.parseStatement("CREATE UNIQUE INDEX idx_users_id ON users(id);");

  assert(result.isOk());
  assert(std::holds_alternative<sqllite::CreateIndexStatement>(result.value()));

  const auto& statement = std::get<sqllite::CreateIndexStatement>(result.value());
  assert(statement.indexName == "idx_users_id");
  assert(statement.tableName == "users");
  assert(statement.columnName == "id");
}

void parsesDelete()
{
  const sqllite::Parser parser;
  auto result = parser.parseStatement("DELETE FROM users;");

  assert(result.isOk());
  assert(std::holds_alternative<sqllite::DeleteStatement>(result.value()));

  const auto& statement = std::get<sqllite::DeleteStatement>(result.value());
  assert(statement.tableName == "users");
  assert(statement.whereConditions.empty());
}

void parsesDeleteWhere()
{
  const sqllite::Parser parser;
  auto result = parser.parseStatement("DELETE FROM users WHERE id > 10;");

  assert(result.isOk());
  assert(std::holds_alternative<sqllite::DeleteStatement>(result.value()));

  const auto& statement = std::get<sqllite::DeleteStatement>(result.value());
  assert(statement.tableName == "users");
  assert(statement.whereConditions.size() == 1);
  assert(statement.whereConditions[0].columnName == "id");
  assert(statement.whereConditions[0].op == sqllite::ComparisonOperator::Greater);
  assert(std::get<std::int64_t>(statement.whereConditions[0].value) == 10);
}

void parsesDeleteWhereEqual()
{
  const sqllite::Parser parser;
  auto result = parser.parseStatement("DELETE FROM events WHERE name = 'test';");

  assert(result.isOk());
  assert(std::holds_alternative<sqllite::DeleteStatement>(result.value()));

  const auto& statement = std::get<sqllite::DeleteStatement>(result.value());
  assert(statement.tableName == "events");
  assert(statement.whereConditions.size() == 1);
  assert(statement.whereConditions[0].columnName == "name");
  assert(statement.whereConditions[0].op == sqllite::ComparisonOperator::Equal);
  assert(std::get<std::string>(statement.whereConditions[0].value) == "test");
}

void parsesUpdateWithWhere()
{
  const sqllite::Parser parser;
  auto result = parser.parseStatement("UPDATE books SET available_count = 5 WHERE isbn = '9780000000001';");

  assert(result.isOk());
  assert(std::holds_alternative<sqllite::UpdateStatement>(result.value()));

  const auto& statement = std::get<sqllite::UpdateStatement>(result.value());
  assert(statement.tableName == "books");
  assert(statement.assignments.size() == 1);
  assert(statement.assignments[0].columnName == "available_count");
  assert(std::get<std::int64_t>(statement.assignments[0].value) == 5);
  assert(statement.whereConditions.size() == 1);
  assert(statement.whereConditions[0].columnName == "isbn");
  assert(statement.whereConditions[0].op == sqllite::ComparisonOperator::Equal);
  assert(std::get<std::string>(statement.whereConditions[0].value) == "9780000000001");
}

void parsesUpdateMultipleAssignments()
{
  const sqllite::Parser parser;
  auto result = parser.parseStatement("UPDATE users SET name = 'bob', status = 'active' WHERE id = 1;");

  assert(result.isOk());
  assert(std::holds_alternative<sqllite::UpdateStatement>(result.value()));

  const auto& statement = std::get<sqllite::UpdateStatement>(result.value());
  assert(statement.tableName == "users");
  assert(statement.assignments.size() == 2);
  assert(statement.assignments[0].columnName == "name");
  assert(std::get<std::string>(statement.assignments[0].value) == "bob");
  assert(statement.assignments[1].columnName == "status");
  assert(std::get<std::string>(statement.assignments[1].value) == "active");
  assert(statement.whereConditions.size() == 1);
  assert(statement.whereConditions[0].columnName == "id");
  assert(statement.whereConditions[0].op == sqllite::ComparisonOperator::Equal);
  assert(std::get<std::int64_t>(statement.whereConditions[0].value) == 1);
}

void parsesUpdateWithoutWhere()
{
  const sqllite::Parser parser;
  auto result = parser.parseStatement("UPDATE users SET name = 'anonymous';");

  assert(result.isOk());
  assert(std::holds_alternative<sqllite::UpdateStatement>(result.value()));

  const auto& statement = std::get<sqllite::UpdateStatement>(result.value());
  assert(statement.tableName == "users");
  assert(statement.assignments.size() == 1);
  assert(statement.whereConditions.empty());
}

void parsesSelectWithAndConditions()
{
  const sqllite::Parser parser;
  auto result = parser.parseStatement("SELECT * FROM users WHERE name = 'alice' AND status = 'active';");

  assert(result.isOk());
  assert(std::holds_alternative<sqllite::SelectStatement>(result.value()));

  const auto& statement = std::get<sqllite::SelectStatement>(result.value());
  assert(statement.tableName == "users");
  assert(statement.whereConditions.size() == 2);
  assert(statement.whereConditions[0].columnName == "name");
  assert(statement.whereConditions[0].op == sqllite::ComparisonOperator::Equal);
  assert(std::get<std::string>(statement.whereConditions[0].value) == "alice");
  assert(statement.whereConditions[1].columnName == "status");
  assert(statement.whereConditions[1].op == sqllite::ComparisonOperator::Equal);
  assert(std::get<std::string>(statement.whereConditions[1].value) == "active");
}

void parsesSelectWithLike()
{
  const sqllite::Parser parser;
  auto result = parser.parseStatement("SELECT * FROM books WHERE title LIKE 'Database%';");

  assert(result.isOk());
  assert(std::holds_alternative<sqllite::SelectStatement>(result.value()));

  const auto& statement = std::get<sqllite::SelectStatement>(result.value());
  assert(statement.tableName == "books");
  assert(statement.whereConditions.size() == 1);
  assert(statement.whereConditions[0].columnName == "title");
  assert(statement.whereConditions[0].op == sqllite::ComparisonOperator::Like);
  assert(std::get<std::string>(statement.whereConditions[0].value) == "Database%");
}

void parsesBeginTransaction()
{
  const sqllite::Parser parser;
  auto result = parser.parseStatement("BEGIN;");
  assert(result.isOk());
  assert(std::holds_alternative<sqllite::BeginTransactionStatement>(result.value()));
}

void parsesCommit()
{
  const sqllite::Parser parser;
  auto result = parser.parseStatement("COMMIT;");
  assert(result.isOk());
  assert(std::holds_alternative<sqllite::CommitStatement>(result.value()));
}

void parsesRollback()
{
  const sqllite::Parser parser;
  auto result = parser.parseStatement("ROLLBACK;");
  assert(result.isOk());
  assert(std::holds_alternative<sqllite::RollbackStatement>(result.value()));
}

void parsesSelectOrderByAsc()
{
  const sqllite::Parser parser;
  auto result = parser.parseStatement("SELECT * FROM books ORDER BY title ASC;");

  assert(result.isOk());
  assert(std::holds_alternative<sqllite::SelectStatement>(result.value()));

  const auto& statement = std::get<sqllite::SelectStatement>(result.value());
  assert(statement.tableName == "books");
  assert(statement.orderByColumn == "title");
  assert(statement.orderByDirection == sqllite::SortOrder::Ascending);
}

void parsesSelectOrderByDesc()
{
  const sqllite::Parser parser;
  auto result = parser.parseStatement("SELECT * FROM books ORDER BY created_at DESC;");

  assert(result.isOk());
  assert(std::holds_alternative<sqllite::SelectStatement>(result.value()));

  const auto& statement = std::get<sqllite::SelectStatement>(result.value());
  assert(statement.tableName == "books");
  assert(statement.orderByColumn == "created_at");
  assert(statement.orderByDirection == sqllite::SortOrder::Descending);
}

void parsesSelectOrderByDefaultAsc()
{
  const sqllite::Parser parser;
  auto result = parser.parseStatement("SELECT * FROM books ORDER BY title;");

  assert(result.isOk());
  assert(std::holds_alternative<sqllite::SelectStatement>(result.value()));

  const auto& statement = std::get<sqllite::SelectStatement>(result.value());
  assert(statement.orderByColumn == "title");
  assert(statement.orderByDirection == sqllite::SortOrder::Ascending);
}

void parsesSelectLimit()
{
  const sqllite::Parser parser;
  auto result = parser.parseStatement("SELECT * FROM books LIMIT 10;");

  assert(result.isOk());
  assert(std::holds_alternative<sqllite::SelectStatement>(result.value()));

  const auto& statement = std::get<sqllite::SelectStatement>(result.value());
  assert(statement.limit.has_value());
  assert(statement.limit.value() == 10);
  assert(!statement.offset.has_value());
}

void parsesSelectLimitOffset()
{
  const sqllite::Parser parser;
  auto result = parser.parseStatement("SELECT * FROM books LIMIT 20 OFFSET 40;");

  assert(result.isOk());
  assert(std::holds_alternative<sqllite::SelectStatement>(result.value()));

  const auto& statement = std::get<sqllite::SelectStatement>(result.value());
  assert(statement.limit.has_value());
  assert(statement.limit.value() == 20);
  assert(statement.offset.has_value());
  assert(statement.offset.value() == 40);
}

void parsesSelectOrderByLimitOffset()
{
  const sqllite::Parser parser;
  auto result = parser.parseStatement("SELECT * FROM books WHERE category = 'db' ORDER BY title DESC LIMIT 20 OFFSET 0;");

  assert(result.isOk());
  assert(std::holds_alternative<sqllite::SelectStatement>(result.value()));

  const auto& statement = std::get<sqllite::SelectStatement>(result.value());
  assert(statement.tableName == "books");
  assert(statement.whereConditions.size() == 1);
  assert(statement.whereConditions[0].columnName == "category");
  assert(statement.orderByColumn == "title");
  assert(statement.orderByDirection == sqllite::SortOrder::Descending);
  assert(statement.limit.has_value());
  assert(statement.limit.value() == 20);
  assert(statement.offset.has_value());
  assert(statement.offset.value() == 0);
}

void parsesSelectOffsetOnly()
{
  const sqllite::Parser parser;
  auto result = parser.parseStatement("SELECT * FROM books OFFSET 10;");

  assert(result.isOk());
  assert(std::holds_alternative<sqllite::SelectStatement>(result.value()));

  const auto& statement = std::get<sqllite::SelectStatement>(result.value());
  assert(!statement.limit.has_value());
  assert(statement.offset.has_value());
  assert(statement.offset.value() == 10);
}


} // namespace

void runParserTests()
{
  parsesCreateTable();
  parsesInsert();
  parsesSelect();
  parsesSelectWhere();
  parsesCreateIndex();
  parsesDelete();
  parsesDeleteWhere();
  parsesDeleteWhereEqual();
  parsesUpdateWithWhere();
  parsesUpdateMultipleAssignments();
  parsesUpdateWithoutWhere();
  parsesSelectWithAndConditions();
  parsesSelectWithLike();
  parsesBeginTransaction();
  parsesCommit();
  parsesRollback();
  parsesSelectOrderByAsc();
  parsesSelectOrderByDesc();
  parsesSelectOrderByDefaultAsc();
  parsesSelectLimit();
  parsesSelectLimitOffset();
  parsesSelectOrderByLimitOffset();
  parsesSelectOffsetOnly();
}
