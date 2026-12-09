#include "sqllite/parser.hpp"
#include "sqllite/result.hpp"
#include "sqllite/statement.hpp"
#include "sqllite/types.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace sqllite {
namespace {

enum class TokenType {
  // SQL keyword or user-defined identifier.
  Identifier,
  // Signed integer literal.
  Number,
  // Single-quoted text literal.
  String,
  // Left parenthesis.
  LeftParen,
  // Right parenthesis.
  RightParen,
  // Comma separator.
  Comma,
  // Semicolon statement terminator.
  Semicolon,
  // Star selector.
  Star,
  // Equality operator.
  Equal,
  // Inequality operator.
  BangEqual,
  // Strictly less-than operator.
  Less,
  // Less-than or equal operator.
  LessEqual,
  // Strictly greater-than operator.
  Greater,
  // Greater-than or equal operator.
  GreaterEqual
};

struct Token {
  TokenType type;
  std::string text;
};

[[nodiscard]] std::string upper(std::string text)
{
  std::ranges::transform(text, text.begin(), [](unsigned char ch) {
    return static_cast<char>(std::toupper(ch));
  });
  return text;
}

[[nodiscard]] bool isIdentifierStart(char ch)
{
  return std::isalpha(static_cast<unsigned char>(ch)) != 0 || ch == '_';
}

[[nodiscard]] bool isIdentifierPart(char ch)
{
  return std::isalnum(static_cast<unsigned char>(ch)) != 0 || ch == '_';
}

[[nodiscard]] Result<std::vector<Token>> tokenize(std::string_view sql)
{
  std::vector<Token> tokens;

  for (std::size_t index = 0; index < sql.size();) {
    const auto ch = sql[index];

    if (std::isspace(static_cast<unsigned char>(ch)) != 0) {
      ++index;
      continue;
    }

    if (isIdentifierStart(ch)) {
      const auto start = index;
      ++index;
      while (index < sql.size() && isIdentifierPart(sql[index])) {
        ++index;
      }
      tokens.push_back({ TokenType::Identifier, std::string(sql.substr(start, index - start)) });
      continue;
    }

    if (std::isdigit(static_cast<unsigned char>(ch)) != 0 || ch == '-') {
      const auto start = index;
      ++index;
      while (index < sql.size() && std::isdigit(static_cast<unsigned char>(sql[index])) != 0) {
        ++index;
      }
      tokens.push_back({ TokenType::Number, std::string(sql.substr(start, index - start)) });
      continue;
    }

    if (ch == '\'') {
      std::string value;
      bool closed = false;
      ++index;
      while (index < sql.size()) {
        if (sql[index] == '\'') {
          if (index + 1 < sql.size() && sql[index + 1] == '\'') {
            value.push_back('\'');
            index += 2;
            continue;
          }

          ++index;
          tokens.push_back({ TokenType::String, std::move(value) });
          closed = true;
          break;
        }

        value.push_back(sql[index]);
        ++index;
      }

      if (!closed) {
        return Result<std::vector<Token>>::failure("unterminated string literal");
      }
      continue;
    }

    switch (ch) {
    case '(':
      tokens.push_back({ TokenType::LeftParen, "(" });
      break;
    case ')':
      tokens.push_back({ TokenType::RightParen, ")" });
      break;
    case ',':
      tokens.push_back({ TokenType::Comma, "," });
      break;
    case ';':
      tokens.push_back({ TokenType::Semicolon, ";" });
      break;
    case '*':
      tokens.push_back({ TokenType::Star, "*" });
      break;
    case '=':
      tokens.push_back({ TokenType::Equal, "=" });
      break;
    case '!':
      if (index + 1 < sql.size() && sql[index + 1] == '=') {
        tokens.push_back({ TokenType::BangEqual, "!=" });
        ++index;
        break;
      }
      return Result<std::vector<Token>>::failure("unexpected character in SQL");
    case '<':
      if (index + 1 < sql.size() && sql[index + 1] == '=') {
        tokens.push_back({ TokenType::LessEqual, "<=" });
        ++index;
        break;
      }
      tokens.push_back({ TokenType::Less, "<" });
      break;
    case '>':
      if (index + 1 < sql.size() && sql[index + 1] == '=') {
        tokens.push_back({ TokenType::GreaterEqual, ">=" });
        ++index;
        break;
      }
      tokens.push_back({ TokenType::Greater, ">" });
      break;
    default:
      return Result<std::vector<Token>>::failure("unexpected character in SQL");
    }
    ++index;
  }

  return Result<std::vector<Token>>::success(std::move(tokens));
}

class TokenCursor {
public:
  explicit TokenCursor(std::vector<Token> tokens)
    : tokens_(std::move(tokens))
  {
  }

  [[nodiscard]] bool isAtEnd() const
  {
    return offset_ >= tokens_.size();
  }

  [[nodiscard]] const Token* peek() const
  {
    if (isAtEnd()) {
      return nullptr;
    }

    return &tokens_[offset_];
  }

  [[nodiscard]] bool match(TokenType type)
  {
    if (peek() == nullptr || peek()->type != type) {
      return false;
    }

    ++offset_;
    return true;
  }

  [[nodiscard]] bool matchKeyword(std::string_view keyword)
  {
    if (peek() == nullptr || peek()->type != TokenType::Identifier) {
      return false;
    }

    if (upper(peek()->text) != keyword) {
      return false;
    }

    ++offset_;
    return true;
  }

  [[nodiscard]] Result<std::string> consumeIdentifier(std::string_view message)
  {
    if (peek() == nullptr || peek()->type != TokenType::Identifier) {
      return Result<std::string>::failure(std::string(message));
    }

    auto text = peek()->text;
    ++offset_;
    return Result<std::string>::success(std::move(text));
  }

  [[nodiscard]] Result<std::string> consumeNumber(std::string_view message)
  {
    if (peek() == nullptr || peek()->type != TokenType::Number) {
      return Result<std::string>::failure(std::string(message));
    }

    auto text = peek()->text;
    ++offset_;
    return Result<std::string>::success(std::move(text));
  }

  [[nodiscard]] Result<Value> consumeLiteral()
  {
    if (peek() == nullptr) {
      return Result<Value>::failure("expected literal value");
    }

    if (peek()->type == TokenType::String) {
      auto text = peek()->text;
      ++offset_;
      return Result<Value>::success(std::move(text));
    }

    if (peek()->type == TokenType::Number) {
      std::int64_t value = 0;
      const auto& text = peek()->text;
      const auto* begin = text.data();
      const auto* end = text.data() + text.size();
      const auto result = std::from_chars(begin, end, value);
      if (result.ec != std::errc{} || result.ptr != end) {
        return Result<Value>::failure("invalid integer literal");
      }

      ++offset_;
      return Result<Value>::success(value);
    }

    return Result<Value>::failure("expected literal value");
  }

  [[nodiscard]] Result<ComparisonOperator> consumeComparisonOperator()
  {
    if (peek() == nullptr) {
      return Result<ComparisonOperator>::failure("expected comparison operator");
    }

    switch (peek()->type) {
    case TokenType::Equal:
      ++offset_;
      return Result<ComparisonOperator>::success(ComparisonOperator::Equal);
    case TokenType::BangEqual:
      ++offset_;
      return Result<ComparisonOperator>::success(ComparisonOperator::NotEqual);
    case TokenType::Less:
      ++offset_;
      return Result<ComparisonOperator>::success(ComparisonOperator::Less);
    case TokenType::LessEqual:
      ++offset_;
      return Result<ComparisonOperator>::success(ComparisonOperator::LessEqual);
    case TokenType::Greater:
      ++offset_;
      return Result<ComparisonOperator>::success(ComparisonOperator::Greater);
    case TokenType::GreaterEqual:
      ++offset_;
      return Result<ComparisonOperator>::success(ComparisonOperator::GreaterEqual);
    default:
      return Result<ComparisonOperator>::failure("expected comparison operator");
    }
  }

private:
  std::vector<Token> tokens_;
  std::size_t offset_ { 0 };
};

[[nodiscard]] Result<DataType> parseType(TokenCursor& cursor)
{
  auto name = cursor.consumeIdentifier("expected column type");
  if (!name.isOk()) {
    return Result<DataType>::failure(name.error());
  }

  const auto normalized = upper(name.value());
  if (normalized == "INT" || normalized == "INTEGER") {
    return Result<DataType>::success(DataType::Integer);
  }

  if (normalized == "TEXT") {
    return Result<DataType>::success(DataType::Text);
  }

  if (normalized == "DATE" || normalized == "DATETIME") {
    return Result<DataType>::success(DataType::Date);
  }

  return Result<DataType>::failure("unsupported column type");
}

[[nodiscard]] Result<Statement> parseCreateTable(TokenCursor& cursor)
{
  if (!cursor.matchKeyword("TABLE")) {
    return Result<Statement>::failure("expected TABLE after CREATE");
  }

  auto tableName = cursor.consumeIdentifier("expected table name");
  if (!tableName.isOk()) {
    return Result<Statement>::failure(tableName.error());
  }

  if (!cursor.match(TokenType::LeftParen)) {
    return Result<Statement>::failure("expected '(' before column list");
  }

  Schema schema;
  while (true) {
    auto columnName = cursor.consumeIdentifier("expected column name");
    if (!columnName.isOk()) {
      return Result<Statement>::failure(columnName.error());
    }

    auto columnType = parseType(cursor);
    if (!columnType.isOk()) {
      return Result<Statement>::failure(columnType.error());
    }

    schema.columns.push_back({ columnName.value(), columnType.value() });

    if (cursor.match(TokenType::RightParen)) {
      break;
    }

    if (!cursor.match(TokenType::Comma)) {
      return Result<Statement>::failure("expected ',' between columns");
    }
  }

  TableDefinition table { tableName.value(), std::move(schema) };
  return Result<Statement>::success(CreateTableStatement { std::move(table) });
}

[[nodiscard]] Result<Statement> parseInsert(TokenCursor& cursor)
{
  if (!cursor.matchKeyword("INTO")) {
    return Result<Statement>::failure("expected INTO after INSERT");
  }

  auto tableName = cursor.consumeIdentifier("expected table name");
  if (!tableName.isOk()) {
    return Result<Statement>::failure(tableName.error());
  }

  if (!cursor.matchKeyword("VALUES")) {
    return Result<Statement>::failure("expected VALUES");
  }

  if (!cursor.match(TokenType::LeftParen)) {
    return Result<Statement>::failure("expected '(' before values");
  }

  Row row;
  while (true) {
    auto value = cursor.consumeLiteral();
    if (!value.isOk()) {
      return Result<Statement>::failure(value.error());
    }

    row.values.push_back(std::move(value.value()));

    if (cursor.match(TokenType::RightParen)) {
      break;
    }

    if (!cursor.match(TokenType::Comma)) {
      return Result<Statement>::failure("expected ',' between values");
    }
  }

  return Result<Statement>::success(InsertStatement { tableName.value(), std::move(row) });
}

[[nodiscard]] Result<WhereCondition> parseWhereCondition(TokenCursor& cursor)
{
  auto columnName = cursor.consumeIdentifier("expected WHERE column name");
  if (!columnName.isOk()) {
    return Result<WhereCondition>::failure(columnName.error());
  }

  ComparisonOperator op;
  if (cursor.matchKeyword("LIKE")) {
    op = ComparisonOperator::Like;
  } else {
    auto opResult = cursor.consumeComparisonOperator();
    if (!opResult.isOk()) {
      return Result<WhereCondition>::failure(opResult.error());
    }
    op = opResult.value();
  }

  auto value = cursor.consumeLiteral();
  if (!value.isOk()) {
    return Result<WhereCondition>::failure(value.error());
  }

  return Result<WhereCondition>::success(WhereCondition {
    columnName.value(),
    op,
    std::move(value.value())
  });
}

[[nodiscard]] Result<Statement> parseSelect(TokenCursor& cursor)
{
  if (!cursor.match(TokenType::Star)) {
    return Result<Statement>::failure("only SELECT * is supported");
  }

  if (!cursor.matchKeyword("FROM")) {
    return Result<Statement>::failure("expected FROM after SELECT *");
  }

  auto tableName = cursor.consumeIdentifier("expected table name");
  if (!tableName.isOk()) {
    return Result<Statement>::failure(tableName.error());
  }

  std::vector<WhereCondition> whereConditions;
  if (cursor.matchKeyword("WHERE")) {
    auto cond = parseWhereCondition(cursor);
    if (!cond.isOk()) {
      return Result<Statement>::failure(cond.error());
    }
    whereConditions.push_back(std::move(cond.value()));

    while (cursor.matchKeyword("AND")) {
      auto nextCond = parseWhereCondition(cursor);
      if (!nextCond.isOk()) {
        return Result<Statement>::failure(nextCond.error());
      }
      whereConditions.push_back(std::move(nextCond.value()));
    }
  }

  // ORDER BY column [ASC|DESC]
  std::string orderByColumn;
  SortOrder orderByDirection = SortOrder::Ascending;
  if (cursor.matchKeyword("ORDER")) {
    if (!cursor.matchKeyword("BY")) {
      return Result<Statement>::failure("expected BY after ORDER");
    }

    auto columnName = cursor.consumeIdentifier("expected column name after ORDER BY");
    if (!columnName.isOk()) {
      return Result<Statement>::failure(columnName.error());
    }
    orderByColumn = std::move(columnName.value());

    if (cursor.matchKeyword("DESC")) {
      orderByDirection = SortOrder::Descending;
    } else {
      [[maybe_unused]] const auto _asc = cursor.matchKeyword("ASC");
    }
  }

  // LIMIT n
  std::optional<std::size_t> limit;
  if (cursor.matchKeyword("LIMIT")) {
    auto numberText = cursor.consumeNumber("expected number after LIMIT");
    if (!numberText.isOk()) {
      return Result<Statement>::failure(numberText.error());
    }

    const auto& text = numberText.value();
    if (text.empty() || text[0] == '-') {
      return Result<Statement>::failure("LIMIT must be a non-negative integer");
    }

    std::size_t value = 0;
    const auto* begin = text.data();
    const auto* end = text.data() + text.size();
    const auto result = std::from_chars(begin, end, value);
    if (result.ec != std::errc{} || result.ptr != end) {
      return Result<Statement>::failure("invalid LIMIT value");
    }

    limit = value;
  }

  // OFFSET n
  std::optional<std::size_t> offset;
  if (cursor.matchKeyword("OFFSET")) {
    auto numberText = cursor.consumeNumber("expected number after OFFSET");
    if (!numberText.isOk()) {
      return Result<Statement>::failure(numberText.error());
    }

    const auto& text = numberText.value();
    if (text.empty() || text[0] == '-') {
      return Result<Statement>::failure("OFFSET must be a non-negative integer");
    }

    std::size_t value = 0;
    const auto* begin = text.data();
    const auto* end = text.data() + text.size();
    const auto result = std::from_chars(begin, end, value);
    if (result.ec != std::errc{} || result.ptr != end) {
      return Result<Statement>::failure("invalid OFFSET value");
    }

    offset = value;
  }

  return Result<Statement>::success(SelectStatement {
    tableName.value(),
    std::move(whereConditions),
    std::move(orderByColumn),
    orderByDirection,
    limit,
    offset
  });
}

[[nodiscard]] Result<Statement> parseDelete(TokenCursor& cursor)
{
  if (!cursor.matchKeyword("FROM")) {
    return Result<Statement>::failure("expected FROM after DELETE");
  }

  auto tableName = cursor.consumeIdentifier("expected table name");
  if (!tableName.isOk()) {
    return Result<Statement>::failure(tableName.error());
  }

  std::vector<WhereCondition> whereConditions;
  if (cursor.matchKeyword("WHERE")) {
    auto cond = parseWhereCondition(cursor);
    if (!cond.isOk()) {
      return Result<Statement>::failure(cond.error());
    }
    whereConditions.push_back(std::move(cond.value()));

    while (cursor.matchKeyword("AND")) {
      auto nextCond = parseWhereCondition(cursor);
      if (!nextCond.isOk()) {
        return Result<Statement>::failure(nextCond.error());
      }
      whereConditions.push_back(std::move(nextCond.value()));
    }
  }

  return Result<Statement>::success(DeleteStatement { tableName.value(), std::move(whereConditions) });
}

[[nodiscard]] Result<Statement> parseUpdate(TokenCursor& cursor)
{
  auto tableName = cursor.consumeIdentifier("expected table name after UPDATE");
  if (!tableName.isOk()) {
    return Result<Statement>::failure(tableName.error());
  }

  if (!cursor.matchKeyword("SET")) {
    return Result<Statement>::failure("expected SET after table name");
  }

  std::vector<Assignment> assignments;
  while (true) {
    auto columnName = cursor.consumeIdentifier("expected column name in SET");
    if (!columnName.isOk()) {
      return Result<Statement>::failure(columnName.error());
    }

    if (!cursor.match(TokenType::Equal)) {
      return Result<Statement>::failure("expected '=' after column name");
    }

    auto value = cursor.consumeLiteral();
    if (!value.isOk()) {
      return Result<Statement>::failure(value.error());
    }

    assignments.push_back({ columnName.value(), std::move(value.value()) });

    if (cursor.match(TokenType::Comma)) {
      continue;
    }
    break;
  }

  std::vector<WhereCondition> whereConditions;
  if (cursor.matchKeyword("WHERE")) {
    auto cond = parseWhereCondition(cursor);
    if (!cond.isOk()) {
      return Result<Statement>::failure(cond.error());
    }
    whereConditions.push_back(std::move(cond.value()));

    while (cursor.matchKeyword("AND")) {
      auto nextCond = parseWhereCondition(cursor);
      if (!nextCond.isOk()) {
        return Result<Statement>::failure(nextCond.error());
      }
      whereConditions.push_back(std::move(nextCond.value()));
    }
  }

  return Result<Statement>::success(UpdateStatement {
    tableName.value(),
    std::move(assignments),
    std::move(whereConditions)
  });
}

[[nodiscard]] Result<Statement> parseBegin(TokenCursor& cursor)
{
  [[maybe_unused]] const auto consumedSemicolon = cursor.match(TokenType::Semicolon);
  if (!cursor.isAtEnd()) {
    return Result<Statement>::failure("unexpected tokens after BEGIN");
  }
  return Result<Statement>::success(BeginTransactionStatement{});
}

[[nodiscard]] Result<Statement> parseCommit(TokenCursor& cursor)
{
  [[maybe_unused]] const auto consumedSemicolon = cursor.match(TokenType::Semicolon);
  if (!cursor.isAtEnd()) {
    return Result<Statement>::failure("unexpected tokens after COMMIT");
  }
  return Result<Statement>::success(CommitStatement{});
}

[[nodiscard]] Result<Statement> parseRollback(TokenCursor& cursor)
{
  [[maybe_unused]] const auto consumedSemicolon = cursor.match(TokenType::Semicolon);
  if (!cursor.isAtEnd()) {
    return Result<Statement>::failure("unexpected tokens after ROLLBACK");
  }
  return Result<Statement>::success(RollbackStatement{});
}

[[nodiscard]] Result<Statement> parseCreateIndex(TokenCursor& cursor)
{
  if (!cursor.matchKeyword("INDEX")) {
    return Result<Statement>::failure("expected INDEX after CREATE UNIQUE");
  }

  auto indexName = cursor.consumeIdentifier("expected index name");
  if (!indexName.isOk()) {
    return Result<Statement>::failure(indexName.error());
  }

  if (!cursor.matchKeyword("ON")) {
    return Result<Statement>::failure("expected ON after index name");
  }

  auto tableName = cursor.consumeIdentifier("expected table name");
  if (!tableName.isOk()) {
    return Result<Statement>::failure(tableName.error());
  }

  if (!cursor.match(TokenType::LeftParen)) {
    return Result<Statement>::failure("expected '(' before column name");
  }

  auto columnName = cursor.consumeIdentifier("expected column name");
  if (!columnName.isOk()) {
    return Result<Statement>::failure(columnName.error());
  }

  if (!cursor.match(TokenType::RightParen)) {
    return Result<Statement>::failure("expected ')' after column name");
  }

  return Result<Statement>::success(CreateIndexStatement {
    indexName.value(),
    tableName.value(),
    columnName.value()
  });
}

[[nodiscard]] Result<Statement> parseTokens(std::vector<Token> tokens)
{
  TokenCursor cursor(std::move(tokens));

  if (cursor.matchKeyword("CREATE")) {
    if (cursor.peek() != nullptr && upper(cursor.peek()->text) == "UNIQUE") {
      [[maybe_unused]] const auto _ = cursor.matchKeyword("UNIQUE");
      auto statement = parseCreateIndex(cursor);
      if (!statement.isOk()) {
        return statement;
      }

      [[maybe_unused]] const auto consumedSemicolon = cursor.match(TokenType::Semicolon);
      if (!cursor.isAtEnd()) {
        return Result<Statement>::failure("unexpected tokens after statement");
      }

      return statement;
    }

    auto statement = parseCreateTable(cursor);
    if (!statement.isOk()) {
      return statement;
    }

    [[maybe_unused]] const auto consumedSemicolon = cursor.match(TokenType::Semicolon);
    if (!cursor.isAtEnd()) {
      return Result<Statement>::failure("unexpected tokens after statement");
    }

    return statement;
  }

  if (cursor.matchKeyword("INSERT")) {
    auto statement = parseInsert(cursor);
    if (!statement.isOk()) {
      return statement;
    }

    [[maybe_unused]] const auto consumedSemicolon = cursor.match(TokenType::Semicolon);
    if (!cursor.isAtEnd()) {
      return Result<Statement>::failure("unexpected tokens after statement");
    }

    return statement;
  }

  if (cursor.matchKeyword("SELECT")) {
    auto statement = parseSelect(cursor);
    if (!statement.isOk()) {
      return statement;
    }

    [[maybe_unused]] const auto consumedSemicolon = cursor.match(TokenType::Semicolon);
    if (!cursor.isAtEnd()) {
      return Result<Statement>::failure("unexpected tokens after statement");
    }

    return statement;
  }

  if (cursor.matchKeyword("DELETE")) {
    auto statement = parseDelete(cursor);
    if (!statement.isOk()) {
      return statement;
    }

    [[maybe_unused]] const auto consumedSemicolon = cursor.match(TokenType::Semicolon);
    if (!cursor.isAtEnd()) {
      return Result<Statement>::failure("unexpected tokens after statement");
    }

    return statement;
  }

  if (cursor.matchKeyword("UPDATE")) {
    auto statement = parseUpdate(cursor);
    if (!statement.isOk()) {
      return statement;
    }

    [[maybe_unused]] const auto consumedSemicolon = cursor.match(TokenType::Semicolon);
    if (!cursor.isAtEnd()) {
      return Result<Statement>::failure("unexpected tokens after statement");
    }

    return statement;
  }

  if (cursor.matchKeyword("BEGIN")) {
    return parseBegin(cursor);
  }

  if (cursor.matchKeyword("COMMIT")) {
    return parseCommit(cursor);
  }

  if (cursor.matchKeyword("ROLLBACK")) {
    return parseRollback(cursor);
  }

  return Result<Statement>::failure("unsupported statement");
}

} // namespace

Result<Statement> Parser::parseStatement(std::string_view sql) const
{
  auto tokens = tokenize(sql);
  if (!tokens.isOk()) {
    return Result<Statement>::failure(tokens.error());
  }

  if (tokens.value().empty()) {
    return Result<Statement>::failure("empty SQL statement");
  }

  return parseTokens(std::move(tokens.value()));
}

} // namespace sqllite
