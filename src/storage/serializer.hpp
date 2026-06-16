#pragma once

#include "sqllite/result.hpp"
#include "sqllite/types.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>

namespace sqllite::storage {

// --- Binary write primitives (append to an output buffer) ---

// Unsigned LEB128 varint.
void putVarint(std::string& out, std::uint64_t value);
// Signed varint using zigzag encoding.
void putSignedVarint(std::string& out, std::int64_t value);
// Fixed-width little-endian integers.
void putU8(std::string& out, std::uint8_t value);
void putU16(std::string& out, std::uint16_t value);
void putI64(std::string& out, std::int64_t value);
// Length-prefixed byte string: varint length followed by raw bytes.
void putString(std::string& out, const std::string& value);

// --- Binary read cursor over a byte range ---

class ByteReader {
public:
  ByteReader(const char* data, std::size_t size);

  [[nodiscard]] Result<std::uint8_t> readU8();
  [[nodiscard]] Result<std::uint16_t> readU16();
  [[nodiscard]] Result<std::int64_t> readI64();
  [[nodiscard]] Result<std::uint64_t> readVarint();
  [[nodiscard]] Result<std::int64_t> readSignedVarint();
  [[nodiscard]] Result<std::string> readString();
  [[nodiscard]] Result<std::string> readBytes(std::size_t count);

  [[nodiscard]] bool eof() const;
  [[nodiscard]] std::size_t remaining() const;

private:
  const char* data_;
  std::size_t size_;
  std::size_t pos_ = 0;
};

// --- Column type tag <-> DataType ---

[[nodiscard]] std::uint8_t columnTypeToByte(DataType type);
[[nodiscard]] Result<DataType> columnTypeFromByte(std::uint8_t tag);

// --- Value / Row binary encoding ---

// Encode a single value as [1-byte type tag][payload]:
//   Integer -> signed varint
//   Text    -> 2-byte length prefix + UTF-8 bytes
//   Date    -> 8-byte little-endian Unix timestamp (seconds)
void serializeValue(std::string& out, const Value& value);
[[nodiscard]] Result<Value> deserializeValue(ByteReader& reader);

// Encode a row record as:
//   [1-byte flag][varint rowId][2-byte column count][per-column value]
void serializeRow(std::string& out, RowId rowId, const Row& row);
[[nodiscard]] Result<std::pair<RowId, Row>> deserializeRow(ByteReader& reader);

} // namespace sqllite::storage
