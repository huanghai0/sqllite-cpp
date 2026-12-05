# SQL 子集

`sqllite` 实现 SQLite 的最小可用子集，重点是打通解析、执行和存储，不追求 SQLite 语法兼容。

## 语句

```sql
CREATE TABLE table_name (column_name INT, other_column TEXT, created_at DATE);
CREATE UNIQUE INDEX index_name ON table_name(column_name);

INSERT INTO table_name VALUES (1, 'text value', '2026-05-19 15:43:00');

SELECT * FROM table_name
  [WHERE column_name = 1 [AND other_column = 'text']]
  [ORDER BY column_name [ASC|DESC]]
  [LIMIT n] [OFFSET n];

UPDATE table_name SET column_name = 1 [, other_column = 'new'] [WHERE column_name = 2];
DELETE FROM table_name [WHERE column_name = 1];

BEGIN;
COMMIT;
ROLLBACK;
```

`Connection::execute()` 和 REPL 每次只处理一条语句；语句末尾的分号可选。

## WHERE

- 支持单个条件，或用 `AND` 连接的多个条件。
- 比较符：`=`、`!=`、`<`、`<=`、`>`、`>=`、`LIKE`。
- `LIKE` 只支持 `%` 通配符，可匹配前缀、后缀和包含关系，例如 `'abc%'`、`'%xyz'`、`'%mid%'`；不支持 `_`。
- `LIKE` 仅在 `SELECT` 中生效。`DELETE`/`UPDATE` 能解析 `LIKE`，但当前不会匹配任何行（已知限制）。
- 不支持 `OR`、括号、列与列比较、函数调用。
- 类型检查是严格的：整数列只接受整数字面量，文本列只接受字符串字面量，日期列接受字符串字面量并按日期格式解析。

## ORDER BY / LIMIT / OFFSET

- 只支持单列排序；`ASC` 为默认值。
- 支持整数、文本和日期列；日期按规范字符串比较，等价于时间顺序。
- 执行顺序：`WHERE` 过滤 → 排序 → `OFFSET` → `LIMIT`。
- `LIMIT`/`OFFSET` 使用非负整数字面量；`OFFSET` 超过结果行数时返回空结果。

## 类型

- `INT` / `INTEGER`：64 位有符号整数；支持负整数字面量。
- `TEXT`：单引号包裹的 UTF-8 文本；字符串中的单引号使用 `''` 转义。序列化长度前缀为 `u16`，超过 65535 字节的值会被截断（已知限制）。
- `DATE` / `DATETIME`：统一存储为 `YYYY-MM-DD HH:mm:ss`；插入时也接受 `YYYY-MM-DD`，会自动补全为 `YYYY-MM-DD 00:00:00`。年、月、日、时、分、秒会做范围校验。

## 标识符与字面量

- 表名和列名仅支持字母、数字和下划线，且不能以数字开头。
- 关键字和类型名大小写不敏感；表名和列名大小写敏感。
- 字符串使用单引号，不支持双引号标识符。
- 不支持 `NULL`、布尔值、浮点数、`CAST`。

## 索引

- 仅支持 `CREATE UNIQUE INDEX index_name ON table(column)`，即单列唯一索引。
- 重复值会导致 `INSERT` 或 `UPDATE` 失败；索引条目会随插入、更新、删除维护，并持久化到数据库文件。
- `SELECT` 目前不使用索引，始终全表扫描；索引只用于唯一性约束检查。
- 不支持非唯一索引、多列联合索引和 `DROP INDEX`。

## 限制

以下语法/能力尚未支持：

- `SELECT` 投影列、`OR`、JOIN、聚合、子查询。
- `UPDATE ... SET` 中的表达式，例如 `count = count - 1`。
- `INSERT INTO table (col1, col2) VALUES (...)` 指定列插入。
- `LIKE` 中的 `_` 通配符。
- `NULL`、`DEFAULT`、`DROP INDEX`、非唯一索引、多列索引。
- 多语句脚本。

## 示例

```sql
CREATE TABLE users (id INT, name TEXT, created_at DATE);
CREATE UNIQUE INDEX idx_users_id ON users(id);

INSERT INTO users VALUES (1, 'alice', '2026-05-01');
INSERT INTO users VALUES (2, 'bob', '2026-05-02');

SELECT * FROM users WHERE name LIKE 'a%';
SELECT * FROM users ORDER BY created_at DESC LIMIT 10 OFFSET 0;

UPDATE users SET name = 'alice_updated' WHERE id = 1;
DELETE FROM users WHERE id = 2;

BEGIN;
INSERT INTO users VALUES (3, 'carol', '2026-05-03');
COMMIT;
```
