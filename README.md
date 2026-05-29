# sqllite

`sqllite` 是一个用于学习数据库内核的 C++20 SQLite clone。当前阶段支持 `CREATE TABLE`、`CREATE UNIQUE INDEX`、`INSERT`、`SELECT`（含 `WHERE` 多条件、`AND`、`LIKE`、`ORDER BY`、`LIMIT`/`OFFSET`）、`UPDATE`、`DELETE`（均含单条件 `WHERE`）、`BEGIN`/`COMMIT`/`ROLLBACK` 事务、基于 B+Tree 的唯一索引查找、单文件持久化、`INT`/`TEXT`/`DATE` 数据类型、并发写入保护（进程内 `std::mutex` + 跨进程 `fcntl` 文件锁），以及面向应用的嵌入式 `Connection` API。

## 构建

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build
```

## 运行

```sh
./build/sqllite demo.db
```

示例：

```sql
CREATE TABLE users (id INT, name TEXT, created_at DATE);
INSERT INTO users VALUES (1, 'alice', '2026-05-01');
INSERT INTO users VALUES (2, 'bob', '2026-05-02');
UPDATE users SET name = 'alice_updated' WHERE id = 1;
SELECT * FROM users ORDER BY created_at DESC LIMIT 10;
SELECT * FROM users WHERE name LIKE 'a%';
.tables
.exit
```

## 嵌入式 API

应用可以通过 `Connection` 类直接嵌入调用：

```cpp
#include "sqllite/connection.hpp"

auto conn = sqllite::Connection::open("library.db");
auto result = conn.value().execute("SELECT * FROM books WHERE isbn = '9780000000001'");
// result.success, result.columns, result.rows, result.affected_rows
```

## 模块

- `src/cli/`：REPL 和元命令。
- `src/parser/`：SQL tokenizer、parser 和 statement 生成。
- `src/executor/`：语句执行分发。
- `src/catalog/`：表结构元数据。
- `src/storage/`：简化行存储和数据库文件读写。
- `src/btree/`：B+Tree 数据结构（插入、查找、序列化/反序列化）。
- `src/index/`：唯一索引管理，维护列级 B+Tree 索引。
- `src/connection.cpp`：`Connection` 入口类，封装 Parser + Executor 供外部调用。
