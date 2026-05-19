#include "sqllite/database.hpp"

#include "sqllite/date.hpp"

#include "serializer.hpp"

#include <fstream>
#include <sstream>
#include <utility>

namespace sqllite {
namespace {

constexpr auto kHeader = "SQLLITE_DB_V1";
constexpr auto kTablePrefix = "TABLE ";
constexpr auto kColumnPrefix = "COLUMN ";
constexpr auto kDataMarker = "DATA";
constexpr auto kRowPrefix = "ROW ";
constexpr auto kEndTableMarker = "END_TABLE";

[[nodiscard]] bool startsWith(const std::string& text, const std::string& prefix)
{
  return text.rfind(prefix, 0) == 0;
}

[[nodiscard]] Result<DataType> parseDataType(const std::string& text)
{
  if (text == "INTEGER") {
    return Result<DataType>::success(DataType::Integer);
  }

  if (text == "TEXT") {
    return Result<DataType>::success(DataType::Text);
  }

  if (text == "DATE") {
    return Result<DataType>::success(DataType::Date);
  }

  return Result<DataType>::failure("unknown stored column type");
}

} // namespace

Database::Database(std::filesystem::path path)
  : path_(std::move(path))
{
}

Result<Database> Database::open(std::filesystem::path path)
{
  Database database(std::move(path));
  const auto status = database.load();
  if (!status.isOk()) {
    return Result<Database>::failure(status.message());
  }

  return Result<Database>::success(std::move(database));
}

Status Database::createTable(TableDefinition table)
{
  const auto tableName = table.name;
  const auto status = catalog_.createTable(std::move(table));
  if (!status.isOk()) {
    return status;
  }

  rows_[tableName] = {};
  return save();
}

Status Database::insert(std::string tableName, Row row)
{
  const auto* table = catalog_.findTable(tableName);
  if (table == nullptr) {
    return Status::error("table does not exist");
  }

  const auto normalized = normalizeRow(*table, std::move(row));
  if (!normalized.isOk()) {
    return Status::error(normalized.error());
  }

  const auto validation = validateRow(*table, normalized.value());
  if (!validation.isOk()) {
    return validation;
  }

  rows_[std::move(tableName)].push_back(std::move(normalized.value()));
  return save();
}

Result<std::vector<Row>> Database::selectAll(const std::string& tableName) const
{
  if (!catalog_.hasTable(tableName)) {
    return Result<std::vector<Row>>::failure("table does not exist");
  }

  const auto iter = rows_.find(tableName);
  if (iter == rows_.end()) {
    return Result<std::vector<Row>>::success({});
  }

  return Result<std::vector<Row>>::success(iter->second);
}

Result<TableDefinition> Database::tableDefinition(const std::string& tableName) const
{
  const auto* table = catalog_.findTable(tableName);
  if (table == nullptr) {
    return Result<TableDefinition>::failure("table does not exist");
  }

  return Result<TableDefinition>::success(*table);
}

std::vector<std::string> Database::tableNames() const
{
  return catalog_.tableNames();
}

Status Database::load()
{
  if (!std::filesystem::exists(path_)) {
    return Status::ok();
  }

  std::ifstream input(path_);
  if (!input.is_open()) {
    return Status::error("failed to open database file");
  }

  std::string line;
  if (!std::getline(input, line)) {
    return Status::ok();
  }

  if (line != kHeader) {
    return Status::error("unsupported database file format");
  }

  while (std::getline(input, line)) {
    if (line.empty()) {
      continue;
    }

    if (!startsWith(line, kTablePrefix)) {
      return Status::error("expected table block");
    }

    TableDefinition table;
    table.name = line.substr(std::string(kTablePrefix).size());
    std::vector<Row> tableRows;
    bool sawEndTable = false;

    while (std::getline(input, line)) {
      if (startsWith(line, kColumnPrefix)) {
        const auto payload = line.substr(std::string(kColumnPrefix).size());
        const auto separator = payload.find(' ');
        if (separator == std::string::npos) {
          return Status::error("invalid column definition");
        }

        auto type = parseDataType(payload.substr(separator + 1));
        if (!type.isOk()) {
          return Status::error(type.error());
        }

        table.schema.columns.push_back({ payload.substr(0, separator), type.value() });
        continue;
      }

      if (line == kDataMarker) {
        continue;
      }

      if (startsWith(line, kRowPrefix)) {
        auto row = storage::deserializeRow(line.substr(std::string(kRowPrefix).size()));
        if (!row.isOk()) {
          return Status::error(row.error());
        }

        tableRows.push_back(std::move(row.value()));
        continue;
      }

      if (line == kEndTableMarker) {
        sawEndTable = true;
        break;
      }

      return Status::error("invalid table block");
    }

    if (!sawEndTable) {
      return Status::error("unterminated table block");
    }

    const auto tableName = table.name;
    const auto status = catalog_.createTable(std::move(table));
    if (!status.isOk()) {
      return status;
    }

    rows_[tableName] = std::move(tableRows);
  }

  return Status::ok();
}

Status Database::save() const
{
  std::ofstream output(path_, std::ios::trunc);
  if (!output.is_open()) {
    return Status::error("failed to write database file");
  }

  output << kHeader << '\n';

  for (const auto& tableName : catalog_.tableNames()) {
    auto table = tableDefinition(tableName);
    if (!table.isOk()) {
      return Status::error(table.error());
    }

    output << kTablePrefix << table.value().name << '\n';
    for (const auto& column : table.value().schema.columns) {
      output << kColumnPrefix << column.name << ' ' << toString(column.type) << '\n';
    }
    output << kDataMarker << '\n';

    const auto rowIter = rows_.find(tableName);
    if (rowIter != rows_.end()) {
      for (const auto& row : rowIter->second) {
        output << kRowPrefix << storage::serializeRow(row) << '\n';
      }
    }

    output << kEndTableMarker << '\n';
  }

  return Status::ok();
}

Result<Row> Database::normalizeRow(const TableDefinition& table, Row row) const
{
  if (row.values.size() != table.schema.columns.size()) {
    return Result<Row>::failure("column count does not match value count");
  }

  for (std::size_t index = 0; index < row.values.size(); ++index) {
    if (table.schema.columns[index].type != DataType::Date) {
      continue;
    }

    if (std::holds_alternative<DateValue>(row.values[index])) {
      continue;
    }

    if (!std::holds_alternative<std::string>(row.values[index])) {
      return Result<Row>::failure("date column received non-date value");
    }

    auto parsed = parseDateLiteral(std::get<std::string>(row.values[index]));
    if (!parsed.isOk()) {
      return Result<Row>::failure(parsed.error());
    }

    row.values[index] = std::move(parsed.value());
  }

  return Result<Row>::success(std::move(row));
}

Status Database::validateRow(const TableDefinition& table, const Row& row) const
{
  if (row.values.size() != table.schema.columns.size()) {
    return Status::error("column count does not match value count");
  }

  for (std::size_t index = 0; index < row.values.size(); ++index) {
    const auto expected = table.schema.columns[index].type;
    const auto& value = row.values[index];

    if (expected == DataType::Integer && !std::holds_alternative<std::int64_t>(value)) {
      return Status::error("integer column received non-integer value");
    }

    if (expected == DataType::Text && !std::holds_alternative<std::string>(value)) {
      return Status::error("text column received non-text value");
    }

    if (expected == DataType::Date && !std::holds_alternative<DateValue>(value)) {
      return Status::error("date column received non-date value");
    }
  }

  return Status::ok();
}

} // namespace sqllite
