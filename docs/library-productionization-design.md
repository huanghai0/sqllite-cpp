# sqllite 图书管理系统生产化开发文档

## 目标

本文档说明如何把当前学习型 `sqllite` 逐步改造成可支撑小型图书管理系统的数据库内核。重点不是一次性实现完整 SQLite，而是围绕图书管理的真实业务路径，优先补齐数据一致性、写入能力、查询能力和应用接入能力。

当前项目已经具备最小闭环：SQL 解析、执行器、表元数据、行存储、文本文件持久化、B+Tree 唯一索引和 CLI REPL。生产化改造应沿用现有架构边界：

```mermaid
flowchart LR
  App["Library App"] --> Api["sqllite API or Service"]
  Api --> Parser["Parser"]
  Parser --> Executor["Executor"]
  Executor --> Database["Database"]
  Database --> Catalog["Catalog"]
  Database --> Rows["Row Storage"]
  Database --> IndexManager["Index Manager"]
  IndexManager --> BPlusTree["B+Tree"]
  Database --> Persistence["Persistence"]
```

## 业务假设

小型图书管理系统至少包含以下数据和操作：

- 图书：ISBN、书名、作者、分类、馆藏数量、可借数量、创建时间、更新时间。
- 读者：读者编号、姓名、状态、创建时间。
- 借阅记录：图书 ID、读者 ID、借出时间、应还时间、归还时间、状态。
- 核心操作：新增图书、查询图书、借书、还书、删除或停用读者、查看借阅记录。

其中风险最高的是借还书。借书不是单条写入，而是“检查可借数量、写入借阅记录、扣减可借数量”的组合操作；还书也需要“更新借阅记录、恢复可借数量”。这些操作必须具备原子性。

## 当前能力与主要差距

### 已支持

- `CREATE TABLE`
- `CREATE UNIQUE INDEX`
- `INSERT INTO ... VALUES`
- `SELECT * FROM ...`
- `SELECT * FROM ... WHERE col op value`
- `DELETE FROM ...`
- `INT` / `TEXT` / `DATE`
- 单列唯一索引，等值查询可通过索引查找
- 单文件文本格式持久化

### 关键差距

- 没有 `UPDATE`，无法修改库存、归还状态、读者状态。
- 没有事务，借还书无法保证多步操作一起成功或一起失败。
- 没有并发控制，多进程或多请求同时写入可能损坏文件。
- 持久化采用文本文件整体重写，崩溃时存在数据文件损坏风险。
- 查询能力不足，不支持 `AND`、`LIKE`、排序、分页、列投影。
- 只有唯一索引，作者、分类、状态、日期等非唯一查询会全表扫描。
- 只有 CLI REPL，缺少给图书系统调用的稳定 API 或服务入口。

## 总体架构设计

建议保持“Parser -> Executor -> Storage”的主线，同时引入三个生产化边界：

- 应用接入层：屏蔽 REPL，提供稳定 C++ API 或轻量 HTTP 服务。
- 事务与持久化层：把多步写入封装成原子提交。
- 查询规划层：根据 WHERE、排序和索引选择执行路径。

```mermaid
flowchart TB
  subgraph appLayer [Application Layer]
    LibraryUi["Library UI or Backend"]
    LibraryService["Library Service"]
  end

  subgraph dbLayer [sqllite Core]
    PublicApi["Public API"]
    ParserNode["Parser"]
    ExecutorNode["Executor"]
    Planner["Query Planner"]
    TxManager["Transaction Manager"]
    Storage["Database Storage"]
    Indexes["Index Manager"]
  end

  subgraph diskLayer [Disk]
    DbFile["Database File"]
    Journal["Journal or Temp File"]
  end

  LibraryUi --> LibraryService
  LibraryService --> PublicApi
  PublicApi --> ParserNode
  ParserNode --> ExecutorNode
  ExecutorNode --> Planner
  ExecutorNode --> TxManager
  TxManager --> Storage
  Storage --> Indexes
  Storage --> DbFile
  TxManager --> Journal
```

## P0 改造：最低生产可用

### 1. UPDATE

目标：支持更新已有行，并维护索引一致性。

建议 SQL 形态：

```sql
UPDATE books SET available_count = 2 WHERE isbn = '9780000000001';
UPDATE borrow_records SET status = 'RETURNED', returned_at = '2026-05-22 11:00:00' WHERE id = 1001;
```

设计要点：

- 在 `include/sqllite/statement.hpp` 增加 `UpdateStatement`，包含表名、赋值列表和可选 WHERE。
- 在 `src/parser/parser.cpp` 增加 `UPDATE ... SET ... WHERE ...` 解析。
- 在 `src/executor/executor.cpp` 增加 UPDATE 执行分发。
- 在 `include/sqllite/database.hpp` / `src/storage/database.cpp` 增加 `updateRows()`。
- 更新唯一索引列时，必须先验证新值不冲突，再删除旧索引项并写入新索引项。
- 更新失败时不能留下半更新状态。

建议先只支持单表、简单字面量赋值、单条件 WHERE，避免过早引入表达式系统。

验收标准：

- 可以更新单行和多行。
- WHERE 不匹配时返回更新 0 行。
- 更新不存在的表、列或类型不匹配时返回可读错误。
- 更新唯一索引列为重复值时失败，原数据不变。
- 更新后重新打开数据库，数据仍存在。

### 2. 事务与原子持久化

目标：让借书、还书这类多步写入具备原子性。

建议先实现单连接、单写事务：

```sql
BEGIN;
INSERT INTO borrow_records VALUES (...);
UPDATE books SET available_count = 2 WHERE id = 1;
COMMIT;
```

设计要点：

- 新增 `BeginTransactionStatement`、`CommitStatement`、`RollbackStatement`。
- `Database` 增加事务状态，例如 `inTransaction_`、事务前快照或变更日志。
- 事务内写操作先修改内存状态，不立即落盘。
- `COMMIT` 时一次性保存。
- `ROLLBACK` 恢复到事务开始前状态。
- 禁止嵌套事务，返回明确错误。

持久化建议分两阶段：

1. 近期方案：临时文件 + flush/fsync + atomic rename。
2. 后续方案：journal/WAL + checkpoint。

近期保存流程：

```mermaid
sequenceDiagram
  participant Db as Database
  participant Tmp as TempFile
  participant Disk as DbFile

  Db->>Tmp: write full database image
  Db->>Tmp: flush and fsync
  Db->>Disk: atomic rename temp to db
  Db->>Disk: fsync parent directory
```

验收标准：

- `BEGIN` 后多次写入，`ROLLBACK` 能恢复。
- `COMMIT` 后重新打开数据库可见。
- 事务中任一步失败时，上层可以回滚。
- 非事务写入仍保持兼容，内部可视为自动事务。

### 3. 并发控制

目标：防止多个进程或多个请求同时写坏数据库。

小型系统建议采用“多读单写”或更保守的“进程级单写锁”。

设计要点：

- 在打开数据库时建立锁文件，例如 `<db>.lock`。
- 写事务开始时获取独占锁。
- 读操作可先不加锁，或使用共享锁；如果实现成本高，第一阶段可采用全局互斥锁。
- 对嵌入式单进程场景，使用 `std::mutex` 保护 `Database` 写操作。
- 对多进程场景，Linux 下可使用 `fcntl` 文件锁。

验收标准：

- 同一进程多个线程并发写不会破坏内存状态。
- 第二个写者拿不到锁时返回可读错误或等待超时。
- 进程异常退出后，锁不会永久阻塞后续启动。

### 4. 应用接入层

目标：让图书系统通过稳定接口调用数据库，而不是依赖 REPL。

建议先提供 C++ 嵌入式 API，再按需要封装 HTTP：

```cpp
auto db = sqllite::Database::open("library.db");
auto result = db->execute("SELECT * FROM books WHERE isbn = '9780000000001'");
```

设计要点：

- 新增公共入口，如 `include/sqllite/connection.hpp`。
- `Connection` 持有 `Database`，对外提供 `execute(std::string_view sql)`。
- 返回结构统一为状态、列名、行数据、影响行数。
- REPL 改为调用同一套 `Connection` API，避免 CLI 和服务层分叉。
- 如果做 HTTP 服务，应只作为薄封装，不把业务规则写进数据库内核。

验收标准：

- 图书系统可以直接调用 API 执行 SQL。
- REPL 仍可工作。
- API 错误消息不暴露底层崩溃细节。

## P1 改造：让图书系统好用

### 1. 查询条件扩展

目标：支持常见组合查询和模糊检索。

建议分步支持：

- `WHERE a = 1 AND b = 2`
- `WHERE title LIKE '数据库%'`
- 保持单表查询，不引入 JOIN。

设计要点：

- 将 `WhereCondition` 从单条件扩展为表达式树或条件列表。
- 第一阶段只支持 AND 条件列表，避免完整布尔表达式复杂度。
- `LIKE` 先支持 `%` 通配符，优先实现前缀匹配。
- 查询执行先用最可选择的索引拿候选行，再在内存中过滤剩余条件。

验收标准：

- 支持按“读者 ID + 未归还状态”查询借阅记录。
- 支持按书名前缀或包含关键字搜索。
- 不支持的表达式返回明确错误。

### 2. 排序与分页

目标：支撑管理后台列表。

建议 SQL 形态：

```sql
SELECT * FROM books WHERE category = 'database' ORDER BY created_at DESC LIMIT 20 OFFSET 0;
```

设计要点：

- `SelectStatement` 增加 `orderBy`、`limit`、`offset`。
- 执行流程为：索引候选集 -> 条件过滤 -> 排序 -> offset/limit。
- 先实现内存排序，后续再利用 B+Tree 顺序扫描优化。

验收标准：

- 图书列表可分页。
- 借阅记录可按借出时间倒序排列。
- `LIMIT` 必须限制为非负整数，并设置合理上限。

### 3. 非唯一索引

目标：优化作者、分类、状态、日期等高频非唯一查询。

当前 `BPlusTree` 是 key 到单个 `RowId`，唯一索引天然适配。非唯一索引可以选择两种方案：

- 方案 A：B+Tree key 仍是业务值，value 改为 `std::vector<RowId>`。
- 方案 B：复合 key 使用 `(业务值, RowId)`，每条索引记录仍唯一。

推荐方案 B，因为删除单行、范围扫描和序列化更简单。

设计要点：

- `IndexDefinition` 增加 `unique` 字段。
- SQL 支持 `CREATE INDEX` 和 `CREATE UNIQUE INDEX`。
- `IndexManager` 根据 `unique` 决定是否拒绝重复业务值。
- 查询等值条件时，非唯一索引返回多个 `RowId`。
- 删除和更新行时，同步移除对应索引项。

验收标准：

- `CREATE INDEX idx_books_author ON books(author)` 可创建。
- 多本书可以拥有同一作者。
- `SELECT * FROM books WHERE author = 'Alice'` 返回多行并走索引。
- 删除某一本书后，其索引项消失，不影响同作者其他书。

## P2 改造：维护与演进

### 1. 列投影

目标：减少 `SELECT *` 带来的不必要数据返回。

建议支持：

```sql
SELECT isbn, title, available_count FROM books WHERE category = 'database';
```

设计要点：

- `SelectStatement` 增加 `columns` 字段。
- Executor 根据列列表构造结果。
- REPL 输出列名与行值。

### 2. NULL、默认值和指定列 INSERT

目标：让借阅记录中的 `returned_at`、备注等可选字段更自然。

建议支持：

```sql
INSERT INTO borrow_records (id, book_id, reader_id, borrowed_at, status)
VALUES (1, 10, 20, '2026-05-22 11:00:00', 'BORROWED');
```

设计要点：

- `Value` 增加 `NullValue`。
- `ColumnDefinition` 增加 nullable/defaultValue。
- 插入时按列名映射并补默认值。
- 唯一索引对 NULL 的行为需要明确，建议第一阶段禁止唯一索引列为 NULL。

### 3. Schema 演进与运维工具

目标：降低生产后修改数据结构和排障成本。

建议功能：

- `ALTER TABLE ADD COLUMN`
- `DROP INDEX`
- 数据库文件校验命令
- 数据导出命令
- 备份命令

## 推荐数据模型

在现有 SQL 子集增强后，图书系统可以使用以下表结构作为目标：

```sql
CREATE TABLE books (
  id INT,
  isbn TEXT,
  title TEXT,
  author TEXT,
  category TEXT,
  total_count INT,
  available_count INT,
  created_at DATE,
  updated_at DATE
);

CREATE TABLE readers (
  id INT,
  name TEXT,
  status TEXT,
  created_at DATE,
  updated_at DATE
);

CREATE TABLE borrow_records (
  id INT,
  book_id INT,
  reader_id INT,
  borrowed_at DATE,
  due_at DATE,
  returned_at DATE,
  status TEXT
);
```

建议索引：

```sql
CREATE UNIQUE INDEX idx_books_id ON books(id);
CREATE UNIQUE INDEX idx_books_isbn ON books(isbn);
CREATE INDEX idx_books_title ON books(title);
CREATE INDEX idx_books_author ON books(author);
CREATE INDEX idx_books_category ON books(category);
CREATE UNIQUE INDEX idx_readers_id ON readers(id);
CREATE INDEX idx_borrow_reader_status ON borrow_records(reader_id);
CREATE INDEX idx_borrow_book_status ON borrow_records(book_id);
```

如果短期不支持多列索引，可以先使用单列索引加内存过滤。

## 借书流程设计

```mermaid
sequenceDiagram
  participant Service as LibraryService
  participant Db as sqllite

  Service->>Db: BEGIN
  Service->>Db: SELECT book WHERE id = bookId
  Service->>Db: verify available_count > 0
  Service->>Db: INSERT borrow_records
  Service->>Db: UPDATE books SET available_count = available_count - 1
  Service->>Db: COMMIT
```

当前 SQL 不支持表达式赋值，因此第一阶段可以由应用层读出 `available_count` 后计算新值，再执行字面量 UPDATE。后续再考虑支持 `available_count = available_count - 1`。

失败处理：

- 图书不存在：回滚。
- 可借数量为 0：回滚并返回“无可借馆藏”。
- 插入借阅记录失败：回滚。
- 更新库存失败：回滚。

## 还书流程设计

```mermaid
sequenceDiagram
  participant Service as LibraryService
  participant Db as sqllite

  Service->>Db: BEGIN
  Service->>Db: SELECT borrow_record WHERE id = recordId
  Service->>Db: verify status = BORROWED
  Service->>Db: UPDATE borrow_records SET status = RETURNED
  Service->>Db: SELECT book WHERE id = bookId
  Service->>Db: UPDATE books SET available_count = available_count + 1
  Service->>Db: COMMIT
```

## 文件级开发路线

### UPDATE

- 修改 `include/sqllite/statement.hpp`：新增 `Assignment` 和 `UpdateStatement`。
- 修改 `src/parser/parser.cpp`：解析 `UPDATE`、`SET`、赋值列表和可选 WHERE。
- 修改 `src/executor/executor.cpp`：执行 UPDATE 并返回影响行数。
- 修改 `include/sqllite/database.hpp`：声明 `updateRows()`。
- 修改 `src/storage/database.cpp`：实现行匹配、类型校验、索引维护和保存。
- 修改 `tests/parser_tests.cpp`、`tests/executor_tests.cpp`、`tests/storage_tests.cpp`：覆盖解析、执行、持久化和索引冲突。

### 事务与持久化

- 修改 `include/sqllite/statement.hpp`：新增事务语句类型。
- 修改 `src/parser/parser.cpp`：解析 `BEGIN`、`COMMIT`、`ROLLBACK`。
- 修改 `include/sqllite/database.hpp` / `src/storage/database.cpp`：增加事务状态和快照。
- 修改 `src/storage/database.cpp`：将 `save()` 改造为原子保存。
- 增加测试：提交持久化、回滚恢复、嵌套事务报错、事务中失败后可回滚。

### 并发保护

- 新增 `include/sqllite/file_lock.hpp` 和 `src/storage/file_lock.cpp`，封装平台文件锁。
- 修改 `Database::open()` 或写事务入口，获取写锁。
- 单进程内再增加 `std::mutex` 保护写路径。
- 增加测试：同库两个连接竞争写锁。

### 应用接入层

- 新增 `include/sqllite/connection.hpp` 和 `src/connection.cpp`。
- 定义统一 `QueryResult`：列名、行、影响行数、状态。
- 修改 `src/cli/repl.cpp`：通过 `Connection` 执行 SQL。
- 增加测试：用 `Connection` 执行建表、插入、查询、错误 SQL。

### 查询扩展

- 修改 `WhereCondition` 为条件列表或表达式树。
- 修改 parser 支持 `AND`、`LIKE`、`ORDER BY`、`LIMIT`、`OFFSET`。
- 修改 executor 支持过滤、排序和分页。
- 增加测试：组合条件、模糊匹配、排序分页和非法 LIMIT。

### 非唯一索引

- 修改 `IndexDefinition`：增加 `unique`。
- 修改 B+Tree 或索引 key 设计，支持同业务值多行。
- 修改 `IndexManager`：等值查询返回多个 `RowId`。
- 修改数据库插入、删除、更新路径，维护所有索引。
- 增加测试：重复键插入、非唯一查询、删除后索引一致性。

## 测试策略

坚持测试先行，优先覆盖行为而不是实现细节。

测试分层：

- Parser 测试：SQL 能否转成正确 Statement。
- Storage 测试：不经过 SQL，直接验证数据变更、索引维护和持久化。
- Executor 测试：端到端执行 SQL。
- Crash/atomic 测试：模拟保存失败，不应破坏旧数据库。
- Concurrency 测试：多个连接竞争写锁。

每个阶段的最低验证命令：

```sh
cmake -DCMAKE_BUILD_TYPE=Debug -S . -B build
cmake --build build --target sqllite_tests
./build/sqllite_tests
ctest --test-dir build
```

新增测试文件时，需要同步更新：

- `CMakeLists.txt`
- `tests/test_main.cpp`

## 分阶段里程碑

### Milestone 1：可更新

交付内容：

- `UPDATE` 语法和执行。
- 更新后索引一致。
- 更新后持久化正常。

达到后，图书库存和借阅状态可以被修改。

### Milestone 2：可原子写

交付内容：

- `BEGIN` / `COMMIT` / `ROLLBACK`。
- 原子保存。
- 基础写锁。

达到后，借书和还书可以作为事务执行。

### Milestone 3：可被应用调用

交付内容：

- `Connection` API。
- REPL 复用 `Connection`。
- 统一结果和错误模型。

达到后，图书管理系统后端可以嵌入调用。

### Milestone 4：可检索和分页

交付内容：

- `AND`。
- `LIKE`。
- `ORDER BY`。
- `LIMIT` / `OFFSET`。

达到后，图书和借阅记录列表可满足日常使用。

### Milestone 5：可优化

交付内容：

- 非唯一索引。
- 查询路径选择。
- 基础运维工具。

达到后，小数据量生产使用的性能和可维护性更可控。

## 风险与取舍

- 不建议短期实现完整 SQL 表达式系统。先支持字面量赋值、AND 条件和简单 LIKE。
- 不建议短期实现 JOIN。图书系统第一阶段可由应用层拆查询。
- 不建议一开始做复杂 WAL。先做原子保存和事务快照，降低实现风险。
- 如果目标是真正稳定生产，成熟 SQLite/PostgreSQL 仍是更优选择；本项目更适合作为可控范围内的学习型生产化演进。

## 最小生产使用门槛

在投入真实小型图书系统前，至少应满足：

- 支持 `UPDATE`。
- 支持事务提交和回滚。
- 写入具备并发保护。
- 数据保存具备崩溃安全的原子替换。
- 提供应用调用 API。
- 具备自动化测试覆盖借书、还书、重复 ISBN、库存不足、回滚和重启后数据恢复。

