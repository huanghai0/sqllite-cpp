# sqllite

`sqllite` 是一个用于学习数据库内核的 C++20 SQLite clone。当前阶段聚焦 CLI MVP：建表、插入、全表查询和单文件持久化。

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
CREATE TABLE users (id INT, name TEXT);
INSERT INTO users VALUES (1, 'alice');
SELECT * FROM users;
.tables
.exit
```

## 模块

- `src/cli/`：REPL 和元命令。
- `src/parser/`：SQL tokenizer、parser 和 statement 生成。
- `src/executor/`：语句执行分发。
- `src/catalog/`：表结构元数据。
- `src/storage/`：简化行存储和数据库文件读写。
