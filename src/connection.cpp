#include "sqllite/connection.hpp"
#include "sqllite/database.hpp"
#include "sqllite/executor.hpp"
#include "sqllite/parser.hpp"
#include "sqllite/result.hpp"
#include <filesystem>
#include <memory>
#include <string_view>
#include <utility>

namespace sqllite {

Connection::Connection(std::unique_ptr<Database> db, Parser parser, Executor executor)
  : database_(std::move(db)),
    parser_(std::move(parser)),
    executor_(std::move(executor))
{
}

Result<Connection> Connection::open(std::filesystem::path path)
{
  auto db = Database::open(std::move(path));
  if (!db.isOk()) {
    return Result<Connection>::failure(db.error());
  }

  auto database = std::make_unique<Database>(std::move(db.value()));
  Parser parser;
  Executor executor(*database);

  return Result<Connection>::success(
    Connection(std::move(database), std::move(parser), std::move(executor)));
}

QueryResult Connection::execute(std::string_view sql)
{
  auto parseResult = parser_.parseStatement(sql);
  if (!parseResult.isOk()) {
    QueryResult result;
    result.success = false;
    result.message = parseResult.error();
    return result;
  }

  return executor_.execute(parseResult.value());
}

} // namespace sqllite
