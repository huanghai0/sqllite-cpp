# sqllite

`sqllite` 是一个用于学习数据库内核的 C++20 SQLite clone。它实现了从 SQL 解析、执行到单文件存储的完整链路，并提供 CLI REPL 和嵌入式 `Connection` API。

## 当前能力

- **SQL**：`CREATE TABLE`、`CREATE UNIQUE INDEX`、`INSERT`、`SELECT *`、`UPDATE`、`DELETE`，支持 `WHERE ... AND ...`、`ORDER BY`、`LIMIT`/`OFFSET`；`LIKE`（`%`）仅在 `SELECT` 中生效。
- **事务**：`BEGIN` / `COMMIT` / `ROLLBACK`，基于内存快照回滚。
- **索引**：单列唯一索引，用于约束检查（重复值插入/更新失败）；`SELECT` 目前不使用索引，始终全表扫描。
- **存储**：单文件二进制格式，写入采用临时文件 + `fsync` + 原子 rename。
- **并发**：进程内 `std::mutex` + 跨进程 POSIX `fcntl` 文件锁；写操作串行化。
- **数据类型**：`INT`/`INTEGER`（64 位有符号）、`TEXT`、`DATE`/`DATETIME`。
- **接口**：CLI REPL 与 C++ `Connection` API。

## 环境要求

- CMake ≥ 3.20
- 支持 C++20 的编译器（默认使用 clang/clang++）
- spdlog（系统包）

```sh
# macOS
brew install spdlog
# Fedora
sudo dnf install spdlog-devel
```

## 构建与测试

```sh
cmake -DCMAKE_BUILD_TYPE=Debug -S . -B build
cmake --build build -j
ctest --test-dir build --output-on-failure
```

测试使用标准 `assert`，Release/`NDEBUG` 构建会禁用断言，因此测试请使用 Debug 构建。测试二进制也可直接运行：

```sh
./build/sqllite_tests
```

## 运行

```sh
./build/sqllite demo.db
```

省略路径时使用当前目录的 `sqllite.db`。示例会话：

```text
$ ./build/sqllite demo.db
sqllite> CREATE TABLE users (id INT, name TEXT, created_at DATE);
table created
sqllite> INSERT INTO users VALUES (1, 'alice', '2026-05-01');
1 row inserted
sqllite> SELECT * FROM users ORDER BY created_at DESC;
id | name | created_at
1 | alice | 2026-05-01 00:00:00
1 row(s)
sqllite> .exit
```

REPL 元命令：

| 命令 | 说明 |
|---|---|
| `.help` | 显示命令和常用 SQL 示例 |
| `.tables` | 列出表名 |
| `.indexes` | 列出索引（名称、表、列） |
| `.exit` | 退出；EOF 也会退出 |

REPL 按行读取，一行只能执行一条语句。

## 嵌入式 API

```cpp
#include "sqllite/connection.hpp"

#include <iostream>

int main()
{
  auto conn = sqllite::Connection::open("library.db");
  if (!conn.isOk()) {
    std::cerr << "open failed: " << conn.error() << '\n';
    return 1;
  }

  auto result = conn.value().execute(
      "SELECT * FROM books WHERE isbn = '9780000000001'");
  if (!result.success) {
    std::cerr << "query failed: " << result.message << '\n';
    return 1;
  }

  return 0;
}
```

`QueryResult` 字段：

| 字段 | 类型 | 说明 |
|---|---|---|
| `success` | `bool` | 是否执行成功 |
| `message` | `std::string` | 成功消息或错误信息 |
| `columns` | `std::vector<std::string>` | 结果列名（仅 SELECT） |
| `rows` | `std::vector<Row>` | 结果行（仅 SELECT） |
| `affected_rows` | `std::size_t` | INSERT 为 1；UPDATE/DELETE 为实际影响行数；SELECT 为返回行数 |

`Connection::execute()` 每次只接受一条 SQL。`Result<T>::value()` 在失败时会抛出 `std::logic_error`，调用前必须检查 `isOk()`。

## 限制

- 仅支持 `SELECT *`，不支持投影列、`OR`、JOIN、聚合、子查询。
- `UPDATE ... SET` 的右值只能是字面量，不支持表达式。
- 仅支持单列唯一索引；不支持非唯一索引、多列索引和 `DROP INDEX`。
- 不支持 `NULL`、`DEFAULT`、指定列 `INSERT`。
- `Connection::execute()` 一次一条语句；REPL 一行一条语句。

完整语法、类型和边界行为见 [docs/sql-subset.md](docs/sql-subset.md)。

## 文档

- [docs/sql-subset.md](docs/sql-subset.md)：SQL 子集、类型、限制
- [docs/file-format.md](docs/file-format.md)：数据库文件格式
- [docs/roadmap.md](docs/roadmap.md)：尚未实现的能力
- [AGENTS.md](AGENTS.md)：构建测试、代码约定、测试注册、已知问题（面向贡献者/编码助手）

## 目录结构

| 路径 | 内容 |
|---|---|
| `include/sqllite/` | 公共头文件 |
| `src/parser/` | SQL tokenizer 与 parser |
| `src/executor/` | 语句执行与查询过滤 |
| `src/storage/` | 行存储、事务、文件锁、序列化 |
| `src/catalog/` | 表结构元数据 |
| `src/cli/` | REPL 与元命令 |
| `src/btree.cpp`、`src/index.cpp` | B+Tree 与唯一索引管理 |
| `app/` | CLI 入口 |
| `tests/` | 断言式测试 |
| `docs/` | 用户文档 |
