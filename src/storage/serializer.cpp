#include "serializer.hpp"

#include "sqllite/date.hpp"
#include "sqllite/result.hpp"
#include "sqllite/types.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <utility>
#include <variant>

namespace sqllite::storage {
namespace {

// Row flag values. Only "live" is used today; the byte leaves room for
// future tombstones without changing the record layout.
constexpr std::uint8_t kRowFlagLive = 0x01;

// Value type tags written before each column payload.
constexpr std::uint8_t kValueInteger = 0x01;
constexpr std::uint8_t kValueText = 0x02;
constexpr std::uint8_t kValueDate = 0x03;

[[nodiscard]] std::uint64_t zigzagEncode(std::int64_t value)
{
  return (static_cast<std::uint64_t>(value) << 1) ^ static_cast<std::uint64_t>(value >> 63);
}

[[nodiscard]] std::int64_t zigzagDecode(std::uint64_t value)
{
  return static_cast<std::int64_t>((value >> 1) ^ (~(value & 1) + 1));
}

} // namespace

void putVarint(std::string& out, std::uint64_t value)
{
  while (value >= 0x80) {
    out.push_back(static_cast<char>((value & 0x7F) | 0x80));
    value >>= 7;
  }
  out.push_back(static_cast<char>(value));
}

void putSignedVarint(std::string& out, std::int64_t value)
{
  putVarint(out, zigzagEncode(value));
}

void putU8(std::string& out, std::uint8_t value)
{
  out.push_back(static_cast<char>(value));
}

void putU16(std::string& out, std::uint16_t value)
{
  out.push_back(static_cast<char>(value & 0xFF));
  out.push_back(static_cast<char>((value >> 8) & 0xFF));
}

void putI64(std::string& out, std::int64_t value)
{
  const auto bits = static_cast<std::uint64_t>(value);
  for (int shift = 0; shift < 64; shift += 8) {
    out.push_back(static_cast<char>((bits >> shift) & 0xFF));
  }
}

void putString(std::string& out, const std::string& value)
{
  putVarint(out, value.size());
  out.append(value);
}

ByteReader::ByteReader(const char* data, std::size_t size)
  : data_(data)
  , size_(size)
{
}

bool ByteReader::eof() const
{
  return pos_ >= size_;
}

std::size_t ByteReader::remaining() const
{
  return size_ - pos_;
}

Result<std::uint8_t> ByteReader::readU8()
{
  if (remaining() < 1) {
    return Result<std::uint8_t>::failure("unexpected end of binary data");
  }
  return Result<std::uint8_t>::success(static_cast<std::uint8_t>(data_[pos_++]));
}

Result<std::uint16_t> ByteReader::readU16()
{
  if (remaining() < 2) {
    return Result<std::uint16_t>::failure("unexpected end of binary data");
  }
  const auto low = static_cast<std::uint16_t>(static_cast<std::uint8_t>(data_[pos_]));
  const auto high = static_cast<std::uint16_t>(static_cast<std::uint8_t>(data_[pos_ + 1]));
  pos_ += 2;
  return Result<std::uint16_t>::success(static_cast<std::uint16_t>(low | (high << 8)));
}

Result<std::int64_t> ByteReader::readI64()
{
  if (remaining() < 8) {
    return Result<std::int64_t>::failure("unexpected end of binary data");
  }
  std::uint64_t bits = 0;
  for (int shift = 0; shift < 64; shift += 8) {
    bits |= static_cast<std::uint64_t>(static_cast<std::uint8_t>(data_[pos_++])) << shift;
  }
  return Result<std::int64_t>::success(static_cast<std::int64_t>(bits));
}

Result<std::uint64_t> ByteReader::readVarint()
{
  std::uint64_t value = 0;
  int shift = 0;
  while (true) {
    if (eof()) {
      return Result<std::uint64_t>::failure("unexpected end of varint");
    }
    if (shift >= 64) {
      return Result<std::uint64_t>::failure("varint is too long");
    }
    const auto byte = static_cast<std::uint8_t>(data_[pos_++]);
    value |= static_cast<std::uint64_t>(byte & 0x7F) << shift;
    if ((byte & 0x80) == 0) {
      break;
    }
    shift += 7;
  }
  return Result<std::uint64_t>::success(value);
}

Result<std::int64_t> ByteReader::readSignedVarint()
{
  auto raw = readVarint();
  if (!raw.isOk()) {
    return Result<std::int64_t>::failure(raw.error());
  }
  return Result<std::int64_t>::success(zigzagDecode(raw.value()));
}

Result<std::string> ByteReader::readBytes(std::size_t count)
{
  if (remaining() < count) {
    return Result<std::string>::failure("unexpected end of binary data");
  }
  std::string out(data_ + pos_, count);
  pos_ += count;
  return Result<std::string>::success(std::move(out));
}

Result<std::string> ByteReader::readString()
{
  auto length = readVarint();
  if (!length.isOk()) {
    return Result<std::string>::failure(length.error());
  }
  return readBytes(static_cast<std::size_t>(length.value()));
}

std::uint8_t columnTypeToByte(DataType type)
{
  switch (type) {
  case DataType::Integer: return kValueInteger;
  case DataType::Text: return kValueText;
  case DataType::Date: return kValueDate;
  }
  return kValueInteger;
}

Result<DataType> columnTypeFromByte(std::uint8_t tag)
{
  switch (tag) {
  case kValueInteger: return Result<DataType>::success(DataType::Integer);
  case kValueText: return Result<DataType>::success(DataType::Text);
  case kValueDate: return Result<DataType>::success(DataType::Date);
  default: return Result<DataType>::failure("unknown stored column type");
  }
}

void serializeValue(std::string& out, const Value& value)
{
  if (std::holds_alternative<std::int64_t>(value)) {
    putU8(out, kValueInteger);
    putSignedVarint(out, std::get<std::int64_t>(value));
    return;
  }

  if (std::holds_alternative<DateValue>(value)) {
    putU8(out, kValueDate);
    const auto seconds = dateTimeToUnix(std::get<DateValue>(value).text);
    putI64(out, seconds.isOk() ? seconds.value() : 0);
    return;
  }

  const auto& text = std::get<std::string>(value);
  putU8(out, kValueText);
  const auto length = text.size() > std::numeric_limits<std::uint16_t>::max()
    ? std::numeric_limits<std::uint16_t>::max()
    : static_cast<std::uint16_t>(text.size());
  putU16(out, length);
  out.append(text.data(), length);
}

Result<Value> deserializeValue(ByteReader& reader)
{
  auto tag = reader.readU8();
  if (!tag.isOk()) {
    return Result<Value>::failure(tag.error());
  }

  switch (tag.value()) {
  case kValueInteger: {
    auto number = reader.readSignedVarint();
    if (!number.isOk()) {
      return Result<Value>::failure(number.error());
    }
    return Result<Value>::success(number.value());
  }
  case kValueText: {
    auto length = reader.readU16();
    if (!length.isOk()) {
      return Result<Value>::failure(length.error());
    }
    auto bytes = reader.readBytes(length.value());
    if (!bytes.isOk()) {
      return Result<Value>::failure(bytes.error());
    }
    return Result<Value>::success(std::move(bytes.value()));
  }
  case kValueDate: {
    auto seconds = reader.readI64();
    if (!seconds.isOk()) {
      return Result<Value>::failure(seconds.error());
    }
    auto text = unixToDateTime(seconds.value());
    if (!isCanonicalDateTime(text)) {
      return Result<Value>::failure("invalid stored date value");
    }
    return Result<Value>::success(DateValue { std::move(text) });
  }
  default:
    return Result<Value>::failure("unknown value encoding");
  }
}

void serializeRow(std::string& out, RowId rowId, const Row& row)
{
  putU8(out, kRowFlagLive);
  putVarint(out, rowId);
  putU16(out, static_cast<std::uint16_t>(row.values.size()));
  for (const auto& value : row.values) {
    serializeValue(out, value);
  }
}

Result<std::pair<RowId, Row>> deserializeRow(ByteReader& reader)
{
  auto flag = reader.readU8();
  if (!flag.isOk()) {
    return Result<std::pair<RowId, Row>>::failure(flag.error());
  }

  auto rowId = reader.readVarint();
  if (!rowId.isOk()) {
    return Result<std::pair<RowId, Row>>::failure(rowId.error());
  }

  auto columnCount = reader.readU16();
  if (!columnCount.isOk()) {
    return Result<std::pair<RowId, Row>>::failure(columnCount.error());
  }

  Row row;
  row.values.reserve(columnCount.value());
  for (std::uint16_t i = 0; i < columnCount.value(); ++i) {
    auto value = deserializeValue(reader);
    if (!value.isOk()) {
      return Result<std::pair<RowId, Row>>::failure(value.error());
    }
    row.values.push_back(std::move(value.value()));
  }

  return Result<std::pair<RowId, Row>>::success({ static_cast<RowId>(rowId.value()), std::move(row) });
}

} // namespace sqllite::storage
