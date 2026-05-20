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
  assert(statement.where.has_value());
  assert(statement.where->columnName == "id");
  assert(statement.where->op == sqllite::ComparisonOperator::GreaterEqual);
  assert(std::get<std::int64_t>(statement.where->value) == 10);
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
  assert(!statement.where.has_value());
}

void parsesDeleteWhere()
{
  const sqllite::Parser parser;
  auto result = parser.parseStatement("DELETE FROM users WHERE id > 10;");

  assert(result.isOk());
  assert(std::holds_alternative<sqllite::DeleteStatement>(result.value()));

  const auto& statement = std::get<sqllite::DeleteStatement>(result.value());
  assert(statement.tableName == "users");
  assert(statement.where.has_value());
  assert(statement.where->columnName == "id");
  assert(statement.where->op == sqllite::ComparisonOperator::Greater);
  assert(std::get<std::int64_t>(statement.where->value) == 10);
}

void parsesDeleteWhereEqual()
{
  const sqllite::Parser parser;
  auto result = parser.parseStatement("DELETE FROM events WHERE name = 'test';");

  assert(result.isOk());
  assert(std::holds_alternative<sqllite::DeleteStatement>(result.value()));

  const auto& statement = std::get<sqllite::DeleteStatement>(result.value());
  assert(statement.tableName == "events");
  assert(statement.where.has_value());
  assert(statement.where->columnName == "name");
  assert(statement.where->op == sqllite::ComparisonOperator::Equal);
  assert(std::get<std::string>(statement.where->value) == "test");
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
}
