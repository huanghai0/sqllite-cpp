# 文件格式

当前数据库文件格式是紧凑的二进制格式，整体保持“段式”结构：文件头之后是一连串表段，每个表段内部包含 schema、索引元数据、行数据段和索引数据段。写入仍是全量写入语义（写临时文件 → fsync → 原子 rename）。

> 注意：这是学习用格式，不追求 SQLite 兼容；尚未实现固定页大小的 pager。

## 整数编码：varint

无符号整数（rowId、长度、计数等）使用 LEB128 varint。有符号整数（`INTEGER` 列的值）先做 zigzag 编码再写 varint。

约定：

- `varint`：无符号 LEB128。
- `svarint`：zigzag + LEB128。
- `u8` / `u16` / `i64`：定长小端整数。
- `string`：`varint 长度前缀 + 原始字节`（用于表名、列名、索引名、索引数据块）。

## 文件头

```
[magic: "SQLLITE_DB_BIN1" 共 15 字节]
[u8 version = 1]
[varint tableCount]
```

随后是 `tableCount` 个表段。

## 表段

```
[string tableName]
[varint columnCount]
  每列: [string columnName][u8 columnType]
[varint indexCount]
  每个索引: [string indexName][string columnName]
[varint rowCount]
  每行: <行记录>
[varint indexDataCount]
  每个索引数据块: [string indexName][string blob]   ; blob 为 B+ 树二进制 dump
```

列类型字节：`0x01 = INTEGER`、`0x02 = TEXT`、`0x03 = DATE`。

## 行记录

```
[u8 flag]            ; 0x01 = 有效行（预留 tombstone 等位）
[varint rowId]
[u16 columnCount]
  每列: <值记录>
```

## 值记录

每个值以 1 字节类型标志开头，后接类型相关的负载：

| 类型 | 标志 | 负载 |
|---|---|---|
| INTEGER | `0x01` | `svarint`（zigzag + varint） |
| TEXT | `0x02` | `u16 长度前缀 + UTF-8 字节流` |
| DATE | `0x03` | `i64` UTC Unix 时间戳（秒，小端） |

日期在内存中仍以 `YYYY-MM-DD HH:mm:ss` 规范字符串表示，落盘时转换为 Unix 时间戳，读取时再还原为规范字符串。

## 索引段

索引保持独立序列化，但同样是二进制：每个索引的 B+ 树按叶子顺序 dump 为

```
[varint entryCount]
  每条: <值记录(键)> [varint rowId]
```

该 blob 以 `string`（varint 长度前缀）形式嵌入表段的索引数据块中。
