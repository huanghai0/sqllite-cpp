# SQL 子集

第一阶段只支持最小 SQL 子集，用于验证解析、执行、存储的闭环。

## 支持语句

```sql
CREATE TABLE table_name (column_name INT, other_column TEXT, created_at DATE);
CREATE UNIQUE INDEX index_name ON table_name(column_name);
INSERT INTO table_name VALUES (1, 'text value', '2026-05-19 15:43:00');
SELECT * FROM table_name;
SELECT * FROM table_name WHERE column_name >= 1;
SELECT * FROM table_name WHERE column_name = 1; -- 命中索引（当存在唯一索引时）
SELECT * FROM table_name WHERE column_name = 1 AND other_column = 'text'; -- AND 条件组合
SELECT * FROM table_name WHERE title LIKE '数据库%'; -- LIKE 前缀匹配（% 通配符）
SELECT * FROM table_name WHERE category = 'database' ORDER BY created_at DESC LIMIT 20 OFFSET 0; -- 排序与分页
DELETE FROM table_name;
DELETE FROM table_name WHERE column_name = 1;
UPDATE table_name SET column_name = 1;
UPDATE table_name SET column_name = 1, other_column = 'new' WHERE column_name = 2;
BEGIN;
COMMIT;
ROLLBACK;
```

``` test sql
CREATE TABLE users (id INT, name TEXT, email TEXT, created_at DATE);

INSERT INTO users VALUES (1, 'alice', 'alice@example.com', '2026-05-01 09:00:00');
INSERT INTO users VALUES (2, 'bob', 'bob@example.com', '2026-05-02 10:30:00');
INSERT INTO users VALUES (3, 'carol', 'carol@example.com', '2026-05-03 11:45:00');
INSERT INTO users VALUES (4, 'dave', 'dave@example.com', '2026-05-04 14:20:00');
INSERT INTO users VALUES (5, 'erin', 'erin@example.com', '2026-05-05 16:10:00');

CREATE UNIQUE INDEX idx_users_id ON users(id);
CREATE UNIQUE INDEX idx_users_email ON users(email);

SELECT * FROM users;
SELECT * FROM users WHERE id = 3;
SELECT * FROM users WHERE email = 'alice@example.com';
SELECT * FROM users WHERE created_at >= '2026-05-03 00:00:00';
SELECT * FROM users WHERE name != 'bob';
SELECT * FROM users ORDER BY name ASC;
SELECT * FROM users ORDER BY created_at DESC LIMIT 3;
SELECT * FROM users ORDER BY created_at DESC LIMIT 2 OFFSET 2;

DELETE FROM users WHERE id = 4;

UPDATE users SET name = 'alice_updated' WHERE id = 1;

SELECT * FROM users;
SELECT * FROM users WHERE id = 4;
```

## 类型

- `INT` / `INTEGER`：64 位有符号整数。
- `TEXT`：单引号包裹的 UTF-8 文本，字符串中的单引号使用 `''` 转义。
- `DATE` / `DATETIME`：日期时间，统一存储为 `YYYY-MM-DD HH:mm:ss`；插入时也接受 `YYYY-MM-DD`，会自动补全为 `YYYY-MM-DD 00:00:00`。

## 嵌入式 API

应用可以通过 `Connection` 类以嵌入式方式调用：

```cpp
auto conn = sqllite::Connection::open("library.db");
auto result = conn.value().execute("SELECT * FROM books WHERE isbn = '9780000000001'");
```

返回的 `QueryResult` 包含：

| 字段 | 类型 | 说明 |
|---|---|---|
| `success` | `bool` | 执行是否成功 |
| `message` | `std::string` | 成功或错误消息 |
| `columns` | `std::vector<std::string>` | 列名（仅 SELECT） |
| `rows` | `std::vector<Row>` | 查询结果行（仅 SELECT） |
| `affected_rows` | `std::size_t` | 受影响的行数（INSERT/UPDATE/DELETE/SELECT） |

## 限制

- `WHERE` 支持单个条件或 `AND` 连接的多个条件（如 `WHERE a = 1 AND b = 'text'`），比较符支持 `=`、`!=`、`<`、`<=`、`>`、`>=`、`LIKE`（`%` 通配符，支持前缀/后缀/包含匹配，如 `LIKE 'abc%'`、`LIKE '%xyz'`、`LIKE '%mid%'`）。当只有一个条件且使用 `=` 比较且该列上存在唯一索引时，`SELECT` 查询会走索引；多条件或 LIKE 时回退到全表扫描，内存中依次过滤。
- `SELECT` 支持 `ORDER BY column [ASC|DESC]` 排序、`LIMIT n` 行数限制、`OFFSET n` 偏移分页。排序在内存中执行，支持整数、文本、日期类型。执行顺序：条件过滤 → 排序 → OFFSET → LIMIT。
- 暂不支持 `OR`、投影列、表达式、普通非唯一索引、多列联合索引、`DROP INDEX`、`UPDATE` 中的表达式赋值（如 `count = count - 1`）、`INSERT INTO table (col1, col2) VALUES (...)` 指定列插入、`LIKE` 中的 `_` 通配符。
- `DELETE` 和 `UPDATE` 的 `WHERE` 同样遵循上述限制。
- 表名和列名仅支持字母、数字和下划线，且不能以数字开头。
- `INSERT` 必须一次提供所有列的值，且值类型需要与列类型一致。
- `Connection::execute()` 每次仅处理单条 SQL 语句。
